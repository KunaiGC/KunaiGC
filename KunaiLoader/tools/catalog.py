"""Build a static, signed KunaiLoader catalog from trusted DOL files."""
import argparse
import hashlib
import ipaddress
import json
from pathlib import Path
import re
import subprocess
import socket
from urllib.parse import urlsplit

root = Path(__file__).resolve().parents[1] / ".catalog"
web = root / "public"
key = root / "signing.pem"


def openssl(*args):
    return subprocess.check_output(["openssl", *args])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", help="HTTP directory, e.g. http://192.168.1.20:8080/")
    parser.add_argument("packages", nargs="+", metavar="NAME=FILE.dol")
    args = parser.parse_args()
    url = urlsplit(args.base)
    if (url.scheme != "http" or not re.fullmatch(r"[a-zA-Z0-9.-]{1,253}(:[0-9]+)?", url.netloc)
            or url.query or url.fragment or url.port == 0
            or not re.fullmatch(r"/[A-Za-z0-9_./-]{0,95}", url.path or "/")):
        parser.error("Use an HTTP directory without credentials, query or fragment")
    address = ipaddress.IPv4Address(socket.gethostbyname(url.hostname))
    prefix = url.path.rstrip("/") + "/"
    if len(args.packages) > 24:
        parser.error("At most 24 packages")
    web.mkdir(parents=True, exist_ok=True)
    entries = []
    for arg in args.packages:
        name, sep, filename = arg.partition("=")
        if not sep or not re.fullmatch(r"[ -~]{1,36}", name):
            parser.error("Use NAME=FILE.dol with a printable name up to 36 characters")
        data = Path(filename).read_bytes()
        if not 256 <= len(data) <= 16 * 1024 * 1024:
            parser.error(f"Invalid DOL size for {name}")
        digest = hashlib.sha256(data).hexdigest()
        (web / (digest + ".dol")).write_bytes(data)
        entries.append(dict(name=name, size=len(data), sha256=digest))
    if not key.exists():
        openssl("genpkey", "-algorithm", "ED25519", "-out", key)
        key.chmod(0o600)
    public = openssl("pkey", "-in", key, "-pubout", "-outform", "DER")[-32:]
    index = web / "index.json"
    index.write_text(json.dumps({"version": 1, "packages": entries}, indent=2) + "\n")
    signature = openssl("pkeyutl", "-sign", "-rawin", "-inkey", key, "-in", index)
    (web / "index.sig").write_bytes(signature)
    (root / "catalog.h").write_text(
        f'#define CATALOG_HOST "{url.netloc}"\n#define CATALOG_IP "{address}"\n#define CATALOG_PORT {url.port or 80}\n'
        f'#define CATALOG_PATH "{prefix}"\n#define CATALOG_KEY {{{",".join(map(str, public))}}}\n')
    print(f"Generated {len(entries)} entries. Serve only {web} at {args.base}")


if __name__ == "__main__":
    main()
