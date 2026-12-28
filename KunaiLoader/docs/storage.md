[← KunaiLoader](../README.md)

# Storage and boot hotkeys

## Connected devices

Device lists show only what is plugged in: **MMCE A/B** for an MMCE device,
**SD Gecko A/B** for an adapter with a card and **SD2SP2** for a card in serial
port 2. Memory cards, USB Geckos, network adapters and empty adapters are not
listed. The list follows cards that are inserted or removed while it is shown.

## Assign boot hotkeys

Hold Z and select **Boot hotkeys**. Pick Internal Flash (LittleFS) or a
connected device. Each row shows the assigned filename, an existing
legacy file or **Unassigned**. Choose a row with Up/Down and press A to browse.
Press A to enter a folder or select a DOL, Left/Right to page and B to go
up one folder. START confirms the new assignment. X on a row restores
the original lookup after confirmation. Neither operation moves or deletes a DOL.

The **START** row sets what boots when START is held at power-on. Without an
assignment it boots `/swiss.dol`, and without that file the default DOL,
skipping a default IPL.

### Internal Flash

For Internal Flash, A first asks where the DOL is:

- **Internal Flash** assigns a DOL that is already there.
- **A card** copies the DOL to the top level of Kunai Flash under its own name,
  then assigns it. A package's `boot.dol` takes the folder's name. Companion
  files are not copied.

A different file of the same name is replaced only after the new copy is
written and verified. If Kunai Flash cannot hold both, the confirmation says so:
the old file is then removed first. Other DOLs stay until you
[delete them](#delete-a-dol).

Internal Flash is also available under **Launch**. Its browser shows free
space in KiB and hides the recovery loader's `/KunaiLoader.dol` to prevent
recursive boot. Internal assignments use the same paths as card assignments
on a separate LittleFS volume. Changes use an atomic rename. Clearing an
internal assignment with X returns that key to the external search order.
Only START has an implicit internal filename, `/swiss.dol`.

### Assignment files

Each card stores assignments in `/KUNAIGC/<button>.key`, for example
`/KUNAIGC/x.key` or `/KUNAIGC/default.key`. Each file contains one absolute
DOL path without a trailing newline. If no mapping is present or the target
cannot be read or fails validation, the loader checks the original file on that device, such as
`/x.dol`, `/left.dol`, `/swiss.dol` for START or `/KUNAIGC/ipl.dol`, then continues in device order.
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

### Reconnects and timeouts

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

## Kunai Flash Manager

The header shows free and total LittleFS capacity in KiB. The bar shows
allocated space and uses the theme’s warning color at 90% usage. Capacity excludes the reserved
recovery area. The display refreshes after flash operations. An unavailable
filesystem is never formatted automatically.

### Copy a DOL from a card

Select **Flash Manager → Copy a DOL from a card**, choose a connected card,
browse to a DOL and confirm with START. It is copied to the top level of Kunai
Flash without a hotkey, with the same naming and replacement rules as for
[hotkeys](#internal-flash). Launch it from **Launch → Internal Flash**, or assign
it under **Boot hotkeys**.

### Delete a DOL

Select **Flash Manager → Delete a DOL**, browse to a file, and confirm its
full path with START. B cancels. Deletion also clears matching internal
assignments. The manager hides
and protects `/KunaiLoader.dol` and cannot delete folders or non-DOL files.

### Update KunaiLoader

To update, boot the external **KunaiLoader.dol**, open **Flash Manager →
FlashUpdater** and confirm with START. Keep power on. The external build
carries an exact copy of **KunaiLoader.flash.dol** in a transient DOL section
captured before video initialization. FlashUpdater checks its SHA-256 digest,
stages it on LittleFS, reads it back and compares every byte before atomically
replacing `/KunaiLoader.dol`. Leave enough space for both versions during the
update. A packed build takes about 340 KiB, older ones about 690 KiB. A
matching interrupted staging file can be retried. Recovery firmware, other
homebrew and settings stay in place.

KunaiRecovery does not pass a boot-source flag. The installed compact build
has no update payload. KunaiLoader also disables it for internal chainloads
and skips installation if the same compact or external build is already at
the recovery path. For manual installation, use the smaller
**KunaiLoader.flash.dol** renamed to **KunaiLoader.dol** on LittleFS.

## Package installation

Open **Download packages** and choose a source if prompted.
Use Up/Down to browse, Left/Right to change pages, A to download and B
to cancel during transfer. After verification, choose a destination.
Press X on this screen to inspect any companion files.

- **RAM** launches the DOL once without saving.
- **A card** opens the hotkey picker. Select
  Default, a button, or **Install without assigning a hotkey**. Press A to
  review the install and START to confirm. X switches
  between a Depot package's original path and `/KUNAIGC/apps/<slug>.dol`.
  Companions keep their archive paths. Y toggles a DOL-only install.
- **Internal Flash (LittleFS)** opens the same picker and saves only the DOL,
  to the top level of Kunai Flash, for example as `/swiss.dol`. See [Internal
  Flash](#internal-flash). Leave power on until completion. This can take
  several minutes.

### Companion files and conflicts

RAM and Internal Flash launches may need companion files already on the card.
Existing boot files are never replaced. Matching companions are
reused. If a companion differs, installation stops before writing anything.
Swiss v0.7.0 and Cubiboot New UI v1.13.0 ship different versions of
`/swiss/patches/apploader.img`, so use separate cards for full installs.
To keep both DOLs on one card, select **DOL only** for the second app and
confirm with START. The existing apploader stays intact. Check compatibility
before relying on features that use it.

SD and MMCE writes stage each file through `/KUNAI.TMP` and install the boot file
last, then update the hotkey. A failed transfer to storage can leave completed companions or a
staging file. Internal writes use `package.tmp` and verify by reading back.
