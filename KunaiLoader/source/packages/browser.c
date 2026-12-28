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

_Static_assert(LIST_ROWS / 2 >= UI_PAGE, "A listing must cover the visible rows");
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
    ui_controls("START  Confirm", "Cancel", NAV_CONFIRM);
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

typedef enum { PICK_ASSIGN, PICK_LAUNCH, PICK_DELETE, PICK_INSTALL } PickAction;

static bool pick_file(const Storage *device, BootPath path, PickAction action, size_t bin_size)
{
    static DolList entries;
    // Positions in the folders above, to return to the folder just left
    List list = {0}, parents[8];
    unsigned depth = 0, start = 0;
    bool refresh = true;
    strcpy(path, "/");
    for (;;) {
        unsigned visible = entries.total < UI_PAGE ? entries.total : UI_PAGE;
        if (refresh || list.top < start || list.top + visible > start + entries.count) {
            // Read ahead in both directions.
            start = list.top > LIST_ROWS / 2 ? list.top - LIST_ROWS / 2 : 0;
            bool ok = device == &internal
                          ? internal_list(path, start, &entries)
                          : list_files(device->read, path, start, &entries, bin_size);
            if (!ok) {
                message("Cannot read directory.");
                return false;
            }
            // The card may have changed since the position was stored.
            unsigned top = list.top;
            ui_scroll(&list, entries.total, 0);
            refresh = list.top != top;
            if (refresh)
                continue;
        }
        char label[32] = "";
        if (entries.total)
            snprintf(label, sizeof(label), "%u / %u", list.pos + 1, entries.total);
        ui_page(action == PICK_DELETE ? "Delete flash DOL" : device->name, label);
        for (unsigned i = list.top; i < entries.total && i < list.top + UI_PAGE; i++)
            ui_item(i - list.top, i == list.pos, entries.directory[i - start] ? FOLDER : PLAY,
                    entries.names[i - start], "");
        ui_scrollbar(&list, entries.total);
        const char *name = entries.total ? entries.names[list.pos - start] : "";
        bool folder = entries.total && entries.directory[list.pos - start];
        if (entries.total) {
            char full[2 * sizeof(BootPath)];
            snprintf(full, sizeof(full), "%s%s%s", path, path[1] ? "/" : "", name);
            ui_detail(full);
        } else {
            ui_hint(0, path);
            ui_hint(1, bin_size == IPL_BYTES ? "No matching files. Select a 2 MiB IPL .bin image."
                                             : "No matching files or folders.");
        }
        ui_controls(!entries.total          ? ""
                    : folder                ? "Open"
                    : bin_size              ? "Choose"
                    : action == PICK_DELETE ? "Delete"
                    : action == PICK_LAUNCH ? "Launch"
                    : action == PICK_INSTALL ? "Install"
                                            : "Assign",
                    "Back", ui_nav(entries.total));
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B) {
            if (!strcmp(path, "/"))
                return false;
            char *slash = strrchr(path, '/');
            slash[slash == path ? 1 : 0] = 0;
            --depth;
            list = depth < 8 ? parents[depth] : (List){0};
            refresh = true;
        } else if ((keys & PAD_BUTTON_A) && entries.total) {
            // Listings only return names that fit the current path.
            if (path[1])
                strcat(path, "/");
            strcat(path, name);
            if (!folder)
                return true;
            if (depth < 8)
                parents[depth] = list;
            ++depth;
            list = (List){0};
            refresh = true;
        } else {
            ui_scroll(&list, entries.total, keys);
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
                           : "Choose the card containing your file.");
        ui_controls("Choose", "Back", NAV_MOVE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return NULL;
        pos = ui_move(pos, DEVICES, keys);
        if (keys & PAD_BUTTON_A)
            return devices + pos;
    }
}

static long read_start_size(void)
{
    if (!mount_flash())
        return -1;
    long size = start_size(&lfs);
    lfs_unmount(&lfs);
    return size;
}

// Write the START DOL, replacing an old one after confirmation. Returns false
// if the user backs out, else sets error (NULL on success).
static bool install_start(const char *name, const void *data, size_t size, const char **error)
{
    long old = -1;
    bool keep = false, fits = false;
    if (mount_flash()) {
        old = start_size(&lfs);
        keep = flash_fits(&lfs, size, 0);
        fits = keep || (old > 0 && flash_fits(&lfs, size, old));
        lfs_unmount(&lfs);
    }
    *error = old < 0 ? "Cannot access internal flash."
             : !fits ? "Insufficient internal flash space."
                     : NULL;
    if (*error)
        return true;
    char detail[512];
    snprintf(detail, sizeof(detail), "%s\n%u KiB\n\n%s\nKeep power on while it is written.", name,
             (unsigned)((size + 1023) / 1024),
             !old   ? "Hold START at power-on to boot it."
             : keep ? "The current START DOL is replaced after the new one is verified."
                    : "There is no room for both, so the current START DOL is removed first. "
                      "A failed write then leaves the slot empty.");
    if (!confirm(old ? "Replace START DOL?" : "Install START DOL?", detail))
        return false;
    ui_busy("Writing START DOL", "Keep power on.");
    if (mount_flash()) {
        *error = save_start(&lfs, data, size, !keep);
        lfs_unmount(&lfs);
    } else {
        *error = "Cannot access internal flash.";
    }
    refresh_flash();
    return true;
}

static void install_start_from_card(void)
{
    const Storage *card;
    BootPath path;
    do {
        card = select_card("Install START DOL", false);
        if (!card)
            return;
    } while (!pick_dol(card, path, PICK_INSTALL));
    ui_busy("Reading DOL", path);
    size_t size;
    void *data = load_selected(card->read, path, &size);
    if (!data) {
        message("Cannot read this DOL or its header is invalid.");
        return;
    }
    const char *error;
    if (install_start(path, data, size, &error))
        message(error ? error : "START DOL saved. Hold START at power-on to boot it.");
    free(data);
}

void flash_manager(void)
{
    enum { START_DOL, DELETE, UPDATE, ROWS };
    static const char *const hints[ROWS] = {
        "Boots when START is held at power-on. Stored as /swiss.dol.",
        "Browse internal flash. KunaiLoader.dol is protected.",
        "Install this build as /KunaiLoader.dol on LittleFS."};
    unsigned pos = 0;
    long start = read_start_size();
    for (;;) {
        char value[24] = "Empty";
        if (start < 0)
            snprintf(value, sizeof(value), "Unavailable");
        else if (start)
            snprintf(value, sizeof(value), "%u KiB", (unsigned)((start + 1023) / 1024));
        ui_page("Kunai Flash Manager", "LittleFS");
        ui_item(0, pos == START_DOL, BTN_START, "START DOL", value);
        ui_item(1, pos == DELETE, FOLDER, "Delete a DOL", "");
        ui_item(2, pos == UPDATE, CHIP, "FlashUpdater", "KunaiLoader");
        ui_hint(0, hints[pos]);
        bool removable = pos == START_DOL && start > 0;
        if (removable)
            ui_options("Remove", "", "");
        ui_controls(pos != START_DOL ? "Open" : start > 0 ? "Replace" : "Install", "Back", NAV_MOVE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return;
        pos = ui_move(pos, ROWS, keys);
        const char *error = NULL, *done = "DOL deleted.";
        BootPath path = "/swiss.dol";
        if (removable && (keys & PAD_BUTTON_X)) {
            if (!confirm("Remove START DOL?",
                         "START at power-on then has no DOL.\nHotkeys for /swiss.dol are cleared."))
                continue;
            ui_busy("Removing START DOL", "Keep power on.");
            error = internal_delete(path);
            done = "START DOL removed.";
        } else if (!(keys & PAD_BUTTON_A)) {
            continue;
        } else if (pos == START_DOL) {
            install_start_from_card();
            start = read_start_size();
            continue;
        } else if (pos == DELETE) {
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
            done = "KunaiLoader updated. Restart to use the installed build.";
        }
        refresh_flash();
        message(error ? error : done);
        start = read_start_size();
    }
}

static const char *key_name(unsigned key)
{
    static char name[32];
    snprintf(name, sizeof(name), "%s%s",
             key == KEY_DEFAULT ? ""
             : key <= KEY_Y     ? "Button "
                                : "D-pad ",
             boot_keys[key].label);
    return name;
}

static void show_keys(const KeyMap *map, const List *list, bool install)
{
    unsigned pos = list->pos, first = list->top;
    for (unsigned row = first; row < first + UI_PAGE && row < (unsigned)KEY_COUNT + install;
         row++) {
        unsigned i = row_key(row, install);
        if (i == KEY_COUNT) {
            ui_item(row - first, pos == row, DOWNLOAD, "Install without assigning a hotkey", "");
            continue;
        }
        const char *target = map->bindings[i][0] ? filename(map->bindings[i])
                             : map->legacy[i]    ? filename(boot_keys[i].fallback)
                                                 : "Unassigned";
        static const Icon icons[KEY_COUNT] = {
            [KEY_DEFAULT] = PLAY, [KEY_A] = BTN_A,      [KEY_B] = BTN_B,        [KEY_X] = BTN_X,
            [KEY_Y] = BTN_Y,      [KEY_LEFT] = DP_LEFT, [KEY_RIGHT] = DP_RIGHT, [KEY_UP] = DP_UP};
        ui_item(row - first, pos == row, icons[i], key_name(i), target);
    }
    ui_scrollbar(list, (unsigned)KEY_COUNT + install);
}

static void edit_keys(const Storage *device)
{
    KeyMap map;
    List list = {0};
    bool reload = true;
    for (;;) {
        unsigned pos = list.pos;
        bool flash = device == &internal;
        if (reload && !(flash ? internal_keys(&map) : read_keys(device->read, &map))) {
            message("Cannot read device.");
            return;
        }
        reload = false;
        ui_page("Boot hotkeys", device->name);
        show_keys(&map, &list, false);
        const char *fallback = flash ? "Use external boot order" : boot_keys[pos].fallback;
        ui_hint(0, map.bindings[pos][0] ? map.bindings[pos] : fallback);
        if (map.bindings[pos][0])
            ui_options("Restore original lookup", "", "");
        ui_controls("Choose DOL", "Back", ui_nav(KEY_COUNT));
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return;
        ui_scroll(&list, KEY_COUNT, keys);
        pos = list.pos;
        BootPath path;
        bool clear = keys & PAD_BUTTON_X;
        if (clear) {
            if (!map.bindings[pos][0])
                continue;
        } else if (!(keys & PAD_BUTTON_A) || !pick_dol(device, path, PICK_ASSIGN)) {
            continue;
        }
        char summary[320];
        snprintf(summary, sizeof(summary), "Device\t%s\nHotkey\t%s\n\n%s\n\nExisting DOL files are kept.",
                 device->name, key_name(pos), clear ? fallback : path);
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
    List list = {0};
    for (;;) {
        unsigned pos = list.pos, first = list.top;
        ui_page(launch ? "Launch homebrew" : "Boot hotkeys", "Choose a device");
        for (unsigned i = first; i <= DEVICES && i < first + UI_PAGE; i++)
            ui_item(i - first, pos == i, CARD, i ? devices[i - 1].name : internal.name,
                    i ? "" : "LittleFS");
        ui_scrollbar(&list, DEVICES + 1);
        ui_hint(0, launch ? "Browse folders and launch a DOL once."
                   : pos  ? "Assignments are stored on the selected card."
                          : "Internal assignments take priority over SD and MMCE.");
        ui_controls("Open", "Back", ui_nav(DEVICES + 1));
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return NULL;
        ui_scroll(&list, DEVICES + 1, keys);
        pos = list.pos;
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
        void *dol = device == &internal ? internal_load(path) : load_selected(device->read, path, NULL);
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
    List list = {0};
    for (;;) {
        const char *target = use_original ? original : managed;
        ui_page("Assign hotkey", device->name);
        show_keys(&map, &list, true);
        ui_hint(0, target);
        ui_options(*original ? "Change path" : "",
                   bundle->count > 1 ? (dol_only ? "DOL only" : "Full package") : "",
                   device->read != device->write ? "Exclusive MMCE write" : "");
        ui_controls("Install", "Back", ui_nav(KEY_COUNT + 1));
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B) {
            *cancel = true;
            return NULL;
        }
        ui_scroll(&list, KEY_COUNT + 1, keys);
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
        unsigned key = row_key(list.pos, true);
        char summary[512];
        snprintf(summary, sizeof(summary), "Device\t%s\nHotkey\t%s\n\n%s\n\n%s%s%s", device->name,
                 key < KEY_COUNT ? key_name(key) : "None", target,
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
        ui_controls("", "Back", count > 1 ? NAV_FILE : NAV_NONE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return;
        index = ui_move(index, count, keys);
    }
}

static bool choose_destination(const char *name, const char *slug, const Bundle *bundle)
{
    const InstallFile *boot = bundle->files;
    List list = {0};
    const unsigned count = DEVICES + 2;
    for (;;) {
        unsigned pos = list.pos, first = list.top;
        ui_page("Install or launch", name);
        for (unsigned i = first; i < count && i < first + UI_PAGE; i++) {
            const char *label = !i       ? "Launch from RAM"
                                : i == 1 ? "Internal Flash (LittleFS)"
                                         : devices[i - 2].name;
            ui_item(i - first, i == pos,
                    i == 1 ? BTN_START
                    : i    ? CARD
                           : PLAY,
                    label, i == 1 ? "START  swiss.dol" : "");
        }
        ui_scrollbar(&list, count);
        char info[96];
        snprintf(info, sizeof(info), "Verified: %s", name);
        ui_hint(0, info);
        if (bundle->count > 1) {
            unsigned files = bundle->count - 1;
            snprintf(info, sizeof(info), "View %u companion file%s", files, files == 1 ? "" : "s");
            ui_options(info, "", "RAM and START use the DOL only.");
        } else {
            ui_hint(1, "Existing files are kept.");
        }
        ui_controls("Choose", "Discard", ui_nav(count));
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return false;
        ui_scroll(&list, count, keys);
        pos = list.pos;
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
            if (!install_start(name, boot->data, boot->size, &error))
                continue;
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
    List position = {0};
    for (;;) {
        unsigned cursor = position.pos, first = position.top;
        char progress_text[32];
        snprintf(progress_text, sizeof(progress_text), "%u / %u", cursor + 1, (unsigned)count);
        ui_page(depot ? "Dolphin Depot" : "Signed catalog", progress_text);
        bool whole = true;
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
            if (!ui_item(i - first, i == cursor, DOWNLOAD, name, kib) && i == cursor)
                whole = false;
        }
        ui_scrollbar(&position, count);
        if (depot) {
            char release[160];
            snprintf(release, sizeof(release), "Release %s", list[cursor]->version);
            ui_hint(0, release);
            // Repeat a name that the row had to cut.
            if (!whole)
                ui_hint(1, list[cursor]->name);
        }
        ui_controls("Download", "Back", ui_nav(count));
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return NULL;
        ui_scroll(&position, count, keys);
        cursor = position.pos;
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
