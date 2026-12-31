#!/usr/bin/env python3
"""Check this project's RP2350 ARM-S UF2 against the binary from the same build."""

import argparse
import struct
from pathlib import Path


def check(uf2, binary):
    raw = uf2.read_bytes()
    expected = binary.read_bytes()
    if (
        not expected
        or len(raw) % 512
        or len(raw) // 512 != (len(expected) + 255) // 256
    ):
        raise ValueError("Unexpected firmware or UF2 size")
    blocks = len(raw) // 512
    payload = bytearray()
    for i in range(blocks):
        block = raw[i * 512 : (i + 1) * 512]
        header = struct.unpack_from("<8I", block)
        wanted = (
            0x0A324655,
            0x9E5D5157,
            0x2000,
            0x10000000 + 256 * i,
            256,
            i,
            blocks,
            0xE48BFF59,
        )
        if header != wanted or struct.unpack_from("<I", block, 508)[0] != 0x0AB16F30:
            raise ValueError(f"Invalid UF2 block {i}")
        payload.extend(block[32:288])
    if payload[: len(expected)] != expected or any(payload[len(expected) :]):
        raise ValueError("UF2 payload differs from firmware.bin")
    print(f"PASS  RP2350 ARM-S  {blocks} UF2 blocks  {len(expected)} binary bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "uf2", type=Path, nargs="?", default=Path(".pio/build/pico/firmware.uf2")
    )
    parser.add_argument(
        "binary", type=Path, nargs="?", default=Path(".pio/build/pico/firmware.bin")
    )
    args = parser.parse_args()
    check(args.uf2, args.binary)
