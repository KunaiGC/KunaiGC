<div align="center">

# KunaiLoader

**A homebrew launcher for the Nintendo GameCube with [KunaiGC](../README.md)**

[Quick start](#quick-start) · [Boot controls](#boot-controls) · [Packages](#download-packages) · [System tools](docs/system-tools.md) · [Build](docs/development.md#build-and-test)

<img src="docs/images/home.png" width="560" alt="KunaiLoader home screen with Swiss set to boot from MMCE A and a Kunai Flash capacity meter">

</div>

Launch a DOL from SD, MMCE or internal flash. Assign a different app to each
boot button, try a download from RAM, or install a default IPL for use without
a card. **Hold <kbd>Z</kbd> at power-on** to open the menu.

## Quick start

Already running KunaiLoader? You only need a GameCube homebrew DOL and a
FAT or exFAT card.

1. Copy your DOL to `/KUNAIGC/ipl.dol` on the card. Create the `KUNAIGC` folder if needed.
2. Insert the card using SD Gecko, SD2SP2 or an MMCE device. Power on without
   holding a button. An existing default IPL or internal assignment takes priority.
3. To pick a file yourself, hold <kbd>Z</kbd>, choose **Launch**, then select
   the device and DOL. This leaves your boot assignments unchanged.

**Installing or updating the loader?** KunaiRecovery loads `/KunaiLoader.dol`
from internal LittleFS. The card path above is for the app you want to run.

| Build output | When to use it |
| --- | --- |
| `KunaiLoader.dol` | Run externally to try the loader or use **Flash Manager → FlashUpdater**. |
| `KunaiLoader.flash.dol` | For manual installation, rename this smaller build (about 350 KB) to `KunaiLoader.dol` on LittleFS. |

[Build both files](docs/development.md#build-and-test) · [Update an existing installation](docs/storage.md#update-kunailoader)

## Boot controls

Hold a button as you power on. All four controller ports work.

| Button | Action |
| --- | --- |
| <kbd>Z</kbd> | Open the menu or leave the USB Gecko wait screen. |
| <kbd>A</kbd> <kbd>B</kbd> <kbd>X</kbd> <kbd>Y</kbd> <kbd>←</kbd> <kbd>→</kbd> <kbd>↑</kbd> | Launch the DOL assigned to that button. |
| <kbd>START</kbd> | Boot the START assignment, by default `/swiss.dol`, and skip the default IPL. |
| <kbd>↓</kbd> | Pause before launching. Release to continue. |
| <kbd>L</kbd> | Force interlaced video for this boot. Combine with <kbd>Z</kbd> to open the menu. |
| No button | Try the default IPL, then the **Default** DOL assignment. |

### Boot order

USB Gecko gets the first chance to upload a DOL. KunaiLoader
polls both slots, starting with B. A failed upload or disconnect resumes boot.
If no shortcut or default IPL launches, KunaiLoader searches for a valid DOL in this order.

**Kunai Flash → SD Gecko B → MMCE B → SD Gecko A → MMCE A → SD2SP2**

Each card's assignment takes priority over its fallback filename, such as
`/x.dol` or `/KUNAIGC/ipl.dol`. KunaiLoader checks section bounds and the entry
point before launch. If nothing boots, press <kbd>A</kbd> to retry or <kbd>Z</kbd>
to open the menu.

## Using the menu

Use <kbd>↑</kbd> <kbd>↓</kbd> to move, <kbd>A</kbd> to select and <kbd>B</kbd> to
go back. Long lists scroll row by row at the first and last visible entry, and
<kbd>←</kbd> <kbd>→</kbd> jump by a page. On the home screen, <kbd>B</kbd>
resumes normal boot.

| Menu | What you can do |
| --- | --- |
| **Launch** | Browse a [connected device](docs/storage.md#connected-devices) and run a DOL once. |
| **[Download packages](#download-packages)** | Try homebrew from RAM or install it to a device. |
| **[Boot hotkeys](docs/storage.md#assign-boot-hotkeys)** | Choose a device, button and DOL, including what <kbd>START</kbd> boots. Confirm with <kbd>START</kbd> or reset a binding with <kbd>X</kbd>. |
| **[Flash Manager](docs/storage.md#kunai-flash-manager)** | Copy DOLs from a card to Kunai Flash, delete them or update KunaiLoader. |
| **[System Tools](docs/system-tools.md)** | Choose a [theme color](docs/system-tools.md#theme-color), manage IPL images and SRAM, or inspect hardware. |

The **Default Boot** panel previews the verified IPL or first valid default DOL. It excludes
USB uploads and the START button. The header shows free and total LittleFS space.
The bar tracks used space and switches to the warning color at 90%.

## Download packages

| Browse Dolphin Depot | Assign a boot button |
| :---: | :---: |
| ![Dolphin Depot showing Cubiboot New UI and other packages](docs/images/depot.png) | ![Choosing button A for Swiss on MMCE A](docs/images/buttons.png) |

Open **Download packages** to connect to [Dolphin Depot](https://dolphindepot.org/apps/).
If you configured a [signed catalog](docs/development.md#optional-signed-catalog),
choose a source first. The header shows whether the console is
[**Online**](docs/system-tools.md#network-status).

Press <kbd>A</kbd> to download or <kbd>B</kbd> to cancel. Once the package is
verified, press <kbd>X</kbd> to inspect companion files or choose a destination.

| Destination | Result |
| --- | --- |
| **Launch from RAM** | Run once without saving. |
| **SD or MMCE** | Install the package and optionally assign a button or make it the default. |
| **Internal Flash** | Save the DOL alone and optionally assign a button, as on a card. |

> [!IMPORTANT]
> MMCE writes temporarily pause memory card emulation. Keep the device inserted
> until the write finishes. Browsing and RAM launches use shared access.

[Package paths and file conflicts](docs/storage.md#package-installation) · [MMCE requirements](docs/storage.md#mmce) · [Depot verification](docs/development.md#refresh-dolphin-depot)

## Video output

KunaiLoader selects the menu mode at startup without changing SRAM settings.
Check **System Tools → System Information** to see the active mode.

| TV standard | Analog AV | Component detected |
| --- | --- | --- |
| NTSC, MPAL, PAL60 | 480i | 480p |
| PAL50 | 576i | 576p |

If the display stays black, hold **L + Z** at power-on. This opens the menu
in interlaced mode. Launched apps can select their own video mode.

## Guides

- **[Storage and boot hotkeys](docs/storage.md)** — device setup, assignment files, MMCE, FlashUpdater and package installs.
- **[System tools](docs/system-tools.md)** — IPL compatibility, [card-free boot](docs/system-tools.md#set-a-default-ipl), SRAM backups and recovery.
- **[Development](docs/development.md)** — libogc2 builds, tests, custom catalogs and GUI assets.

---

Based on iplboot · [GNU GPL v2](LICENSE) · [Font](docs/development.md#gui-assets) and [3D model](docs/development.md#3d-console) credits

Screenshots show the [menu renderer](docs/development.md#reproduce-the-screenshots) with simulated devices and example data.
