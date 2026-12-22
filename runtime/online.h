/* Online play, net new (not the game's LAN mode, not eth.c): the protocol core.
 *
 * Design (see the wiki / memory notes "online"): every console simulates every kart. A console sends
 * its own player's controller input for each race frame (the game's own 2-byte KartPadData plus the
 * port's extra bits: the jump and trick buttons) and the others run that kart from it, with gentle
 * corrections from the owner's reported state. The host keeps the race clock and (later) rolls the
 * items and keeps scores. Nothing here knows the game: this file is the transport-independent core, so
 * the same code runs over the local network now and a relay on the internet later, and a self test
 * (tools/online_selftest.c) can run it with simulated loss and latency.
 *
 * One OnNode per console. Not thread safe: the caller serialises every call (online_udp.c holds a lock).
 * The wire format is little endian, every datagram starts with an 8 byte header (OnHdr). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ON_VERSION 10        /* 9: 16 consoles, two of them may share a kart; 10: what is not picked yet (OnKart.open) */
#define ON_PORT 51910        /* the game's LAN mode uses 51900: the two never meet */
/* the broadcast address of the network an address is on (host order). Home mesh networks are often wider than /24: a search sent to
 * x.y.z.255 on a /22 reaches nobody (2026-12-14: a Switch could not find a PC host) */
static inline uint32_t on_broadcast_of(uint32_t ip, uint32_t mask) { return ip | ~mask; }
/* the broadcast addresses to search, from a machine's interfaces (address and mask, host order); returns how many. Self-assigned
 * 169.254 networks only when there is no other (a PC has several dead adapters with one; a LAN party without a router has nothing else).
 * own (may be NULL): the first address used */
int on_broadcast_list(const uint32_t *ip, const uint32_t *mask, int n, uint32_t *out, int max, uint32_t *own);
#define ON_MAX_SLOTS 16      /* consoles in a lobby: eight karts of two */
#define ON_MAX_KARTS 8       /* karts in a race, over all consoles */
#define ON_CONSOLE_PADS 4    /* controllers on one console: up to 4 karts (split screen), or two riders in one kart */
#define ON_NAME 16
#define ON_CFG 144            /* the host's race settings and cup standings, opaque to the core (online_game.c's CFG_*) */
#define ON_INPUT_RING 256    /* race frames of input kept per slot */
#define ON_INPUT_REDUNDANT 12 /* frames of input in each datagram: a lost one is covered by the next */
#define ON_STATE_MAX 48

typedef struct { uint32_t ip; uint16_t port; } OnAddr; /* host byte order IPv4 */
static inline bool on_addr_eq(OnAddr a, OnAddr b) { return a.ip == b.ip && a.port == b.port; }

typedef enum {
    ON_IDLE, ON_LOBBY_HOST, ON_JOINING, ON_LOBBY_CLIENT, ON_LOADING, ON_RACE, ON_FAILED
} OnState;

typedef enum {
    ON_OK, ON_REJ_VERSION = 1, ON_REJ_CONTENT, ON_REJ_FULL, ON_REJ_STARTED, ON_REJ_TIMEOUT, ON_REJ_KICKED
} OnReason;

/* Two consoles in one kart: a console with one controller may bring no kart and take the free seat of another console's instead
 * (OnPlayer.ride). Its k[0] stays, for the driver it brings: driver[0] is then the kart's second. */
#define ON_RIDE(slot, local) ((uint8_t)(1 + (slot) * ON_CONSOLE_PADS + (local)))
#define ON_RIDE_SLOT(r) (((r) - 1) / ON_CONSOLE_PADS)
#define ON_RIDE_LOCAL(r) (((r) - 1) % ON_CONSOLE_PADS)
typedef struct { uint8_t pads, driver[2], kart, open; } OnKart; /* one kart of a console: its controllers (1, or 2 riding together), the game's character and kart ids;
                                                              * open: what its player has not picked yet (bits: 1 the driver, 2 the passenger, 4 the kart), shown as empty */
typedef struct {
    bool used, ready;
    char name[ON_NAME];
    uint8_t nk;                 /* karts on that console, 1..4; their pads add up to at most ON_CONSOLE_PADS */
    OnKart k[ON_CONSOLE_PADS];  /* chosen on that console */
    uint8_t ride;               /* 0: its own karts; else ON_RIDE: it sits second in that kart and brings none */
    uint16_t ping_ms;
} OnPlayer;
/* kart number -> whose it is: consoles in slot order, each one's karts in order (the same on every console) */
typedef struct {
    uint8_t console, local, pads, pad0; /* pads: its riders, 1 or 2; pad0: that console's first controller for this kart */
    uint8_t rcon[2], rpad[2];           /* each rider's console and which controller there (the second: another console's when they share it) */
} OnSeat;
static inline bool on_shared(const OnSeat *s) { return s->pads == 2 && s->rcon[1] != s->rcon[0]; }
typedef struct { uint8_t d[4], extra; } OnPad; /* the pad: buttons (little endian), stick x, stick y; the port's extra bits (jump, trick nibble, signature) */

typedef struct {
    void (*send)(void *user, OnAddr to, const void *data, int len); /* to.ip == 0xFFFFFFFF: broadcast */
    uint64_t (*now_ns)(void *user);                                  /* monotonic */
    void *user;
} OnIO;

typedef struct { OnAddr addr; char name[ON_NAME]; uint8_t players, max, state; uint64_t seen_ns; bool other; /* other content (joining says so) */ uint16_t session; /* one host answers once per address it has */ } OnFound;

typedef struct {
    uint32_t frame;                  /* race frame the entry is for */
    OnPad p[ON_CONSOLE_PADS];        /* that console's controllers, its own numbering */
    bool valid;
} OnInput;

typedef struct {
    OnIO io;
    OnState state;
    OnReason reason;                 /* why ON_FAILED */
    bool host;
    char name[ON_NAME];
    uint32_t fp;                     /* the content fingerprint: build, disc, tracks, karts, characters */
    uint16_t session;
    int slot;                        /* mine; the host is 0 */
    OnPlayer pl[ON_MAX_SLOTS];
    OnAddr addr[ON_MAX_SLOTS];       /* host: each client's address; client: [0] the host's */
    uint64_t last_heard[ON_MAX_SLOTS];
    uint8_t cfg[ON_CFG];             /* the host's race settings */
    uint8_t lobby_ver;               /* host: bumped on every change; client: last seen */
    uint8_t sel_seq[ON_MAX_SLOTS];   /* host: the last SEL seq taken from each client; client: [slot] my latest choice's */
    bool sel_pending;                /* client: my choice has not been echoed by the host yet */
    uint64_t t_resend;               /* host: START resend timer */
    uint64_t t_lobby, t_join, t_ping;/* timers */
    /* race */
    uint16_t race_id;
    /* the karts and consoles of the race as it was started: what follows must not move when a console leaves */
    OnSeat rseat[ON_MAX_KARTS];
    int rnk;
    uint16_t rused;                  /* slots that started it */
    uint16_t gone;                   /* slots that have left it (bit per slot) */
    uint32_t gone_from[ON_MAX_SLOTS];/* a gone console has no input from this label on: it is neutral, nobody waits for it */
    bool race_live;                  /* client: I am back in the lobby, the race runs on for others (until the host's lobby is heard) */
    uint32_t my_from;                /* client: my gone_from, told to the host until then */
    uint64_t t_gone;                 /* resend timer */
    uint64_t go_host_ns;             /* race frame 0 on the host's clock; 0 until GO */
    bool loaded[ON_MAX_SLOTS];       /* host: who reported READY */
    bool started_ack[ON_MAX_SLOTS];  /* host: who got START */
    bool got_go;
    uint64_t t_start;
    uint64_t t_loading;              /* client: when the START was taken */
    uint64_t t_over0, t_over1;       /* client: the host's lobby first and last heard while this console is still in the race */
    bool ended;                      /* client: the host ended the race for everyone (on_host_end) */
    uint64_t t_ended, t_end_sent;    /* host: when it did (0: it did not): told again for a while, a datagram may be lost */
    OnInput in[ON_MAX_SLOTS][ON_INPUT_RING];
    uint32_t in_top[ON_MAX_SLOTS];   /* highest frame received (valid only if in_any) */
    bool in_any[ON_MAX_SLOTS];
    uint32_t in_contig[ON_MAX_SLOTS];/* every frame below this has arrived */
    uint32_t peer_acked[ON_MAX_SLOTS];/* what each peer says it has of mine: stops redundant resends */
    OnInput mine[ON_INPUT_RING];     /* my own recent frames, for the redundant tail */
    uint32_t mine_top; bool mine_any;
    /* clock: host's clock minus mine, from the best (shortest) ping of the last 8 */
    int64_t off_ns[8], rtt_ns[8]; int noff, ioff;
    int64_t offset_ns; uint64_t rtt_ns_best; bool offset_ok;
    /* state samples from others */
    struct { uint32_t frame; uint8_t d[ON_STATE_MAX]; uint8_t n; bool fresh; } st[ON_MAX_KARTS];
    uint8_t bun[1200]; int nbun;     /* host: inputs and kart states on their way to every client, several in one datagram (on_flush) */
    OnFound found[8]; int nfound;
    uint64_t rx, tx, rx_bad, rx_dup;  /* counters for the log */
} OnNode;

/* lifecycle */
void on_init(OnNode *n, OnIO io, const char *name, uint32_t fingerprint);
void on_host(OnNode *n);                    /* open a lobby */
void on_join(OnNode *n, OnAddr host);       /* join one (found or typed) */
void on_find(OnNode *n);                    /* ask the local network who is hosting */
void on_leave(OnNode *n);
void on_packet(OnNode *n, OnAddr from, const void *data, int len);
void on_poll(OnNode *n);                    /* every frame or so */

/* lobby */
void on_select(OnNode *n, const OnKart *karts, int nk, bool ready); /* this console's karts and riders (the host cuts them down when the race is full) */
int on_karts(const OnNode *n, OnSeat seat[ON_MAX_KARTS]);            /* the race's karts; returns how many */
OnKart on_seat_kart(const OnNode *n, const OnSeat *s);               /* a race kart's drivers and kart (a shared one: each console's own driver) */
bool on_seat_open(const OnNode *n, uint8_t ride, int who);           /* that kart (ON_RIDE) has a free seat console `who` could take (-1: a new one) */
bool on_ride(OnNode *n, uint8_t ride);                               /* this console takes that seat, or (0) goes back to a kart of its own; false: it cannot */
bool on_kart_room(const OnNode *n, int who);                         /* the race has room for a kart of console `who`'s own */
int on_people(const OnNode *n);                                      /* controllers over all consoles */
int on_pads(const OnPlayer *q);                                      /* controllers that console brings */
void on_set_cfg(OnNode *n, const uint8_t cfg[ON_CFG]);  /* host only */
int on_count(const OnNode *n);
bool on_all_ready(const OnNode *n);
bool on_host_force(OnNode *n); /* the host starts whoever is in the lobby, ready or not */

/* race: the host starts it, every console loads it (the game layer) and reports on_loaded, the host answers GO */
bool on_host_start(OnNode *n);              /* host: START to everyone, state LOADING */
void on_loaded(OnNode *n);                  /* this console's race scene is loaded and waiting */
bool on_started(const OnNode *n);           /* a START arrived (client) or was sent (host) and the race is still to run */
void on_end_race(OnNode *n);                /* this console's race is over: back to the lobby */
/* This console leaves a race that is still running: a client goes back to the lobby; the host's game does too but it stays the race's hub
 * (state ON_RACE, gone bit 0) until the others are out. */
void on_quit_race(OnNode *n);
/* The host ends the race for everyone, whether its own game is still in it or has left: it is back in the lobby at once, the others are told
 * (on_host_over is true there). false: there is no race of this host's running. */
bool on_host_end(OnNode *n);
bool on_in_race(const OnNode *n);           /* loading or racing, and this console has not left it */
bool on_gone(const OnNode *n, int slot);    /* that console has left the current race */
bool on_go(const OnNode *n);                /* GO known: race frame 0 time is fixed */
/* The race frame the clock says it is now (floor), host clock; -1 before GO. frac gets 0..1 into it. */
int64_t on_race_frame(const OnNode *n, uint64_t now_ns, double *frac);

/* race input */
static inline bool on_host_over(const OnNode *n) { /* client: the host ended the race, or has been back in its lobby for 3 s: its race is over, and it sends no more input */
    return !n->host && n->state == ON_RACE && (n->ended || (n->t_over0 && n->t_over1 - n->t_over0 > 3000000000ull));
}
void on_input_reset(OnNode *n);              /* the race starts: forget the menus' inputs */
void on_input_local(OnNode *n, uint32_t frame, const OnPad p[ON_CONSOLE_PADS]); /* every race frame, in order; frame: the one it is for (the sender adds its input delay) */
void on_input_resend(OnNode *n);            /* while a frame waits for the others: my last inputs again */
/* the entry for (slot, frame): exact if it arrived, else the latest one before it (a guess: the same buttons), else false */
bool on_input_get(OnNode *n, int slot, uint32_t frame, OnInput *out, bool *exact);
/* the newest entry from that slot whatever its frame (the shared menus: no frame numbers to agree on) */
bool on_input_latest(OnNode *n, int slot, OnInput *out);
/* state: each of my karts', to the others; theirs, newest first-come */
void on_state_local(OnNode *n, int kart, uint32_t frame, const void *d, int len);
int on_reporter(const OnNode *n, int kart);  /* the console that reports kart k: its owner, or the one left in it when the owner has gone; the host for the computer's */
void on_flush(OnNode *n);                    /* host: what waits to be relayed goes out (on_poll and on_input_local do it too) */
bool on_state_get(OnNode *n, int kart, uint32_t *frame, void *d, int *len);

/* in a session the console must not dim and sleep: an idle lobby is silent for a sleeping console, and it is dropped */
static inline bool on_keep_awake(OnState s) { return s != ON_IDLE && s != ON_FAILED; }
/* the socket is to be opened again: the machine slept (the thread's loop took seconds), it keeps failing, or the network came back
 * or changed (ip_now: this machine's address, 0 none) */
static inline bool on_sock_stale(uint64_t gap_ns, int errors, uint32_t ip_was, uint32_t ip_now) {
    return gap_ns > 5000000000ull || errors >= 8 || (ip_now && ip_now != ip_was);
}

const char *on_state_name(OnState s);
const char *on_reason_name(OnReason r);
