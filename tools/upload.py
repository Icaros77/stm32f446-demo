#!/usr/bin/env python3
"""Talk to the STM32 bootloader over its serial protocol (see bootloader/protocol.c).

    upload.py [-p PORT] [-b BAUD] hello
    upload.py [-p PORT] [-b BAUD] upload firmware.bin [--boot]
    upload.py [-p PORT] [-b BAUD] selftest

Enter the bootloader first: hold the USER button (PC13), press and release RESET, keep
holding for about a second.

Frame, both directions (all numbers little-endian):

    A5 | cmd | len (u16) | payload (len bytes) | crc32 (u32)

The CRC-32 (zlib) covers cmd, len and payload, not the start byte. The reply has the
command or'ed with 0x80 and the payload is [status, data...].

The host is stop-and-wait: it sends one frame and waits for the reply before the next.
"""

import argparse
import struct
import sys
import time
import zlib

START = 0xA5
REPLY_FLAG = 0x80

CMD_HELLO, CMD_ERASE, CMD_WRITE, CMD_FINISH, CMD_BOOT = 1, 2, 3, 4, 5

STATUS_OK, STATUS_BAD_CRC, STATUS_BAD_LENGTH, STATUS_BAD_COMMAND = 0, 1, 2, 3
STATUS_HANDLER_FAILED, STATUS_NOT_READY = 4, 5
STATUS_NAMES = {
    0: "ok",
    1: "bad crc",
    2: "bad length",
    3: "bad command",
    4: "handler failed",
    5: "not ready",
}

APP_SIZE = 448 * 1024          # sectors 4..7
IMAGE_HEADER_OFFSET = 0x200
IMAGE_HEADER_SIZE = 32
IMAGE_MAGIC = 0xB007AB1E
WRITE_OFFSET_SIZE = 4          # a WRITE payload starts with the u32 offset
WRITE_RETRIES = 3              # only for "bad crc": the bootloader did not act on the frame

# Erasing sectors 4..7 stalls the chip for seconds, and the reply is sent only afterwards.
ERASE_TIMEOUT_S = 60.0
DEFAULT_TIMEOUT_S = 2.0


class BootloaderError(Exception):
    pass


def crc32(data):
    return zlib.crc32(data) & 0xFFFFFFFF


def build_frame(cmd, payload=b""):
    body = bytes([cmd]) + struct.pack("<H", len(payload)) + payload
    return bytes([START]) + body + struct.pack("<I", crc32(body))


def read_exact(port, count, deadline):
    """Read exactly `count` bytes or raise on the deadline."""
    data = bytearray()
    while len(data) < count:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise BootloaderError(f"timeout: got {len(data)} of {count} bytes")
        port.timeout = remaining
        chunk = port.read(count - len(data))
        data.extend(chunk)
    return bytes(data)


def read_reply(port, timeout):
    """Return (cmd, status, data) of the next valid reply frame."""
    deadline = time.monotonic() + timeout

    # skip noise until the start byte
    while read_exact(port, 1, deadline)[0] != START:
        pass

    header = read_exact(port, 3, deadline)
    cmd = header[0]
    length = struct.unpack("<H", header[1:3])[0]
    payload = read_exact(port, length, deadline)
    received_crc = struct.unpack("<I", read_exact(port, 4, deadline))[0]

    if received_crc != crc32(header + payload):
        raise BootloaderError("reply has a bad crc")
    if length < 1:
        raise BootloaderError("reply has no status byte")

    return cmd, payload[0], payload[1:]


class Bootloader:
    def __init__(self, port):
        self.port = port

    def send(self, cmd, payload=b"", timeout=DEFAULT_TIMEOUT_S):
        """Send one frame, wait for its reply, return (status, data)."""
        self.port.reset_input_buffer()
        self.port.write(build_frame(cmd, payload))
        self.port.flush()

        reply_cmd, status, data = read_reply(self.port, timeout)

        if reply_cmd != (cmd | REPLY_FLAG):
            raise BootloaderError(f"reply 0x{reply_cmd:02X} does not answer command 0x{cmd:02X}")
        return status, data

    def command(self, cmd, payload=b"", timeout=DEFAULT_TIMEOUT_S):
        """Like send(), but anything other than status ok is an error."""
        status, data = self.send(cmd, payload, timeout)
        if status != STATUS_OK:
            raise BootloaderError(f"command 0x{cmd:02X} failed: {STATUS_NAMES.get(status, status)}")
        return data

    def hello(self):
        data = self.command(CMD_HELLO)
        if len(data) != 3:
            raise BootloaderError(f"hello reply has {len(data)} data bytes, expected 3")
        version, max_payload = struct.unpack("<BH", data)
        return version, max_payload

    def erase(self):
        self.command(CMD_ERASE, timeout=ERASE_TIMEOUT_S)

    def write(self, offset, data):
        payload = struct.pack("<I", offset) + data
        for attempt in range(WRITE_RETRIES):
            status, _ = self.send(CMD_WRITE, payload)
            if status == STATUS_OK:
                return
            if status != STATUS_BAD_CRC:
                raise BootloaderError(
                    f"write at 0x{offset:X} failed: {STATUS_NAMES.get(status, status)}"
                )
            # bad crc: the frame was damaged on the wire, the bootloader did nothing, resend
        raise BootloaderError(f"write at 0x{offset:X}: bad crc {WRITE_RETRIES} times in a row")

    def finish(self):
        self.command(CMD_FINISH)

    def boot(self):
        self.command(CMD_BOOT)


def check_image(image):
    """Refuse files that cannot be an app image before touching the chip."""
    if len(image) > APP_SIZE:
        raise BootloaderError(f"image is {len(image)} bytes, the app region is {APP_SIZE}")
    if len(image) < IMAGE_HEADER_OFFSET + IMAGE_HEADER_SIZE:
        raise BootloaderError("image is too small to contain the image header")
    magic = struct.unpack_from("<I", image, IMAGE_HEADER_OFFSET)[0]
    if magic != IMAGE_MAGIC:
        raise BootloaderError(f"no image header at 0x{IMAGE_HEADER_OFFSET:X} (magic 0x{magic:08X})")


def pad_to_word(image):
    """The flash is programmed in 4-byte words, the last chunk is padded with erased bytes."""
    return image + b"\xFF" * (-len(image) % 4)


def chunks(image, chunk_size):
    for offset in range(0, len(image), chunk_size):
        yield offset, image[offset:offset + chunk_size]


def cmd_hello(boot, _args):
    version, max_payload = boot.hello()
    print(f"bootloader protocol version {version}, max payload {max_payload} bytes")


def cmd_upload(boot, args):
    with open(args.file, "rb") as f:
        image = f.read()
    check_image(image)
    image = pad_to_word(image)

    _, max_payload = boot.hello()
    chunk_size = (max_payload - WRITE_OFFSET_SIZE) // 4 * 4
    if chunk_size <= 0:
        raise BootloaderError(f"bootloader max payload {max_payload} is too small")

    print(f"erasing app region ({APP_SIZE // 1024} KiB), this takes a few seconds ...")
    started = time.monotonic()
    boot.erase()
    print(f"erased in {time.monotonic() - started:.1f} s")

    sent = 0
    for offset, chunk in chunks(image, chunk_size):
        boot.write(offset, chunk)
        sent += len(chunk)
        print(f"\rwriting {sent}/{len(image)} bytes", end="", flush=True)
    print()

    boot.finish()
    print("image verified by the bootloader")

    if args.boot:
        boot.boot()
        print("booting the app")


def cmd_selftest(boot, _args):
    """Exercise the protocol's error paths. Does not touch flash.

    Run it on a freshly reset bootloader: the BOOT check relies on no FINISH having
    succeeded yet.
    """
    failures = []

    def check(name, ok):
        print(f"{'pass' if ok else 'FAIL'}  {name}")
        if not ok:
            failures.append(name)

    version, max_payload = boot.hello()
    check("hello reports version 1 and max payload 512", (version, max_payload) == (1, 512))

    # a frame with one bad crc byte
    frame = bytearray(build_frame(CMD_HELLO))
    frame[-1] ^= 0xFF
    boot.port.reset_input_buffer()
    boot.port.write(bytes(frame))
    _, status, _ = read_reply(boot.port, DEFAULT_TIMEOUT_S)
    check("bad crc is refused with 'bad crc'", status == STATUS_BAD_CRC)
    check("still answers after a bad crc", boot.send(CMD_HELLO)[0] == STATUS_OK)

    status, _ = boot.send(0x42)
    check("unknown command is refused with 'bad command'", status == STATUS_BAD_COMMAND)

    status, _ = boot.send(CMD_HELLO, b"\x00")
    check("hello with a payload is refused with 'bad length'", status == STATUS_BAD_LENGTH)

    status, _ = boot.send(CMD_WRITE, b"\x00\x00\x00\x00")
    check("write without data is refused with 'bad length'", status == STATUS_BAD_LENGTH)

    # oversized length: refused as soon as the 4-byte header arrived
    boot.port.reset_input_buffer()
    boot.port.write(bytes([START, CMD_WRITE]) + struct.pack("<H", 0xFFFF))
    _, status, _ = read_reply(boot.port, DEFAULT_TIMEOUT_S)
    check("oversized length is refused with 'bad length'", status == STATUS_BAD_LENGTH)
    check("still answers after an oversized length", boot.send(CMD_HELLO)[0] == STATUS_OK)

    # half a frame, then silence: dropped after 500 ms
    boot.port.write(bytes([START, CMD_WRITE, 0x10]))
    time.sleep(0.8)
    check("answers after a half frame timed out", boot.send(CMD_HELLO)[0] == STATUS_OK)

    # garbage before a frame is skipped
    boot.port.reset_input_buffer()
    boot.port.write(b"\x00\x13\x37" + build_frame(CMD_HELLO))
    _, status, _ = read_reply(boot.port, DEFAULT_TIMEOUT_S)
    check("noise before the start byte is skipped", status == STATUS_OK)

    status, _ = boot.send(CMD_BOOT)
    check("boot before finish is refused with 'not ready'", status == STATUS_NOT_READY)

    if failures:
        raise BootloaderError(f"{len(failures)} self-test check(s) failed")
    print("all checks passed")


def open_port(name, baud):
    import serial  # imported late so the framing code can be tested without pyserial

    return serial.serial_for_url(name, baudrate=baud, timeout=DEFAULT_TIMEOUT_S)


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("-p", "--port", default="/dev/ttyACM0")
    parser.add_argument("-b", "--baud", type=int, default=115200)
    sub = parser.add_subparsers(dest="command", required=True)

    sub.add_parser("hello").set_defaults(run=cmd_hello)

    up = sub.add_parser("upload")
    up.add_argument("file")
    up.add_argument("--boot", action="store_true", help="start the app after a good upload")
    up.set_defaults(run=cmd_upload)

    sub.add_parser("selftest").set_defaults(run=cmd_selftest)
    return parser.parse_args(argv)


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        port = open_port(args.port, args.baud)
    except Exception as error:  # serial.SerialException and friends
        print(f"upload: cannot open {args.port}: {error}", file=sys.stderr)
        return 2
    try:
        args.run(Bootloader(port), args)
    except (BootloaderError, OSError) as error:
        print(f"upload: {error}", file=sys.stderr)
        return 1
    finally:
        port.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
