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
u32 PAD_ButtonsDown(int port)
{
    if (port)
        return 0;
    assert(*script);
    return *script++;
}
void netmon_start(void) {}
NetState netmon_poll(void) { return NET_OFFLINE; }
bool netmon_online(void) { return false; }
DISC_INTERFACE mmce_a, mmce_b, mmce_write_a, mmce_write_b, __io_gcsda, __io_gcsdb, __io_gcsd2;
const BootKey boot_keys[KEY_COUNT] = {{"Default", "/KUNAIGC/ipl.dol", NULL},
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
const char *internal_set_key(unsigned key, const char *path)
{
    assert(key == KEY_DEFAULT && (!path || !strcmp(path, "/Swiss.dol")));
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
    // The START install frees what it read.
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
// The START slot: its size, and whether a new DOL fits beside or instead of it.
static long start_bytes;
static bool fits_beside = true, fits_instead = true, removed_old;
long start_size(lfs_t *fs)
{
    assert(fs == &lfs);
    return start_bytes;
}
bool flash_fits(lfs_t *fs, size_t size, size_t reclaim)
{
    assert(fs == &lfs && size == 1);
    return reclaim ? fits_instead : fits_beside;
}
const char *save_start(lfs_t *fs, const void *data, size_t size, bool remove_old)
{
    assert(fs == &lfs && data && size == 1);
    ++flash_writes;
    removed_old = remove_old;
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
    assert(!strcmp(path, "/Swiss.dol") || !strcmp(path, "/swiss.dol"));
    ++deletes;
    return NULL;
}
const char *update_loader(bool install)
{
    updates += install;
    return NULL;
}
static void start_dol(void)
{
    // Card, DOL, confirmation, result message. B at the file list returns to
    // the card list.
    static const u16 install[] = {PAD_BUTTON_A, PAD_BUTTON_UP,    PAD_BUTTON_A,
                                  PAD_BUTTON_A, PAD_BUTTON_START, PAD_BUTTON_B,
                                  PAD_BUTTON_B, 0};
    static const u16 back[] = {PAD_BUTTON_A, PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_B,
                               PAD_BUTTON_B, PAD_BUTTON_B,  0};
    static const u16 cancel[] = {PAD_BUTTON_A, PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_A,
                                 PAD_BUTTON_B, PAD_BUTTON_B,  0};
    flash_writes = 0;
    script = back;
    flash_manager();
    assert(!flash_writes && !*script);
    script = cancel;
    flash_manager();
    assert(!flash_writes && !*script);
    script = install;
    flash_manager();
    assert(flash_writes == 1 && !removed_old && !*script);
    // An occupied slot is replaced, keeping the old DOL while there is room.
    start_bytes = 900 * 1024;
    script = install;
    flash_manager();
    assert(flash_writes == 2 && !removed_old && !*script);
    fits_beside = false;
    script = install;
    flash_manager();
    assert(flash_writes == 3 && removed_old && !*script);
    // Too large even alone: nothing is removed.
    fits_instead = false;
    script = (u16[]){PAD_BUTTON_A, PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_A,
                     PAD_BUTTON_B, PAD_BUTTON_B,  0};
    flash_manager();
    assert(flash_writes == 3 && !*script);
    fits_beside = fits_instead = true;
    unsigned before = deletes;
    script = (u16[]){PAD_BUTTON_X, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    flash_manager();
    assert(deletes == before && !*script);
    script = (u16[]){PAD_BUTTON_X, PAD_BUTTON_START, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    flash_manager();
    assert(deletes == before + 1 && !*script);
    start_bytes = 0;
    // X does nothing on an empty slot.
    script = (u16[]){PAD_BUTTON_X, PAD_BUTTON_B, 0};
    flash_manager();
    assert(deletes == before + 1 && !*script);
    flash_writes = 0;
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
    script = (u16[]){PAD_BUTTON_DOWN,  PAD_BUTTON_A, PAD_BUTTON_A, PAD_BUTTON_START,
                     PAD_BUTTON_B,     PAD_BUTTON_B, 0};
    flash_manager();
    assert(deletes == 1 && !*script);
    script = (u16[]){PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    flash_manager();
    assert(!updates && !*script);
    script = (u16[]){PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_START, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    flash_manager();
    assert(updates == 1 && !*script);
    start_dol();
    if (argc == 2 && !strcmp(argv[1], "--capture")) {
        capture_keys((List){2, 0}, "build/gui-buttons.yuv");
        capture_keys((List){6, 4}, "build/gui-directions.yuv");
    }
    BootPath app;
    assert(!strcmp(boot_preview(app), "MMCE B") && !strcmp(app, "Swiss"));
    long_directory();
    script = (u16[]){PAD_BUTTON_A, PAD_BUTTON_A, 0};
    assert(launch_menu() == &payload && !*script);
    script = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_A, PAD_BUTTON_A, 0};
    assert(launch_menu() == &payload && !*script);
    script = (u16[]){
        PAD_BUTTON_A, PAD_BUTTON_A, PAD_BUTTON_A, PAD_BUTTON_START, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    hotkey_menu();
    assert(assigned && !*script && !strcmp(boot_preview(app), "Internal Flash"));
    script = (u16[]){PAD_BUTTON_A, PAD_BUTTON_X, PAD_BUTTON_START, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    hotkey_menu();
    assert(!assigned && !*script && !strcmp(boot_preview(app), "MMCE B"));
    assert(row_key(0, true) == KEY_COUNT && row_key(1, true) == KEY_DEFAULT &&
           row_key(8, true) == KEY_UP);
    static Bundle bundle = {.count = 2, .files = {{.path = "/apps/swiss/boot.dol"}}};
    bundle.files[0].data = &payload;
    bundle.files[0].size = 1;
    script = (u16[]){PAD_BUTTON_DOWN, PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    assert(!choose_destination("Swiss", "swiss", &bundle) && !flash_writes && !*script);
    script = (u16[]){PAD_BUTTON_DOWN, PAD_BUTTON_A, PAD_BUTTON_START, PAD_BUTTON_B, 0};
    assert(!choose_destination("Swiss", "swiss", &bundle) && flash_writes == 1 && !*script);
    bool cancel;
    script = (u16[]){PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    assert(!assign_install(devices, "Swiss", "swiss", &bundle, &cancel) && cancel && !writes &&
           !*script);
    script = (u16[]){PAD_BUTTON_X,
                     PAD_BUTTON_Y,
                     PAD_BUTTON_RIGHT,
                     PAD_BUTTON_UP,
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
