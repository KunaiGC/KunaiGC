[← KunaiLoader](../README.md)

# System tools

Hold **Z** at startup and open **System Tools**. Choose **IPL Manager** for
the console ROM and boot images, or **SRAM Manager** for console settings.

| IPL Manager | SRAM Manager |
| :---: | :---: |
| ![IPL Manager with Kunai Flash selected as the default](images/ipl.png) | ![SRAM editor showing language, sound, video and screen position](images/sram.png) |

## Theme color

Open **System Tools → Theme color** to choose the colors. The editor shows
the exact hex value and a live preview of the shades used throughout the menu.
A turning 3D GameCube shows the shell in the chosen color.
The background, text, highlights and meters follow the colors.
Dark highlights are lightened for readability. Controller icons keep their
GameCube colors.

| GameCube shell | Custom colors |
| :---: | :---: |
| ![Theme presets with the Spice shell selected](images/theme-gamecube.png) | ![Custom menu color set to orange](images/theme.png) |

| Custom: orange menu, Spice console | Jet Black shell |
| :---: | :---: |
| ![Home screen with an orange menu and an orange console](images/theme-home.png) | ![Home screen with a black console and a grey menu](images/home-console.png) |

The **Style** row switches between four sets with **Left / Right**:

- **Original**: KunaiLoader's own indigo and mint colors.
- **GameCube**: choose a console shell. Indigo, Jet Black, Platinum, Spice,
  Emerald Blue, Starlight Gold and Symphonic Green.
- **Aftermarket**: choose a replacement shell. Atomic Purple, Clear Blue,
  Clear Red, Clear Green, Glacier, Pink and Glow.
- **Custom**: set the console and menu colors separately with red, green
  and blue bars. They start from the colors shown, so a shell can be tuned.

With a shell, the 3D console here and on the home screen takes its real color
and every menu color is derived from it. The grey front panel, ports, handle
and lid keep their own colors. The shell values approximate the real consoles.

Move **Down** to the shell row or, in Custom, to **Edit** and the bars. On
**Edit**, **Left / Right** chooses whether the bars change the console or the
menu color. In Custom, **Y** switches between steps of 16 and 1. **X**
previews the original colors. **A** saves to Kunai Flash. **B** cancels and
restores the previous colors.

Only saving a changed color writes to LittleFS. The files `/KUNAIGC/theme.rgb`
(menu) and `/KUNAIGC/console.rgb` (console) contain three bytes in RGB order.
Saving the original colors removes both files. Saved colors that match a
shell reopen in its style. If a setting is missing or unreadable, KunaiLoader
uses its original palette and artwork.

## Inspect or back up the original IPL

KunaiLoader reads the original 2 MiB ROM twice in blocks and compares
the reads. Inspect shows CRC32, SHA-256 and the revision when recognized.
An unknown ROM CRC falls back to decrypting and identifying the boot code.
Backup saves the original, encrypted ROM bytes. That file can be booted or
set as the default IPL directly. Press B to cancel
during the read. The loader never writes to the original IPL ROM.

## Try an IPL from RAM

> [!WARNING]
> Back up SRAM first. A running IPL can change settings, and a different TV
> standard can leave the display blank. Hold **Z** at startup to reopen the menu.

**Boot IPL once** starts an IPL image without installing it. Select a 2 MiB `.bin` image from SD
or MMCE. Both encrypted ROM dumps (the bytes of the chip, like Swiss
`ipl.bin` or a Dolphin `IPL.bin`) and decrypted images (Swiss
`ipl_clear.bin`) work. An encrypted dump is decrypted in RAM with the
bootrom descrambler ported from Swiss. The loader recognizes retail BS2
revisions by length and XXH3, selects the corresponding video standard and uses its
low-memory DOL relocator to start BS2 from RAM after START confirmation.
Before the jump it restores the memory mapping and video state the boot ROM
leaves for BS2.
The confirmation screen shows the revision, region family, whether the
file is encrypted or decrypted, source, CRC32 and SHA-256 of the entire
file as stored. The loader checks the boot code against known revisions and validates
its memory layout before confirmation. The full-file digest lets you compare
the selected image with your own trusted copy. Press B to cancel.

Supported revisions are NTSC 1.0, 1.1 and both 1.2 variants, PAL 1.0 and
1.2, and MPAL 1.1.

## Choose USA or Japan for an NTSC IPL

USA and Japanese consoles run the same NTSC boot code. It reads a line on the
console's board to decide between them, so on a USA or PAL console a Japanese
dump also starts in English. In the IPL Manager, press **X** to choose the
**NTSC region**:

| Setting | Menu | Discs | Memory cards |
| --- | --- | --- | --- |
| Console | As wired | As wired | As wired |
| USA, English | English | USA | Western format |
| Japan, Japanese | Japanese | Japan | Japanese format |

The choice is saved in `/KUNAIGC/ipl-region` and applies to **Boot IPL once**
and to the default IPL. The confirmation screen shows it. The loader changes six
instructions in RAM after verifying the boot code. The IPL file stays as it
is. Only NTSC 1.0 is supported so far. NTSC 1.1 and 1.2 keep the console's
region, and PAL and MPAL images are not affected.

> [!CAUTION]
> As on a real Japanese console, the Japanese IPL reports a Western memory
> card as unformatted and offers to format it. That erases every save on the
> card. The same applies to Japanese cards with the USA setting.

Games read the region line themselves, and software cannot change it. A
game started from the Japanese IPL on a Western console still expects Western
memory cards.

## Set a default IPL

Test the image with **Boot IPL once** first. Then choose **Set default IPL**,
choose storage if prompted, select the source file and press **START**.

- **Keep on SD / MMCE** saves the device, path and SHA-256 digest on
  LittleFS. On 2 MiB chips the manager goes directly to card selection.
- **Install to Kunai Flash** is available on 4, 8 and 16 MiB chips. It
  stores the full image, encrypted or not as selected, with its settings
  in `/KUNAIGC/ipl-v1.cfg` and boots without a card. Installation needs room for a new copy plus
  filesystem overhead while the previous default remains in place.
  KunaiLoader reads back and compares the staged file before replacing
  the default. Keep power on throughout the write and verification.

KunaiLoader checks the full image digest and BS2 revision at each boot.
If verification fails or the source is missing, normal DOL boot applies.
USB Gecko, START and button assignments still take priority. Hold Z to
return to the menu. **Clear default IPL** removes the setting and any
installed copy. Switching to a card also removes the installed copy.
The source file, original console ROM and DOL assignments are preserved.

## Edit or restore SRAM

> [!CAUTION]
> **Restore SRAM** replaces all 64 bytes, including memory card and wireless
> IDs. Use a trusted backup. To change one setting, choose **Edit settings**.

**Backup SRAM** saves a 64-byte file. In the editor, use Up/Down to
select language, sound, progressive scan, PAL60 or horizontal position.
Left/Right changes the value, B discards it and X opens the backup and
save flow. The editor preserves device IDs.

For a restore, select a 64-byte `.bin` file. Keep the original filename for
full CRC verification. Other names receive only the settings checksum and
range checks.

Before either write, START confirms the operation. KunaiLoader saves and
verifies the old SRAM on the selected card, checks that the console SRAM
has not changed and reads back the new values from hardware. A failed
verification after writing requires checking SRAM before continuing.

## Backup files

KunaiLoader saves `sram-XXXXXXXX.bin` and `ipl-XXXXXXXX.bin` under
`/KUNAIGC/Backups/`. The eight digits encode the CRC32. Identical
backups are reused. Conflicting files are kept. MMCE writes temporarily
request exclusive access.

## System information and hardware

**System Information** shows the console type code, current video mode,
flash JEDEC ID, RTC, SRAM clock bias, settings status and EXI device IDs.

**Hardware** controls KunaiGC activation and passthrough. Passthrough reserves
EXI channel 0 until you leave the screen. It also holds the setting for
[disc drive debug mode](#disc-drive-debug-mode).

The ROM revision identifiers come from [Dolphin](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/Core/Boot/Boot.cpp)
and the BS2 identifiers from [Swiss](https://github.com/emukidid/swiss-gc/blob/master/cube/swiss/source/nkit.c).

## Disc drive debug mode

Set **System Tools → Hardware → Disc drive debug mode at boot** to **On** to
unlock the drive's debug commands at every boot. The setting is off by default,
is saved in `/KUNAIGC/drive-debug` and applies from the next boot. While it is
off, KunaiLoader does not touch the drive.

When it is on, KunaiLoader restarts the drive and unlocks it. This does not
change the drive firmware. The mode lasts until the drive is reset, so an IPL
or a program that resets the drive has to unlock it again. If the drive does
not answer within 0.2 seconds, the boot continues without debug mode. A worn
drive can need much longer while it looks for a disc.

## Network status

KunaiLoader starts the network adapter in the background when the menu opens
and shows **Online** or **Offline** in the header. It checks the connection
every two seconds and updates the header without any input. A check needs an IP
address, a link and a ping reply from the router. One missed reply is
tolerated. If the router never answers pings, address and link decide.

With a Broadband Adapter, you can plug in the cable after the menu opens. While
the adapter starts, it blocks Kunai Flash and memory card slot A for about five
seconds. If you open them during that time, KunaiLoader shows a message and
continues by itself.
