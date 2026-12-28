[← KunaiLoader](../README.md)

# Building and maintaining KunaiLoader

## Build and test

Run all commands from the [KunaiLoader directory](../).

Install Python 3, devkitPPC, MMCE-capable libogc2 and the Jansson, zlib,
xxHash and libsodium PPC portlibs. Run `make` to produce both
`build/KunaiLoader.dol` and `build/KunaiLoader.flash.dol`. Both are
[packed](#packed-dols).
Legacy packaging targets require additional tools or ROM inputs.

The tested Linux container includes the cross compiler and native C compiler.
Run the following command with Docker.

```sh
docker run --rm -v "$PWD:/src" -w /src \
  ghcr.io/extremscorner/libogc2@sha256:81dd56273bbc42aa791d4b379dcb499ec4d14bc80906cd2378876cf8c64355e4 \
  sh -c 'make clean && make && make test'
```

Do not add `-j` on x86-64: the link-time optimizer of this toolchain then
crashes while linking.

GitHub Actions
([kunailoader.yml](../../.github/workflows/kunailoader.yml)) builds and tests
every push in the same container and keeps both DOLs as a workflow artifact.
Pushing a tag also publishes a GitHub release with `KunaiLoader.dol` and
`KunaiLoader.flash.dol`. These builds have no [signed
catalog](#optional-signed-catalog).

`make test` exercises FatFs, simulated EXI, exclusive MMCE, hotkey changes, SD devices and LittleFS
on simulated flash. It checks 480/576-line rendering, framebuffer swaps,
controller input, failed EXI transactions and flash busy timeouts.
With a configured catalog, `make test-packages` runs
a loopback HTTP server and checks every listed DOL plus failure cases.
`make test-depot` uses the real API and CDN, downloads the pinned Swiss and
Cubiboot New UI releases and verifies both files per archive on simulated
FAT16 media. It also checks conflicting and identical companion files.
The online test requires those versions to be current. In the disposable
container above, run `apt-get install -y libsodium23 zlib1g-dev` before
the two network tests.

On hardware, check cold boot from both slots, a shortcut, fallback to SD2SP2 with the file
missing, and memory card availability in a payload that keeps shared mode.

## Refresh Dolphin Depot

The loader requests the live [public catalog](https://api.dolphindepot.org/apps?select=slug,name&is_published=eq.true&order=name.asc)
and shows current releases matching SHA-256 hashes in [releases.h](../source/packages/releases.h).
The console uses HTTP. Titles, download paths, sizes and trusted hashes come
from the build. Network traffic is visible, and a server can hide releases
or replay previously pinned metadata. KunaiLoader checks the entire ZIP
against its pinned hash before extraction and verifies file CRCs and DOL bounds.

To accept new versions or refresh the API and CDN IPv4 addresses, run
`python3 tools/depot.py` with curl installed, review the generated changes
and rebuild. This refresh uses HTTPS. A release whose hash has changed
will disappear until refreshed. The optional signed catalog updates independently.

Supported archives use stored or deflated files in a single ZIP without
an archive comment. The loader accepts up to 128 files, 14 MiB compressed
and 16 MiB combined compressed and expanded, subject to available memory.
The boot DOL must be `apps/<slug>/default.dol`, `ipl.dol`, `default.dol` or
`boot.dol`. Unsupported layouts and oversized expansions fail before saving.
Listing a package does not guarantee that it fits.

## Optional signed catalog

Run the generator with Python 3 and OpenSSL 3 or newer before building.
Use trusted DOLs. Here is an example for sibling checkouts on a LAN.

```sh
python3 tools/catalog.py http://192.168.1.20:8080/ \
  "Swiss r1975=../../swiss_kunai/dist/DOL/swiss_r1975.dol" \
  "CubiBoot New UI=../../cubiboot-new-ui/cubeboot/cubeboot.dol"
```

Replace the example address with the web server's address. The URL can
include a hostname, port and subdirectory. The generator resolves the IPv4
address at build time and retains the HTTP Host header for virtual hosting.
Rebuild after changing the address, URL or signing key. Without this configuration
the loader opens Dolphin Depot directly.

Serve **only** `.catalog/public/` at the configured URL. For a LAN test
with a root URL, run this from KunaiLoader on the server machine, substituting
its own LAN address and port.

```sh
python3 -m http.server 8080 --bind 192.168.1.20 --directory .catalog/public
```

For another web host, copy the public files into its static directory.
Use HTTP 200 responses with Content-Length and no compression, redirects
or chunked encoding. The client uses plain HTTP. It verifies the Ed25519
signature in `index.sig` against the exact bytes of `index.json` before
parsing, then checks each DOL's SHA-256, size and section bounds.
Traffic remains visible and a previously signed catalog can be replayed.

Keep `.catalog/signing.pem` private and backed up. The generated header
contains the public key and endpoint. The entire `.catalog/` directory is
ignored by Git. To update the index, rerun the generator with the complete
list (up to 24 packages, 16 MiB each, subject to available memory) and the
same endpoint and key. Upload the hash-named DOLs before the index and
signature. Existing loaders can fetch the new entries without a rebuild.

## Reproduce the screenshots

After `make test`, run the three host binaries in the same Linux environment.
They render the actual menu with simulated devices and example data.

```sh
build/test-ui --capture
build/test-browser --capture
build/test-system-ui --capture
```

With FFmpeg installed, convert the 640 × 480 framebuffers from the loader directory.

```sh
for screen in home depot buttons ipl sram theme theme-gamecube theme-home home-console; do
  ffmpeg -y -f rawvideo -pix_fmt yuyv422 -s 640x480 \
    -i "build/gui-$screen.yuv" -frames:v 1 "docs/images/$screen.png"
done
```

## Packed DOLs

`tools/pack.py` compresses the linked loader with XZ and puts the unpacker
from `unpacker/` in front of it. This halves the loader in Kunai Flash, so an
update still fits next to Swiss on a 2 MiB flash. Unpacking takes about 0.2
seconds on a GameCube.

- The packed DOL loads at `0x80003100` and unpacks to `0x81300000`, where the
  loader has always run. Its work memory is the 64 KiB below the loader.
- The sections in low memory are contiguous. Launchers copy them from a buffer
  just behind that address, and a gap would overwrite data not yet copied.
- The update descriptor from `source/etc/update.c` stays uncompressed in the
  unpacker, which copies it into the loader. This lets `tools/flash_image.py`
  build the external DOL from the exact flash image, and lets an installed
  loader turn off updates in a DOL it starts.
- A CRC32 protects the packed data. If it does not match, the console stops
  with the previous picture.

`make test` unpacks both DOLs and compares them with the linked loader. The
decoder in `unpacker/xz/` is [XZ Embedded](https://tukaani.org/xz/embedded.html)
(0BSD), taken from Swiss. General DOL packers do not work here: a loader
packed with dolxz hangs, because it runs at a high address.

## GUI assets

The normal build uses the checked-in `assets/gui.bin`. It includes the
background, controller sprites, icon masks and proportional glyphs.
Run these commands only when regenerating the assets.

```sh
npm install --no-save --package-lock=false @napi-rs/canvas@1.2.1 @fontsource/lato@5.3.1
node tools/gui.cjs
```

The header and lid use the original `source/gfx/kunai_logo.h` bitmap.
The Lato glyphs are distributed under the [SIL Open Font License](../assets/Lato-LICENSE.txt).

## 3D console

The turning console comes from `assets/cube.bin`, 21 KB with about 3800
triangles. `source/cube.c` draws it in software with four samples per pixel,
at 30 frames per second on a GameCube. It does not use the graphics hardware,
so the host tests check the same picture and launched programs find the
hardware untouched.

The model is adapted from [Gamecube](https://sketchfab.com/3d-models/gamecube-92dda0599e0b455287b1e817b89b8aa8)
by lily_neko739, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
It was reduced from 107,000 triangles. The vents were rebuilt, the lettering
and inserted memory cards removed, and the Kunai logo and closed card slots
added. To repeat this, download the model as GLB and run:

```sh
pip install numpy scipy networkx trimesh meshoptimizer
python3 tools/cube_model.py gamecube.glb assets/cube.bin
```
