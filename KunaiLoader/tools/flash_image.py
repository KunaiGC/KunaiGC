"""Add the unmodified install DOL as an extra, transient GameCube data section."""
import hashlib
from pathlib import Path
import struct
import sys

MARK = b"KunaiUpdateBase!"
FRAME_BYTES = 640 * 576 * 2


def package(base):
    image = bytearray(base)
    if base.count(MARK + bytes(36)) != 1 or len(base) > 2 * FRAME_BYTES or len(base) % 32:
        raise ValueError("Unexpected install image layout")
    if any(base[0xe4:0xf0]):
        raise ValueError("DOL reserved header in use")
    image[0xe4:0xec] = b"KUNAIUP2"
    marker = base.index(MARK + bytes(36))
    struct.pack_into(">I", image, 0xec, marker)
    if base[marker + 16:marker + 52] != bytes(36):
        raise ValueError("Invalid descriptor")
    offsets, addresses, sizes = (struct.unpack_from(">18I", base, n) for n in (0, 72, 144))
    bss, length = struct.unpack_from(">II", base, 216)
    scratch = (bss + length + 31) & ~31
    if not 0x81300000 <= scratch <= 0x81800000 - 2 * FRAME_BYTES:
        raise ValueError("Framebuffer scratch outside MEM1")
    if any(a + n > scratch or o + n > len(base) for o, a, n in zip(offsets, addresses, sizes) if n):
        raise ValueError("Section overlaps update scratch or exceeds image")
    slot = next(i for i in range(7, 18) if not sizes[i])
    for start, value in ((0, len(base)), (72, scratch), (144, len(base))):
        struct.pack_into(">I", image, start + 4 * slot, value)
    struct.pack_into(">I32s", image, marker + 16, len(base), hashlib.sha256(base).digest())
    return image + base


if __name__ == "__main__":
    Path(sys.argv[2]).write_bytes(package(Path(sys.argv[1]).read_bytes()))
