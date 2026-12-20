// Feed controller input to the production screens. No network or storage writes.
#include <assert.h>
#include <ogc/exi.h>
#include "../source/packages/browser.c"
#include "../source/ui.c"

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
u32 net_gethostip(void) { return 0; }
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
static unsigned writes;
const char *install_key(DISC_INTERFACE *d, const char *path, const Bundle *b, unsigned key,
                        bool only)
{
    assert(d == &mmce_write_a && b->count == 2 && !strcmp(path, "/KUNAIGC/apps/swiss.dol"));
    assert(key == KEY_X && only);
    writes++;
    return NULL;
}
int main(void)
{
    GXRModeObj mode = {640, 480};
    ui_init(&mode);
    BootPath app;
    assert(!strcmp(boot_preview(app), "MMCE B") && !strcmp(app, "Swiss"));
    assert(row_key(0, true) == KEY_COUNT && row_key(1, true) == KEY_DEFAULT &&
           row_key(8, true) == KEY_UP);
    static Bundle bundle = {.count = 2, .files = {{.path = "/apps/swiss/boot.dol"}}};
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
    puts("Boot preview, MMCE assignment, path toggle, confirmation and cancellation passed");
}
