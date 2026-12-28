#include "netmon.h"
#include "../ui.h"
#include <gccore.h>
#include <network.h>
#include <ogc/exi.h>
#include <ogc/lwp.h>
#include <ogc/lwp_watchdog.h>
#include <string.h>
#include <unistd.h>

enum {
    CHECK_MS = 2000,
    REPLY_MS = 900, // Below 1 s, libogc2's select does not carry into seconds
    LINK_POLL_MS = 250,
    LINK_WAIT_MS = 4000, // Autonegotiation takes about 2 s
    MAX_MISSES = 2,
    ICMP = 1, // libogc2 has no IPPROTO_ICMP
    // Above the main thread, so a register access is never interrupted.
    PRIORITY = LWP_PRIO_NORMAL + 16,
    // Below it, because if_config polls without sleeping.
    PRIORITY_CONFIG = LWP_PRIO_NORMAL / 2,
};

// The start of lwIP's interface. libogc2 does not install the header. The
// default interface is set as soon as the adapter driver is running.
struct netif {
    struct netif *next;
    u32 address, mask, gateway;
};
extern struct netif *volatile netif_default;

typedef enum { STOPPED, LINK, READY, CONFIG, RUNNING, FAILED } Phase;
static volatile Phase phase;
static volatile bool online, checked;

// Broadband Adapter (MX98730EC) on channel 0, device 2
enum {
    BBA_ID = 0x04020200,
    BBA_WAKE = 0x0F, // Command register, unlike the others
    BBA_NCRA = 0x00,
    BBA_NWAYC = 0x30,
    BBA_NWAYS = 0x31,
    BBA_SIA = 0x58,
    BBA_POWER = 0x60,
    BBA_LINK = 3,
    BBA_NEGOTIATE = 4,
};
static bool bba;

static bool bba_transfer(u32 command, u32 size, u8 *value, u32 direction, u32 hold_us)
{
    if (!EXI_LockEx(EXI_CHANNEL_0, EXI_DEVICE_2))
        return false;
    bool ok = EXI_Select(EXI_CHANNEL_0, EXI_DEVICE_2, EXI_SPEED32MHZ);
    if (ok) {
        ok = EXI_ImmEx(EXI_CHANNEL_0, &command, size, EXI_WRITE) &&
             EXI_ImmEx(EXI_CHANNEL_0, value, 1, direction);
        if (hold_us)
            usleep(hold_us);
        ok = EXI_Deselect(EXI_CHANNEL_0) && ok;
    }
    return EXI_Unlock(EXI_CHANNEL_0) && ok;
}

static bool bba_register(u32 reg, u8 *value, u32 direction)
{
    u32 command = reg << 8 | (direction == EXI_WRITE ? 0xC0000000 : 0x80000000);
    return bba_transfer(command, sizeof(command), value, direction, 0);
}

static void bba_write(u32 reg, u8 value, u32 wait_us)
{
    bba_register(reg, &value, EXI_WRITE);
    usleep(wait_us);
}

static bool bba_link(void)
{
    u8 status;
    // Without an adapter on the bus, every bit reads 1.
    return bba_register(BBA_NWAYS, &status, EXI_READ) && status != 0xFF && (status & BBA_LINK);
}

static bool bba_negotiating(void)
{
    u8 control;
    return bba_register(BBA_NWAYC, &control, EXI_READ) && control != 0xFF &&
           (control & BBA_NEGOTIATE);
}

// Wake the adapter and start autonegotiation like libogc2's driver. After
// power-on it sleeps: registers read 0 and ignore writes. After a warm start,
// the previous program may have changed the transceiver settings.
static void bba_negotiate(void)
{
    u8 value;
    bba_write(BBA_POWER, 0, 10000);
    bba_transfer(BBA_WAKE << 24, 2, &value, EXI_READ, 200);
    usleep(10000);
    bba_write(BBA_NCRA, 1, 100); // Reset
    bba_write(BBA_NCRA, 0, 100);
    static const u8 transceiver[] = {0x80, 0x00, 0x03, 0x83, 0x32, 0xFE, 0x1F, 0x1F};
    for (unsigned i = 0; i < sizeof(transceiver); ++i)
        bba_write(BBA_SIA + i, transceiver[i], 100);
    if (!bba_register(BBA_NWAYC, &value, EXI_READ))
        return;
    value &= 0xC0;
    bba_write(BBA_NWAYC, value, 100);
    bba_write(BBA_NWAYC, value | BBA_NEGOTIATE, 100);
    bba_write(BBA_NWAYC, value | BBA_NEGOTIATE | 0x08, 100); // Restart
}

// One ICMP echo to the gateway. libogc2 keeps the DHCP address after the
// cable is gone, so having an address does not prove a connection.
static bool ping(u32 address)
{
    static int fd = -1;
    static u16 sequence;
    if (fd < 0 && (fd = net_socket(AF_INET, SOCK_RAW, ICMP)) < 0)
        return false;
    u16 echo[8] = {htons(0x0800), 0, 0x4B4C, ++sequence};
    u32 sum = 0;
    for (int i = 0; i < 8; ++i)
        sum += echo[i];
    sum = (sum >> 16) + (sum & 0xFFFF);
    echo[1] = ~(sum + (sum >> 16));
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_addr.s_addr = address};
#ifdef GEKKO
    to.sin_len = sizeof(to);
#endif
    if (net_sendto(fd, echo, sizeof(echo), 0, (struct sockaddr *)&to, sizeof(to)) < 0)
        return false;
    // Skip late replies and other ICMP traffic.
    u64 start = gettime();
    for (;;) {
        u32 elapsed = diff_msec(start, gettime());
        if (elapsed >= REPLY_MS)
            return false;
        struct timeval timeout = {.tv_usec = (REPLY_MS - elapsed) * 1000};
        fd_set readers;
        FD_ZERO(&readers);
        FD_SET(fd, &readers);
        if (net_select(fd + 1, &readers, NULL, NULL, &timeout) <= 0)
            return false;
        u16 reply[8];
        int n = net_recvfrom(fd, reply, sizeof(reply), 0, NULL, NULL);
        if (n < 0)
            return false;
        if (n >= 8 && !reply[0] && reply[2] == echo[2] && reply[3] == echo[3])
            return true;
    }
}

static void check(void)
{
    static u32 gateway;
    static bool answers;
    static unsigned misses;
    u32 current = netif_default->gateway;
    if (current != gateway) {
        gateway = current;
        answers = false;
    }
    bool up = net_gethostip() && (!bba || bba_link());
    if (!up) {
        misses = MAX_MISSES; // Needs a new reply after the cable returns
    } else if (gateway && ping(gateway)) {
        answers = true;
        misses = 0;
    } else if (misses < MAX_MISSES) {
        ++misses;
    }
    // Some routers never answer pings. Judge those by link and address only.
    online = up && (!answers || misses < MAX_MISSES);
    checked = true;
}

static void *monitor(void *arg)
{
    (void)arg;
    u32 id;
    while (!EXI_GetID(EXI_CHANNEL_0, EXI_DEVICE_2, &id))
        usleep(1000);
    bba = id == BBA_ID;
    if (bba) {
        // libogc2 configures the network only once and gives up without a
        // link. Wait for the cable first.
        for (unsigned waited = 0; !bba_link(); waited += LINK_POLL_MS) {
            if (waited >= LINK_WAIT_MS)
                checked = true;
            // Once, and again if the adapter lost its state since
            if (!waited || !bba_negotiating())
                bba_negotiate();
            usleep(LINK_POLL_MS * 1000);
        }
        checked = false;
    }
    phase = READY;
    while (phase == READY)
        usleep(10000);
    LWP_SetThreadPriority(LWP_THREAD_NULL, PRIORITY_CONFIG);
    if_config(NULL, NULL, NULL, true);
    LWP_SetThreadPriority(LWP_THREAD_NULL, PRIORITY);
    if (!netif_default) {
        phase = FAILED;
        return NULL;
    }
    // DHCP continues in the background if it did not finish yet.
    phase = RUNNING;
    for (;;) {
        check();
        usleep(CHECK_MS * 1000);
    }
}

void netmon_start(void)
{
    static lwp_t thread;
    static u8 stack[16384] __attribute__((aligned(32)));
    if (phase != STOPPED)
        return;
    phase = LINK;
    if (LWP_CreateThread(&thread, monitor, NULL, stack, sizeof(stack), PRIORITY) < 0)
        phase = FAILED;
}

NetState netmon_poll(void)
{
    if (phase == READY)
        phase = CONFIG;
    return online ? NET_ONLINE : phase == FAILED || checked ? NET_OFFLINE : NET_STARTING;
}

bool netmon_online(void) { return online; }

bool netmon_busy(void) { return phase == CONFIG && !netif_default; }

void netmon_settle(void)
{
    if (!netmon_busy())
        return;
    // libogc2 holds the channel for 5 s while a Broadband Adapter starts.
    ui_busy("Network adapter", "Starting. This takes a few seconds...");
    while (phase == CONFIG && !netif_default)
        VIDEO_WaitVSync();
}
