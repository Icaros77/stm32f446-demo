#!/usr/bin/env python3
"""The Rust CLI (tools/app) against proto_sim: the real protocol.c and image validation
behind a pseudo-terminal, a RAM flash, exactly what the board does.

Usage: test_cli_rust.py <path to proto_sim> <path to the app binary>
"""

import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

CLI = sys.argv.pop()
SIM = sys.argv.pop()

APP_SIZE = 448 * 1024
APP_BASE = 0x08010000


def make_image(size=0x1234):
    """A minimal valid app image: vectors, a header at 0x200, the CRC the bootloader expects."""
    assert size % 4 == 0
    image = bytearray(os.urandom(size))
    struct.pack_into("<II", image, 0, 0x20020000, APP_BASE + 0x301)     # sp, reset vector (thumb)
    struct.pack_into("<IIII", image, 0x200, 0xB007AB1E, 1, size, 0)     # magic, ver, size, crc hole
    struct.pack_into("<I", image, 0x200 + 16, 1)                        # app_version
    struct.pack_into("<I", image, 0x200 + 12, zlib.crc32(bytes(image)) & 0xFFFFFFFF)
    return bytes(image)


class Sim:
    """proto_sim running in the background; `path` is the pty the CLI talks to."""

    def __init__(self, env=None):
        dump = tempfile.NamedTemporaryFile(delete=False)
        dump.close()
        os.unlink(dump.name)
        self.dump = dump.name
        self.proc = subprocess.Popen([SIM, self.dump], stdout=subprocess.PIPE, text=True,
                                     env={**os.environ, **(env or {})})
        self.path = self.proc.stdout.readline().strip()
        assert self.path.startswith("/dev/"), "proto_sim did not print its pty"

    def dumped(self):
        # BOOT is answered first, the simulator writes its flash dump and exits right after
        self.proc.wait(timeout=10)
        with open(self.dump, "rb") as f:
            return f.read()

    def close(self):
        self.proc.kill()
        self.proc.wait()
        self.proc.stdout.close()
        if os.path.exists(self.dump):
            os.unlink(self.dump)


class CliAgainstSim(unittest.TestCase):
    sim_env = None

    def setUp(self):
        self.sim = Sim(self.sim_env)

    def tearDown(self):
        self.sim.close()

    def cli(self, *args, port=None):
        return subprocess.run(
            [CLI, *args, f"port={port or self.sim.path}"],
            capture_output=True, text=True, timeout=60,
        )

    def image_file(self, image):
        f = tempfile.NamedTemporaryFile(delete=False, suffix=".bin")
        f.write(image)
        f.close()
        self.addCleanup(os.unlink, f.name)
        return f.name

    def test_hello(self):
        result = self.cli("hello")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("version 1", result.stdout)
        self.assertIn("512", result.stdout)

    def test_help_needs_no_port(self):
        result = subprocess.run([CLI, "help"], capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("upload", result.stdout)

    def test_selftest_passes(self):
        result = self.cli("selftest")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("FAIL", result.stdout)
        self.assertIn("all checks passed", result.stdout)

    def test_erase_alone(self):
        result = self.cli("erase")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_boot_before_a_verified_image_is_refused(self):
        result = self.cli("boot")
        self.assertEqual(result.returncode, 1)
        self.assertIn("not ready", result.stderr)

    def test_finish_without_an_image_fails(self):
        result = self.cli("finish")
        self.assertEqual(result.returncode, 1)
        self.assertIn("failed", result.stderr)

    def test_upload_then_boot_puts_the_exact_image_in_flash(self):
        image = make_image()
        result = self.cli("upload", f"file={self.image_file(image)}", "boot")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        flash = self.sim.dumped()
        self.assertEqual(flash[:len(image)], image)
        self.assertEqual(flash[len(image):], b"\xFF" * (APP_SIZE - len(image)))

    def test_upload_of_a_size_not_multiple_of_four_is_padded_with_ff(self):
        odd = make_image(0x1234) + b"\x11\x22"
        result = self.cli("upload", f"file={self.image_file(odd)}", "boot")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        flash = self.sim.dumped()
        self.assertEqual(flash[:len(odd)], odd)
        self.assertEqual(flash[len(odd):len(odd) + 2], b"\xFF\xFF")

    def test_upload_without_boot_does_not_boot(self):
        result = self.cli("upload", f"file={self.image_file(make_image())}")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIsNone(self.sim.proc.poll())
        self.assertFalse(os.path.exists(self.sim.dump))

    def test_a_corrupted_image_is_refused_at_finish_and_never_booted(self):
        image = bytearray(make_image())
        image[0x800] ^= 0xFF
        result = self.cli("upload", f"file={self.image_file(bytes(image))}", "boot")
        self.assertEqual(result.returncode, 1)
        self.assertIn("failed", result.stderr)
        self.assertIsNone(self.sim.proc.poll())
        self.assertFalse(os.path.exists(self.sim.dump))

    def test_a_file_without_a_header_is_refused_before_touching_the_chip(self):
        result = self.cli("upload", f"file={self.image_file(bytes(0x400))}")
        self.assertEqual(result.returncode, 1)
        self.assertIn("image header", result.stderr)

    def test_a_missing_file_is_an_error(self):
        result = self.cli("upload", "file=/does/not/exist.bin")
        self.assertEqual(result.returncode, 1)
        self.assertIn("exist.bin", result.stderr)

    def test_upload_without_a_file_argument_is_refused(self):
        result = self.cli("upload")
        self.assertNotEqual(result.returncode, 0)

    def test_the_app_region_is_erased_before_writing(self):
        image = make_image()
        result = self.cli("upload", f"file={self.image_file(image)}", "boot")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.sim.dumped()[len(image):], b"\xFF" * (APP_SIZE - len(image)))

    def test_missing_port_gives_exit_code_2(self):
        result = self.cli("hello", port="/dev/does-not-exist")
        self.assertEqual(result.returncode, 2, result.stderr)

    def test_unknown_command_is_refused(self):
        result = subprocess.run([CLI, "frobnicate"], capture_output=True, text=True, timeout=10)
        self.assertNotEqual(result.returncode, 0)


class DamagedFrame(CliAgainstSim):
    """One byte of one WRITE frame is corrupted on the way in: the bootloader answers
    'bad crc' without acting on it, and the CLI sends that chunk again."""

    sim_env = {"PROTO_SIM_FLIP_BYTE": "700"}      # inside the payload of the second WRITE

    def test_upload_survives_a_damaged_write_frame(self):
        image = make_image()
        result = self.cli("upload", f"file={self.image_file(image)}", "boot")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.sim.dumped()[:len(image)], image)

    # the inherited tests would hit the damaged byte in unplanned places
    for _name in [n for n in dir(CliAgainstSim) if n.startswith("test_")]:
        locals()[_name] = None


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
