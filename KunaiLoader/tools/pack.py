"""Pack a loader DOL behind the unpacker in unpacker/."""
import lzma
from pathlib import Path
import struct
import sys

MARK = b"KunaiUpdateBase!" + bytes(36)
BASE = 0x80003100  # See unpacker/link.ld
WORK = 0x812F0000


def flatten(dol):
    offsets, addresses, sizes = (struct.unpack_from(">18I", dol, n) for n in (0, 72, 144))
    sections = [s for s in zip(offsets, addresses, sizes) if s[2]]
    start = min(a for _, a, _ in sections)
    image = bytearray(max(a + n for _, a, n in sections) - start)
    for offset, address, size in sections:
        image[address - start:address - start + size] = dol[offset:offset + size]
    return start, bytes(image)


def pack(unpacker, dol):
    bss, bss_size, entry = struct.unpack_from(">3I", dol, 216)
    start, image = flatten(dol)
    if entry != start or start < WORK + 0x10000 or image.count(MARK) != 1:
        raise ValueError("Unexpected loader layout")
    packed = lzma.compress(image, lzma.FORMAT_XZ, lzma.CHECK_CRC32, filters=[
        {"id": lzma.FILTER_POWERPC},
        {"id": lzma.FILTER_LZMA2, "preset": 9 | lzma.PRESET_EXTREME, "dict_size": 1 << 20,
         "lc": 0, "lp": 2, "pb": 2},
    ])
    text = bytearray(unpacker + bytes(-len(unpacker) % 32))
    if text.count(MARK) != 1:
        raise ValueError("Unexpected unpacker layout")
    data = BASE + len(text)
    struct.pack_into(">5I", text, text.index(MARK) - 20, data, len(packed), start, len(image),
                     start + image.index(MARK))
    padded = packed + bytes(-len(packed) % 32)
    if data + len(padded) > WORK:
        raise ValueError("Packed loader reaches the unpacker's work memory")
    header = bytearray(256)
    for slot, value in ((0, (256, BASE, len(text))), (7, (256 + len(text), data, len(padded)))):
        for table, number in enumerate(value):
            struct.pack_into(">I", header, 72 * table + 4 * slot, number)
    # Keep the loader's BSS, because its end is where the update image goes.
    struct.pack_into(">3I", header, 216, bss, bss_size, BASE)
    return bytes(header + text) + padded


if __name__ == "__main__":
    unpacker, dol, out = map(Path, sys.argv[1:])
    out.write_bytes(pack(unpacker.read_bytes(), dol.read_bytes()))
