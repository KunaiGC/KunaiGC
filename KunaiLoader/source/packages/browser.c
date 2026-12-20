#include "../ui.h"
#include "catalog.h"
#include "../etc/ffshim.h"
#include "../kunaigc/kunaigc.h"
#include <gccore.h>
#include <network.h>
#include <sdcard/gcsd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if __has_include("../../.catalog/catalog.h")
#include "../../.catalog/catalog.h"
#endif

static void message(const char *text)
{
    ui_clear();
    ui_printf("  KunaiGC\n\n  %s\n\n  Press B to return.\n", text);
    while (!(ui_wait() & PAD_BUTTON_B)) {
    }
}

static size_t total;
static int percent;

static bool progress(size_t bytes)
{
    int next = bytes * 100 / total;
    if (next != percent) {
        ui_progress("Downloading", next, "B  Cancel");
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
    ui_printf("  Fetching catalog...\n");
    ui_present();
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

typedef struct {
    const char *name;
    DISC_INTERFACE *read, *write;
} Storage;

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

static bool confirm(const char *action)
{
    ui_printf("\n  %s\n  START  Confirm    B  Cancel\n", action);
    u16 keys;
    do {
        keys = ui_wait();
    } while (!(keys & (PAD_BUTTON_START | PAD_BUTTON_B)));
    return !(keys & PAD_BUTTON_B);
}

static bool pick_dol(const Storage *device, BootPath path)
{
    static DolPage entries;
    strcpy(path, "/");
    unsigned page = 0, pos = 0;
    bool refresh = true;
    for (;;) {
        if (refresh) {
            if (!list_dols(device->read, path, page, &entries)) {
                message("Cannot read directory.");
                return false;
            }
            pos = 0;
            refresh = false;
        }
        ui_clear();
        ui_printf("  %s    Page %u\n\n  %s\n\n", device->name, page + 1, path);
        for (unsigned i = 0; i < entries.count; ++i)
            ui_printf("  %c %.58s%s\n", i == pos ? '>' : ' ', entries.names[i],
                      entries.directory[i] ? "/" : "");
        if (!entries.count)
            ui_printf("  No DOLs or folders here.\n");
        ui_printf("\n  A  Open or assign    B  Parent or back    Left/Right  Page\n");
        if (entries.count && strlen(entries.names[pos]) > 58)
            ui_printf("\n  %s\n", entries.names[pos]);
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
                // list_dols only returns names that fit the current path.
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

static void show_keys(const KeyMap *map, unsigned pos)
{
    for (unsigned i = 0; i < KEY_COUNT; ++i) {
        const char *target = map->bindings[i][0] ? map->bindings[i]
                             : map->legacy[i]    ? boot_keys[i].fallback
                                                 : "-";
        ui_printf("  %c %-8s %.56s\n", pos == i ? '>' : ' ', boot_keys[i].label, target);
    }
}

static void edit_keys(const Storage *device)
{
    KeyMap map;
    unsigned pos = 0;
    bool reload = true;
    for (;;) {
        if (reload && !read_keys(device->read, &map)) {
            message("Cannot read device.");
            return;
        }
        reload = false;
        ui_clear();
        ui_printf("  Boot hotkeys    %s\n\n", device->name);
        show_keys(&map, pos);
        ui_printf("\n  A  Choose DOL    X  Restore legacy path    B  Back\n");
        if (map.bindings[pos][0])
            ui_printf("\n  %s\n", map.bindings[pos]);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return;
        if (keys & PAD_BUTTON_UP)
            pos = (pos + KEY_COUNT - 1) % KEY_COUNT;
        if (keys & PAD_BUTTON_DOWN)
            pos = (pos + 1) % KEY_COUNT;
        BootPath path;
        bool clear = keys & PAD_BUTTON_X;
        if (clear) {
            if (!map.bindings[pos][0])
                continue;
        } else if (!(keys & PAD_BUTTON_A) || !pick_dol(device, path)) {
            continue;
        }
        ui_clear();
        ui_printf("  %s    %s\n\n  %s\n", device->name, boot_keys[pos].label,
                  clear ? boot_keys[pos].fallback : path);
        if (!confirm(clear ? "Restore original lookup? DOL files are kept." : "Save assignment?"))
            continue;
        ui_printf("\n  Saving hotkey. Keep the card inserted.\n");
        ui_present();
        const char *error = set_key(device->write, pos, clear ? NULL : path);
        if (error)
            message(error);
        reload = true;
    }
}

void hotkey_menu(void)
{
    unsigned pos = 0;
    for (;;) {
        ui_clear();
        ui_printf("  Boot hotkeys    Choose a device\n\n");
        for (unsigned i = 0; i < DEVICES; ++i)
            ui_printf("  %c %s\n", pos == i ? '>' : ' ', devices[i].name);
        ui_printf("\n  A  Edit    B  Back\n\n  Assignments apply to this card. Boot order is "
                  "unchanged.\n");
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return;
        if (keys & PAD_BUTTON_UP)
            pos = (pos + DEVICES - 1) % DEVICES;
        if (keys & PAD_BUTTON_DOWN)
            pos = (pos + 1) % DEVICES;
        if (keys & PAD_BUTTON_A)
            edit_keys(&devices[pos]);
    }
}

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
    unsigned pos = KEY_COUNT;
    for (;;) {
        const char *target = use_original ? original : managed;
        ui_clear();
        ui_printf("  %s    %.50s\n\n  %s\n\n", device->name, name, target);
        show_keys(&map, pos);
        ui_printf("  %c Install without assigning a hotkey\n", pos == KEY_COUNT ? '>' : ' ');
        ui_printf("\n  Up/Down  Hotkey    A  Install    B  Back\n");
        if (*original)
            ui_printf("  X  Switch between app and original path\n");
        if (bundle->count > 1)
            ui_printf("  Y  Contents    %s\n",
                      dol_only ? "DOL only (companions skipped)" : "Full package");
        if (device->read != device->write)
            ui_printf("\n  MMCE will use exclusive mode during installation.\n");
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B) {
            *cancel = true;
            return NULL;
        }
        if (keys & PAD_BUTTON_UP)
            pos = (pos + KEY_COUNT) % (KEY_COUNT + 1);
        if (keys & PAD_BUTTON_DOWN)
            pos = (pos + 1) % (KEY_COUNT + 1);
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
        if (pos < KEY_COUNT && (map.bindings[pos][0] || map.legacy[pos])) {
            ui_clear();
            ui_printf("  %s    %s\n\n  %s\n", device->name, boot_keys[pos].label, target);
            if (!confirm("Change this boot assignment? The previous DOL is kept."))
                continue;
        }
        if (dol_only) {
            ui_clear();
            ui_printf("  DOL only\n\n  %s\n", target);
            if (!confirm("Skip companions? The app may need compatible files on this card."))
                continue;
        }
        ui_clear();
        ui_printf("  Installing. Keep the card inserted.\n");
        ui_present();
        return install_key(device->write, target, bundle, pos, dol_only);
    }
}

static bool choose_destination(const char *name, const char *slug, const Bundle *bundle)
{
    const InstallFile *boot = bundle->files;
    unsigned pos = 0;
    const unsigned count = DEVICES + 2;
    for (;;) {
        ui_clear();
        ui_printf("  Verified   %.55s\n\n", name);
        for (unsigned i = 0; i < count; ++i) {
            const char *label = !i               ? "Launch from RAM"
                                : i == count - 1 ? "Internal START slot (swiss.dol)"
                                                 : devices[i - 1].name;
            ui_printf("  %c %s\n", i == pos ? '>' : ' ', label);
        }
        if (bundle->count > 1) {
            ui_printf("\n  Card includes %u companion file(s). RAM and START use DOL only.\n",
                      (unsigned)bundle->count - 1);
            for (size_t i = 1; i < bundle->count && i <= 3; ++i)
                ui_printf("    %.64s\n", bundle->files[i].path);
        }
        ui_printf("\n  A  Choose    B  Discard    Existing files are kept.\n");
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return false;
        if (keys & PAD_BUTTON_UP)
            pos = (pos + count - 1) % count;
        if (keys & PAD_BUTTON_DOWN)
            pos = (pos + 1) % count;
        if (!(keys & PAD_BUTTON_A))
            continue;
        if (pos == 0)
            return true;
        const char *error;
        if (pos == count - 1) {
            ui_printf("\n  Write internal START slot? This can take several minutes.\n"
                      "  Press START to confirm, B to cancel. Keep power on.\n");
            do {
                keys = ui_wait();
            } while (!(keys & (PAD_BUTTON_START | PAD_BUTTON_B)));
            if (keys & PAD_BUTTON_B)
                continue;
            if (mount_flash()) {
                error = save_start(&lfs, boot->data, boot->size);
                lfs_unmount(&lfs);
            } else {
                error = "Cannot mount internal flash.";
            }
        } else {
            bool cancel;
            error = assign_install(&devices[pos - 1], name, slug, bundle, &cancel);
            if (cancel)
                continue;
        }
        if (error) {
            message(error);
            continue;
        }
        ui_clear();
        ui_printf("  Saved. A  Launch now    B  Return to packages\n");
        do {
            keys = ui_wait();
        } while (!(keys & (PAD_BUTTON_A | PAD_BUTTON_B)));
        return (keys & PAD_BUTTON_A) != 0;
    }
}

static void *browse(bool depot)
{
    static const Release *list[DEPOT_LIMIT];
    static Bundle bundle;
#ifdef CATALOG_IP
    static Package packages[PACKAGE_LIMIT];
#endif
    size_t count = 0;
    ui_clear();
    ui_printf("  Network\n\n  Checking network...\n");
    ui_present();
    if (!net_gethostip() && (if_config(NULL, NULL, NULL, true) < 0 || !net_gethostip())) {
        message("No network. Check the adapter, cable and DHCP.");
        return NULL;
    }
    if (depot) {
        ui_printf("  Fetching Dolphin Depot releases...\n");
        ui_present();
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
        ui_clear();
        ui_printf("  %s    %u / %u\n\n", depot ? "Dolphin Depot" : "Signed catalog", cursor + 1,
                  (unsigned)count);
        unsigned first = cursor / 10 * 10;
        for (unsigned i = first; i < count && i < first + 10; ++i) {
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
            ui_printf("  %c %-43.43s  %5u KiB\n", i == cursor ? '>' : ' ', name,
                      (unsigned)((size + 1023) / 1024));
        }
        if (depot)
            ui_printf("\n  Release  %s\n", list[cursor]->version);
        ui_printf("\n  A  Download     Left/Right  Page     B  Back\n\n");
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return NULL;
        if (keys & PAD_BUTTON_UP)
            cursor = (cursor + count - 1) % count;
        if (keys & PAD_BUTTON_DOWN)
            cursor = (cursor + 1) % count;
        if (keys & PAD_BUTTON_LEFT)
            cursor = cursor >= 10 ? cursor - 10 : 0;
        if (keys & PAD_BUTTON_RIGHT)
            cursor = cursor + 10 < count ? cursor + 10 : count - 1;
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
        ui_clear();
        ui_printf("  Package source\n\n  %c Dolphin Depot\n  %c Signed catalog   %s\n"
                  "\n  Up/Down  Select     A  Open     B  Back\n",
                  depot ? '>' : ' ', depot ? ' ' : '>', CATALOG_HOST);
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
