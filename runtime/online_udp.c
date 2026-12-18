/* Online play over UDP: the socket, its thread and the one OnNode (online.h). Never blocking (as the LAN tunnel's
 * socket: blocking calls slow the game on Ryujinx); the thread sleeps a millisecond between looks. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define close_sock closesocket
typedef SOCKET Sock;
#define BAD_SOCK INVALID_SOCKET
#else
#ifdef __SWITCH__
#include <switch.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#endif
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#define close_sock close
typedef int Sock;
#define BAD_SOCK (-1)
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "online_net.h"
#include "plat.h"
#include "rt.h"

static Sock s_sock = BAD_SOCK;
static OnNode s_node;
static PMutex s_lock;
static volatile bool s_open, s_stop;
static uint16_t s_port;
#define BCASTS 6
static uint32_t s_bcast[BCASTS]; /* each network's own broadcast address (255.255.255.255 does not always get through, and a PC sends it out of one adapter only) */
static int s_nbcast;
static uint64_t s_bcast_at;      /* when they were last asked for */
static uint32_t s_own_ip;        /* an address of theirs, for a network with no route out */
static int s_errs;               /* the socket's failures in a row */
static int s_loss, s_burst; /* test (MKDD_ONLINE_LOSS=percent[,ms]): datagrams dropped, and the whole link dead for ms of every 700 */

void onl_lock(void) { pmutex_lock(&s_lock); }
void onl_unlock(void) { pmutex_unlock(&s_lock); }
OnNode *onl_node(void) { return &s_node; }
bool onl_is_open(void) { return s_open; }
uint16_t onl_port(void) { return s_port; }
/* This machine's address on the network, host order (0: none). The Switch asks its own stack; elsewhere a UDP "connect" (nothing is sent)
 * picks the route out and getsockname says which address it would use. */
uint32_t onl_local_ip(void) {
#ifdef __SWITCH__
    uint32_t self = ntohl((uint32_t)gethostid());
    return self == 0x7f000001u ? 0 : self;
#else
    uint32_t ip = 0;
    Sock t = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (t == BAD_SOCK) return 0;
    struct sockaddr_in to = {0}, me = {0};
    to.sin_family = AF_INET, to.sin_port = htons(9), to.sin_addr.s_addr = htonl(0xc0000201u); /* 192.0.2.1: never routed */
    socklen_t ml = sizeof me;
    if (connect(t, (struct sockaddr *)&to, sizeof to) == 0 && getsockname(t, (struct sockaddr *)&me, &ml) == 0) ip = ntohl(me.sin_addr.s_addr);
    close_sock(t);
    if (!ip) ip = s_own_ip; /* (no router: the address of the network it is on) */
    return ip == 0x7f000001u ? 0 : ip;
#endif
}

OnAddr onl_parse_addr(const char *text, bool *ok) {
    OnAddr a = {0, ON_PORT};
    unsigned b[4], port = 0;
    int got = text ? sscanf(text, "%u.%u.%u.%u:%u", &b[0], &b[1], &b[2], &b[3], &port) : 0;
    *ok = got >= 4 && b[0] < 256 && b[1] < 256 && b[2] < 256 && b[3] < 256 && (got == 4 || (port > 0 && port < 65536));
    if (*ok) a.ip = b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3], a.port = got == 5 ? (uint16_t)port : ON_PORT;
    return a;
}
void onl_addr_str(OnAddr a, char out[24]) {
    snprintf(out, 24, "%u.%u.%u.%u:%u", a.ip >> 24, a.ip >> 16 & 255, a.ip >> 8 & 255, a.ip & 255, a.port);
}

/* the networks this machine is on, asked again at most every 3 s (Wi-Fi may come up after the socket did) */
static void bcast_refresh(void) {
    const uint64_t now = plat_now_ns();
    if (s_bcast_at && now - s_bcast_at < 3000000000ull) return;
    s_bcast_at = now;
    uint32_t ips[16], masks[16], was[BCASTS];
    int n = 0;
    const int nwas = s_nbcast;
    memcpy(was, s_bcast, sizeof was);
#ifdef __SWITCH__
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User))) {
        u32 ip = 0, mask = 0, gw = 0, dns1 = 0, dns2 = 0;
        if (R_SUCCEEDED(nifmGetCurrentIpConfigInfo(&ip, &mask, &gw, &dns1, &dns2)) && ip) ips[n] = ntohl(ip), masks[n] = ntohl(mask), n++;
        nifmExit();
    }
    if (!n && (ips[0] = onl_local_ip()) != 0) masks[0] = 0xFFFFFF00u, n = 1;
#elif !defined(_WIN32)
    struct ifaddrs *all = NULL;
    if (getifaddrs(&all) == 0) {
        for (struct ifaddrs *a = all; a && n < 16; a = a->ifa_next)
            if (a->ifa_addr && a->ifa_netmask && a->ifa_addr->sa_family == AF_INET && (a->ifa_flags & IFF_UP))
                ips[n] = ntohl(((struct sockaddr_in *)a->ifa_addr)->sin_addr.s_addr),
                masks[n] = ntohl(((struct sockaddr_in *)a->ifa_netmask)->sin_addr.s_addr), n++;
        freeifaddrs(all);
    }
#else
    INTERFACE_INFO it[16];
    DWORD got = 0;
    if (s_sock != BAD_SOCK && !WSAIoctl(s_sock, SIO_GET_INTERFACE_LIST, NULL, 0, it, sizeof it, &got, NULL, NULL))
        for (unsigned i = 0; i < got / sizeof it[0] && n < 16; i++)
            if (it[i].iiFlags & IFF_UP) ips[n] = ntohl(it[i].iiAddress.AddressIn.sin_addr.s_addr), masks[n] = ntohl(it[i].iiNetmask.AddressIn.sin_addr.s_addr), n++;
#endif
    s_nbcast = on_broadcast_list(ips, masks, n, s_bcast, BCASTS, &s_own_ip);
    if (nwas != s_nbcast || memcmp(was, s_bcast, sizeof(uint32_t) * (size_t)s_nbcast))
        for (int i = 0; i < s_nbcast; i++) rt_log("online: searching on %u.%u.%u.%u too", s_bcast[i] >> 24, s_bcast[i] >> 16 & 255, s_bcast[i] >> 8 & 255, s_bcast[i] & 255);
}

/* the socket, on the first free port from `want` up (the old one again after a sleep: the others know this console by it) */
static bool sock_open(uint16_t want) {
    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock == BAD_SOCK) return false;
    int one = 1;
    setsockopt(s_sock, SOL_SOCKET, SO_BROADCAST, (const char *)&one, sizeof one);
#ifdef _WIN32
    BOOL no = FALSE;
    DWORD got;
    WSAIoctl(s_sock, _WSAIOW(IOC_VENDOR, 12) /* SIO_UDP_CONNRESET */, &no, sizeof no, NULL, 0, &got, NULL, NULL);
    u_long nb = 1;
    ioctlsocket(s_sock, FIONBIO, &nb);
#else
    fcntl(s_sock, F_SETFL, fcntl(s_sock, F_GETFL, 0) | O_NONBLOCK);
#endif
    struct sockaddr_in me = {0};
    me.sin_family = AF_INET, me.sin_addr.s_addr = htonl(INADDR_ANY);
    s_port = 0;
    for (int i = -1; i < ON_MAX_SLOTS && !s_port; i++) {
        const uint16_t p = i < 0 ? want : (uint16_t)(ON_PORT + i);
        if (!p) continue;
        me.sin_port = htons(p);
        if (bind(s_sock, (struct sockaddr *)&me, sizeof me) == 0) s_port = p;
    }
    if (!s_port) close_sock(s_sock), s_sock = BAD_SOCK;
    return s_port != 0;
}

/* no auto-sleep while in a session (net thread: Windows keeps this per thread) */
static void keep_awake(bool on) {
    static bool is;
    if (on == is) return;
    is = on;
#ifdef __SWITCH__
    const Result rc = appletSetMediaPlaybackState(on);
    rt_log("online: auto-sleep %s (%#x)", on ? "off while in a lobby" : "as before", rc);
#elif !defined(_WIN32)
    rt_log("online: auto-sleep is left to the desktop");
#else
    SetThreadExecutionState(ES_CONTINUOUS | (on ? ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED : 0));
    rt_log("online: auto-sleep %s", on ? "off while in a lobby" : "as before");
#endif
}

static uint64_t now_cb(void *u) { (void)u; return plat_now_ns(); }

/* a failure of the socket itself, not "nothing there yet" */
static bool sock_failed(void) {
#ifdef _WIN32
    const int e = WSAGetLastError();
    return e != WSAEWOULDBLOCK && e != WSAEMSGSIZE && e != WSAECONNRESET && e != WSAENOBUFS;
#else
    return errno != EWOULDBLOCK && errno != EAGAIN && errno != EMSGSIZE && errno != ENOBUFS && errno != EINTR;
#endif
}

static bool raw_send(OnAddr to, const void *d, int len) {
    struct sockaddr_in sa = {0};
    sa.sin_family = AF_INET, sa.sin_addr.s_addr = htonl(to.ip), sa.sin_port = htons(to.port);
    return sendto(s_sock, (const char *)d, len, 0, (struct sockaddr *)&sa, sizeof sa) >= 0;
}
static void send_cb(void *u, OnAddr to, const void *d, int len) {
    (void)u;
    if (s_sock == BAD_SOCK) return;
    if (to.ip != 0xFFFFFFFFu) {
        static uint32_t x = 2463534242u;
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        if ((s_burst && plat_now_ns() / 1000000ull % 700 < (uint64_t)s_burst) || (int)(x % 100) < s_loss) return;
        /* (a search reaches for networks that may not be there: only a datagram to a console counts as a failure) */
        if (!raw_send(to, d, len) && sock_failed()) s_errs++;
        return;
    }
    /* a broadcast (finding hosts): every port a console may have taken (several on one PC: tests), the network's own broadcast
     * addresses, and this PC (127.0.0.1) */
    bcast_refresh();
    for (unsigned i = 0; i < ON_MAX_SLOTS; i++) {
        OnAddr a = {0xFFFFFFFFu, (uint16_t)(ON_PORT + i)};
        raw_send(a, d, len);
        for (int j = 0; j < s_nbcast; j++) a.ip = s_bcast[j], raw_send(a, d, len);
        a.ip = 0x7F000001u;
        if (a.port != s_port) raw_send(a, d, len);
    }
}

static void net_thread(void *arg) {
    (void)arg;
    uint8_t buf[1500];
    uint64_t last = plat_now_ns(), looked = last, opened = last;
    uint32_t ip_was = onl_local_ip(), ip_now = ip_was;
    const char *redo = getenv("MKDD_ONLINE_REOPEN"); /* test: the socket opened again every so many seconds */
    const uint64_t redo_ns = redo ? (uint64_t)atoi(redo) * 1000000000ull : 0;
    while (!s_stop) {
        int got = 0;
        const uint64_t t = plat_now_ns();
        const uint64_t gap = t - last;
        last = t;
        if (t - looked >= 2000000000ull) looked = t, ip_now = onl_local_ip();
        onl_lock();
        if ((on_sock_stale(gap, s_errs, ip_was, ip_now) && (t - opened >= 2000000000ull || gap > 5000000000ull)) || s_sock == BAD_SOCK ||
            (redo_ns && t - opened >= redo_ns)) {
            if (s_sock != BAD_SOCK || t - opened >= 2000000000ull) {
                const uint16_t port = s_port;
                if (s_sock != BAD_SOCK) close_sock(s_sock), s_sock = BAD_SOCK;
                const bool ok = sock_open(port);
                if (!ok) s_port = port;
                rt_log("online: socket opened again (%.1f s gap, %d errors): %s, port %u", (double)gap / 1e9, s_errs, ok ? "ok" : "failed", s_port);
                s_errs = 0, s_bcast_at = 0, opened = t;
                if (ip_now) ip_was = ip_now;
            }
        }
        for (; got < 128 && s_sock != BAD_SOCK; got++) {
            struct sockaddr_in from;
#ifdef _WIN32
            int fl = sizeof from;
#else
            socklen_t fl = sizeof from;
#endif
            int n = (int)recvfrom(s_sock, (char *)buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
            if (n <= 0) {
                if (n < 0 && sock_failed()) s_errs++;
                break;
            }
            s_errs = 0;
            on_packet(&s_node, (OnAddr){ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)}, buf, n);
        }
        on_poll(&s_node);
        const bool busy = on_keep_awake(s_node.state);
        onl_unlock();
        keep_awake(busy);
        /* always a rest, whatever came in: this thread never keeps a core or the lock to itself */
        plat_sleep_ns(got ? 200000 : 1000000);
    }
    keep_awake(false);
}

bool onl_open(const char *name, uint32_t fp) {
    if (s_open) return true;
    pmutex_init(&s_lock);
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) { rt_log("online: no sockets (WSAStartup)"); return false; }
#endif
    if (!plat_net_up()) { rt_log("online: no sockets"); return false; }
    if (!sock_open(0)) {
        rt_log("online: no socket (UDP ports %d-%d)", ON_PORT, ON_PORT + ON_MAX_SLOTS - 1);
        plat_net_down();
        return false;
    }
    s_bcast_at = 0, s_nbcast = 0;
    bcast_refresh();
    { const char *l = getenv("MKDD_ONLINE_LOSS"); if (l && sscanf(l, "%d,%d", &s_loss, &s_burst) >= 1) rt_log("online: TEST: dropping %d%% of datagrams, %d ms bursts", s_loss, s_burst); }
    on_init(&s_node, (OnIO){send_cb, now_cb, NULL}, name, fp);
    s_stop = false;
    /* Switch: not on the menu's core, and at the default (time-sliced) priority: above it, a stuck loop here would
     * stop the menu and the log with it (2026-12-14) */
    if (!pthread_start("mkdd-online", net_thread, NULL, 64u << 10, 2, 0)) {
        rt_log("online: no thread");
        close_sock(s_sock), s_sock = BAD_SOCK, plat_net_down();
        return false;
    }
    s_open = true;
    { uint32_t ip = onl_local_ip(); rt_log("online: UDP port %u, content fingerprint %08x, this machine %u.%u.%u.%u", s_port, fp, ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255); }
    return true;
}

void onl_close(void) {
    if (!s_open) return;
    onl_lock();
    on_leave(&s_node);
    onl_unlock();
    s_stop = true;
    plat_sleep_ns(10000000);
    close_sock(s_sock), s_sock = BAD_SOCK;
    plat_net_down();
    s_open = false;
}
