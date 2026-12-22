/* Online play protocol core (see online.h): lobby, race start barrier, input stream, state samples, clock.
 * No sockets and no game here: everything goes through OnIO, so tools/online_selftest.c can run two nodes
 * with loss and latency. Topology: a star through the host (a console now, a relay server later): clients
 * send to the host, the host relays to the other clients. */
#include "online.h"

#include <stdio.h>
#include <string.h>

enum {
    T_FIND = 1, T_HOSTINFO, T_JOIN, T_ACCEPT, T_REJECT, T_LOBBY, T_SEL, T_START, T_START_ACK, T_READY, T_GO, T_GO_ACK,
    T_INPUT, T_STATE, T_PING, T_PONG, T_LEAVE, T_OUT, T_GONE, T_BUNDLE, T_END
};
#define HDR 8
#define FRAME_NS 16666667ull
#define LOBBY_MS 200
#define JOIN_MS 250
#define PING_MS 500
#define RESEND_MS 120
#define SILENCE_LOBBY_NS 6000000000ull
#define SILENCE_RACE_NS 10000000000ull

static void p8(uint8_t **p, unsigned v) { *(*p)++ = (uint8_t)v; }
static void p16(uint8_t **p, unsigned v) { p8(p, v), p8(p, v >> 8); }
static void p32(uint8_t **p, uint32_t v) { p16(p, v & 0xFFFF), p16(p, v >> 16); }
static void p64(uint8_t **p, uint64_t v) { p32(p, (uint32_t)v), p32(p, (uint32_t)(v >> 32)); }
static void pn(uint8_t **p, const void *d, int n) { memcpy(*p, d, n), *p += n; }
static unsigned g8(const uint8_t **p) { return *(*p)++; }
static unsigned g16(const uint8_t **p) { unsigned a = g8(p); return a | g8(p) << 8; }
static uint32_t g32(const uint8_t **p) { uint32_t a = g16(p); return a | (uint32_t)g16(p) << 16; }
static uint64_t g64(const uint8_t **p) { uint64_t a = g32(p); return a | (uint64_t)g32(p) << 32; }

static uint64_t now(OnNode *n) { return n->io.now_ns(n->io.user); }

static uint8_t *begin(OnNode *n, uint8_t *buf, int type) {
    uint8_t *p = buf;
    p8(&p, 'M'), p8(&p, 'K'), p8(&p, 'O'), p8(&p, ON_VERSION), p8(&p, type), p8(&p, n->slot < 0 ? 0xFF : n->slot), p16(&p, n->session);
    return p;
}
static void send_to(OnNode *n, OnAddr to, const uint8_t *buf, const uint8_t *end) {
    n->io.send(n->io.user, to, buf, (int)(end - buf));
    n->tx++;
}
/* host: to every client (except one slot: -1 none) */
static void send_clients(OnNode *n, const uint8_t *buf, const uint8_t *end, int except) {
    for (int s = 1; s < ON_MAX_SLOTS; s++)
        if (n->pl[s].used && s != except) send_to(n, n->addr[s], buf, end);
}
/* Host: a datagram every client gets, put with the others that go out together. With 16 consoles each input and kart state on its own
 * would be some 20000 datagrams a second. `origin` (whose it is) gets it back and ignores it; -1: the host's own. */
void on_flush(OnNode *n) {
    if (!n->nbun) return;
    send_clients(n, n->bun, n->bun + n->nbun, -1);
    n->nbun = 0;
}
static void relay(OnNode *n, const uint8_t *d, int len, int origin) {
    bool any = false;
    for (int s = 1; s < ON_MAX_SLOTS; s++) any = any || (n->pl[s].used && s != origin);
    if (!any || len < HDR || HDR + 2 + len > (int)sizeof n->bun) return;
    if (n->nbun + 2 + len > (int)sizeof n->bun) on_flush(n);
    if (!n->nbun) n->nbun = (int)(begin(n, n->bun, T_BUNDLE) - n->bun);
    uint8_t *p = n->bun + n->nbun;
    p16(&p, (unsigned)len), pn(&p, d, len);
    n->nbun = (int)(p - n->bun);
}
static void name_copy(char *d, const char *s) {
    size_t l = s ? strlen(s) : 0;
    memset(d, 0, ON_NAME);
    memcpy(d, s ? s : "", l < ON_NAME - 1 ? l : ON_NAME - 1);
}

static void kart_default(OnPlayer *q) {
    q->nk = 1;
    q->k[0] = (OnKart){1, {0, 1}, 0, 7};
}

int on_pads(const OnPlayer *q) {
    int c = 0;
    for (int i = 0; i < q->nk && i < ON_CONSOLE_PADS; i++) c += q->k[i].pads;
    return c;
}

/* a console's karts made valid: 1 or 2 pads each, ON_CONSOLE_PADS in all, at most `room` karts */
static void karts_trim(OnPlayer *q, int room) {
    int pads = 0, k = 0;
    if (room > ON_CONSOLE_PADS) room = ON_CONSOLE_PADS;
    while (k < q->nk && k < room && pads < ON_CONSOLE_PADS) {
        OnKart *c = &q->k[k];
        if (c->pads < 1) c->pads = 1;
        if (c->pads > 2) c->pads = 2;
        if (pads + c->pads > ON_CONSOLE_PADS) c->pads = 1;
        pads += c->pads, k++;
    }
    q->nk = (uint8_t)k;
    memset(q->k + k, 0, sizeof q->k[0] * (size_t)(ON_CONSOLE_PADS - k));
}

static int karts_others(const OnNode *n, int slot) {
    int c = 0;
    for (int s = 0; s < ON_MAX_SLOTS; s++)
        if (s != slot && n->pl[s].used && !n->pl[s].ride) c += n->pl[s].nk;
    return c;
}

/* ---- two consoles in one kart ---- */
bool on_seat_open(const OnNode *n, uint8_t ride, int who) {
    if (!ride) return false;
    const int s = ON_RIDE_SLOT(ride), l = ON_RIDE_LOCAL(ride);
    if (s >= ON_MAX_SLOTS || s == who) return false;
    const OnPlayer *q = &n->pl[s];
    if (!q->used || q->ride || l >= q->nk || q->k[l].pads != 1) return false;
    for (int i = 0; i < ON_MAX_SLOTS; i++)
        if (i != who && n->pl[i].used && n->pl[i].ride == ride) return false;
    return true;
}
bool on_kart_room(const OnNode *n, int who) { return karts_others(n, who) < ON_MAX_KARTS; }
static uint8_t first_open(const OnNode *n, int who) {
    for (int s = 0; s < ON_MAX_SLOTS; s++)
        for (int l = 0; l < ON_CONSOLE_PADS; l++)
            if (on_seat_open(n, ON_RIDE(s, l), who)) return ON_RIDE(s, l);
    return 0;
}
/* Host: everyone who sits in somebody's kart still has that seat, or gets a kart of their own. A kart that went away left its place in the
 * race, so its rider goes first; only a kart whose owner now brings two riders can leave nowhere to go, and the owner's second one gives way. */
static void settle(OnNode *n) {
    for (int pass = 0; pass < 2; pass++)
        for (int r = 0; r < ON_MAX_SLOTS; r++) {
            OnPlayer *q = &n->pl[r];
            if (!q->used || !q->ride || on_seat_open(n, q->ride, r)) continue;
            OnPlayer *o = &n->pl[ON_RIDE_SLOT(q->ride)];
            const int l = ON_RIDE_LOCAL(q->ride);
            const bool there = o->used && !o->ride && l < o->nk;
            if (!pass && there) continue;
            if (on_kart_room(n, r)) q->ride = 0, q->ready = false;
            else if (there && o->k[l].pads == 2) o->k[l].pads = 1;
            else q->ride = first_open(n, r), q->ready = false;
        }
}
/* Host: console s wants this. A seat that is taken is not given, and a race full of karts leaves a seat only. */
static void host_take(OnNode *n, int s, OnPlayer want) {
    const uint8_t had = n->pl[s].used ? n->pl[s].ride : 0;
    if (want.ride && !on_seat_open(n, want.ride, s)) want.ride = on_seat_open(n, had, s) ? had : 0;
    if (!want.ride && !on_kart_room(n, s)) want.ride = on_seat_open(n, had, s) ? had : first_open(n, s);
    if (!want.nk) kart_default(&want);
    if (want.ride) want.nk = 1, want.k[0].pads = 1;
    karts_trim(&want, want.ride ? 1 : ON_MAX_KARTS - karts_others(n, s));
    n->pl[s] = want;
    settle(n);
}

int on_karts(const OnNode *n, OnSeat seat[ON_MAX_KARTS]) {
    int k = 0;
    for (int s = 0; s < ON_MAX_SLOTS; s++) {
        const OnPlayer *q = &n->pl[s];
        if (!q->used || q->ride) continue;
        int pad = 0;
        for (int i = 0; i < q->nk && i < ON_CONSOLE_PADS && k < ON_MAX_KARTS; i++, k++) {
            seat[k] = (OnSeat){(uint8_t)s, (uint8_t)i, q->k[i].pads, (uint8_t)pad, {(uint8_t)s, (uint8_t)s}, {(uint8_t)pad, (uint8_t)(pad + 1)}};
            pad += q->k[i].pads;
            for (int r = 0; r < ON_MAX_SLOTS && seat[k].pads == 1; r++) /* another console's player in the second seat */
                if (r != s && n->pl[r].used && n->pl[r].ride == ON_RIDE(s, i)) seat[k].pads = 2, seat[k].rcon[1] = (uint8_t)r, seat[k].rpad[1] = 0;
        }
    }
    return k;
}
OnKart on_seat_kart(const OnNode *n, const OnSeat *s) {
    OnKart k = n->pl[s->console].k[s->local % ON_CONSOLE_PADS];
    k.pads = s->pads;
    if (on_shared(s)) k.driver[1] = n->pl[s->rcon[1]].k[0].driver[0], k.open = (uint8_t)((k.open & 5) | (n->pl[s->rcon[1]].k[0].open & 1) << 1);
    return k;
}
int on_people(const OnNode *n) {
    int c = 0;
    for (int s = 0; s < ON_MAX_SLOTS; s++) c += n->pl[s].used ? on_pads(&n->pl[s]) : 0;
    return c;
}

static void p_karts(uint8_t **p, const OnPlayer *q) {
    p8(p, q->nk), p8(p, q->ride);
    for (int i = 0; i < ON_CONSOLE_PADS; i++) p8(p, q->k[i].pads), p8(p, q->k[i].driver[0]), p8(p, q->k[i].driver[1]), p8(p, q->k[i].kart), p8(p, q->k[i].open);
}
static void g_karts(const uint8_t **q, OnPlayer *pl) {
    pl->nk = (uint8_t)g8(q), pl->ride = (uint8_t)g8(q);
    if (pl->nk > ON_CONSOLE_PADS) pl->nk = ON_CONSOLE_PADS;
    for (int i = 0; i < ON_CONSOLE_PADS; i++) {
        OnKart *k = &pl->k[i];
        k->pads = (uint8_t)g8(q), k->driver[0] = (uint8_t)g8(q), k->driver[1] = (uint8_t)g8(q), k->kart = (uint8_t)g8(q), k->open = (uint8_t)(g8(q) & 7);
    }
}
#define KARTS_BYTES (2 + 5 * ON_CONSOLE_PADS)

const char *on_state_name(OnState s) {
    static const char *const nm[] = {"idle", "lobby (host)", "joining", "lobby (client)", "loading", "race", "failed"};
    return (unsigned)s < sizeof nm / sizeof *nm ? nm[s] : "?";
}
const char *on_reason_name(OnReason r) {
    switch (r) {
    case ON_OK: return "ok";
    case ON_REJ_VERSION: return "different online version";
    case ON_REJ_CONTENT: return "a different build or game disc";
    case ON_REJ_FULL: return "the lobby is full";
    case ON_REJ_STARTED: return "the race has started";
    case ON_REJ_TIMEOUT: return "no answer";
    case ON_REJ_KICKED: return "the host left";
    }
    return "?";
}

void on_init(OnNode *n, OnIO io, const char *name, uint32_t fp) {
    memset(n, 0, sizeof *n);
    n->io = io;
    n->fp = fp;
    n->slot = -1;
    name_copy(n->name, name);
    uint64_t t = io.now_ns(io.user);
    n->session = (uint16_t)((t ^ t >> 17 ^ t >> 33) | 1);
}

void on_host(OnNode *n) {
    n->state = ON_LOBBY_HOST, n->host = true, n->slot = 0, n->lobby_ver = 1;
    uint64_t t = now(n);
    n->session = (uint16_t)((t ^ t >> 17 ^ t >> 33) | 1); /* (one per lobby: searchers tell lobbies apart by it) */
    n->pl[0].used = true;
    kart_default(&n->pl[0]);
    name_copy(n->pl[0].name, n->name);
    n->last_heard[0] = now(n);
}

void on_join(OnNode *n, OnAddr host) {
    n->state = ON_JOINING, n->host = false, n->addr[0] = host, n->slot = -1, n->t_join = 0, n->t_start = now(n);
    n->session = 0;
    n->race_id = 0; /* (another host, another count) */
    n->noff = n->ioff = 0, n->offset_ok = false, n->offset_ns = 0, n->rtt_ns_best = 0, n->t_ping = 0; /* (and another clock) */
}

void on_find(OnNode *n) {
    /* hosts heard in the last 5 s stay listed (a menu asks every second or two: the list must not blink), older ones go */
    uint64_t t = now(n);
    int k = 0;
    for (int i = 0; i < n->nfound; i++)
        if (t - n->found[i].seen_ns < 5000000000ull) n->found[k++] = n->found[i];
    n->nfound = k;
    uint8_t b[32], *p = begin(n, b, T_FIND);
    send_to(n, (OnAddr){0xFFFFFFFFu, ON_PORT}, b, p);
}

static void fail(OnNode *n, OnReason r) { n->state = ON_FAILED, n->reason = r; }

void on_leave(OnNode *n) {
    uint8_t b[16], *p = begin(n, b, T_LEAVE);
    if (n->host) send_clients(n, b, p, -1);
    else if (n->state != ON_IDLE && n->state != ON_FAILED && n->state != ON_JOINING) send_to(n, n->addr[0], b, p);
    n->state = ON_IDLE;
    n->slot = -1, n->nbun = 0;
    memset(n->pl, 0, sizeof n->pl);
}

int on_count(const OnNode *n) {
    int c = 0;
    for (int i = 0; i < ON_MAX_SLOTS; i++) c += n->pl[i].used;
    return c;
}
bool on_all_ready(const OnNode *n) {
    for (int i = 0; i < ON_MAX_SLOTS; i++)
        if (n->pl[i].used && !n->pl[i].ready) return false;
    return on_count(n) >= 2; /* (two consoles in one kart is a race when the computer drives the others: online_game.c field_ok) */
}

int on_broadcast_list(const uint32_t *ip, const uint32_t *mask, int n, uint32_t *out, int max, uint32_t *own) {
    int k = 0;
    if (own) *own = 0;
    for (int self = 0; self < 2 && !k; self++) /* real networks, else the self-assigned ones */
        for (int i = 0; i < n && k < max; i++) {
            if (!ip[i] || !mask[i] || mask[i] == 0xFFFFFFFFu || ip[i] >> 24 == 127 || (ip[i] >> 16 == 0xA9FE) != self) continue;
            const uint32_t b = on_broadcast_of(ip[i], mask[i]);
            bool had = false;
            for (int j = 0; j < k; j++) had = had || out[j] == b;
            if (had) continue;
            if (!k && own) *own = ip[i];
            out[k++] = b;
        }
    return k;
}

/* ---- lobby ---- */

static void send_lobby(OnNode *n, int only) {
    uint8_t b[HDR + 1 + ON_CFG + ON_MAX_SLOTS * (4 + ON_NAME + KARTS_BYTES)], *p = begin(n, b, T_LOBBY);
    p8(&p, n->lobby_ver);
    pn(&p, n->cfg, ON_CFG);
    for (int s = 0; s < ON_MAX_SLOTS; s++) {
        const OnPlayer *q = &n->pl[s];
        p8(&p, q->used | q->ready << 1);
        pn(&p, q->name, ON_NAME);
        p_karts(&p, q), p16(&p, q->ping_ms), p8(&p, n->sel_seq[s]);
    }
    if (only > 0) send_to(n, n->addr[only], b, p);
    else send_clients(n, b, p, -1);
}

static void lobby_changed(OnNode *n) { n->lobby_ver++; n->t_lobby = 0; }

void on_select(OnNode *n, const OnKart *karts, int nk, bool ready) {
    if (n->slot < 0 || nk < 1) return;
    OnPlayer *q = &n->pl[n->slot], c = *q;
    c.nk = (uint8_t)(nk > ON_CONSOLE_PADS ? ON_CONSOLE_PADS : nk);
    memcpy(c.k, karts, sizeof c.k[0] * c.nk);
    if (c.ride) c.nk = 1, c.k[0].pads = 1; /* (a seat in somebody's kart is one player's) */
    karts_trim(&c, n->host && !c.ride ? ON_MAX_KARTS - karts_others(n, n->slot) : ON_CONSOLE_PADS);
    if (q->used && q->ready == ready && q->nk == c.nk && !memcmp(q->k, c.k, sizeof c.k)) return;
    c.used = true, c.ready = ready;
    if (n->host) host_take(n, n->slot, c), lobby_changed(n);
    else *q = c, n->sel_seq[n->slot]++, n->sel_pending = true, n->t_lobby = 0;
}

bool on_ride(OnNode *n, uint8_t ride) {
    if ((n->state != ON_LOBBY_HOST && n->state != ON_LOBBY_CLIENT) || n->slot < 0) return false;
    if (ride ? !on_seat_open(n, ride, n->slot) : !on_kart_room(n, n->slot)) return false;
    OnPlayer *q = &n->pl[n->slot], c = *q;
    if (c.ride == ride) return true;
    c.ride = ride, c.used = true, c.ready = false;
    if (ride) c.nk = 1, c.k[0].pads = 1;
    if (n->host) host_take(n, n->slot, c), lobby_changed(n);
    else *q = c, n->sel_seq[n->slot]++, n->sel_pending = true, n->t_lobby = 0; /* (the host has the last word: its lobby comes back) */
    return true;
}

void on_set_cfg(OnNode *n, const uint8_t cfg[ON_CFG]) {
    if (!n->host || !memcmp(n->cfg, cfg, ON_CFG)) return;
    memcpy(n->cfg, cfg, ON_CFG);
    lobby_changed(n);
}

/* ---- race start ---- */
static void send_start(OnNode *n, int s) {
    uint8_t b[HDR + 2 + ON_CFG + ON_MAX_SLOTS * (1 + ON_NAME + KARTS_BYTES)], *p = begin(n, b, T_START);
    p16(&p, n->race_id);
    pn(&p, n->cfg, ON_CFG);
    for (int i = 0; i < ON_MAX_SLOTS; i++) {
        const OnPlayer *q = &n->pl[i];
        p8(&p, q->used), p_karts(&p, q);
        pn(&p, q->name, ON_NAME);
    }
    send_to(n, n->addr[s], b, p);
}

static void race_snapshot(OnNode *n) {
    n->rnk = on_karts(n, n->rseat);
    n->rused = 0;
    for (int s = 0; s < ON_MAX_SLOTS; s++)
        if (n->pl[s].used) n->rused |= (uint16_t)(1u << s);
    n->gone = 0, n->race_live = false;
    memset(n->gone_from, 0, sizeof n->gone_from);
}

bool on_gone(const OnNode *n, int slot) { return slot >= 0 && slot < ON_MAX_SLOTS && (n->gone >> slot & 1); }
int on_reporter(const OnNode *n, int kart) {
    if (kart < 0 || kart >= n->rnk) return 0;
    const OnSeat *s = &n->rseat[kart];
    return on_shared(s) && on_gone(n, s->console) ? s->rcon[1] : s->console;
}
bool on_in_race(const OnNode *n) { return (n->state == ON_LOADING || n->state == ON_RACE) && !on_gone(n, n->slot); }

static void set_gone(OnNode *n, int slot, uint32_t from) {
    if (slot < 0 || slot >= ON_MAX_SLOTS || on_gone(n, slot)) return;
    n->gone |= (uint16_t)(1u << slot), n->gone_from[slot] = from, n->t_gone = 0;
}

static void send_gone(OnNode *n) {
    uint8_t b[HDR + 4 + 4 * ON_MAX_SLOTS], *p = begin(n, b, T_GONE);
    p16(&p, n->race_id), p16(&p, n->gone);
    for (int s = 0; s < ON_MAX_SLOTS; s++) p32(&p, n->gone_from[s]);
    send_clients(n, b, p, -1);
}

static void send_end(OnNode *n) {
    uint8_t b[16], *p = begin(n, b, T_END);
    p16(&p, n->race_id);
    send_clients(n, b, p, -1);
    n->t_end_sent = now(n);
}
bool on_host_end(OnNode *n) {
    if (!n->host || n->state != ON_RACE) return false;
    on_end_race(n);
    n->t_ended = now(n);
    send_end(n);
    return true;
}

bool on_host_start(OnNode *n) {
    if (!n->host || n->state != ON_LOBBY_HOST || !on_all_ready(n)) return false;
    n->race_id++, n->t_ended = 0;
    n->state = ON_LOADING, n->go_host_ns = 0, n->got_go = false, n->t_start = now(n);
    memset(n->loaded, 0, sizeof n->loaded);
    memset(n->started_ack, 0, sizeof n->started_ack);
    memset(n->peer_acked, 0, sizeof n->peer_acked); /* (a rematch: the last race's acks would keep GO from the clients) */
    memset(n->in_any, 0, sizeof n->in_any);
    memset(n->in, 0, sizeof n->in);
    memset(n->in_contig, 0, sizeof n->in_contig);
    n->mine_any = false;
    memset(n->st, 0, sizeof n->st); /* (kart reports too: one unread from the race before would be compared in this one) */
    race_snapshot(n);
    for (int s = 1; s < ON_MAX_SLOTS; s++)
        if (n->pl[s].used) send_start(n, s);
    return true;
}

/* The host's force start: whoever is in the lobby goes (an unready console is made ready as the race starts; its picks are the ones it sent). */
bool on_host_force(OnNode *n) {
    if (!n->host || n->state != ON_LOBBY_HOST || on_count(n) < 2) return false;
    for (int s = 0; s < ON_MAX_SLOTS; s++)
        if (n->pl[s].used) n->pl[s].ready = true;
    return on_host_start(n);
}

bool on_started(const OnNode *n) { return n->state == ON_LOADING || n->state == ON_RACE; }
bool on_go(const OnNode *n) { return n->got_go; }

void on_loaded(OnNode *n) {
    if (n->state != ON_LOADING) return;
    if (n->host) n->loaded[0] = true;
    else {
        uint8_t b[16], *p = begin(n, b, T_READY);
        p16(&p, n->race_id);
        send_to(n, n->addr[0], b, p);
        n->loaded[n->slot] = true; /* resent from on_poll until GO */
    }
}

int64_t on_race_frame(const OnNode *n, uint64_t t, double *frac) {
    if (!n->got_go) return -1;
    int64_t host_now = n->host ? (int64_t)t : (int64_t)t + n->offset_ns;
    int64_t d = host_now - (int64_t)n->go_host_ns;
    if (d < 0) { if (frac) *frac = 0; return -1; }
    if (frac) *frac = (double)(d % (int64_t)FRAME_NS) / (double)FRAME_NS;
    return d / (int64_t)FRAME_NS;
}

/* ---- input and state ---- */
static void in_store(OnNode *n, int slot, uint32_t frame, const OnPad pads[ON_CONSOLE_PADS]) {
    OnInput *e = &n->in[slot][frame % ON_INPUT_RING];
    if (e->valid && e->frame == frame) { n->rx_dup++; return; }
    memcpy(e->p, pads, sizeof e->p), e->frame = frame, e->valid = true;
    if (!n->in_any[slot] || frame > n->in_top[slot]) n->in_top[slot] = frame, n->in_any[slot] = true;
    while (n->in[slot][n->in_contig[slot] % ON_INPUT_RING].valid && n->in[slot][n->in_contig[slot] % ON_INPUT_RING].frame == n->in_contig[slot])
        n->in_contig[slot]++;
}

static void send_input(OnNode *n, int slot_of, const OnInput *ring, uint32_t top, int to_slot_except) {
    uint8_t b[512], *p = begin(n, b, T_INPUT);
    int np = on_pads(&n->pl[slot_of]);
    if (np < 1 || np > ON_CONSOLE_PADS) np = ON_CONSOLE_PADS;
    b[5] = (uint8_t)slot_of; /* the origin, whoever sends (the host relays) */
    p16(&p, n->race_id);
    p32(&p, top);
    int cnt = 0;
    uint32_t first = top >= ON_INPUT_REDUNDANT - 1 ? top - (ON_INPUT_REDUNDANT - 1) : 0;
    uint8_t *cp = p;
    p8(&p, 0), p8(&p, np);
    for (uint32_t f = first; f <= top; f++) {
        const OnInput *e = &ring[f % ON_INPUT_RING];
        if (!e->valid || e->frame != f) continue;
        p32(&p, f);
        for (int i = 0; i < np; i++) pn(&p, e->p[i].d, 4), p8(&p, e->p[i].extra);
        cnt++;
    }
    *cp = (uint8_t)cnt;
    if (!cnt) return;
    if (n->host) relay(n, b, (int)(p - b), to_slot_except), on_flush(n);
    else send_to(n, n->addr[0], b, p);
}

/* Forget every input (the race starts: the frame numbers begin again). */
void on_input_reset(OnNode *n) {
    memset(n->in_any, 0, sizeof n->in_any), memset(n->in, 0, sizeof n->in), memset(n->in_contig, 0, sizeof n->in_contig);
    memset(n->mine, 0, sizeof n->mine), n->mine_any = false;
    n->t_over0 = n->t_over1 = 0;
    n->ended = false, n->t_ended = 0;
}

void on_input_local(OnNode *n, uint32_t frame, const OnPad pads[ON_CONSOLE_PADS]) {
    if (n->slot < 0 || (n->state != ON_RACE && n->state != ON_LOADING)) return; /* LOADING: the menus before the race (shared) */
    in_store(n, n->slot, frame, pads);
    OnInput *e = &n->mine[frame % ON_INPUT_RING];
    memcpy(e->p, pads, sizeof e->p), e->frame = frame, e->valid = true;
    n->mine_top = frame, n->mine_any = true;
    send_input(n, n->slot, n->mine, frame, -1);
}

/* My last inputs again: a console held waiting sends nothing new, and if the others are waiting on what was lost nobody would move. */
void on_input_resend(OnNode *n) {
    if (n->slot >= 0 && n->mine_any && (n->state == ON_RACE || n->state == ON_LOADING)) send_input(n, n->slot, n->mine, n->mine_top, -1);
}

bool on_input_get(OnNode *n, int slot, uint32_t frame, OnInput *out, bool *exact) {
    if (slot < 0 || slot >= ON_MAX_SLOTS) return false;
    const OnInput *e = &n->in[slot][frame % ON_INPUT_RING];
    if (e->valid && e->frame == frame) { *out = *e, *exact = true; return true; }
    *exact = false;
    for (uint32_t k = 1; k < ON_INPUT_RING && k <= frame; k++) { /* the latest before it: the guess */
        const OnInput *g = &n->in[slot][(frame - k) % ON_INPUT_RING];
        if (g->valid && g->frame == frame - k) { *out = *g; out->frame = frame; return true; }
    }
    return false;
}

bool on_input_latest(OnNode *n, int slot, OnInput *out) {
    if (slot < 0 || slot >= ON_MAX_SLOTS || !n->in_any[slot]) return false;
    const OnInput *e = &n->in[slot][n->in_top[slot] % ON_INPUT_RING];
    if (!e->valid || e->frame != n->in_top[slot]) return false;
    *out = *e;
    return true;
}

void on_state_local(OnNode *n, int kart, uint32_t frame, const void *d, int len) {
    if (n->slot < 0 || n->state != ON_RACE || kart < 0 || kart >= ON_MAX_KARTS || len <= 0 || len > ON_STATE_MAX) return;
    uint8_t b[96], *p = begin(n, b, T_STATE);
    p16(&p, n->race_id), p32(&p, frame), p8(&p, kart), p8(&p, len);
    pn(&p, d, len);
    if (n->host) relay(n, b, (int)(p - b), -1); /* (goes out with this frame's input) */
    else send_to(n, n->addr[0], b, p);
}

bool on_state_get(OnNode *n, int slot, uint32_t *frame, void *d, int *len) { /* (slot: the kart) */
    if (slot < 0 || slot >= ON_MAX_KARTS || !n->st[slot].fresh) return false;
    n->st[slot].fresh = false;
    *frame = n->st[slot].frame, *len = n->st[slot].n;
    memcpy(d, n->st[slot].d, n->st[slot].n);
    return true;
}

/* ---- clock ---- */
static void clock_sample(OnNode *n, int64_t off, int64_t rtt) {
    n->off_ns[n->ioff] = off, n->rtt_ns[n->ioff] = rtt;
    n->ioff = (n->ioff + 1) % 8;
    if (n->noff < 8) n->noff++;
    int best = 0;
    for (int i = 1; i < n->noff; i++)
        if (n->rtt_ns[i] < n->rtt_ns[best]) best = i;
    n->offset_ns = n->off_ns[best], n->rtt_ns_best = (uint64_t)n->rtt_ns[best], n->offset_ok = true;
}

/* ---- receive ---- */
static int find_slot(OnNode *n, OnAddr a) {
    for (int s = 1; s < ON_MAX_SLOTS; s++)
        if (n->pl[s].used && on_addr_eq(n->addr[s], a)) return s;
    return -1;
}

static void reject(OnNode *n, OnAddr to, OnReason r) {
    uint8_t b[16], *p = begin(n, b, T_REJECT);
    p8(&p, r);
    send_to(n, to, b, p);
}

void on_packet(OnNode *n, OnAddr from, const void *data, int len) {
    const uint8_t *d = data, *q = d + HDR;
    if (len < HDR || d[0] != 'M' || d[1] != 'K' || d[2] != 'O') { n->rx_bad++; return; }
    int type = d[4], hslot = d[5];
    uint16_t sess = (uint16_t)(d[6] | d[7] << 8);
    const uint8_t *end = d + len;
    uint64_t t = now(n);
    n->rx++;
    const bool alien = d[3] != ON_VERSION;
    if (alien) {
        /* The header, FIND, HOSTINFO and REJECT keep their layout across versions, so that a mismatch is said and not silent:
         * the lobby is listed and marked, and joining it says why not */
        n->rx_bad++;
        if (type == T_JOIN && n->host) reject(n, from, ON_REJ_VERSION);
        else if (type == T_REJECT && n->state == ON_JOINING && on_addr_eq(from, n->addr[0])) fail(n, ON_REJ_VERSION);
        if (type != T_FIND && type != T_HOSTINFO) return;
    }
    /* anything from a console we know counts as heard from */
    if (n->host) {
        int s = find_slot(n, from);
        if (s > 0) n->last_heard[s] = t;
    } else if (on_addr_eq(from, n->addr[0])) n->last_heard[0] = t;

    switch (type) {
    case T_FIND:
        if (n->host && n->state == ON_LOBBY_HOST) {
            uint8_t b[64], *p = begin(n, b, T_HOSTINFO);
            pn(&p, n->name, ON_NAME), p8(&p, on_people(n)), p8(&p, 2 * ON_MAX_KARTS), p8(&p, n->state), p32(&p, n->fp);
            send_to(n, from, b, p);
        }
        break;
    case T_HOSTINFO: {
        if (end - q < ON_NAME + 7) break;
        OnFound f = {0};
        f.addr = from, f.seen_ns = t;
        memcpy(f.name, q, ON_NAME), f.name[ON_NAME - 1] = 0, q += ON_NAME;
        f.players = (uint8_t)g8(&q), f.max = (uint8_t)g8(&q), f.state = (uint8_t)g8(&q);
        f.other = g32(&q) != n->fp || alien; /* listed and marked: a lobby left out looks like a network fault */
        f.session = sess;
        for (int i = 0; i < n->nfound; i++) {
            if (on_addr_eq(n->found[i].addr, from)) { n->found[i] = f; return; }
            /* the same lobby heard from a second address (several networks on a PC): one row, the first address */
            if (n->found[i].session == sess && !strcmp(n->found[i].name, f.name)) { n->found[i].seen_ns = t; return; }
        }
        if (n->nfound < 8) n->found[n->nfound++] = f;
        break;
    }
    case T_JOIN: {
        if (!n->host || end - q < ON_NAME + 4) break;
        char nm[ON_NAME];
        memcpy(nm, q, ON_NAME), nm[ON_NAME - 1] = 0, q += ON_NAME;
        uint32_t fp = g32(&q);
        int s = find_slot(n, from);
        if (s > 0 && n->state != ON_LOBBY_HOST) { /* a console of the race asks to join: it started over, its place in the race is empty */
            set_gone(n, s, n->in_any[s] ? n->in_top[s] + 1 : 0);
            n->pl[s].used = n->pl[s].ready = false;
            lobby_changed(n);
            s = -1;
        }
        if (s < 0) {
            if (n->state != ON_LOBBY_HOST) { reject(n, from, ON_REJ_STARTED); break; }
            if (fp != n->fp) { reject(n, from, ON_REJ_CONTENT); break; }
            for (s = 1; s < ON_MAX_SLOTS && n->pl[s].used; s++) {}
            if (s == ON_MAX_SLOTS || (!on_kart_room(n, -1) && !first_open(n, -1))) { reject(n, from, ON_REJ_FULL); break; }
            memset(&n->pl[s], 0, sizeof n->pl[s]);
            n->pl[s].used = true, n->addr[s] = from, n->last_heard[s] = t, n->sel_seq[s] = 0;
            name_copy(n->pl[s].name, nm);
            OnPlayer want = n->pl[s];
            kart_default(&want);
            host_take(n, s, want); /* (eight karts already: it sits down in one with a free seat) */
            lobby_changed(n);
        }
        uint8_t b[16], *p = begin(n, b, T_ACCEPT);
        b[5] = (uint8_t)s;
        send_to(n, from, b, p);
        break;
    }
    case T_ACCEPT:
        if (n->state == ON_JOINING && on_addr_eq(from, n->addr[0]) && hslot > 0 && hslot < ON_MAX_SLOTS) {
            n->state = ON_LOBBY_CLIENT, n->slot = hslot, n->session = sess, n->last_heard[0] = t;
            n->pl[hslot].used = true;
            kart_default(&n->pl[hslot]);
            name_copy(n->pl[hslot].name, n->name);
            n->sel_seq[hslot] = 0, n->sel_pending = false;
        }
        break;
    case T_REJECT:
        if (n->state == ON_JOINING && on_addr_eq(from, n->addr[0]) && q < end) fail(n, (OnReason)g8(&q));
        break;
    case T_LOBBY: {
        if (n->host || !on_addr_eq(from, n->addr[0]) || end - q < 1 + ON_CFG + ON_MAX_SLOTS * (4 + ON_NAME + KARTS_BYTES)) break;
        /* the host sends it from its lobby only: still loading well after START, the race was given up there */
        if (n->state == ON_LOADING && t - n->t_loading > 3000000000ull) on_end_race(n), n->race_live = false;
        if (n->state == ON_RACE) { if (!n->t_over0) n->t_over0 = t; n->t_over1 = t; } /* on_host_over */
        if (n->state != ON_LOBBY_CLIENT) break;
        n->race_live = false; /* (the host sends it from the lobby only: the race is over) */
        n->lobby_ver = (uint8_t)g8(&q);
        memcpy(n->cfg, q, ON_CFG), q += ON_CFG;
        for (int s = 0; s < ON_MAX_SLOTS; s++) {
            unsigned f = g8(&q);
            char nm[ON_NAME];
            memcpy(nm, q, ON_NAME), nm[ON_NAME - 1] = 0, q += ON_NAME;
            OnPlayer ch = {0};
            g_karts(&q, &ch);
            unsigned ping = g16(&q), seq = g8(&q);
            if (s == n->slot) {
                if (n->sel_pending && seq == n->sel_seq[n->slot]) n->sel_pending = false;
                if (n->sel_pending) continue; /* my choice has not reached the host yet: it stays mine */
                if (!(f & 1)) { fail(n, ON_REJ_KICKED); return; }
            }
            OnPlayer *pl = &n->pl[s];
            pl->used = f & 1, pl->ready = f >> 1 & 1, pl->ping_ms = (uint16_t)ping, pl->nk = ch.nk, pl->ride = ch.ride;
            memcpy(pl->k, ch.k, sizeof pl->k);
            memcpy(pl->name, nm, ON_NAME);
        }
        break;
    }
    case T_SEL: {
        if (!n->host || end - q < 4) break;
        int s = find_slot(n, from);
        if (s < 0 || n->state != ON_LOBBY_HOST) break;
        if (end - q < 2 + KARTS_BYTES) break;
        unsigned seq = g8(&q), ready = g8(&q);
        if (seq != n->sel_seq[s]) {
            n->sel_seq[s] = (uint8_t)seq;
            OnPlayer want = n->pl[s];
            g_karts(&q, &want);
            want.ready = ready & 1;
            host_take(n, s, want);
            lobby_changed(n);
        }
        break;
    }
    case T_START: {
        if (n->host || !on_addr_eq(from, n->addr[0]) || end - q < 2 + ON_CFG + ON_MAX_SLOTS * (1 + KARTS_BYTES + ON_NAME)) break;
        uint16_t rid = (uint16_t)g16(&q);
        if (n->state == ON_LOADING && rid == n->race_id) { /* a repeat: just answer it */ }
        else if ((n->state == ON_LOBBY_CLIENT && rid != n->race_id) || n->state == ON_LOADING) { /* (not a late copy of the last race's) */
            n->t_loading = t, n->ended = false, n->t_over0 = n->t_over1 = 0; /* (the last race's end is not this one's) */
            n->race_id = rid, n->state = ON_LOADING, n->got_go = false, n->go_host_ns = 0, n->t_start = t;
            memcpy(n->cfg, q, ON_CFG);
            memset(n->in_any, 0, sizeof n->in_any), memset(n->in, 0, sizeof n->in), memset(n->in_contig, 0, sizeof n->in_contig);
            memset(n->loaded, 0, sizeof n->loaded);
            memset(n->st, 0, sizeof n->st); /* (as on the host) */
            n->mine_any = false;
            const uint8_t *r = q + ON_CFG;
            for (int s = 0; s < ON_MAX_SLOTS; s++) {
                OnPlayer *pl = &n->pl[s];
                pl->used = g8(&r) != 0;
                g_karts(&r, pl);
                memcpy(pl->name, r, ON_NAME), r += ON_NAME;
                pl->ready = true;
            }
            race_snapshot(n);
        } else break;
        uint8_t b[16], *p = begin(n, b, T_START_ACK);
        p16(&p, rid);
        send_to(n, from, b, p);
        break;
    }
    case T_START_ACK: {
        int s = n->host ? find_slot(n, from) : -1;
        if (s > 0 && end - q >= 2 && g16(&q) == n->race_id) n->started_ack[s] = true;
        break;
    }
    case T_READY: {
        int s = n->host ? find_slot(n, from) : -1;
        if (s > 0 && end - q >= 2 && g16(&q) == n->race_id) n->loaded[s] = n->started_ack[s] = true;
        break;
    }
    case T_GO: {
        if (n->host || !on_addr_eq(from, n->addr[0]) || end - q < 10) break;
        uint16_t rid = (uint16_t)g16(&q);
        uint64_t go = g64(&q);
        if (rid != n->race_id || (n->state != ON_LOADING && n->state != ON_RACE)) break;
        if (!n->got_go) n->got_go = true, n->go_host_ns = go, n->state = ON_RACE;
        uint8_t b[16], *p = begin(n, b, T_GO_ACK);
        p16(&p, rid);
        send_to(n, from, b, p);
        break;
    }
    case T_GO_ACK: {
        int s = n->host ? find_slot(n, from) : -1;
        if (s > 0 && end - q >= 2 && g16(&q) == n->race_id) n->loaded[s] = n->started_ack[s] = true, n->peer_acked[s] = 1;
        break;
    }
    case T_INPUT: {
        if (n->state != ON_RACE && n->state != ON_LOADING) break;
        if (end - q < 7) break;
        uint16_t rid = (uint16_t)g16(&q);
        (void)g32(&q);
        unsigned cnt = g8(&q);
        if (end - q < 1) break;
        unsigned np = g8(&q);
        int origin = hslot;
        if (rid != n->race_id || origin >= ON_MAX_SLOTS || origin == n->slot || np < 1 || np > ON_CONSOLE_PADS || end - q < (int)(cnt * (4 + 5 * np))) break;
        if (n->host) {
            int s = find_slot(n, from);
            if (s != origin) break; /* a client only speaks for itself */
        } else if (!on_addr_eq(from, n->addr[0])) break;
        for (unsigned i = 0; i < cnt; i++) {
            uint32_t f = g32(&q);
            OnPad pads[ON_CONSOLE_PADS] = {{{0}, 0}};
            for (unsigned j = 0; j < np; j++) {
                memcpy(pads[j].d, q, 4), q += 4;
                pads[j].extra = (uint8_t)g8(&q);
            }
            in_store(n, origin, f, pads);
        }
        if (n->host) { /* relay to the other clients, as received */
            uint8_t b[512];
            if (len <= (int)sizeof b) { memcpy(b, d, len); relay(n, b, len, origin); }
        }
        break;
    }
    case T_STATE: {
        if (n->state != ON_RACE || end - q < 7) break;
        uint16_t rid = (uint16_t)g16(&q);
        uint32_t f = g32(&q);
        unsigned kart = g8(&q), l = g8(&q);
        int origin = hslot;
        if (rid != n->race_id || origin >= ON_MAX_SLOTS || origin == n->slot || l > ON_STATE_MAX || end - q < (int)l) break;
        if (n->host ? find_slot(n, from) != origin : !on_addr_eq(from, n->addr[0])) break;
        /* a console reports its own karts only; the karts past the players' are the computer's, the host's to report */
        if (kart >= ON_MAX_KARTS || on_reporter(n, (int)kart) != origin) break;
        if (!n->st[kart].fresh || f >= n->st[kart].frame) {
            n->st[kart].frame = f, n->st[kart].n = (uint8_t)l, n->st[kart].fresh = true;
            memcpy(n->st[kart].d, q, l);
        }
        if (n->host) { uint8_t b[160]; if (len <= (int)sizeof b) { memcpy(b, d, len); relay(n, b, len, origin); } }
        break;
    }
    case T_BUNDLE: /* several of the host's at once */
        if (n->host || !on_addr_eq(from, n->addr[0])) break;
        while (end - q >= 2) {
            const int l = (int)g16(&q);
            if (l < HDR || end - q < l) break;
            if (q[4] == T_INPUT || q[4] == T_STATE) on_packet(n, from, q, l);
            q += l;
        }
        break;
    case T_PING: {
        if (end - q < 10) break;
        uint64_t t0 = g64(&q);
        unsigned rtt = g16(&q);
        if (n->host) {
            int s = find_slot(n, from);
            if (s > 0) n->pl[s].ping_ms = (uint16_t)rtt;
        }
        uint8_t b[32], *p = begin(n, b, T_PONG);
        p64(&p, t0), p64(&p, t);
        send_to(n, from, b, p);
        break;
    }
    case T_PONG: {
        if (n->host || end - q < 16 || !on_addr_eq(from, n->addr[0])) break;
        uint64_t t0 = g64(&q), t1 = g64(&q);
        if (t < t0) break;
        int64_t rtt = (int64_t)(t - t0);
        clock_sample(n, (int64_t)t1 + rtt / 2 - (int64_t)t, rtt);
        break;
    }
    case T_OUT: {
        int s = n->host ? find_slot(n, from) : -1;
        if (s > 0 && end - q >= 6 && (n->state == ON_RACE || n->state == ON_LOADING) && g16(&q) == n->race_id) {
            bool was = on_gone(n, s);
            set_gone(n, s, g32(&q));
            if (!was) send_gone(n);
        }
        break;
    }
    case T_GONE: {
        if (n->host || !on_addr_eq(from, n->addr[0]) || end - q < 4 + 4 * ON_MAX_SLOTS || !on_in_race(n) || g16(&q) != n->race_id) break;
        unsigned mask = g16(&q);
        for (int s = 0; s < ON_MAX_SLOTS; s++) {
            uint32_t f = g32(&q);
            if (mask >> s & 1) set_gone(n, s, f);
        }
        break;
    }
    case T_END:
        if (!n->host && on_addr_eq(from, n->addr[0]) && end - q >= 2 && g16(&q) == n->race_id && n->state == ON_RACE) n->ended = true;
        break;
    case T_LEAVE:
        if (n->host) {
            int s = find_slot(n, from);
            if (s > 0) {
                if (n->state == ON_RACE || n->state == ON_LOADING) set_gone(n, s, n->in_any[s] ? n->in_top[s] + 1 : 0);
                n->pl[s].used = false; n->pl[s].ready = false;
                if (n->state == ON_LOBBY_HOST) settle(n);
                lobby_changed(n);
            }
        } else if (on_addr_eq(from, n->addr[0])) fail(n, ON_REJ_KICKED);
        break;
    default: break;
    }
}

/* ---- timers ---- */
void on_poll(OnNode *n) {
    uint64_t t = now(n);
    if (n->state == ON_JOINING) {
        if (t - n->t_start > 6000000000ull) { fail(n, ON_REJ_TIMEOUT); return; }
        if (!n->t_join || t - n->t_join >= JOIN_MS * 1000000ull) {
            uint8_t b[48], *p = begin(n, b, T_JOIN);
            pn(&p, n->name, ON_NAME), p32(&p, n->fp);
            send_to(n, n->addr[0], b, p);
            n->t_join = t;
        }
        return;
    }
    if (n->state == ON_IDLE || n->state == ON_FAILED) return;
    bool racing = n->state == ON_LOADING || n->state == ON_RACE;
    uint64_t silence = racing ? SILENCE_RACE_NS : SILENCE_LOBBY_NS;
    if (n->host) {
        for (int s = 1; s < ON_MAX_SLOTS; s++)
            if (n->pl[s].used && t - n->last_heard[s] > silence) {
                if (racing) set_gone(n, s, n->in_any[s] ? n->in_top[s] + 1 : 0);
                n->pl[s].used = n->pl[s].ready = false;
                if (n->state == ON_LOBBY_HOST) settle(n); /* (in a race the seats stay as it started: on_end_race) */
                lobby_changed(n);
            }
        on_flush(n);
        if ((n->state == ON_RACE || n->state == ON_LOADING) && n->gone && (!n->t_gone || t - n->t_gone >= RESEND_MS * 1000000ull)) {
            send_gone(n), n->t_gone = t;
            if (on_gone(n, 0) && n->mine_any) send_input(n, 0, n->mine, n->mine_top, -1); /* (my last inputs: nothing later carries them) */
        }
        if (n->state == ON_RACE && on_gone(n, 0)) { /* my game has left: the hub until the last of the others is out */
            bool left = false;
            for (int s = 1; s < ON_MAX_SLOTS; s++)
                if (n->pl[s].used && (n->rused >> s & 1) && !on_gone(n, s)) left = true;
            if (!left) on_end_race(n);
        }
        if (n->t_ended && t - n->t_ended > 2000000000ull) n->t_ended = 0; /* (one that missed all of them hears the lobby: on_host_over) */
        if (n->state == ON_LOBBY_HOST && n->t_ended && t - n->t_end_sent >= RESEND_MS * 1000000ull) send_end(n);
        if (n->state == ON_LOBBY_HOST && (!n->t_lobby || t - n->t_lobby >= LOBBY_MS * 1000000ull)) send_lobby(n, -1), n->t_lobby = t;
        if (n->state == ON_LOADING) {
            if (t - n->t_resend >= RESEND_MS * 1000000ull) {
                n->t_resend = t;
                for (int s = 1; s < ON_MAX_SLOTS; s++)
                    if (n->pl[s].used && !n->started_ack[s]) send_start(n, s);
            }
            bool all = true;
            for (int s = 0; s < ON_MAX_SLOTS; s++)
                if (n->pl[s].used && !n->loaded[s]) all = false;
            if (all && !n->got_go) { /* everyone is waiting: the race starts 1.5 s from now (the clocks are within a few ms) */
                n->go_host_ns = t + 1500000000ull, n->got_go = true, n->state = ON_RACE;
                n->t_start = 0;
            }
        }
        if (n->state == ON_RACE && n->got_go) { /* GO until every client confirmed (the first input also does) */
            for (int s = 1; s < ON_MAX_SLOTS; s++) {
                if (!n->pl[s].used || n->peer_acked[s]) continue;
                if (n->in_any[s]) { n->peer_acked[s] = 1; continue; }
                if (!n->t_start || t - n->t_start >= RESEND_MS * 1000000ull) {
                    uint8_t b[32], *p = begin(n, b, T_GO);
                    p16(&p, n->race_id), p64(&p, n->go_host_ns);
                    send_to(n, n->addr[s], b, p);
                    n->t_start = t;
                }
            }
        }
    } else {
        if (n->state != ON_IDLE && t - n->last_heard[0] > silence) { fail(n, ON_REJ_TIMEOUT); return; }
        if (n->state == ON_LOBBY_CLIENT && n->race_live && (!n->t_gone || t - n->t_gone >= RESEND_MS * 1000000ull)) {
            uint8_t b[32], *p = begin(n, b, T_OUT);
            p16(&p, n->race_id), p32(&p, n->my_from);
            send_to(n, n->addr[0], b, p);
            if (n->mine_any) send_input(n, n->slot, n->mine, n->mine_top, -1);
            n->t_gone = t;
        }
        if (n->state == ON_LOBBY_CLIENT && n->sel_pending && (!n->t_lobby || t - n->t_lobby >= 100000000ull)) {
            const OnPlayer *q = &n->pl[n->slot];
            uint8_t b[HDR + 2 + KARTS_BYTES], *p = begin(n, b, T_SEL);
            p8(&p, n->sel_seq[n->slot]), p8(&p, q->ready), p_karts(&p, q);
            send_to(n, n->addr[0], b, p);
            n->t_lobby = t;
        }
        if (n->state == ON_LOADING && n->loaded[n->slot] && !n->got_go && (!n->t_start || t - n->t_start >= RESEND_MS * 1000000ull)) {
            uint8_t b[16], *p = begin(n, b, T_READY);
            p16(&p, n->race_id);
            send_to(n, n->addr[0], b, p);
            n->t_start = t;
        }
        if (!n->t_ping || t - n->t_ping >= (n->offset_ok ? PING_MS : 100) * 1000000ull) {
            uint8_t b[32], *p = begin(n, b, T_PING);
            p64(&p, t), p16(&p, (unsigned)(n->rtt_ns_best / 1000000ull));
            send_to(n, n->addr[0], b, p);
            n->t_ping = t;
        }
    }
}

/* The race is over on this console (it left the race scene): back to the lobby, everyone not ready. */
void on_end_race(OnNode *n) {
    if (n->state != ON_LOADING && n->state != ON_RACE) return;
    if (!n->host) { /* the host may be the hub for others still racing: it must hear that I am out */
        n->race_live = true, n->t_gone = 0;
        n->my_from = n->mine_any ? n->mine_top + 1 : 0;
    }
    n->state = n->host ? ON_LOBBY_HOST : ON_LOBBY_CLIENT;
    n->got_go = false, n->go_host_ns = 0, n->t_lobby = 0;
    for (int s = 0; s < ON_MAX_SLOTS; s++) n->pl[s].ready = false;
    n->nbun = 0;
    if (n->host) settle(n), n->lobby_ver++;
    else n->last_heard[0] = n->io.now_ns(n->io.user);
}

void on_quit_race(OnNode *n) {
    if (!on_in_race(n)) return;
    if (!n->host) { on_end_race(n); return; }
    set_gone(n, 0, n->mine_any ? n->mine_top + 1 : 0);
    n->pl[0].ready = false;
    send_gone(n);
}
