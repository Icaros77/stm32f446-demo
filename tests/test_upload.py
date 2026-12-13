#!/usr/bin/env python3
"""Tests for tools/upload.py: the framing on its own, and the whole upload against proto_sim
(the real protocol.c and image validation behind a pseudo-terminal).

Usage: test_upload.py <path to proto_sim>
"""

import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import upload  # noqa: E402

SIM = sys.argv.pop(1) if len(sys.argv) > 1 else "./proto_sim"

APP_BASE = 0x08010000


def make_image(size=0x1234):
    """A minimal valid app image: vectors, a header at 0x200, the CRC the bootloader expects."""
    assert size % 4 == 0
    image = bytearray(os.urandom(size))
    struct.pack_into("<II", image, 0, 0x20020000, APP_BASE + 0x301)     # sp, reset vector (thumb, after the header)
    struct.pack_into("<IIII", image, 0x200, 0xB007AB1E, 1, size, 0)     # magic, ver, size, crc hole
    struct.pack_into("<I", image, 0x200 + 16, 1)                        # app_version
    struct.pack_into("<I", image, 0x200 + 12, zlib.crc32(bytes(image)) & 0xFFFFFFFF)
    return bytes(image)


class Sim:
    """proto_sim running in the background; `path` is the pty the script talks to."""

    def __init__(self, env=None):
        self.dump = tempfile.NamedTemporaryFile(delete=False)
        self.dump.close()
        os.unlink(self.dump.name)
        self.proc = subprocess.Popen([SIM, self.dump.name], stdout=subprocess.PIPE, text=True,
                                     env={**os.environ, **(env or {})})
        self.path = self.proc.stdout.readline().strip()
        assert self.path.startswith("/dev/"), "proto_sim did not print its pty"

    def dumped(self):
        # BOOT is answered first, the simulator writes its flash dump and exits right after
        self.proc.wait(timeout=10)
        with open(self.dump.name, "rb") as f:
            return f.read()

    def close(self):
        self.proc.kill()
        self.proc.wait()
        self.proc.stdout.close()
        if os.path.exists(self.dump.name):
            os.unlink(self.dump.name)


class FramingTests(unittest.TestCase):
    def test_hello_frame_is_the_documented_bytes(self):
        frame = upload.build_frame(upload.CMD_HELLO)
        self.assertEqual(frame[:4], bytes([0xA5, 0x01, 0x00, 0x00]))
        self.assertEqual(struct.unpack("<I", frame[4:])[0], zlib.crc32(b"\x01\x00\x00"))
        self.assertEqual(len(frame), 8)

    def test_crc_does_not_cover_the_start_byte(self):
        frame = upload.build_frame(upload.CMD_WRITE, b"\x01\x02\x03")
        body, crc = frame[1:-4], struct.unpack("<I", frame[-4:])[0]
        self.assertEqual(crc, zlib.crc32(body))

    def test_length_is_little_endian_u16(self):
        frame = upload.build_frame(upload.CMD_WRITE, bytes(0x0123))
        self.assertEqual(frame[2:4], bytes([0x23, 0x01]))

    def test_pad_to_word(self):
        self.assertEqual(upload.pad_to_word(b"\x01"), b"\x01\xFF\xFF\xFF")
        self.assertEqual(upload.pad_to_word(b"\x01\x02\x03\x04"), b"\x01\x02\x03\x04")
        self.assertEqual(upload.pad_to_word(b""), b"")

    def test_chunks_cover_everything_in_order(self):
        data = bytes(range(256)) * 5
        parts = list(upload.chunks(data, 508))
        self.assertEqual(b"".join(c for _, c in parts), data)
        self.assertEqual([o for o, _ in parts], list(range(0, len(data), 508)))

    def test_every_chunk_offset_is_word_aligned(self):
        for offset, _ in upload.chunks(bytes(5000), 508):
            self.assertEqual(offset % 4, 0)

    def test_check_image_refuses_a_file_without_header(self):
        with self.assertRaises(upload.BootloaderError):
            upload.check_image(bytes(0x400))

    def test_check_image_refuses_a_tiny_file(self):
        with self.assertRaises(upload.BootloaderError):
            upload.check_image(bytes(16))

    def test_check_image_refuses_a_file_bigger_than_the_app_region(self):
        with self.assertRaises(upload.BootloaderError):
            upload.check_image(bytes(upload.APP_SIZE + 4))

    def test_check_image_accepts_a_valid_image(self):
        upload.check_image(make_image())


class AgainstSimTests(unittest.TestCase):
    sim_env = None

    def setUp(self):
        self.sim = Sim(self.sim_env)

    def tearDown(self):
        self.sim.close()

    def run_cli(self, *args):
        return subprocess.run(
            [sys.executable, os.path.join(os.path.dirname(upload.__file__), "upload.py"),
             "-p", self.sim.path, *args],
            capture_output=True, text=True, timeout=60,
        )

    def write_image(self, image):
        f = tempfile.NamedTemporaryFile(delete=False, suffix=".bin")
        f.write(image)
        f.close()
        self.addCleanup(os.unlink, f.name)
        return f.name

    def test_hello(self):
        result = self.run_cli("hello")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("version 1", result.stdout)
        self.assertIn("512", result.stdout)

    def test_selftest_passes(self):
        result = self.run_cli("selftest")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("FAIL", result.stdout)

    def test_upload_then_boot_puts_the_exact_image_in_flash(self):
        image = make_image()
        result = self.run_cli("upload", self.write_image(image), "--boot")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        flash = self.sim.dumped()
        self.assertEqual(flash[:len(image)], image)
        self.assertEqual(flash[len(image):], b"\xFF" * (upload.APP_SIZE - len(image)))

    def test_upload_of_a_size_not_multiple_of_four_is_padded_with_ff(self):
        image = make_image(0x1234)
        odd = image + b"\x11\x22"                 # 2 stray bytes after the image, not word sized
        result = self.run_cli("upload", self.write_image(odd), "--boot")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        flash = self.sim.dumped()
        self.assertEqual(flash[:len(odd)], odd)
        self.assertEqual(flash[len(odd):len(odd) + 2], b"\xFF\xFF")

    def test_upload_without_boot_does_not_boot(self):
        result = self.run_cli("upload", self.write_image(make_image()))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIsNone(self.sim.proc.poll())                 # still running
        self.assertFalse(os.path.exists(self.sim.dump.name))    # nothing dumped

    def test_a_corrupted_image_is_refused_at_finish_and_never_booted(self):
        image = bytearray(make_image())
        image[0x800] ^= 0xFF                                    # crc no longer matches
        result = self.run_cli("upload", self.write_image(bytes(image)), "--boot")
        self.assertEqual(result.returncode, 1)
        self.assertIn("failed", result.stderr)
        self.assertIsNone(self.sim.proc.poll())
        self.assertFalse(os.path.exists(self.sim.dump.name))

    def test_a_file_without_a_header_is_refused_before_touching_the_chip(self):
        result = self.run_cli("upload", self.write_image(bytes(0x400)))
        self.assertEqual(result.returncode, 1)
        self.assertIn("image header", result.stderr)

    def test_the_app_region_is_erased_before_writing(self):
        # the simulated flash starts as 0x00, so only an erase can leave 0xFF behind the image
        image = make_image()
        result = self.run_cli("upload", self.write_image(image), "--boot")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.sim.dumped()[len(image):], b"\xFF" * (upload.APP_SIZE - len(image)))

    def test_missing_port_gives_exit_code_2(self):
        result = subprocess.run(
            [sys.executable, os.path.join(os.path.dirname(upload.__file__), "upload.py"),
             "-p", "/dev/does-not-exist", "hello"], capture_output=True, text=True)
        self.assertEqual(result.returncode, 2)


class DamagedFrameTests(AgainstSimTests):
    """One byte of one WRITE frame is corrupted on the way in: the bootloader answers
    'bad crc' without acting on it, and the script resends that chunk."""

    sim_env = {"PROTO_SIM_FLIP_BYTE": "700"}      # inside the payload of the second WRITE

    def test_upload_survives_a_damaged_write_frame(self):
        image = make_image()
        result = self.run_cli("upload", self.write_image(image), "--boot")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.sim.dumped()[:len(image)], image)

    # the inherited tests would hit the damaged byte in unplanned places, run only the one above
    for _name in [n for n in dir(AgainstSimTests) if n.startswith("test_")]:
        locals()[_name] = None


if __name__ == "__main__":
    unittest.main()
