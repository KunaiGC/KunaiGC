// Feed controller input to the production screens. No network or storage writes.
#include <assert.h>
#include <ogc/exi.h>
#include "../source/packages/browser.c"
#include "../source/ui.c"
u64 gettime(void) { return 1; }
u32 diff_msec(u64 start, u64 end) { return end - start; }

u8 __xfb[640 * 576 * 2], __xfb_back[640 * 576 * 2];
static void *front;
void VIDEO_SetNextFramebuffer(void *fb) { front = fb; }
void *VIDEO_GetCurrentFramebuffer(void) { return front; }
void VIDEO_WaitVSync(void) {}
void VIDEO_Flush(void) {}
u32 PAD_ScanPads(void) { return 1; }
static const u16 *script;
// The connected ports. PLUG | mask in a script changes them, without a button.
static unsigned plugged = (1u << PORTS) - 1;
#define PLUG 0x8000
unsigned detect_all(void) { return plugged; }
unsigned detect_poll(void) { return plugged; }
u32 PAD_ButtonsDown(int port)
{
    if (port)
        return 0;
    assert(*script);
    if (*script & PLUG) {
        plugged = *script++ & ~PLUG;
        return 0;
    }
    return *script++;
}
void netmon_start(void) {}
NetState netmon_poll(void) { return NET_OFFLINE; }
bool netmon_online(void) { return false; }
DISC_INTERFACE mmce_a, mmce_b, mmce_write_a, mmce_write_b, __io_gcsda, __io_gcsdb, __io_gcsd2;
const BootKey boot_keys[KEY_COUNT] = {{"Default", "/KUNAIGC/ipl.dol", NULL},
                                      {"START", "/swiss.dol", NULL},
                                      {"A", "/a.dol", NULL},
                                      {"B", "/b.dol", NULL},
                                      {"X", "/x.dol", NULL},
                                      {"Y", "/y.dol", NULL},
                                      {"Left", "/left.dol", NULL},
                                      {"Right", "/right.dol", NULL},
                                      {"Up", "/up.dol", NULL}};
bool read_keys(DISC_INTERFACE *d, KeyMap *map)
{
    assert(d == &mmce_a);
    memset(map, 0, sizeof(*map));
    return true;
}
bool default_path(DISC_INTERFACE *d, BootPath path)
{
    strcpy(path, "/apps/Swiss/boot.dol");
    return d == &mmce_b;
}
static bool assigned;
static char payload;
bool internal_default(BootPath path)
{
    strcpy(path, "/Swiss.dol");
    return assigned;
}
bool internal_keys(KeyMap *map)
{
    memset(map, 0, sizeof(*map));
    if (assigned)
        strcpy(map->bindings[KEY_DEFAULT], "/Swiss.dol");
    return true;
}
bool internal_list(const char *dir, unsigned start, DolList *out)
{
    assert(!strcmp(dir, "/") && !start);
    *out = (DolList){.count = 1, .total = 1, .names = {"Swiss.dol"}};
    return true;
}
void *internal_load(const char *path)
{
    assert(!strcmp(path, "/Swiss.dol"));
    return &payload;
}
static unsigned set_keys, last_key;
static char last_path[sizeof(BootPath)];
const char *internal_set_key(unsigned key, const char *path)
{
    ++set_keys;
    last_key = key;
    snprintf(last_path, sizeof(last_path), "%s", path ? path : "");
    if (key == KEY_DEFAULT)
        assigned = path != NULL;
    return NULL;
}
static unsigned listings;
bool list_files(DISC_INTERFACE *d, const char *dir, unsigned start, DolList *out, size_t bin_size)
{
    assert(!bin_size);
    if (d == devices[3].read) {
        // 100 entries. Entry 40 is a folder with one file.
        ++listings;
        *out = (DolList){.total = strcmp(dir, "/") ? 1 : 100};
        for (unsigned i = start; i < out->total && out->count < LIST_ROWS; ++i) {
            out->directory[out->count] = out->total == 100 && i == 40;
            sprintf(out->names[out->count++], out->total == 100 ? "%02u" : "%02u.dol", i);
        }
        return true;
    }
    assert(d == devices[4].read);
    return internal_list(dir, start, out);
}
void *load_selected(DISC_INTERFACE *d, const char *path, size_t *size)
{
    assert(d == devices[4].read);
    if (!size)
        return internal_load(path);
    // The copy to flash frees what it read.
    assert(!strcmp(path, "/Swiss.dol"));
    *size = 1;
    return malloc(1);
}
const char *set_key(DISC_INTERFACE *d, unsigned key, const char *path)
{
    (void)d;
    (void)key;
    (void)path;
    abort();
}
static unsigned writes, flash_writes;
lfs_t lfs;
bool mount_flash(void) { return true; }
int lfs_unmount(lfs_t *fs)
{
    assert(fs == &lfs);
    return 0;
}
// The file of the same name on flash, and whether a new one fits beside or
// instead of it.
static long dol_bytes;
static bool fits_beside = true, fits_instead = true, removed_old;
static char written[sizeof(BootPath)];
long dol_size(lfs_t *fs, const char *path)
{
    assert(fs == &lfs && path[0] == '/');
    return dol_bytes;
}
bool flash_fits(lfs_t *fs, size_t size, size_t reclaim)
{
    assert(fs == &lfs && size == 1);
    return reclaim ? fits_instead : fits_beside;
}
const char *save_dol(lfs_t *fs, const char *path, const void *data, size_t size, bool remove_old)
{
    assert(fs == &lfs && data && size == 1);
    ++flash_writes;
    removed_old = remove_old;
    snprintf(written, sizeof(written), "%s", path);
    return NULL;
}
const char *install_key(DISC_INTERFACE *d, const char *path, const Bundle *b, unsigned key,
                        bool only)
{
    assert(d == &mmce_write_a && b->count == 2 && !strcmp(path, "/KUNAIGC/apps/swiss.dol"));
    assert(key == KEY_X && only);
    writes++;
    return NULL;
}
static unsigned deletes, updates, theme_reads;
int internal_theme(void)
{
    ++theme_reads;
    return 0x0210ff;
}
int internal_console(void) { return 0x202022; }
const char *internal_delete(const char *path)
{
    assert(!strcmp(path, "/Swiss.dol"));
    ++deletes;
    return NULL;
}
const char *update_loader(bool install)
{
    updates += install;
    return NULL;
}
static void press(const u16 *keys)
{
    script = keys;
    hotkey_menu();
    assert(!*script);
}

// Boot hotkeys, Internal Flash, START: a DOL from a card is copied over.
static void copy_to_key(void)
{
    enum { A = PAD_BUTTON_A, B = PAD_BUTTON_B, UP = PAD_BUTTON_UP, DOWN = PAD_BUTTON_DOWN,
           START = PAD_BUTTON_START };
    flash_writes = set_keys = 0;
    // The last source is SD2SP2. Its file list leads back to the sources.
    press((const u16[]){A, DOWN, A, UP, A, B, B, B, B, 0});
    press((const u16[]){A, DOWN, A, UP, A, A, B, B, B, 0});
    assert(!flash_writes && !set_keys);
    press((const u16[]){A, DOWN, A, UP, A, A, START, B, B, 0});
    assert(flash_writes == 1 && !removed_old && !strcmp(written, "/Swiss.dol"));
    assert(set_keys == 1 && last_key == KEY_START && !strcmp(last_path, "/Swiss.dol"));
    // A file of the same name is kept while there is room for both.
    dol_bytes = 900 * 1024;
    press((const u16[]){A, DOWN, A, UP, A, A, START, B, B, 0});
    assert(flash_writes == 2 && !removed_old);
    fits_beside = false;
    press((const u16[]){A, DOWN, A, UP, A, A, START, B, B, 0});
    assert(flash_writes == 3 && removed_old);
    // Too large even alone: nothing is removed. B closes the message.
    fits_instead = false;
    press((const u16[]){A, DOWN, A, UP, A, A, B, B, B, 0});
    assert(flash_writes == 3 && set_keys == 3);
    fits_beside = fits_instead = true;
    dol_bytes = 0;
    // A DOL already in flash is only assigned.
    press((const u16[]){A, DOWN, A, A, A, START, B, B, 0});
    assert(flash_writes == 3 && set_keys == 4 && last_key == KEY_START);
    flash_writes = set_keys = 0;

    BootPath name;
    flash_name(name, "/apps/swiss/boot.dol");
    assert(!strcmp(name, "/swiss.dol"));
    flash_name(name, "/boot.dol");
    assert(!strcmp(name, "/boot.dol"));
    flash_name(name, "/tools/gbi.dol");
    assert(!strcmp(name, "/gbi.dol"));
    // Flash Manager copies from a card without a hotkey. Cancelling returns to
    // the files, and B leads back through the cards.
    script = (u16[]){A, UP, A, A, B, B, B, B, 0};
    flash_manager();
    assert(!flash_writes && !*script);
    script = (u16[]){A, UP, A, A, START, B, B, 0};
    flash_manager();
    assert(flash_writes == 1 && !set_keys && !strcmp(written, "/Swiss.dol") && !*script);
    flash_writes = 0;
    const char *error;
    assert(install_flash("/kunailoader.dol", &payload, 1, KEY_A, &error) && error && !flash_writes);
}

// Device lists show what is connected and follow changes.
static void device_lists(void)
{
    enum { A = PAD_BUTTON_A, B = PAD_BUTTON_B, DOWN = PAD_BUTTON_DOWN, UP = PAD_BUTTON_UP };
    const unsigned all = (1u << PORTS) - 1;
    // Nothing to choose until a card appears.
    plugged = 0;
    script = (u16[]){A, PLUG | 1u << PORT_SP2, A, 0};
    assert(select_card("Cards", false) == &devices[PORT_SP2] && !*script);
    script = (u16[]){PLUG, A, B, 0};
    assert(!select_card("Cards", false) && !*script);
    // The cursor stays on its device when another one comes or goes.
    plugged = all;
    List list = {0};
    script = (u16[]){UP, PLUG | (all & ~(1u << PORT_MMCE_A)), A, 0};
    assert(pick_storage("Storage", "", "", &list) == &devices[PORT_SP2] && !*script);
    assert(list.pos == 4);
    script = (u16[]){PLUG | all, A, 0};
    assert(pick_storage("Storage", "", "", &list) == &devices[PORT_SP2] && !*script);
    // Removing the selected card moves to what took its row.
    plugged = 1u << PORT_MMCE_A | 1u << PORT_SD_B;
    script = (u16[]){DOWN, PLUG | 1u << PORT_MMCE_A, A, 0};
    assert(select_card("Cards", false) == &devices[PORT_MMCE_A] && !*script);
    plugged = 0;
    list = (List){0};
    script = (u16[]){A, 0};
    assert(pick_storage("Storage", "", "", &list) == &internal && !*script);
    // The Depot destinations follow too.
    static Bundle bundle = {.count = 1, .files = {{.path = "/apps/swiss/boot.dol"}}};
    script = (u16[]){UP, PLUG | 1u << PORT_SP2, B, 0};
    assert(!choose_destination("Swiss", "swiss", &bundle) && !*script);
    plugged = all;
}

static void long_directory(void)
{
    BootPath path;
    u16 keys[128] = {0};
    // Every entry can be reached, with few card accesses.
    for (unsigned entry = 0; entry < 100; entry += 9) {
        memset(keys, 0, sizeof(keys));
        for (unsigned i = 0; i < entry; ++i)
            keys[i] = PAD_BUTTON_DOWN;
        keys[entry] = PAD_BUTTON_A;
        char expected[8];
        sprintf(expected, "/%02u", entry);
        listings = 0;
        script = keys;
        assert(pick_dol(devices + 3, path, PICK_LAUNCH) && !strcmp(path, expected));
        assert(!*script && listings <= 1 + entry / 11);
    }
    script = (u16[]){PAD_BUTTON_UP, PAD_BUTTON_A, 0};
    assert(pick_dol(devices + 3, path, PICK_LAUNCH) && !strcmp(path, "/99"));
    // Leaving a folder returns to its entry.
    memset(keys, 0, sizeof(keys));
    for (unsigned i = 0; i < 8; ++i)
        keys[i] = PAD_BUTTON_RIGHT;
    const u16 rest[] = {PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_UP, PAD_BUTTON_A};
    memcpy(keys + 8, rest, sizeof(rest));
    script = keys;
    assert(pick_dol(devices + 3, path, PICK_LAUNCH) && !strcmp(path, "/39") && !*script);
}

static void capture_keys(List list, const char *file)
{
    KeyMap map = {0};
    strcpy(map.bindings[KEY_LEFT], "/apps/swiss/boot.dol");
    ui_page("Assign hotkey", "MMCE A");
    show_keys(&map, &list, true);
    ui_hint(0, "/KUNAIGC/apps/swiss.dol");
    ui_options("Change path", "Full package", "Exclusive MMCE write");
    ui_controls("Install", "Back", NAV_PAGE);
    ui_present();
    FILE *f = fopen(file, "wb");
    assert(f && fwrite(front, 1, 480 * STRIDE, f) == 480 * STRIDE);
    fclose(f);
}

int main(int argc, char **argv)
{
    GXRModeObj mode = {640, 480};
    ui_init(&mode);
    assert(!theme_reads);
    refresh_flash();
    assert(ui_theme() == 0x0210ff && ui_console() == 0x202022 && theme_reads == 1);
    ui_set_theme(-1);
    ui_set_console(-1);
    refresh_flash();
    assert(ui_theme() == -1 && theme_reads == 1);
    script = (u16[]){PAD_BUTTON_DOWN, PAD_BUTTON_A, PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    flash_manager();
    assert(!deletes && !*script);
    script = (u16[]){PAD_BUTTON_DOWN,  PAD_BUTTON_A, PAD_BUTTON_A,
                     PAD_BUTTON_START, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    flash_manager();
    assert(deletes == 1 && !*script);
    script = (u16[]){PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    flash_manager();
    assert(!updates && !*script);
    script =
        (u16[]){PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_START, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    flash_manager();
    assert(updates == 1 && !*script);
    if (argc == 2 && !strcmp(argv[1], "--capture")) {
        capture_keys((List){3, 0}, "build/gui-buttons.yuv");
        capture_keys((List){6, 4}, "build/gui-directions.yuv");
    }
    BootPath app;
    assert(!strcmp(boot_preview(app), "MMCE B") && !strcmp(app, "Swiss"));
    long_directory();
    script = (u16[]){PAD_BUTTON_A, PAD_BUTTON_A, 0};
    assert(launch_menu() == &payload && !*script);
    script = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_A, PAD_BUTTON_A, 0};
    assert(launch_menu() == &payload && !*script);
    script = (u16[]){PAD_BUTTON_A, PAD_BUTTON_A,     PAD_BUTTON_A, PAD_BUTTON_A,
                     PAD_BUTTON_START, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    hotkey_menu();
    assert(assigned && !*script && !strcmp(boot_preview(app), "Internal Flash"));
    script = (u16[]){PAD_BUTTON_A, PAD_BUTTON_X, PAD_BUTTON_START, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    hotkey_menu();
    assert(!assigned && !*script && !strcmp(boot_preview(app), "MMCE B"));
    assert(row_key(0, true) == KEY_COUNT && row_key(1, true) == KEY_DEFAULT &&
           row_key(2, true) == KEY_START && row_key(9, true) == KEY_UP);
    copy_to_key();
    device_lists();
    static Bundle bundle = {.count = 2, .files = {{.path = "/apps/swiss/boot.dol"}}};
    bundle.files[0].data = &payload;
    bundle.files[0].size = 1;
    // Internal Flash asks for a hotkey as a card does.
    script = (u16[]){PAD_BUTTON_DOWN, PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    assert(!choose_destination("Swiss", "swiss", &bundle) && !flash_writes && !*script);
    script = (u16[]){PAD_BUTTON_DOWN, PAD_BUTTON_A, PAD_BUTTON_A, PAD_BUTTON_START,
                     PAD_BUTTON_B, 0};
    assert(!choose_destination("Swiss", "swiss", &bundle) && flash_writes == 1 && !set_keys &&
           !strcmp(written, "/swiss.dol") && !*script);
    script = (u16[]){PAD_BUTTON_DOWN, PAD_BUTTON_A,     PAD_BUTTON_DOWN, PAD_BUTTON_DOWN,
                     PAD_BUTTON_A,    PAD_BUTTON_START, PAD_BUTTON_B,    0};
    assert(!choose_destination("Swiss", "swiss", &bundle) && flash_writes == 2 && set_keys == 1 &&
           last_key == KEY_START && !strcmp(last_path, "/swiss.dol") && !*script);
    bool cancel;
    script = (u16[]){PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    assert(!assign_install(devices, "Swiss", "swiss", &bundle, &cancel) && cancel && !writes &&
           !*script);
    script = (u16[]){PAD_BUTTON_X,
                     PAD_BUTTON_Y,
                     PAD_BUTTON_RIGHT,
                     PAD_BUTTON_UP,
                     PAD_BUTTON_DOWN,
                     PAD_BUTTON_A,
                     PAD_BUTTON_START,
                     0};
    assert(!assign_install(devices, "Swiss", "swiss", &bundle, &cancel) && !cancel && writes == 1 &&
           !*script);
    puts("Boot preview, long directories, MMCE assignment, path toggle, confirmation and cancellation passed");
}

bool internal_space(unsigned *available, unsigned *total_kib)
{
    *available = 1024;
    *total_kib = 1792;
    return true;
}

const char *preview_ipl(BootPath app)
{
    (void)app;
    return NULL;
}
