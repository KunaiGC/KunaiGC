#include "../ui.h"
#include "catalog.h"
#include "storage_menu.h"
#include "../etc/ipl_boot.h"
#include "../etc/netmon.h"
#include "../etc/update.h"
#include "../kunaigc/kunaigc.h"
#include <gccore.h>
#include <sdcard/gcsd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#if __has_include("../../.catalog/catalog.h")
#include "../../.catalog/catalog.h"
#endif

void message(const char *text)
{
    ui_message("KunaiLoader", text);
    ui_controls("", "Back", NAV_NONE);
    while (!(ui_wait() & PAD_BUTTON_B)) {
    }
}

static size_t total;
static int percent;

static bool progress(size_t bytes)
{
    int next = bytes * 100 / total;
    if (next != percent) {
        ui_progress("Downloading", next, NULL);
        percent = next;
    }
    return !(ui_held() & PAD_BUTTON_B);
}

#ifdef CATALOG_IP
static void *download(const Package *package)
{
    char filename[69];
    snprintf(filename, sizeof(filename), "%s.dol", package->hash);
    void *data = allocate_dol(package->size);
    if (!data) {
        message("Not enough memory.");
        return NULL;
    }
    total = package->size;
    percent = -1;
    int n = http_get(CATALOG_IP, CATALOG_PORT, CATALOG_HOST, CATALOG_PATH, filename, data, total,
                     progress);
    if (n != (int)total || !verify_package(package, data)) {
        free(data);
        message(n != (int)total ? "Download cancelled or incomplete." : "Invalid DOL or checksum.");
        return NULL;
    }
    return data;
}

static size_t fetch_index(Package *packages)
{
    static const unsigned char key[32] = CATALOG_KEY;
    static unsigned char index[INDEX_LIMIT];
    unsigned char signature[64];
    ui_busy("Signed catalog", "Fetching catalog...");
    int n = http_get(CATALOG_IP, CATALOG_PORT, CATALOG_HOST, CATALOG_PATH, "index.json", index,
                     sizeof(index), NULL);
    if (n <= 0 || http_get(CATALOG_IP, CATALOG_PORT, CATALOG_HOST, CATALOG_PATH, "index.sig",
                           signature, sizeof(signature), NULL) != sizeof(signature)) {
        message("Catalog server unavailable or invalid HTTP response.");
        return 0;
    }
    size_t count = parse_index(packages, index, n, signature, key);
    if (!count)
        message("Empty, malformed or untrusted catalog.");
    return count;
}

#endif

static const Storage internal = {.name = "Internal Flash"};

// Use the SD-only interfaces for SD, even when an MMCE device is present.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
static const Storage devices[] = {
    {"MMCE A", &mmce_a, &mmce_write_a},       {"MMCE B", &mmce_b, &mmce_write_b},
    {"SD Gecko A", &__io_gcsda, &__io_gcsda}, {"SD Gecko B", &__io_gcsdb, &__io_gcsdb},
    {"SD2SP2", &__io_gcsd2, &__io_gcsd2},
};
#pragma GCC diagnostic pop
#define DEVICES (sizeof(devices) / sizeof(devices[0]))

_Static_assert(PAGE_ROWS == UI_PAGE, "DOL and menu page sizes must agree");
const Storage *card_named(const char *name)
{
    for (size_t i = 0; i < DEVICES; ++i)
        if (!strcmp(name, devices[i].name))
            return devices + i;
    return NULL;
}

static const char *boot_device = "";
static const char *filename(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

const char *boot_preview(BootPath app)
{
    // Match find_payload's removable media order. Never initiate USB here.
    static const unsigned order[] = {3, 1, 2, 0, 4};
    _Static_assert(sizeof(order) / sizeof(*order) == DEVICES, "Update boot preview order");
    BootPath path;
    boot_device = preview_ipl(app);
    if (boot_device) {
        ui_status(boot_device);
        return boot_device;
    }
    boot_device = "";
    strcpy(app, "No boot DOL");
    for (unsigned i = 0; i <= DEVICES; i++) {
        const Storage *d = i ? &devices[order[i - 1]] : &internal;
        if (!(i ? default_path(d->read, path) : internal_default(path)))
            continue;
        boot_device = d->name;
        // Standard /apps/<name>/boot.dol packages share the same filename.
        char *leaf = strrchr(path, '/');
        if (leaf && leaf != path && !strcasecmp(leaf + 1, "boot.dol")) {
            *leaf = 0;
            strcpy(app, filename(path));
        } else {
            strcpy(app, filename(path));
            char *dot = strrchr(app, '.');
            if (dot)
                *dot = 0;
        }
        break;
    }
    ui_status(boot_device);
    return boot_device;
}

bool confirm(const char *title, const char *detail)
{
    ui_message(title, detail);
    ui_controls("START   Confirm", "Cancel", NAV_CONFIRM);
    u16 keys;
    do {
        keys = ui_wait();
    } while (!(keys & (PAD_BUTTON_START | PAD_BUTTON_B)));
    return !(keys & PAD_BUTTON_B);
}

// Installation adds a safe, unassigned choice before the regular bindings.
static unsigned row_key(unsigned row, bool install)
{
    return install ? (row ? row - 1 : KEY_COUNT) : row;
}

static unsigned first_row(unsigned pos) { return pos / UI_PAGE * UI_PAGE; }

void refresh_flash(void)
{
    // Load preferences only when a screen is needed, after the USB boot probe.
    static bool theme_loaded;
    if (!theme_loaded) {
        ui_set_theme(internal_theme());
        ui_set_console(internal_console());
        theme_loaded = true;
    }
    unsigned available, total_kib;
    if (internal_space(&available, &total_kib))
        ui_flash(available, total_kib);
    else
        ui_flash(0, 0);
}

typedef enum { PICK_ASSIGN, PICK_LAUNCH, PICK_DELETE } PickAction;

static bool pick_file(const Storage *device, BootPath path, PickAction action, size_t bin_size)
{
    static DolPage entries;
    strcpy(path, "/");
    unsigned page = 0, pos = 0;
    bool refresh = true;
    for (;;) {
        if (refresh) {
            bool ok = device == &internal
                          ? internal_list(path, page, &entries)
                          : list_files(device->read, path, page, &entries, bin_size);
            if (!ok) {
                message("Cannot read directory.");
                return false;
            }
            pos = 0;
            refresh = false;
        }
        char label[32];
        snprintf(label, sizeof(label), "Page %u", page + 1);
        ui_page(action == PICK_DELETE ? "Delete flash DOL" : device->name, label);
        for (unsigned i = 0; i < entries.count; i++)
            ui_item(i, i == pos, entries.directory[i] ? FOLDER : PLAY, entries.names[i], "");
        ui_hint(0, path);
        ui_hint(1, entries.count           ? entries.names[pos]
                   : bin_size == IPL_BYTES ? "No matching files. Select a 2 MiB IPL .bin image."
                                           : "No matching files or folders.");
        ui_controls(!entries.count           ? ""
                    : entries.directory[pos] ? "Open"
                    : bin_size               ? "Choose"
                    : action == PICK_DELETE  ? "Delete"
                    : action == PICK_LAUNCH  ? "Launch"
                                             : "Assign",
                    "Back", NAV_PAGE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B) {
            if (!strcmp(path, "/"))
                return false;
            char *slash = strrchr(path, '/');
            slash[slash == path ? 1 : 0] = 0;
            page = 0;
            refresh = true;
        } else if ((keys & PAD_BUTTON_LEFT) && page) {
            --page;
            refresh = true;
        } else if ((keys & PAD_BUTTON_RIGHT) && entries.more) {
            ++page;
            refresh = true;
        } else if (entries.count) {
            if (keys & PAD_BUTTON_UP)
                pos = (pos + entries.count - 1) % entries.count;
            if (keys & PAD_BUTTON_DOWN)
                pos = (pos + 1) % entries.count;
            if (keys & PAD_BUTTON_A) {
                // list_files only returns names that fit the current path.
                if (path[1])
                    strcat(path, "/");
                strcat(path, entries.names[pos]);
                if (!entries.directory[pos])
                    return true;
                page = 0;
                refresh = true;
            }
        }
    }
}

static bool pick_dol(const Storage *device, BootPath path, PickAction action)
{
    return pick_file(device, path, action, 0);
}

bool select_backup(const Storage *device, BootPath path, size_t size)
{
    return pick_file(device, path, PICK_LAUNCH, size);
}

const Storage *select_card(const char *title, bool writing)
{
    unsigned pos = 0;
    for (;;) {
        ui_page(title, "Choose a device");
        for (unsigned i = 0; i < DEVICES; ++i)
            ui_item(i, i == pos, CARD, devices[i].name, "");
        ui_hint(0, writing ? "MMCE writes temporarily need exclusive access."
                           : "Choose the card containing your .bin file.");
        ui_controls("Choose", "Back", NAV_MOVE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return NULL;
        pos = ui_move(pos, DEVICES, keys);
        if (keys & PAD_BUTTON_A)
            return devices + pos;
    }
}

void flash_manager(void)
{
    unsigned pos = 0;
    for (;;) {
        ui_page("Kunai Flash Manager", "LittleFS");
        ui_item(0, pos == 0, FOLDER, "Delete a DOL", "");
        ui_item(1, pos == 1, CHIP, "FlashUpdater", "KunaiLoader");
        ui_hint(0, pos ? "Install this build as /KunaiLoader.dol on LittleFS."
                       : "Browse internal flash. KunaiLoader.dol is protected.");
        ui_controls("Open", "Back", NAV_MOVE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return;
        pos = ui_move(pos, 2, keys);
        if (!(keys & PAD_BUTTON_A))
            continue;
        const char *error;
        if (pos == 0) {
            BootPath path;
            if (!pick_dol(&internal, path, PICK_DELETE))
                continue;
            char detail[360];
            snprintf(detail, sizeof(detail),
                     "%s\n\nThis permanently removes the DOL and its internal hotkeys.%s", path,
                     !strcmp(path, "/swiss.dol") ? "\nThis also clears the START slot." : "");
            if (!confirm("Delete from Kunai Flash?", detail))
                continue;
            ui_busy("Deleting DOL", "Keep power on.");
            error = internal_delete(path);
        } else {
            ui_busy("FlashUpdater", "Checking this build and the installed loader...");
            error = update_loader(false);
            if (error) {
                message(error);
                continue;
            }
            if (!confirm(
                    "Update KunaiLoader?",
                    "Replace /KunaiLoader.dol with the running build?\n\nThe current loader stays "
                    "in place until verification succeeds. Keep power on throughout the update."))
                continue;
            error = update_loader(true);
        }
        refresh_flash();
        message(error ? error
                : pos ? "KunaiLoader updated. Restart to use the installed build."
                      : "DOL deleted.");
    }
}

static void show_keys(const KeyMap *map, unsigned pos, bool install)
{
    unsigned first = first_row(pos);
    for (unsigned row = first; row < first + UI_PAGE && row < (unsigned)KEY_COUNT + install;
         row++) {
        unsigned i = row_key(row, install);
        if (i == KEY_COUNT) {
            ui_item(row - first, pos == row, NO_ICON, "Install without assigning a hotkey", "");
            continue;
        }
        const char *target = map->bindings[i][0] ? filename(map->bindings[i])
                             : map->legacy[i]    ? filename(boot_keys[i].fallback)
                                                 : "Unassigned";
        static const Icon icons[KEY_COUNT] = {
            [KEY_DEFAULT] = PLAY, [KEY_A] = BTN_A,      [KEY_B] = BTN_B,        [KEY_X] = BTN_X,
            [KEY_Y] = BTN_Y,      [KEY_LEFT] = DP_LEFT, [KEY_RIGHT] = DP_RIGHT, [KEY_UP] = DP_UP};
        char label[32];
        snprintf(label, sizeof(label), "%s%s",
                 i == KEY_DEFAULT ? ""
                 : i <= KEY_Y     ? "Button "
                                  : "D-pad ",
                 boot_keys[i].label);
        ui_item(row - first, pos == row, icons[i], label, target);
    }
}

static void edit_keys(const Storage *device)
{
    KeyMap map;
    unsigned pos = 0;
    bool reload = true;
    for (;;) {
        bool flash = device == &internal;
        if (reload && !(flash ? internal_keys(&map) : read_keys(device->read, &map))) {
            message("Cannot read device.");
            return;
        }
        reload = false;
        ui_page("Boot hotkeys", device->name);
        show_keys(&map, pos, false);
        const char *fallback = flash ? "Use external boot order" : boot_keys[pos].fallback;
        ui_hint(0, map.bindings[pos][0] ? map.bindings[pos] : fallback);
        ui_options("Restore original lookup", "", "");
        ui_controls("Choose DOL", "Back", NAV_PAGE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return;
        pos = ui_move(pos, KEY_COUNT, keys);
        BootPath path;
        bool clear = keys & PAD_BUTTON_X;
        if (clear) {
            if (!map.bindings[pos][0])
                continue;
        } else if (!(keys & PAD_BUTTON_A) || !pick_dol(device, path, PICK_ASSIGN)) {
            continue;
        }
        char summary[320];
        snprintf(summary, sizeof(summary), "%s    %s\n\n%s\n\nExisting DOL files are kept.",
                 device->name, boot_keys[pos].label, clear ? fallback : path);
        if (!confirm(clear ? "Restore original lookup?" : "Save assignment?", summary))
            continue;
        ui_busy("Saving hotkey", flash ? "Keep power on." : "Keep the card inserted.");
        const char *error = flash ? internal_set_key(pos, clear ? NULL : path)
                                  : set_key(device->write, pos, clear ? NULL : path);
        if (flash)
            refresh_flash();
        if (error)
            message(error);
        reload = true;
    }
}

static void *device_menu(bool launch)
{
    unsigned pos = 0;
    for (;;) {
        ui_page(launch ? "Launch homebrew" : "Boot hotkeys", "Choose a device");
        unsigned first = first_row(pos);
        for (unsigned i = first; i <= DEVICES && i < first + UI_PAGE; i++)
            ui_item(i - first, pos == i, CARD, i ? devices[i - 1].name : internal.name,
                    i ? "" : "LittleFS");
        ui_hint(0, launch ? "Browse folders and launch a DOL once."
                   : pos  ? "Assignments are stored on the selected card."
                          : "Internal assignments take priority over SD and MMCE.");
        ui_controls("Open", "Back", NAV_PAGE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return NULL;
        pos = ui_move(pos, DEVICES + 1, keys);
        if (!(keys & PAD_BUTTON_A))
            continue;
        const Storage *device = pos ? &devices[pos - 1] : &internal;
        if (!launch) {
            edit_keys(device);
            continue;
        }
        BootPath path;
        if (!pick_dol(device, path, PICK_LAUNCH))
            continue;
        ui_busy("Launching", path);
        void *dol = device == &internal ? internal_load(path) : load_selected(device->read, path);
        if (dol)
            return dol;
        message("Cannot read this DOL or its header is invalid.");
    }
}

void hotkey_menu(void) { device_menu(false); }
void *launch_menu(void) { return device_menu(true); }

static const char *assign_install(const Storage *device, const char *name, const char *slug,
                                  const Bundle *bundle, bool *cancel)
{
    *cancel = false;
    KeyMap map;
    if (!read_keys(device->read, &map))
        return "Cannot read device.";
    BootPath managed;
    snprintf(managed, sizeof(managed), "/KUNAIGC/apps/%.100s.dol", slug ? slug : name);
    if (!slug) {
        for (char *p = managed + strlen("/KUNAIGC/apps/"); *p; ++p)
            if (strchr("/\\:*?\"<>|", *p))
                *p = '_';
    }
    const char *original = bundle->files[0].path;
    bool use_original = !strncmp(original, "/apps/", 6);
    bool dol_only = false;
    unsigned pos = 0;
    for (;;) {
        const char *target = use_original ? original : managed;
        ui_page("Assign hotkey", device->name);
        show_keys(&map, pos, true);
        ui_hint(0, target);
        ui_options(*original ? "Change path" : "",
                   bundle->count > 1 ? (dol_only ? "DOL only" : "Full package") : "",
                   device->read != device->write ? "Exclusive MMCE write" : "");
        ui_controls("Install", "Back", NAV_PAGE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B) {
            *cancel = true;
            return NULL;
        }
        pos = ui_move(pos, KEY_COUNT + 1, keys);
        if ((keys & PAD_BUTTON_X) && *original) {
            use_original = !use_original;
            continue;
        }
        if ((keys & PAD_BUTTON_Y) && bundle->count > 1) {
            dol_only = !dol_only;
            continue;
        }
        if (!(keys & PAD_BUTTON_A))
            continue;
        unsigned key = row_key(pos, true);
        char summary[512];
        snprintf(summary, sizeof(summary), "%s    %s\n%s\n\n%s%s%s", device->name,
                 key < KEY_COUNT ? boot_keys[key].label : "No hotkey", target,
                 key < KEY_COUNT && (map.bindings[key][0] || map.legacy[key])
                     ? "Reassign this key. The previous DOL is kept.\n"
                     : "",
                 dol_only ? "Skip companions. The app may need existing files.\n" : "",
                 device->read != device->write ? "MMCE will temporarily use exclusive mode." : "");
        if (!confirm("Install package?", summary))
            continue;
        ui_busy("Installing", "Keep the card inserted.");
        return install_key(device->write, target, bundle, key, dol_only);
    }
}

static void companions(const Bundle *bundle)
{
    unsigned index = 0, count = bundle->count - 1;
    for (;;) {
        char page[32];
        snprintf(page, sizeof(page), "%u / %u", index + 1, count);
        ui_message("Companion files", bundle->files[index + 1].path);
        ui_hint(1, page);
        ui_controls("", "Back", NAV_FILE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return;
        index = ui_move(index, count, keys);
    }
}

static bool choose_destination(const char *name, const char *slug, const Bundle *bundle)
{
    const InstallFile *boot = bundle->files;
    unsigned pos = 0;
    const unsigned count = DEVICES + 2;
    for (;;) {
        ui_page("Install or launch", name);
        unsigned first = first_row(pos);
        for (unsigned i = first; i < count && i < first + UI_PAGE; i++) {
            const char *label = !i       ? "Launch from RAM"
                                : i == 1 ? "Internal Flash (LittleFS)"
                                         : devices[i - 2].name;
            ui_item(i - first, i == pos,
                    i == 1 ? BTN_START
                    : i    ? CARD
                           : PLAY,
                    label, i == 1 ? "START   swiss.dol" : "");
        }
        char info[96];
        snprintf(info, sizeof(info), "Verified   %s", name);
        ui_hint(0, info);
        if (bundle->count > 1) {
            snprintf(info, sizeof(info), "View %u companion file(s)", (unsigned)bundle->count - 1);
            ui_options(info, "", "RAM and START use the DOL only.");
        } else {
            ui_hint(1, "Existing files are kept.");
        }
        ui_controls("Choose", "Discard", NAV_PAGE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return false;
        pos = ui_move(pos, count, keys);
        if ((keys & PAD_BUTTON_X) && bundle->count > 1) {
            companions(bundle);
            continue;
        }
        if (!(keys & PAD_BUTTON_A))
            continue;
        if (pos == 0)
            return true;
        const char *error;
        if (pos == 1) {
            if (!confirm("Write internal START slot?",
                         "This can take several minutes.\nKeep power on until completion."))
                continue;
            if (mount_flash()) {
                error = save_start(&lfs, boot->data, boot->size);
                lfs_unmount(&lfs);
            } else {
                error = "Cannot mount internal flash.";
            }
            refresh_flash();
        } else {
            bool cancel;
            error = assign_install(&devices[pos - 2], name, slug, bundle, &cancel);
            if (cancel)
                continue;
        }
        if (error) {
            message(error);
            continue;
        }
        ui_message("Package saved", name);
        ui_controls("Launch now", "Packages", NAV_NONE);
        do {
            keys = ui_wait();
        } while (!(keys & (PAD_BUTTON_A | PAD_BUTTON_B)));
        return (keys & PAD_BUTTON_A) != 0;
    }
}

static bool connect_network(void)
{
    netmon_start();
    ui_message("Network", "Connecting...");
    ui_controls("", "Cancel", NAV_NONE);
    ui_present();
    NetState state;
    while ((state = netmon_poll()) == NET_STARTING) {
        VIDEO_WaitVSync();
        if (ui_held() & PAD_BUTTON_B)
            return false;
    }
    if (state == NET_OFFLINE)
        message("No network. Check the adapter, cable and DHCP.");
    return state == NET_ONLINE;
}

static void *browse(bool depot)
{
    static const Release *list[DEPOT_LIMIT];
    static Bundle bundle;
#ifdef CATALOG_IP
    static Package packages[PACKAGE_LIMIT];
#endif
    size_t count = 0;
    if (!connect_network())
        return NULL;
    if (depot) {
        ui_busy("Dolphin Depot", "Fetching releases...");
        count = depot_list(list);
        if (!count)
            message("Depot unavailable or no matching releases. Check build pins.");
    }
#ifdef CATALOG_IP
    else
        count = fetch_index(packages);
#endif
    if (!count)
        return NULL;
    unsigned cursor = 0;
    for (;;) {
        char progress_text[32];
        snprintf(progress_text, sizeof(progress_text), "%u / %u", cursor + 1, (unsigned)count);
        ui_page(depot ? "Dolphin Depot" : "Signed catalog", progress_text);
        unsigned first = first_row(cursor);
        for (unsigned i = first; i < count && i < first + UI_PAGE; i++) {
            const char *name;
            size_t size;
#ifdef CATALOG_IP
            if (!depot) {
                name = packages[i].name;
                size = packages[i].size;
            } else
#endif
            {
                name = list[i]->name;
                size = list[i]->size;
            }
            char kib[32];
            snprintf(kib, sizeof(kib), "%u KiB", (unsigned)((size + 1023) / 1024));
            ui_item(i - first, i == cursor, DOWNLOAD, name, kib);
        }
        if (depot) {
            char release[160];
            snprintf(release, sizeof(release), "Release %s", list[cursor]->version);
            ui_hint(0, list[cursor]->name);
            ui_hint(1, release);
        }
        ui_controls("Download", "Back", NAV_PAGE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return NULL;
        cursor = ui_move(cursor, count, keys);
        if (!(keys & PAD_BUTTON_A))
            continue;

        const char *name;
#ifdef CATALOG_IP
        if (!depot) {
            name = packages[cursor].name;
            bundle.files[0].path[0] = 0;
            bundle.files[0].data = download(&packages[cursor]);
            if (!bundle.files[0].data)
                continue;
            bundle.files[0].size = packages[cursor].size;
            bundle.count = 1;
        } else
#endif
        {
            const Release *release = list[cursor];
            name = release->name;
            total = release->size;
            percent = -1;
            if (!depot_download(release, &bundle, progress)) {
                message("Download failed, cancelled or unsupported ZIP.");
                continue;
            }
        }
        bool launch = choose_destination(name, depot ? list[cursor]->slug : NULL, &bundle);
        void *dol = launch ? bundle.files[0].data : NULL;
        if (launch)
            bundle.files[0].data = NULL;
        free_bundle(&bundle);
        if (launch)
            return dol;
    }
}

void *package_browser(void)
{
#ifdef CATALOG_IP
    bool depot = true;
    for (;;) {
        ui_page("Download packages", "Package source");
        ui_item(0, depot, DOWNLOAD, "Dolphin Depot", "");
        ui_item(1, !depot, NETWORK, "Signed catalog", CATALOG_HOST);
        ui_controls("Open", "Back", NAV_MOVE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return NULL;
        if (keys & (PAD_BUTTON_UP | PAD_BUTTON_DOWN))
            depot = !depot;
        if (keys & PAD_BUTTON_A) {
            void *dol = browse(depot);
            if (dol)
                return dol;
        }
    }
#else
    return browse(true);
#endif
}
