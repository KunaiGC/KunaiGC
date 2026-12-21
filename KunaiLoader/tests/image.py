"""Check the two production DOLs as a DOL relocator and the unpacker would see them."""
import hashlib
import lzma
import re
from pathlib import Path
import struct
import subprocess
import sys

MARK = b"KunaiUpdateBase!"
base = Path("build/KunaiLoader.flash.dol").read_bytes()
external = Path("build/KunaiLoader.dol").read_bytes()
raw = Path("build/KunaiLoader.raw.dol").read_bytes()


def symbols(elf):
    # LTO renames file-local symbols it moves between partitions (name.lto_priv.N).
    rows = subprocess.check_output([sys.argv[1], elf], text=True).splitlines()
    return {re.sub(r"\.lto_priv\.\d+$", "", row.split()[2]): int(row.split()[0], 16)
            for row in rows if len(row.split()) == 3}


def load(dol):
    sections = {}
    end = None
    for i in range(18):
        offset, address, length = (struct.unpack_from(">I", dol, j + 4*i)[0]
                                   for j in (0, 72, 144))
        if not length:
            continue
        assert offset >= 256 and offset + length <= len(dol) and not length % 32
        assert all(address + length <= addr or addr + len(buf) <= address
                   for addr, buf in sections.items())
        # A launcher may copy from a buffer just behind the first section.
        # Low sections must be contiguous, or they overwrite later sources.
        assert end in (None, address) or address >= 0x81300000
        end = address + length
        sections[address] = dol[offset:offset+length]
    return sections


def unpack(dol):
    """Return the loader's memory image and its update descriptor."""
    text = load(dol)[0x80003100]
    assert struct.unpack_from(">I", dol, 224)[0] == 0x80003100
    info = stub["pack"] - 0x80003100
    data, size, start, length, descriptor = struct.unpack_from(">5I", text, info)
    image = bytearray(lzma.decompress(load(dol)[data][:size]))
    assert len(image) == length and start == struct.unpack_from(">I", raw, 224)[0]
    # The unpacker's work memory and stack end below the loader.
    assert data + size <= stub["__bss_start"] and stub["__bss_end"] + 0x4000 <= start
    assert descriptor == loader["descriptor"]
    update = text[info+20:info+72]
    assert update[:16] == MARK
    image[descriptor-start:descriptor-start+52] = update
    return image, update


loader, stub = symbols("build/KunaiLoader.elf"), symbols("build/unpack.elf")
image, update = unpack(base)
assert not any(update[16:])
for address, data in load(raw).items():
    assert image[address-0x81300000:address-0x81300000+len(data)] == data
assert len(external) == 2 * len(base) and 2 * len(base) < len(raw)
assert external[0xe4:0xec] == b"KUNAIUP2"
marker = struct.unpack_from(">I", external, 0xec)[0]
assert base[marker:marker+16] == MARK and not any(base[marker+16:marker+52])
size, digest = struct.unpack_from(">I32s", external, marker+16)
assert size == len(base) and digest == hashlib.sha256(base).digest()
image, update = unpack(external)
assert update == external[marker:marker+52]
assert load(external)[loader["__xfb"] - 0x40000000] == base
print("Packed DOLs unpack to the linked loader, external DOL carries the exact flash image")
