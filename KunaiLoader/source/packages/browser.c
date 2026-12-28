#include "../ui.h"
#include "catalog.h"
#include "storage_menu.h"
#include "../etc/detect.h"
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
_Static_assert(DEVICES == PORTS, "One device per detected port, in this order");

// The connected cards in list order. Returns how many there are.
static unsigned connected_cards(unsigned ports, const Storage **cards)
{
    unsigned n = 0;
    for (unsigned i = 0; i < DEVICES; ++i)
        if (ports & 1u << i)
            cards[n++] = &devices[i];
    return n;
}

static unsigned shown_ports, found_ports;

static bool ports_changed(void) { return (found_ports = detect_poll()) != shown_ports; }

// Wait for a button on a device list whose cards start at row fixed. Returns 0
// when a card was connected or removed. The cursor stays on its device.
static u16 wait_devices(unsigned *ports, unsigned fixed, unsigned *pos)
{
    shown_ports = *ports;
    u16 keys = ui_wait_until(ports_changed);
    if (keys)
        return keys;
    if (*pos >= fixed) {
        unsigned port = 0, row = *pos - fixed;
        for (; port < DEVICES; ++port)
            if (*ports & 1u << port && !row--)
                break;
        unsigned before = port < DEVICES ? found_ports & ((1u << port) - 1) : 0;
        unsigned count = fixed + __builtin_popcount(found_ports);
        *pos = fixed + __builtin_popcount(before);
        if (*pos >= count)
            *pos = count ? count - 1 : 0;
    }
    *ports = found_ports;
    return 0;
}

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

static const Storage *choose_card(const char *title, const char *hint)
{
    unsigned pos = 0, ports = detect_all();
    for (;;) {
        const Storage *cards[DEVICES];
        const unsigned count = connected_cards(ports, cards);
        ui_page(title, count ? "Choose a device" : "No card found");
        for (unsigned i = 0; i < count; ++i)
            ui_item(i, i == pos, CARD, cards[i]->name, "");
        ui_hint(0, count ? hint : "Insert an SD card or MMCE device.");
        ui_controls(count ? "Choose" : "", "Back", ui_nav(count));
        u16 keys = wait_devices(&ports, 0, &pos);
        if (keys & PAD_BUTTON_B)
            return NULL;
        pos = ui_move(pos, count, keys);
        if (count && (keys & PAD_BUTTON_A))
            return cards[pos];
    }
}

const Storage *select_card(const char *title, bool writing)
{
    return choose_card(title, writing ? "MMCE writes temporarily need exclusive access."
                                      : "Choose the card containing your .bin file.");
}

static bool copy_to_flash(const Storage *card, const char *path, unsigned key);

// Copy a DOL from a card to Kunai Flash without assigning a hotkey.
static void add_dol(void)
{
    const Storage *card;
    while ((card = choose_card("Copy a DOL to flash", "Choose the card containing the DOL."))) {
        BootPath path;
        while (pick_dol(card, path, PICK_INSTALL)) {
            if (copy_to_flash(card, path, KEY_COUNT)) {
                message("DOL copied to Kunai Flash.");
                return;
            }
        }
    }
}

void flash_manager(void)
{
    unsigned pos = 0;
    for (;;) {
        ui_page("Kunai Flash Manager", "LittleFS");
        ui_item(0, pos == 0, CARD, "Copy a DOL from a card", "");
        ui_item(1, pos == 1, FOLDER, "Delete a DOL", "");
        ui_item(2, pos == 2, CHIP, "FlashUpdater", "KunaiLoader");
        ui_hint(0, pos == 0   ? "Add homebrew to Kunai Flash without a hotkey."
                   : pos == 1 ? "Browse internal flash. KunaiLoader.dol is protected."
                              : "Install this build as /KunaiLoader.dol on LittleFS.");
        ui_controls("Open", "Back", NAV_MOVE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return;
        pos = ui_move(pos, 3, keys);
        if (!(keys & PAD_BUTTON_A))
            continue;
        const char *error;
        if (pos == 0) {
            add_dol();
            continue;
        }
        if (pos == 1) {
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
                : pos == 2 ? "KunaiLoader updated. Restart to use the installed build."
                           : "DOL deleted.");
    }
}

static const char *key_name(unsigned key)
{
    static char name[32];
    snprintf(name, sizeof(name), "%s%s",
             key <= KEY_START ? ""
             : key <= KEY_Y   ? "Button "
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
            [KEY_DEFAULT] = PLAY,    [KEY_START] = BTN_START, [KEY_A] = BTN_A,
            [KEY_B] = BTN_B,         [KEY_X] = BTN_X,         [KEY_Y] = BTN_Y,
            [KEY_LEFT] = DP_LEFT,    [KEY_RIGHT] = DP_RIGHT,  [KEY_UP] = DP_UP};
        ui_item(row - first, pos == row, icons[i], key_name(i), target);
    }
    ui_scrollbar(list, (unsigned)KEY_COUNT + install);
}

// Internal flash followed by the cards. Returns NULL for Back.
static const Storage *pick_storage(const char *title, const char *flash_hint,
                                   const char *card_hint, List *list)
{
    unsigned ports = detect_all();
    for (;;) {
        const Storage *cards[DEVICES];
        const unsigned count = 1 + connected_cards(ports, cards);
        ui_scroll(list, count, 0);
        unsigned pos = list->pos, first = list->top;
        ui_page(title, "Choose a device");
        for (unsigned i = first; i < count && i < first + UI_PAGE; i++)
            ui_item(i - first, pos == i, CARD, i ? cards[i - 1]->name : internal.name,
                    i ? "" : "LittleFS");
        ui_scrollbar(list, count);
        ui_hint(0, pos ? card_hint : flash_hint);
        if (count == 1)
            ui_hint(1, "No card found. Insert one to list it here.");
        ui_controls("Open", "Back", ui_nav(count));
        u16 keys = wait_devices(&ports, 1, &list->pos);
        if (!keys)
            continue; // The list changed
        if (keys & PAD_BUTTON_B)
            return NULL;
        ui_scroll(list, count, keys);
        if (keys & PAD_BUTTON_A)
            return list->pos ? cards[list->pos - 1] : &internal;
    }
}

// The flash file name for a DOL from a card. A package folder names its
// boot.dol.
static void flash_name(BootPath target, const char *source)
{
    const char *name = filename(source);
    if (!strcasecmp(name, "boot.dol") && name - source > 1) {
        const char *folder = name - 1;
        while (folder > source && folder[-1] != '/')
            --folder;
        snprintf(target, sizeof(BootPath), "/%.*s.dol", (int)(name - 1 - folder), folder);
    } else {
        snprintf(target, sizeof(BootPath), "/%s", name);
    }
}

// Write a DOL to Kunai Flash after confirmation and assign it to key, or to
// none with KEY_COUNT. Returns false if the user backs out, else sets error
// (NULL on success).
static bool install_flash(const char *target, const void *data, size_t size, unsigned key,
                          const char **error)
{
    if (!strcasecmp(target, "/KunaiLoader.dol")) {
        *error = "This name belongs to the loader. Rename the DOL.";
        return true;
    }
    long old = -1;
    bool keep = false, fits = false;
    if (mount_flash()) {
        old = dol_size(&lfs, target);
        keep = flash_fits(&lfs, size, 0);
        fits = keep || (old > 0 && flash_fits(&lfs, size, old));
        lfs_unmount(&lfs);
    }
    *error = old < 0 ? "Cannot access internal flash."
             : !fits ? "Insufficient internal flash space. Delete a DOL in the Flash Manager."
                     : NULL;
    if (*error)
        return true;
    char detail[512], hotkey[48] = "";
    if (key < KEY_COUNT)
        snprintf(hotkey, sizeof(hotkey), "Hotkey\t%s\n\n", key_name(key));
    snprintf(detail, sizeof(detail), "%s%s\n%u KiB\n\n%sKeep power on while it is written.", hotkey,
             target, (unsigned)((size + 1023) / 1024),
             !old   ? ""
             : keep ? "Replaces the file of this name.\n"
                    : "No room for both: the old file is removed first.\n");
    if (!confirm("Install to Kunai Flash?", detail))
        return false;
    ui_busy("Writing internal flash", "Keep power on.");
    if (mount_flash()) {
        *error = save_dol(&lfs, target, data, size, !keep);
        lfs_unmount(&lfs);
    } else {
        *error = "Cannot access internal flash.";
    }
    if (!*error && key < KEY_COUNT)
        *error = internal_set_key(key, target);
    refresh_flash();
    return true;
}

// Choose the DOL for a hotkey. Kunai Flash also takes one from a card, which
// is copied over. Returns where the DOL is, or NULL for Back.
static const Storage *pick_source(const Storage *device, unsigned key, BootPath path)
{
    if (device != &internal)
        return pick_dol(device, path, PICK_ASSIGN) ? device : NULL;
    char title[32];
    snprintf(title, sizeof(title), "DOL for %s", key_name(key));
    List list = {0};
    const Storage *source;
    do {
        source = pick_storage(title, "Choose a DOL that is already in Kunai Flash.",
                              "Copy a DOL from this card into Kunai Flash.", &list);
    } while (source &&
             !pick_dol(source, path, source == &internal ? PICK_ASSIGN : PICK_INSTALL));
    return source;
}

// Returns whether the DOL is in Kunai Flash now.
static bool copy_to_flash(const Storage *card, const char *path, unsigned key)
{
    ui_busy("Reading DOL", path);
    size_t size;
    void *data = load_selected(card->read, path, &size);
    if (!data) {
        message("Cannot read this DOL or its header is invalid.");
        return false;
    }
    BootPath target;
    flash_name(target, path);
    const char *error = NULL;
    bool confirmed = install_flash(target, data, size, key, &error);
    free(data);
    if (error)
        message(error);
    return confirmed && !error;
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
        const char *fallback = !flash              ? boot_keys[pos].fallback
                               : map.legacy[pos] ? boot_keys[pos].fallback
                                                 : "Use external boot order";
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
        const Storage *source = device;
        if (clear) {
            if (!map.bindings[pos][0])
                continue;
        } else if (!(keys & PAD_BUTTON_A) || !(source = pick_source(device, pos, path))) {
            continue;
        }
        if (source != device) {
            copy_to_flash(source, path, pos);
            reload = true;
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
    const char *once = "Browse folders and launch a DOL once.";
    List list = {0};
    for (;;) {
        const Storage *device = pick_storage(
            launch ? "Launch homebrew" : "Boot hotkeys",
            launch ? once : "Internal assignments take priority over SD and MMCE.",
            launch ? once : "Assignments are stored on the selected card.", &list);
        if (!device)
            return NULL;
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
    bool flash = device == &internal;
    KeyMap map;
    if (!(flash ? internal_keys(&map) : read_keys(device->read, &map)))
        return "Cannot read device.";
    // Kunai Flash takes the DOL alone, at the top level.
    const char *folder = flash ? "/" : "/KUNAIGC/apps/";
    BootPath managed;
    snprintf(managed, sizeof(managed), "%s%.100s.dol", folder, slug ? slug : name);
    if (!slug) {
        for (char *p = managed + strlen(folder); *p; ++p)
            if (strchr("/\\:*?\"<>|", *p))
                *p = '_';
    }
    const char *original = flash ? "" : bundle->files[0].path;
    bool use_original = !strncmp(original, "/apps/", 6);
    bool dol_only = false;
    List list = {0};
    for (;;) {
        const char *target = use_original ? original : managed;
        ui_page("Assign hotkey", device->name);
        show_keys(&map, &list, true);
        ui_hint(0, target);
        ui_options(*original ? "Change path" : "",
                   !flash && bundle->count > 1 ? (dol_only ? "DOL only" : "Full package") : "",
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
        if ((keys & PAD_BUTTON_Y) && !flash && bundle->count > 1) {
            dol_only = !dol_only;
            continue;
        }
        if (!(keys & PAD_BUTTON_A))
            continue;
        unsigned key = row_key(list.pos, true);
        if (flash) {
            const char *error;
            if (!install_flash(target, bundle->files[0].data, bundle->files[0].size, key, &error))
                continue;
            return error;
        }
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
    List list = {0};
    unsigned ports = detect_all();
    for (;;) {
        const Storage *cards[DEVICES];
        const unsigned count = 2 + connected_cards(ports, cards);
        ui_scroll(&list, count, 0);
        unsigned pos = list.pos, first = list.top;
        ui_page("Install or launch", name);
        for (unsigned i = first; i < count && i < first + UI_PAGE; i++) {
            const char *label = !i       ? "Launch from RAM"
                                : i == 1 ? "Internal Flash (LittleFS)"
                                         : cards[i - 2]->name;
            ui_item(i - first, i == pos, i ? CARD : PLAY, label, "");
        }
        ui_scrollbar(&list, count);
        char info[96];
        snprintf(info, sizeof(info), "Verified: %s", name);
        ui_hint(0, info);
        if (bundle->count > 1) {
            unsigned files = bundle->count - 1;
            snprintf(info, sizeof(info), "View %u companion file%s", files, files == 1 ? "" : "s");
            ui_options(info, "", "RAM and Internal Flash use the DOL only.");
        } else {
            ui_hint(1, "Existing files are kept.");
        }
        ui_controls("Choose", "Discard", ui_nav(count));
        u16 keys = wait_devices(&ports, 2, &list.pos);
        if (!keys)
            continue; // The list changed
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
        bool cancel;
        const char *error = assign_install(pos == 1 ? &internal : cards[pos - 2], name, slug,
                                           bundle, &cancel);
        if (cancel)
            continue;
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
