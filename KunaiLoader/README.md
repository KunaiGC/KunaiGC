# KunaiLoader

KunaiLoader is a GameCube DOL loader for KunaiGC, based on iplboot.
KunaiRecovery loads `KunaiLoader.dol` from internal LittleFS. The external
payload defaults to `/KUNAIGC/ipl.dol` on FAT or exFAT.

## Boot controls

KunaiLoader offers USB Gecko uploads before START, hotkeys and all storage.
It polls both slots, checking B first, so an idle adapter in B does not
block a sender in A. Press Z while waiting to enter the menu. A failed
upload or disconnected adapter lets the boot search continue.

After USB, hold START to try internal `swiss.dol` and skip the default IPL.
With no boot shortcut, a configured IPL is tried before the DOL search.
An explicit LittleFS
assignment for the selected key (or Default) takes priority over SD and
MMCE. Missing or invalid internal targets fall through to SD Gecko B,
MMCE B, SD Gecko A, MMCE A, then SD2SP2.

Hold A, B, X, Y, Left, Right or Up during boot to use an assignment.
With no shortcut held, the **Default** assignment applies. Down pauses
handoff, Z opens the KunaiGC menu and START retains its internal boot slot.

The menu automatically selects progressive scan when libogc2 detects a
component-capable output, even with progressive scan disabled in SRAM.
NTSC, MPAL and PAL60 use 480p, and PAL50 uses 576p. Standard analog AV
uses 480i or 576i. Hold **L** at power-on to force interlaced output for
this boot, or **L + Z** to open the menu in that mode if the screen stays
black. Check the active mode in **System Tools → System Information**.
This does not change SRAM settings. Launched software can select its own
video mode. The menu uses two framebuffers and TV-safe margins.
Opening the menu does not write a counter to flash. All four ports work for
shortcuts, menus and download cancellation.

The loader checks DOL section bounds and the entry point before launch.
If no valid payload is found, press A to retry or Z to open the menu.

### GUI v2

Hold Z to open the graphical menu. Up/Down moves the highlight, A opens the
selection and B goes back. The white arrows on each D-pad icon show the
active directions. Left/Right moves by five entries on paged lists.
B on the home screen resumes normal boot. The default preview shows the
verified default IPL when available, otherwise the first valid internal or
card DOL. The preview excludes USB and the internal START slot.
The network indicator reflects the current IP configuration. Opening the
menu alone does not start DHCP.

- **Launch** browses a device and runs a validated DOL without changing any hotkeys.
- **Download packages** opens Dolphin Depot or a configured signed catalog.
- **Boot hotkeys** edits assignments on the selected device.
- **Flash Manager** lets you delete internal DOLs and open FlashUpdater.
- **System Tools** opens the IPL and SRAM managers, system information
  and Kunai Hardware. Leaving Kunai Hardware releases passthrough.

### System Tools

**IPL Manager** reads the original 2 MiB ROM twice in blocks and compares
the reads. Inspect shows CRC32, SHA-256 and the revision when recognized.
Backup saves the original ROM bytes without decryption. Press B to cancel
during the read. The loader never writes to the original IPL ROM.

**Boot plain IPL once** is experimental. Select a plain 2 MiB `.bin`
image from SD or MMCE. The loader recognizes retail BS2 revisions by
length and XXH3, selects the corresponding video standard and uses its
low-memory DOL relocator to start BS2 from RAM after START confirmation.
The confirmation screen shows the revision, region family, source, CRC32
and SHA-256 of the entire file. NTSC revisions are shared by the USA and
Japan. The loader checks the boot code against known revisions and validates
its memory layout before confirmation. The full-file digest lets you compare
the selected image with your own trusted copy. Press B to cancel.

Supported revisions are NTSC 1.0, 1.1 and both 1.2 variants, PAL 1.0 and
1.2, and MPAL 1.1. A raw encrypted backup cannot be used directly.
The loader does not change the NTSC-U/J hardware region or patch disc
checks. A different TV standard can cause a blank display. Back up SRAM
first because the running IPL can change settings.

**Set default IPL** in System Tools → IPL Manager lets you choose where
to keep a supported plain 2 MiB image. Test it once before making it the
default. Select the source file and press START to confirm.

- **Keep on SD / MMCE** saves the device, path and SHA-256 digest on
  LittleFS. On 2 MiB chips the manager goes directly to card selection.
- **Install to Kunai Flash** is available on 4, 8 and 16 MiB chips. It
  stores the full image with its settings in `/KUNAIGC/ipl-v1.cfg` and
  boots without a card. Installation needs room for a new copy plus
  filesystem overhead while the previous default remains in place.
  KunaiLoader reads back and compares the staged file before replacing
  the default. Keep power on throughout the write and verification.

KunaiLoader checks the full image digest and BS2 revision at each boot.
If verification fails or the source is missing, normal DOL boot applies.
USB Gecko, START and button assignments still take priority. Hold Z to
return to the menu. **Clear default IPL** removes the setting and any
installed copy. Switching to a card also removes the installed copy.
The source file, original console ROM and DOL assignments are preserved.

**SRAM Manager** saves 64-byte backups. In the editor, use Up/Down to
select language, sound, progressive scan, PAL60 or horizontal position.
Left/Right changes the value, B discards it and X opens the backup and
save flow. The editor preserves device IDs. Restore accepts a 64-byte
`.bin` and replaces all bytes, including memory card and wireless IDs.
Keep the original filename for full CRC verification. Other names receive
only the settings checksum and range checks. Use trusted backups.

Before either write, START confirms the operation. KunaiLoader saves and
verifies the old SRAM on the selected card, checks that the console SRAM
has not changed and reads back the new values from hardware. A failed
verification after writing requires checking SRAM before continuing.
Backups are stored as `/KUNAIGC/Backups/sram-XXXXXXXX.bin` or
`ipl-XXXXXXXX.bin`, where the eight digits encode the CRC32. Identical
backups are reused. Conflicting files are kept. MMCE writes temporarily
request exclusive access.

**System Information** shows the console type code, current video mode,
flash JEDEC ID, RTC, SRAM clock bias, settings status and EXI device IDs.
The ROM revision identifiers come from [Dolphin](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/Core/Boot/Boot.cpp)
and the BS2 identifiers from [Swiss](https://github.com/emukidid/swiss-gc/blob/master/cube/swiss/source/nkit.c).

### Kunai Flash Manager

The header shows free and total LittleFS capacity in KiB. The bar shows
allocated space and turns pink at 90% usage. Capacity excludes the reserved
recovery area. The display refreshes after flash operations. An unavailable
filesystem is never formatted automatically.

Select **Flash Manager → Delete a DOL**, browse to a file, and confirm its
full path with START. B cancels. Deletion also clears matching internal
assignments. Deleting `/swiss.dol` frees the START slot. The manager hides
and protects `/KunaiLoader.dol` and cannot delete folders or non-DOL files.

To update, boot the external **KunaiLoader.dol**, open **Flash Manager →
FlashUpdater** and confirm with START. Keep power on. The external build
carries an exact copy of **KunaiLoader.flash.dol** in a transient DOL section
captured before video initialization. FlashUpdater checks its SHA-256 digest,
stages it on LittleFS, reads it back and compares every byte before atomically
replacing `/KunaiLoader.dol`. Leave enough space for both versions during the
update. A matching interrupted staging file can be retried. Recovery firmware,
other homebrew and settings stay in place.

KunaiRecovery does not pass a boot-source flag. The installed compact build
has no update payload. KunaiLoader also disables it for internal chainloads
and skips installation if the same compact or external build is already at
the recovery path. For manual installation, use the smaller
**KunaiLoader.flash.dol** renamed to **KunaiLoader.dol** on LittleFS.

### Assign boot hotkeys

Hold Z and select **Boot hotkeys**. Pick Internal Flash (LittleFS), MMCE A/B, SD
Gecko A/B or SD2SP2. Each row shows the assigned filename, an existing
legacy file or **Unassigned**. Choose a row with Up/Down and press A to browse.
Press A to enter a folder or select a DOL, Left/Right to page and B to go
up one folder. START confirms the new assignment. X on a row restores
the original lookup after confirmation. Neither operation moves the DOL.

Internal Flash is also available under **Launch**. Its browser shows free
space in KiB and hides the recovery loader's `/KunaiLoader.dol` to prevent
recursive boot. Internal assignments use the same paths as card assignments
on a separate LittleFS volume. Changes use an atomic rename. Clearing an
internal assignment with X returns that key to the external search order.
Only START has an implicit internal filename.

Each card stores assignments in `/KUNAIGC/<button>.key`, for example
`/KUNAIGC/x.key` or `/KUNAIGC/default.key`. Each file contains one absolute
DOL path without a trailing newline. If no mapping is present or the target
cannot be read or fails validation, the loader checks the original file on that device, such as
`/x.dol`, `/left.dol` or `/KUNAIGC/ipl.dol`, then continues in device order.
A file on a higher-priority card can take precedence over a later card.
Each button uses its own staging and backup files, such as `x.new` and
`x.bak`. If power fails between renames and the main assignment is missing,
boot uses the previous backup. The next edit restores it before writing.

## MMCE

Use a card supporting MMCE block reads (protocol 1.1 or later), such as
FlipperMCE, in either memory card slot. Booting, browsing and downloading
to RAM leave memory card emulation active. Installing to MMCE or editing a
hotkey requests exclusive microSD access on the selected slot. This temporarily
disables memory card emulation. Keep the device inserted until the write
finishes. KunaiLoader unmounts FatFs and checks for shared mode before
reporting success. The launched application controls its own access.

The shared EXI reader is adapted from CubiBoot's `emu/mmce.c`.
After identifying an MMCE device, KunaiLoader waits up to five seconds
for the card image to load and the device to report its access mode.
It can restart the initial sector-zero read after a reconnect. A card
change during a file read aborts the load. Each sector has a one-second
timeout, with up to three retries for the unread sectors.
A failed read discards the payload and allows the next device to boot.
Mode changes wait up to five seconds for the card interrupt. Each write
waits for the final sector acknowledgement. An unconfirmed write is never
retried automatically. If shutdown fails, check the card mode before use.

## Download packages

Hold Z during boot and choose **Download packages**.
[Dolphin Depot](https://dolphindepot.org/apps/) is the default source. No
local server is required. If a signed catalog is configured, select either
source with Up/Down and A. Only opening a source starts DHCP.

Use Up/Down to browse, Left/Right to change pages, A to download and B
to cancel during transfer. After verification, choose a destination.
Press X on this screen to inspect any companion files.

- **RAM** launches the DOL once without saving.
- **MMCE A/B, SD Gecko A/B or SD2SP2** opens the hotkey picker. Select
  Default, a button, or **Install without assigning a hotkey**. Press A to
  review the install and START to confirm. X switches
  between a Depot package's original path and `/KUNAIGC/apps/<slug>.dol`.
  Companions keep their archive paths. Y toggles a DOL-only install.
- **Internal Flash (LittleFS)** saves only the DOL to LittleFS as `swiss.dol`,
  the filename used by START regardless of the app. Press START again to
  confirm. Leave power on until completion. This can take several minutes.

RAM and START launches may need companion files already on the card. Existing boot files are never replaced. Matching companions are
reused. If a companion differs, installation stops before writing anything.
Swiss v0.7.0 and Cubiboot New UI v1.13.0 ship different versions of
`/swiss/patches/apploader.img`, so use separate cards for full installs.
To keep both DOLs on one card, select **DOL only** for the second app and
confirm with START. The existing apploader stays intact. Check compatibility
before relying on features that use it.

SD and MMCE writes stage each file through `/KUNAI.TMP` and install the boot file
last, then update the hotkey. A failed transfer to storage can leave completed companions or a
staging file. Internal writes use `package.tmp` and verify by reading back.

### Refresh Dolphin Depot

The loader requests the live [public catalog](https://api.dolphindepot.org/apps?select=slug,name&is_published=eq.true&order=name.asc)
and shows current releases matching SHA-256 hashes in `source/packages/releases.h`.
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

### Optional signed catalog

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

## GUI assets

The normal build uses the checked-in `assets/gui.bin`. It includes the
background, console, controller sprites, icon masks and proportional glyphs. To regenerate it
from the repository root's KunaiLoader directory, run:

```sh
npm install --no-save --package-lock=false @napi-rs/canvas@1.2.1 @fontsource/lato@5.3.1
node tools/gui.cjs
```

The header and lid use the original `source/gfx/kunai_logo.h` bitmap.
The console image is adapted from [Gamecube-console.png](https://commons.wikimedia.org/wiki/File:Gamecube-console.png)
by Evan-Amos and Alphathon. The controller, cable and card were removed,
the image resized and the Kunai jewel added during packing. The photo and
its adaptations are [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/).
The Lato glyphs are distributed under the [SIL Open Font License](assets/Lato-LICENSE.txt).

## Build and test

With Python 3, devkitPPC, MMCE-capable libogc2 and the Jansson, zlib, xxHash and libsodium
PPC portlibs installed, run `make` in this directory. The default output is `build/KunaiLoader.dol`. Legacy packaging
targets are separate and require additional tools or ROM inputs.

The tested Linux container includes the cross compiler and native C compiler.
Run from this directory with Docker:

```sh
docker run --rm -v "$PWD:/src" -w /src \
  ghcr.io/extremscorner/libogc2@sha256:81dd56273bbc42aa791d4b379dcb499ec4d14bc80906cd2378876cf8c64355e4 \
  sh -c 'make clean && make -j4 && make test'
```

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

On hardware, check
cold boot from both slots, a shortcut, fallback to SD2SP2 with the file
missing, and memory card availability in a payload that keeps shared mode.
