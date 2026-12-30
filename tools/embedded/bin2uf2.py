#!/usr/bin/env python3
"""A flat firmware image as a .uf2, the file a Pico takes when it is held in BOOTSEL
and shows up as a drive.

    python bin2uf2.py thermostat.bin thermostat.uf2 [--base 0x10000000] [--family rp2350-arm-s]

The Pico SDK makes this file with picotool, which it builds for the host -- and that
needs a host C++ compiler the cross-build otherwise does not. This is the same
container written directly: 512-byte blocks of 256 bytes of flash each.

For an RP2350 the first block is the one picotool also writes (its --abs-block): a
block for the last page of the flash's address space, of the "absolute" family, which
keeps the A2 chip's boot ROM from mistaking where a partition-less image goes (the
chip's erratum E10).

Not tried on a board by whoever wrote it. If the drive does not take the file, the
.elf beside it is the same firmware for a debug probe, and
thermostat-pico.ps1 -Uf2 has picotool make the file.
"""
import argparse
import struct
import sys

MAGIC0, MAGIC1, MAGIC_END = 0x0A324655, 0x9E5D5157, 0x0AB16F30
FAMILY_PRESENT = 0x00002000
FAMILIES = {
    "rp2040": 0xE48BFF56,
    "absolute": 0xE48BFF57,
    "rp2350-arm-s": 0xE48BFF59,
    "rp2350-riscv": 0xE48BFF5A,
    "rp2350-arm-ns": 0xE48BFF5B,
}
PAGE = 256


def block(addr, data, number, total, family):
    head = struct.pack("<8I", MAGIC0, MAGIC1, FAMILY_PRESENT, addr, PAGE, number, total, family)
    return head + data.ljust(476, b"\0") + struct.pack("<I", MAGIC_END)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("bin")
    ap.add_argument("uf2")
    ap.add_argument("--base", default="0x10000000", help="where the image's first byte goes (the flash's start)")
    ap.add_argument("--family", default="rp2350-arm-s", choices=sorted(FAMILIES))
    ap.add_argument("--no-abs-block", action="store_true", help="leave out the RP2350's first block")
    a = ap.parse_args()

    image = open(a.bin, "rb").read()
    if not image:
        sys.exit("bin2uf2: the image is empty")
    base = int(a.base, 0)
    pages = [image[i:i + PAGE].ljust(PAGE, b"\0") for i in range(0, len(image), PAGE)]
    out = bytearray()
    if a.family.startswith("rp2350") and not a.no_abs_block:
        out += block(0x10FFFF00, b"\xEF" * PAGE, 0, 2, FAMILIES["absolute"])
    for n, page in enumerate(pages):
        out += block(base + n * PAGE, page, n, len(pages), FAMILIES[a.family])
    open(a.uf2, "wb").write(out)
    print(f"bin2uf2: {a.uf2}, {len(pages)} pages of flash from {base:#x}, {len(out):,} bytes")


if __name__ == "__main__":
    main()
