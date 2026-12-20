"""Check the two production DOLs as a DOL relocator would see them."""
import hashlib
import re
from pathlib import Path
import struct
import subprocess
import sys

base = Path("build/KunaiLoader.flash.dol").read_bytes()
external = Path("build/KunaiLoader.dol").read_bytes()
symbols = subprocess.check_output([sys.argv[1], "build/KunaiLoader.elf"], text=True)
# LTO renames file-local symbols it moves between partitions (name.lto_priv.N).
addresses = {re.sub(r"\.lto_priv\.\d+$", "", row.split()[2]): int(row.split()[0], 16)
             for row in symbols.splitlines() if len(row.split()) == 3}
assert len(external) == 2 * len(base)
assert external[0xe4:0xec] == b"KUNAIUP2"
marker = struct.unpack_from(">I", external, 0xec)[0]
assert base[marker:marker+16] == b"KunaiUpdateBase!"
assert not any(base[marker+16:marker+52])
size, digest = struct.unpack_from(">I32s", external, marker+16)
assert size == len(base) and digest == hashlib.sha256(base).digest()
sections = {}
for i in range(18):
    offset, address, length = (struct.unpack_from(">I", external, j + 4*i)[0]
                               for j in (0, 72, 144))
    if length:
        assert offset >= 256 and offset + length <= len(external)
        assert all(address + length <= addr or addr + len(buf) <= address
                   for addr, buf in sections.items())
        sections[address] = external[offset:offset+length]
        if offset <= marker < offset + length:
            assert address + marker - offset == addresses["descriptor"]
assert sections[addresses["__xfb"] - 0x40000000] == base
print("External DOL maps the exact verified flash image to framebuffer scratch")
