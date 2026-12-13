#!/usr/bin/env python3
"""Fill in the CRC of the image header, in the ELF and in the .bin.

The firmware defines a 32-byte header at offset 0x200 (see boot/include/image.h):

    +0 magic  +4 version  +8 size  +12 crc32  +16 app_version  +20..31 reserved

The linker fills in `size`; the CRC is only known after linking. The CRC is zlib's
CRC-32 over bytes [0, size) of the image, with the 4 bytes of the crc field read as zero.

Usage: patch_image.py firmware.elf firmware.bin

The ELF is patched too, because gdb `load` flashes the ELF, and the bootloader would
refuse an image whose CRC is still the placeholder. The .bin is made from the patched ELF,
so the two files cannot disagree.
"""

import struct
import subprocess
import sys
import zlib

HEADER_OFFSET = 0x200
HEADER_SIZE = 32
OFF_MAGIC, OFF_VERSION, OFF_SIZE, OFF_CRC = 0, 4, 8, 12

IMAGE_MAGIC = 0xB007AB1E
IMAGE_HEADER_VERSION = 1
SECTION = ".image_header"


def fail(message):
    print(f"patch_image: error: {message}", file=sys.stderr)
    sys.exit(1)


def objcopy(*args):
    try:
        subprocess.run(["arm-none-eabi-objcopy", *args], check=True)
    except (OSError, subprocess.CalledProcessError) as error:
        fail(f"arm-none-eabi-objcopy failed: {error}")


def image_crc(image, size):
    """CRC of image[0:size] with the crc field counted as four zero bytes."""
    data = bytearray(image[:size])
    data[HEADER_OFFSET + OFF_CRC : HEADER_OFFSET + OFF_CRC + 4] = bytes(4)
    return zlib.crc32(bytes(data)) & 0xFFFFFFFF


def main():
    if len(sys.argv) != 3:
        fail("usage: patch_image.py firmware.elf firmware.bin")

    elf, bin_path = sys.argv[1], sys.argv[2]

    # 1. raw image from the ELF
    objcopy("-O", "binary", elf, bin_path)

    with open(bin_path, "rb") as f:
        image = bytearray(f.read())

    # 2. the header must be where the bootloader expects it, and agree with the file
    if len(image) < HEADER_OFFSET + HEADER_SIZE:
        fail(f"image is only {len(image)} bytes: no room for the header at {HEADER_OFFSET:#x}")

    magic, version, size = struct.unpack_from("<III", image, HEADER_OFFSET)

    if magic != IMAGE_MAGIC:
        fail(f"no image header at {HEADER_OFFSET:#x} (magic {magic:#010x}, expected {IMAGE_MAGIC:#010x})")

    if version != IMAGE_HEADER_VERSION:
        fail(f"header version {version}, this script knows {IMAGE_HEADER_VERSION}")

    if size != len(image):
        fail(f"header says size {size}, but the image is {len(image)} bytes "
             f"(linker script and header disagree)")

    if size % 4 != 0:
        fail(f"image size {size} is not a multiple of 4")

    # 3. compute and store the crc
    crc = image_crc(image, size)
    struct.pack_into("<I", image, HEADER_OFFSET + OFF_CRC, crc)

    # 4. write the patched header back into the ELF, then rebuild the .bin from it
    header_file = bin_path + ".header"
    with open(header_file, "wb") as f:
        f.write(image[HEADER_OFFSET : HEADER_OFFSET + HEADER_SIZE])

    objcopy("--update-section", f"{SECTION}={header_file}", elf)
    objcopy("-O", "binary", elf, bin_path)

    with open(bin_path, "rb") as f:
        final = f.read()

    if final != bytes(image):
        fail("the .bin made from the patched ELF differs from the patched image")

    print(f"patch_image: {len(final)} bytes, crc32 {crc:#010x}")


if __name__ == "__main__":
    main()
