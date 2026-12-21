// Drive the network monitor against a simulated adapter, cable and gateway.
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include "../source/etc/netmon.c"

enum { IP = 0x0100000a, GATEWAY = 0xfe00000a };
struct netif *volatile netif_default;
static struct netif interface;
static u64 now;
static bool cable, has_bba, locked, selected, answering, stale, configured;
// The adapter sleeps after power-on. Registers read 0 and ignore writes.
static bool awake;
static bool detached; // Off the bus: all bits read 1
static unsigned detached_reads;
static u8 registers[0x80];
static unsigned link_ready_at, negotiation, pings, busy_screens;
static u16 last_echo[8];
static bool reply_pending, stale_pending;
static void *(*thread)(void *);
static u8 thread_priority;
static jmp_buf stop;
static void (*on_sleep)(void);

u64 gettime(void) { return now; }
u32 diff_msec(u64 start, u64 end) { return end - start; }
int usleep(useconds_t us)
{
    assert(!locked || us == 200); // Only the wake command holds the bus
    now += us / 1000;
    if (on_sleep)
        on_sleep();
    return 0;
}
void VIDEO_WaitVSync(void)
{
    now += 16;
    if (on_sleep)
        on_sleep();
}
void ui_busy(const char *title, const char *text)
{
    assert(title && text);
    ++busy_screens;
}

s32 EXI_GetID(s32 chan, s32 dev, u32 *id)
{
    static bool contended = true;
    assert(!chan && dev == EXI_DEVICE_2);
    // The first attempt finds the channel in use.
    if ((contended = !contended))
        return 0;
    *id = has_bba ? BBA_ID : 0xffffffff;
    return 1;
}
s32 EXI_LockEx(s32 chan, s32 dev)
{
    assert(!chan && dev == EXI_DEVICE_2 && !locked && has_bba);
    return locked = true;
}
s32 EXI_Unlock(s32 chan)
{
    assert(!chan && locked && !selected);
    locked = false;
    return 1;
}
s32 EXI_Select(s32 chan, s32 dev, s32 speed)
{
    assert(!chan && dev == EXI_DEVICE_2 && speed == EXI_SPEED32MHZ && locked);
    return selected = true;
}
s32 EXI_Deselect(s32 chan)
{
    assert(!chan && selected);
    selected = false;
    return 1;
}
s32 EXI_ImmEx(s32 chan, void *data, u32 size, u32 mode)
{
    static u32 command;
    static bool wake;
    assert(!chan && selected);
    if (size == 4) {
        assert(mode == EXI_WRITE);
        memcpy(&command, data, 4);
        return 1;
    }
    if (size == 2) {
        // The console is big-endian, so the first two bytes are the upper half.
        u32 value;
        memcpy(&value, data, 4);
        assert(mode == EXI_WRITE && value == 0x0f000000 && !registers[BBA_POWER]);
        return wake = true;
    }
    assert(size == 1);
    if (wake) {
        assert(mode == EXI_READ);
        wake = false;
        awake = !detached;
        return 1;
    }
    u32 reg = (command >> 8) & 0xffff;
    u8 *value = data;
    if (detached) {
        if (mode == EXI_READ) {
            *value = 0xff;
            ++detached_reads;
        }
        return 1;
    }
    assert(reg < sizeof(registers) && (command >> 30 == 3) == (mode == EXI_WRITE));
    if (mode == EXI_WRITE) {
        if (!awake) {
            assert(reg == BBA_POWER);
            return 1;
        }
        if (reg == BBA_NCRA && *value == 1) {
            memset(registers, 0, sizeof(registers));
            registers[BBA_NWAYC] = 0x83;
            negotiation = 0;
        }
        registers[reg] = *value;
        if (reg == BBA_NWAYC) {
            static const u8 steps[] = {0x80, 0x84, 0x8c};
            static const u8 defaults[] = {0x80, 0, 3, 0x83, 0x32, 0xfe, 0x1f, 0x1f};
            assert(!registers[BBA_NCRA] && !memcmp(registers + 0x58, defaults, 8));
            assert(negotiation < 3 && *value == steps[negotiation]);
            if (++negotiation == 3)
                link_ready_at = now + 2000;
        }
    } else if (reg == BBA_NWAYS) {
        *value = awake && cable && negotiation == 3 && now >= link_ready_at ? 0x1e : 0;
    } else {
        *value = awake ? registers[reg] : 0;
    }
    return 1;
}

s32 LWP_CreateThread(lwp_t *id, void *(*entry)(void *), void *arg, void *stack, u32 size, u8 prio)
{
    assert(id && !arg && stack && size && !thread);
    thread = entry;
    thread_priority = prio;
    return 0;
}
s32 LWP_SetThreadPriority(lwp_t id, u8 prio)
{
    assert(id == LWP_THREAD_NULL);
    thread_priority = prio;
    return 0;
}

s32 if_config(char *ip, char *mask, char *gw, bool dhcp)
{
    // Only from the user interface's idle loop, and never above its priority.
    assert(!ip && !mask && !gw && dhcp && !configured && phase == CONFIG);
    assert(thread_priority < LWP_PRIO_NORMAL);
    configured = true;
    if (has_bba) {
        assert(bba_link());
        interface.address = IP;
        interface.gateway = GATEWAY;
        netif_default = &interface;
        return 0;
    }
    return -1;
}
u32 net_gethostip(void) { return interface.address; }
s32 net_socket(u32 domain, u32 type, u32 protocol)
{
    assert(domain == AF_INET && type == SOCK_RAW && protocol == IPPROTO_ICMP);
    return 3;
}
s32 net_sendto(s32 fd, const void *data, size_t size, u32 flags, struct sockaddr *to,
               socklen_t length)
{
    assert(fd == 3 && size == 16 && !flags && length == sizeof(struct sockaddr_in));
    assert(((struct sockaddr_in *)to)->sin_addr.s_addr == GATEWAY);
    memcpy(last_echo, data, size);
    u32 sum = 0;
    for (int i = 0; i < 8; ++i)
        sum += last_echo[i];
    assert((u16)(sum + (sum >> 16)) == 0xffff);
    ++pings;
    reply_pending = cable && answering;
    stale_pending = stale;
    return size;
}
s32 net_select(s32 count, fd_set *readers, fd_set *writers, fd_set *errors, struct timeval *timeout)
{
    assert(count == 4 && FD_ISSET(3, readers) && !writers && !errors);
    // libogc2 adds 500 us and rejects a full second in the fraction.
    assert(!timeout->tv_sec && timeout->tv_usec > 0 && timeout->tv_usec + 500 < 1000000);
    if (stale_pending || reply_pending) {
        now += 3;
        return 1;
    }
    now += timeout->tv_sec * 1000 + timeout->tv_usec / 1000 + 1;
    return 0;
}
s32 net_recvfrom(s32 fd, void *data, size_t size, u32 flags, struct sockaddr *from,
                 socklen_t *length)
{
    assert(fd == 3 && size == 16 && !flags && !from && !length);
    memcpy(data, last_echo, size);
    ((u16 *)data)[0] = 0;
    if (stale_pending) {
        stale_pending = false;
        --((u16 *)data)[3]; // The previous sequence number
    } else {
        assert(reply_pending);
        reply_pending = false;
    }
    return size;
}

// Before the main loop permits it, the adapter must stay untouched.
static unsigned waits;
static void bring_up(void)
{
    // The adapter drops off the bus for a second and returns asleep.
    bool off = phase == LINK && has_bba && now > 5000 && now < 6000;
    if (off && !detached)
        awake = false;
    detached = off;
    if (phase == LINK && has_bba && now > 7000)
        cable = true;
    if (phase == LINK && now < 3000)
        assert(netmon_poll() == NET_STARTING);
    if (phase == LINK && now > 5000 && now < 7000)
        assert(netmon_poll() == NET_OFFLINE);
    if (phase == READY && ++waits == 5) {
        assert(!configured && !busy_screens);
        netmon_settle(); // Nothing to wait for yet
        assert(!busy_screens && netmon_poll() == NET_STARTING && phase == CONFIG);
    }
    if (phase == RUNNING || phase == FAILED)
        longjmp(stop, 1);
}

static void check_after(unsigned ms, bool expected)
{
    now += ms;
    check();
    assert(netmon_online() == expected);
    assert(netmon_poll() == (expected ? NET_ONLINE : NET_OFFLINE));
}

static void finish_start(void)
{
    if (now > 100)
        netif_default = &interface;
}

int main(void)
{
    // No adapter: a clear result instead of an endless wait.
    assert(netmon_poll() == NET_STARTING);
    netmon_settle();
    netmon_start();
    netmon_start();
    assert(thread && thread_priority > LWP_PRIO_NORMAL);
    on_sleep = bring_up;
    if (!setjmp(stop))
        thread(NULL);
    assert(phase == FAILED && configured && netmon_poll() == NET_OFFLINE && !pings);
    netmon_settle();
    assert(!busy_screens);

    // Broadband Adapter whose cable is plugged in after 7 s.
    has_bba = true;
    configured = false;
    answering = stale = true;
    waits = now = 0;
    phase = LINK;
    if (!setjmp(stop))
        thread(NULL);
    on_sleep = NULL;
    assert(phase == RUNNING && configured && now > 7000 && detached_reads);
    assert(thread_priority > LWP_PRIO_NORMAL);
    assert(netmon_online() && netmon_poll() == NET_ONLINE && pings == 1);

    // One lost ping is tolerated, two are not. A reply restores the state.
    answering = false;
    check_after(2000, true);
    check_after(2000, false);
    check_after(2000, false);
    answering = true;
    check_after(2000, true);

    // The address survives a pulled cable. Do not report it as online, and
    // require a reply once the cable is back.
    cable = false;
    unsigned before = pings;
    check_after(2000, false);
    assert(pings == before && net_gethostip() == IP);
    cable = true;
    answering = false;
    check_after(2000, false);
    answering = true;
    check_after(2000, true);

    // DHCP address lost
    interface.address = 0;
    check_after(2000, false);
    interface.address = IP;
    check_after(2000, true);

    // A new gateway that never answers pings: link and address decide.
    answering = false;
    before = pings;
    {
        // Forget the old gateway first.
        interface.gateway = 0;
        check_after(2000, true);
        assert(pings == before);
        interface.gateway = GATEWAY;
    }
    for (int i = 0; i < 4; ++i)
        check_after(2000, true);
    cable = false;
    check_after(2000, false);
    cable = true;
    check_after(2000, true);

    // Storage waits, with an explanation, until the driver is running.
    phase = CONFIG;
    netif_default = NULL;
    now = 0;
    on_sleep = finish_start;
    netmon_settle();
    assert(busy_screens == 1 && netif_default && now > 100);
    netmon_settle();
    assert(busy_screens == 1);
    puts("Network monitor cable, ping loss, silent gateway, no adapter and storage wait passed");
}
