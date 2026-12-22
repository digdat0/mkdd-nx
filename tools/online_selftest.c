/* Self test of the online protocol core (runtime/online_core.c) with simulated loss, latency and jitter,
 * in virtual time (deterministic, runs in a second). No game, no sockets.
 *   build + run: tools/online_selftest.sh   (needs gcc: the UCRT64 or devkitPro one both work) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/online.h"

typedef struct { uint64_t at; int to; OnAddr from; int len; uint8_t d[1400]; } Pkt;
#define QMAX 16384
#define NODES 17 /* sixteen consoles, and one more to be turned away */
static Pkt q[QMAX];
static int nq, nn = 3; /* nn: the consoles of the test in hand */
static uint64_t g_now = 1000000000ull;
static double g_loss = 0;
static uint64_t g_lat_ms = 5, g_jit_ms = 0;
static OnNode node[NODES];
static uint32_t rng = 12345;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }

typedef struct { int idx; } Ctx;
static Ctx ctx[NODES] = {{0}, {1}, {2}, {3}, {4}, {5}, {6}, {7}, {8}, {9}, {10}, {11}, {12}, {13}, {14}, {15}, {16}};

static bool g_two_addr; /* the host's answers also arrive from a second address */
static int g_alien = -1; /* this node runs another online version: what it sends and gets looks so to the other end */
static int64_t skew_of(int i) { return i == 0 ? 0 : (i & 1 ? 1 : -1) * (int64_t)i * 617283945ll; } /* each console's own clock offset */
static uint64_t now_of(void *u) { return (uint64_t)((int64_t)g_now + skew_of(((Ctx *)u)->idx)); }
static void enqueue(int to, int from, const void *d, int len) {
    if ((double)(rnd() % 10000) / 10000.0 < g_loss) return;
    if (nq >= QMAX || len > (int)sizeof q[0].d) { fprintf(stderr, "queue full (%d, %d bytes)\n", nq, len); exit(2); }
    Pkt *p = &q[nq++];
    p->at = g_now + (g_lat_ms + (g_jit_ms ? rnd() % (g_jit_ms + 1) : 0)) * 1000000ull;
    p->to = to, p->from = (OnAddr){(uint32_t)from + 1, ON_PORT}, p->len = len;
    memcpy(p->d, d, len);
    if (g_two_addr && from == 0 && nq < QMAX) q[nq] = *p, q[nq].from.ip = 100, nq++;
}
static void send_cb(void *u, OnAddr to, const void *d, int len) {
    int from = ((Ctx *)u)->idx;
    if (to.ip == 0xFFFFFFFFu) { for (int i = 0; i < nn; i++) if (i != from) enqueue(i, from, d, len); }
    else if (to.ip >= 1 && to.ip <= (uint32_t)nn && (int)to.ip - 1 != from) enqueue((int)to.ip - 1, from, d, len);
}
static void deliver(void) {
    for (int i = 0; i < nq;) {
        if (q[i].at <= g_now) {
            Pkt p = q[i];
            q[i] = q[--nq];
            if (p.to == g_alien || (int)p.from.ip - 1 == g_alien) p.d[3] = ON_VERSION + 1;
            on_packet(&node[p.to], p.from, p.d, p.len);
        } else i++;
    }
    for (int i = 0; i < nn; i++) if (node[i].host) on_flush(&node[i]); /* (the net thread: after each round of receiving) */
}
static void step_ms(int ms, bool poll) {
    for (int i = 0; i < ms; i++) {
        g_now += 1000000ull;
        deliver();
        if (poll && g_now / 1000000ull % 16 == 0) for (int k = 0; k < nn; k++) on_poll(&node[k]);
    }
}
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void setup(int consoles, uint32_t fp_odd_one, int odd) {
    nq = 0, nn = consoles;
    for (int i = 0; i < nn; i++) {
        char nm[ON_NAME];
        snprintf(nm, sizeof nm, i ? "guest%d" : "host", i);
        on_init(&node[i], (OnIO){send_cb, now_of, &ctx[i]}, nm, i == odd ? fp_odd_one : 0xABCDu);
    }
}

/* What each console brings: `layout`, a string per console of its karts' controller counts ("11": two karts, one each; "2": one kart, two riders) */
static void choose(int k, const char *lay, bool ready) {
    OnKart c[ON_CONSOLE_PADS] = {{0}};
    int nk = (int)strlen(lay);
    for (int i = 0; i < nk; i++) c[i] = (OnKart){(uint8_t)(lay[i] - '0'), {(uint8_t)(k * 2 + i), (uint8_t)(k * 2 + i + 1)}, (uint8_t)(k + i), 0};
    on_select(&node[k], c, nk, ready);
}

static void check_lobby(const char *const *lay, const char *what) {
    int karts = 0;
    for (int i = 0; i < nn; i++) karts += (int)strlen(lay[i]);
    for (int k = 0; k < nn; k++) {
        const OnNode *n = &node[k];
        OnSeat seat[ON_MAX_KARTS];
        int got = on_karts(n, seat);
        CHECK(on_count(n) == nn && got == karts, "%s: node %d sees %d consoles %d karts (wanted %d, %d)", what, k, on_count(n), got, nn, karts);
        for (int i = 0; i < nn; i++) {
            const OnPlayer *p = &n->pl[node[i].slot];
            CHECK(p->nk == (int)strlen(lay[i]), "%s: node %d sees console %d with %d karts", what, k, i, p->nk);
            for (int j = 0; j < p->nk && j < (int)strlen(lay[i]); j++)
                CHECK(p->k[j].pads == lay[i][j] - '0' && p->k[j].driver[0] == i * 2 + j && p->k[j].kart == i + j, "%s: node %d, console %d kart %d: %d pads driver %d kart %d",
                      what, k, i, j, p->k[j].pads, p->k[j].driver[0], p->k[j].kart);
        }
    }
}

static void lobby_test(const char *const *lay, int consoles, double loss, uint64_t lat, uint64_t jit) {
    printf("lobby: %d consoles, loss %.0f%% latency %llu+%llu ms\n", consoles, loss * 100, (unsigned long long)lat, (unsigned long long)jit);
    g_loss = loss, g_lat_ms = lat, g_jit_ms = jit;
    setup(consoles, 0, -1);
    on_host(&node[0]);
    g_two_addr = true;
    on_find(&node[1]);
    step_ms(400, true);
    for (int tries = 0; tries < 10 && !node[1].nfound; tries++) on_find(&node[1]), step_ms(300, true);
    CHECK(node[1].nfound == 1 && !strcmp(node[1].found[0].name, "host"), "discovery found %d hosts", node[1].nfound);
    g_two_addr = false;
    on_join(&node[1], (OnAddr){1, ON_PORT});
    for (int k = 2; k < nn; k++) on_join(&node[k], (OnAddr){1, ON_PORT});
    step_ms(3000, true);
    for (int k = 1; k < nn; k++) CHECK(node[k].state == ON_LOBBY_CLIENT && node[k].slot > 0, "node %d joined: %s slot %d", k, on_state_name(node[k].state), node[k].slot);
    for (int a = 1; a < nn; a++)
        for (int b = a + 1; b < nn; b++) CHECK(node[a].slot != node[b].slot, "nodes %d and %d share slot %d", a, b, node[a].slot);
    for (int k = 0; k < nn; k++) choose(k, lay[k], k != nn - 1);
    uint8_t cfg[ON_CFG] = {2, 0, 5};
    on_set_cfg(&node[0], cfg);
    step_ms(3000, true);
    check_lobby(lay, "lobby");
    for (int k = 0; k < nn; k++) CHECK(node[k].cfg[0] == 2 && node[k].cfg[2] == 5, "node %d cfg", k);
    CHECK(!on_all_ready(&node[0]), "not all ready yet");
    choose(nn - 1, lay[nn - 1], true);
    step_ms(2000, true);
    CHECK(on_all_ready(&node[0]), "all ready");
}

static void expect_pad(OnPad *p, int console, int j, int f) {
    p->d[0] = (uint8_t)(console * 50 + f), p->d[1] = (uint8_t)(f >> 2), p->d[2] = (uint8_t)(f * 3), p->d[3] = (uint8_t)(j + 7), p->extra = (uint8_t)(console << 2 | j);
}

static void race_test(const char *const *lay, int consoles, double loss, uint64_t lat, uint64_t jit, int delay, bool expect_all_exact) {
    printf("race: %d consoles, loss %.0f%% latency %llu+%llu ms, input delay %d frames\n", consoles, loss * 100, (unsigned long long)lat, (unsigned long long)jit, delay);
    lobby_test(lay, consoles, loss, lat, jit);
    CHECK(on_host_start(&node[0]), "host starts");
    step_ms(1500, true);
    for (int k = 1; k < nn; k++) CHECK(node[k].state == ON_LOADING, "node %d loading: %s", k, on_state_name(node[k].state));
    check_lobby(lay, "at the start");
    for (int k = 0; k < nn; k++) on_loaded(&node[k]);
    step_ms(2500, true);
    for (int k = 0; k < nn; k++) CHECK(node[k].state == ON_RACE && on_go(&node[k]), "node %d: race (%s)", k, on_state_name(node[k].state));
    /* clocks: every console's race frame, from its own skewed clock, within one frame of the host's */
    int64_t f0 = on_race_frame(&node[0], now_of(&ctx[0]), NULL);
    for (int k = 1; k < nn; k++) {
        int64_t f = on_race_frame(&node[k], now_of(&ctx[k]), NULL);
        CHECK(f0 < 0 || (f - f0 >= -1 && f - f0 <= 1) || f < 0, "node %d race frame %lld vs host %lld (offset est %lld ms, truth %lld ms)", k, (long long)f, (long long)f0,
              (long long)(node[k].offset_ns / 1000000), (long long)(-skew_of(k) / 1000000));
    }
    /* 900 race frames: each console sends its controllers labelled f+delay, reports its karts, and reads everyone's */
    OnSeat seat[ON_MAX_KARTS];
    int karts = on_karts(&node[0], seat);
    int exact = 0, guessed = 0, missing = 0, wrong = 0, states_seen = 0;
    for (int f = 0; f < 900; f++) {
        for (int k = 0; k < nn; k++) {
            OnPad pads[ON_CONSOLE_PADS] = {0};
            for (int j = 0; j < on_pads(&node[k].pl[node[k].slot]); j++) expect_pad(&pads[j], k, j, f);
            on_input_local(&node[k], (uint32_t)(f + delay), pads);
            for (int c = 0; f % 2 == 0 && c < karts; c++)
                if (seat[c].console == node[k].slot) { uint8_t st[24]; memset(st, c, sizeof st); on_state_local(&node[k], c, (uint32_t)f, st, sizeof st); }
        }
        step_ms(16, true); step_ms(1, false);
        for (int k = 0; k < nn; k++) {
            for (int o = 0; o < nn && f >= delay; o++) {
                OnInput in; bool ex;
                if (!on_input_get(&node[k], node[o].slot, (uint32_t)f, &in, &ex)) { missing++; continue; }
                if (!ex) { guessed++; continue; }
                exact++;
                for (int j = 0; j < on_pads(&node[o].pl[node[o].slot]); j++) {
                    OnPad want;
                    expect_pad(&want, o, j, f - delay);
                    if (memcmp(&in.p[j], &want, sizeof want)) wrong++;
                }
            }
            for (int c = 0; c < karts; c++) {
                uint32_t sf; uint8_t st[ON_STATE_MAX]; int sl;
                if (on_state_get(&node[k], c, &sf, st, &sl)) { states_seen++; if (sl != 24 || st[0] != c || seat[c].console == node[k].slot) wrong++; }
            }
        }
    }
    int total = exact + guessed + missing;
    printf("  inputs: %d exact, %d guessed, %d missing of %d (%.2f%% exact), wrong %d, kart reports received %d\n", exact, guessed, missing, total, 100.0 * exact / total, wrong, states_seen);
    CHECK(wrong == 0, "wrong input or kart data");
    CHECK(missing == 0, "missing %d", missing);
    CHECK(states_seen > 300 * karts * (nn - 1) / 2, "kart reports received %d", states_seen);
    if (expect_all_exact) CHECK(guessed == 0, "%d guessed with a perfect link", guessed);
    else CHECK(100.0 * exact / total > 97.0, "exact only %.2f%%", 100.0 * exact / total);
}

/* A rematch: the race ends on every console, everyone readies again, the host starts another (2026-12-11: GO was never resent in the second race, the
 * first race's acknowledgements still stood, and the clients waited for it for good) */
static void rematch_test(const char *const *lay, int consoles, double loss, uint64_t lat, uint64_t jit, int delay) {
    printf("rematch: %d consoles, loss %.0f%% latency %llu+%llu ms\n", consoles, loss * 100, (unsigned long long)lat, (unsigned long long)jit);
    lobby_test(lay, consoles, loss, lat, jit);
    for (int round = 0; round < 3; round++) {
        CHECK(on_host_start(&node[0]), "round %d: host starts", round);
        step_ms(1500, true);
        for (int k = 0; k < nn; k++) on_loaded(&node[k]);
        step_ms(2500, true);
        for (int k = 0; k < nn; k++) CHECK(node[k].state == ON_RACE && on_go(&node[k]), "round %d: node %d in the race (%s)", round, k, on_state_name(node[k].state));
        OnSeat seat[ON_MAX_KARTS];
        int karts = on_karts(&node[0], seat);
        for (int k = 0; k < nn; k++) /* nothing of the race before: a report left unread there would be compared in this one */
            for (int c = 0; c < karts; c++) { uint32_t sf; int sl; uint8_t st[ON_STATE_MAX]; CHECK(!on_state_get(&node[k], c, &sf, st, &sl), "round %d: node %d still holds kart %d's report of frame %u from before", round, k, c, sf); }
        int exact = 0, other = 0;
        for (int f = 0; f < 120; f++) {
            for (int k = 0; k < nn; k++) { OnPad pads[ON_CONSOLE_PADS] = {{{(uint8_t)f}, 0}}; on_input_local(&node[k], (uint32_t)(f + delay), pads); }
            step_ms(16, true); step_ms(1, false);
            for (int k = 0; k < nn; k++)
                for (int s = 0; s < nn && f >= delay; s++) { OnInput in; bool ex; if (on_input_get(&node[k], s, (uint32_t)f, &in, &ex) && ex) exact++; else other++; }
        }
        CHECK(loss > 0 ? other * 20 < exact : other == 0, "round %d: %d inputs missing or guessed (%d exact)", round, other, exact);
        for (int c = 0; c < karts; c++) { uint8_t st[24] = {(uint8_t)c}; for (int k = 0; k < nn; k++) if (node[k].slot == seat[c].console) on_state_local(&node[k], c, 100000, st, sizeof st); } /* (a last report, never read) */
        step_ms(200, true);
        for (int k = 0; k < nn; k++) on_end_race(&node[k]);
        for (int k = 0; k < nn; k++) CHECK(node[k].state == ON_LOBBY_HOST || node[k].state == ON_LOBBY_CLIENT, "round %d: node %d back in the lobby", round, k);
        for (int k = 0; k < nn; k++) choose(k, lay[k], true);
        step_ms(2000, true);
        CHECK(on_all_ready(&node[0]), "round %d: ready again", round);
    }
}

/* The race holds eight karts: a console that would bring more is cut down, one more console than that is turned away */
static void full_test(void) {
    printf("full: eight karts\n");
    g_loss = 0, g_lat_ms = 3, g_jit_ms = 0;
    setup(9, 0, -1);
    on_host(&node[0]);
    choose(0, "1111", true);
    for (int k = 1; k < 3; k++) on_join(&node[k], (OnAddr){1, ON_PORT}), step_ms(400, true);
    choose(1, "111", true);
    step_ms(800, true);
    choose(2, "111", true); /* four + three karts taken: one left */
    step_ms(800, true);
    OnSeat seat[ON_MAX_KARTS];
    for (int k = 0; k < 3; k++) CHECK(on_karts(&node[k], seat) == 8 && node[k].pl[node[2].slot].nk == 1, "node %d: %d karts, the last console brings %d", k, on_karts(&node[k], seat), node[k].pl[node[2].slot].nk);
    CHECK(seat[7].console == node[2].slot && seat[7].local == 0 && seat[4].console == node[1].slot && seat[4].local == 0 && seat[6].pad0 == 2, "seats out of order");
    on_join(&node[3], (OnAddr){1, ON_PORT});
    step_ms(800, true);
    CHECK(node[3].state == ON_LOBBY_CLIENT && node[0].pl[node[3].slot].ride == ON_RIDE(0, 0), "a console past the eighth kart gets a free seat: %s, ride %d", on_state_name(node[3].state), node[0].pl[node[3].slot].ride);
    on_leave(&node[3]);
    choose(0, "22", true), choose(1, "22", true); /* (two free places: the third console keeps one kart) */
    step_ms(800, true);
    choose(2, "22", true);
    step_ms(800, true);
    CHECK(on_karts(&node[0], seat) == 6, "six karts of two: %d", on_karts(&node[0], seat));
    on_join(&node[3], (OnAddr){1, ON_PORT}), step_ms(800, true), choose(3, "22", true), step_ms(800, true);
    CHECK(on_karts(&node[0], seat) == 8 && on_people(&node[0]) == 16, "sixteen people: %d karts, %d people", on_karts(&node[0], seat), on_people(&node[0]));
    on_join(&node[4], (OnAddr){1, ON_PORT});
    step_ms(800, true);
    CHECK(node[4].state == ON_FAILED && node[4].reason == ON_REJ_FULL, "a seventeenth player: %s (%s)", on_state_name(node[4].state), on_reason_name(node[4].reason));
}

/* ---- two consoles in one kart ---- */
/* every node agrees with the host on who sits where; every kart is one console's or shared by two, and nobody sits twice */
static void same_seats(const char *what) {
    OnSeat a[ON_MAX_KARTS], b[ON_MAX_KARTS];
    const int na = on_karts(&node[0], a);
    int people = 0;
    unsigned in = 0;
    for (int k = 0; k < na; k++) {
        people += a[k].pads;
        in |= 1u << a[k].rcon[0];
        if (a[k].pads == 2) { CHECK(!on_shared(&a[k]) || !(in >> a[k].rcon[1] & 1), "%s: console %d sits twice", what, a[k].rcon[1]); in |= 1u << a[k].rcon[1]; }
    }
    CHECK(people == on_people(&node[0]), "%s: %d people in %d karts, the lobby has %d", what, people, na, on_people(&node[0]));
    for (int s = 0; s < ON_MAX_SLOTS; s++) CHECK(!node[0].pl[s].used || (in >> s & 1), "%s: console %d has no seat", what, s);
    for (int k = 1; k < nn; k++) {
        if (node[k].state != ON_LOBBY_CLIENT && node[k].state != ON_LOADING && node[k].state != ON_RACE) continue;
        const int nb = on_karts(&node[k], b);
        CHECK(na == nb && !memcmp(a, b, sizeof a[0] * (size_t)na), "%s: node %d sees other seats (%d karts, the host %d)", what, k, nb, na);
        for (int i = 0; i < na && i < nb; i++) {
            const OnKart x = on_seat_kart(&node[0], &a[i]), y = on_seat_kart(&node[k], &b[i]);
            CHECK(!memcmp(&x, &y, sizeof x), "%s: node %d sees kart %d with other drivers", what, k, i);
        }
    }
}
static int slot_node(int slot) { for (int k = 0; k < nn; k++) if (node[k].slot == slot) return k; return -1; }

/* sixteen consoles: eight bring karts, the next eight find them taken and sit down in them */
static void sixteen_lobby(void) {
    g_loss = 0, g_lat_ms = 4, g_jit_ms = 0;
    setup(16, 0, -1);
    on_host(&node[0]);
    for (int k = 1; k < 16; k++) on_join(&node[k], (OnAddr){1, ON_PORT}), step_ms(300, true), choose(k, "1", true);
    choose(0, "1", true);
    step_ms(1000, true);
    OnSeat seat[ON_MAX_KARTS];
    CHECK(on_count(&node[0]) == 16 && on_karts(&node[0], seat) == 8 && on_people(&node[0]) == 16, "sixteen: %d consoles, %d karts, %d people", on_count(&node[0]), on_karts(&node[0], seat), on_people(&node[0]));
    for (int k = 0; k < 8; k++) CHECK(on_shared(&seat[k]), "sixteen: kart %d is not shared", k);
    same_seats("sixteen");
    CHECK(on_all_ready(&node[0]), "sixteen: all ready");
}
static void ride_lobby_test(void) {
    printf("sharing a kart: the lobby\n");
    g_loss = 0, g_lat_ms = 4, g_jit_ms = 0;
    setup(4, 0, -1);
    on_host(&node[0]);
    for (int k = 1; k < 4; k++) on_join(&node[k], (OnAddr){1, ON_PORT}), step_ms(300, true);
    for (int k = 0; k < 4; k++) choose(k, "1", true);
    step_ms(600, true);
    OnSeat seat[ON_MAX_KARTS];
    /* node 1 rides with the host: both drivers are in the kart, each console's own choice */
    CHECK(on_ride(&node[1], ON_RIDE(0, 0)), "a free seat is refused");
    step_ms(600, true);
    CHECK(on_karts(&node[0], seat) == 3 && on_shared(&seat[0]) && seat[0].rcon[1] == node[1].slot, "riding: %d karts", on_karts(&node[0], seat));
    { const OnKart k = on_seat_kart(&node[0], &seat[0]); CHECK(k.driver[0] == 0 && k.driver[1] == 2 && k.pads == 2, "drivers %d %d", k.driver[0], k.driver[1]); }
    CHECK(!on_all_ready(&node[0]), "changing seats keeps READY");
    same_seats("riding");
    choose(1, "1", true), step_ms(400, true); /* (its choice again: the seat stays) */
    CHECK(node[0].pl[node[1].slot].ride == ON_RIDE(0, 0) && node[0].pl[node[1].slot].ready, "the seat is lost with a new choice");
    CHECK(!on_ride(&node[2], ON_RIDE(0, 0)), "a taken seat is given");
    CHECK(!on_ride(&node[2], ON_RIDE(node[1].slot, 0)), "a seat in the kart of someone who has none");
    /* two at the same moment for one seat: the host gives it to one, the other keeps a kart */
    on_ride(&node[1], 0), step_ms(400, true);
    on_ride(&node[1], ON_RIDE(node[3].slot, 0)), on_ride(&node[2], ON_RIDE(node[3].slot, 0));
    step_ms(600, true);
    CHECK((node[0].pl[node[1].slot].ride != 0) != (node[0].pl[node[2].slot].ride != 0) && on_karts(&node[0], seat) == 3, "two for one seat: rides %d %d", node[0].pl[node[1].slot].ride, node[0].pl[node[2].slot].ride);
    same_seats("two for one seat");
    /* the owner brings a second player into the kart: the rider has a kart again */
    choose(3, "2", true), step_ms(600, true);
    CHECK(on_karts(&node[0], seat) == 4, "the seat went to the owner's own: %d karts", on_karts(&node[0], seat));
    same_seats("seat gone");
    /* the owner leaves the lobby, and the owner sits down elsewhere */
    choose(3, "1", true), step_ms(400, true);
    on_ride(&node[1], ON_RIDE(node[3].slot, 0)), step_ms(400, true);
    on_leave(&node[3]), step_ms(600, true);
    CHECK(on_karts(&node[0], seat) == 3 && !node[0].pl[node[1].slot].ride, "the owner left: %d karts", on_karts(&node[0], seat));
    same_seats("owner left");
    on_ride(&node[1], ON_RIDE(0, 0)), step_ms(400, true);
    on_ride(&node[0], ON_RIDE(node[2].slot, 0)), step_ms(400, true);
    CHECK(on_karts(&node[0], seat) == 2 && node[0].pl[0].ride && !node[0].pl[node[1].slot].ride, "the host rides: %d karts", on_karts(&node[0], seat));
    same_seats("the host rides");
}
/* eight karts of two consoles, then everybody changes their mind at random for a while: the seats must always add up */
static void ride_full_test(double loss) {
    printf("sharing karts: sixteen consoles, loss %.0f%%\n", loss * 100);
    sixteen_lobby();
    nn = 17, on_init(&node[16], (OnIO){send_cb, now_of, &ctx[16]}, "late", 0xABCDu), on_join(&node[16], (OnAddr){1, ON_PORT}), step_ms(800, true);
    CHECK(node[16].state == ON_FAILED && node[16].reason == ON_REJ_FULL, "a seventeenth console: %s", on_state_name(node[16].state));
    nn = 16;
    static const char *const LAY[5] = {"1", "11", "2", "12", "1111"};
    g_loss = loss;
    for (int i = 0; i < 400; i++) {
        const int k = (int)(rnd() % 16);
        if (rnd() % 2) on_ride(&node[k], rnd() % 4 ? ON_RIDE(rnd() % 16, rnd() % 2) : 0);
        else choose(k, LAY[rnd() % 5], rnd() % 2);
        if (i % 40 != 39) { step_ms((int)(rnd() % 60), true); continue; }
        g_loss = 0, step_ms(1500, true), g_loss = loss;
        OnSeat seat[ON_MAX_KARTS];
        CHECK(on_karts(&node[0], seat) <= 8 && on_people(&node[0]) <= 16, "round %d: %d karts, %d people", i, on_karts(&node[0], seat), on_people(&node[0]));
        same_seats("shuffle");
    }
    g_loss = 0;
}
/* a race of shared karts: every rider's input reaches every console, the owner reports the kart; at frame 200 one owner leaves and the
 * player left in the kart reports it from then on; back in the lobby that player has a kart */
static void ride_race_test(double loss, uint64_t lat, uint64_t jit) {
    printf("sharing karts: a race of sixteen, loss %.0f%%\n", loss * 100);
    sixteen_lobby();
    g_loss = loss, g_lat_ms = lat, g_jit_ms = jit;
    const int delay = 6;
    CHECK(on_host_start(&node[0]), "ride race: host starts");
    step_ms(2500, true);
    same_seats("at the start");
    for (int k = 0; k < nn; k++) on_loaded(&node[k]);
    step_ms(2500, true);
    const OnSeat gone = node[0].rseat[3];
    const int quitter = slot_node(gone.console);
    const uint64_t tx0 = node[0].tx;
    int exact = 0, other = 0, wrong = 0, late_reports = 0;
    for (int f = 0; f < 400; f++) {
        if (f == 200) on_quit_race(&node[quitter]);
        for (int k = 0; k < nn; k++) {
            if (!on_in_race(&node[k])) continue;
            OnPad pads[ON_CONSOLE_PADS] = {0};
            expect_pad(&pads[0], node[k].slot, 0, f);
            on_input_local(&node[k], (uint32_t)(f + delay), pads);
            for (int c = 0; c < node[k].rnk; c++)
                if (on_reporter(&node[k], c) == node[k].slot) { uint8_t st[24]; memset(st, node[k].slot, sizeof st); on_state_local(&node[k], c, (uint32_t)f, st, sizeof st); }
        }
        step_ms(16, true); step_ms(1, false);
        for (int k = 0; k < nn; k++) {
            if (!on_in_race(&node[k])) continue;
            for (int c = 0; c < node[k].rnk; c++) {
                const OnSeat *s = &node[k].rseat[c];
                for (int r = 0; r < s->pads && f >= delay; r++) {
                    if (s->rcon[r] == gone.console && f >= 200) continue;
                    OnInput in; bool ex; OnPad want;
                    expect_pad(&want, s->rcon[r], 0, f - delay);
                    if (!on_input_get(&node[k], s->rcon[r], (uint32_t)f, &in, &ex) || !ex) { other++; continue; }
                    exact++;
                    if (memcmp(&in.p[s->rpad[r]], &want, sizeof want)) wrong++;
                }
                uint32_t sf; uint8_t st[ON_STATE_MAX]; int sl;
                while (on_state_get(&node[k], c, &sf, st, &sl)) if (c == 3 && f > 260) { if (st[0] == gone.rcon[1]) late_reports++; else wrong++; }
            }
        }
    }
    printf("  inputs: %d exact, %d not, %d wrong; the host sent %.0f datagrams a second\n", exact, other, wrong, (double)(node[0].tx - tx0) / (400 * 17 / 1000.0));
    CHECK(wrong == 0, "ride race: %d wrong", wrong);
    CHECK(loss > 0 ? other * 33 < exact : other == 0, "ride race: %d inputs not there", other);
    CHECK(late_reports > 1000, "ride race: the player left in the kart reported it %d times", late_reports);
    for (int k = 0; k < nn; k++) if (on_in_race(&node[k])) on_end_race(&node[k]);
    g_loss = 0, step_ms(2000, true);
    CHECK(on_count(&node[0]) == 16, "ride race: %d consoles back", on_count(&node[0]));
    same_seats("after the race");
}

static void reject_test(void) {
    printf("reject: content, full, started\n");
    g_loss = 0, g_lat_ms = 3, g_jit_ms = 0;
    setup(3, 0x2222u, 1);
    on_host(&node[0]);
    for (int tries = 0; tries < 10 && !node[1].nfound; tries++) on_find(&node[1]), step_ms(300, true);
    CHECK(node[1].nfound == 1 && node[1].found[0].other, "a lobby with other content is listed and marked: %d found", node[1].nfound);
    on_join(&node[1], (OnAddr){1, ON_PORT});
    step_ms(500, true);
    CHECK(node[1].state == ON_FAILED && node[1].reason == ON_REJ_CONTENT, "other content: %s (%s)", on_state_name(node[1].state), on_reason_name(node[1].reason));
    on_join(&node[2], (OnAddr){1, ON_PORT});
    step_ms(500, true);
    CHECK(node[2].state == ON_LOBBY_CLIENT, "same content joins");
    choose(0, "1", true), choose(2, "1", true);
    step_ms(800, true);
    CHECK(on_host_start(&node[0]), "start with two");
    step_ms(100, true);
    on_join(&node[1], (OnAddr){1, ON_PORT}); node[1].fp = 0xABCDu;
    step_ms(600, true);
    CHECK(node[1].state == ON_FAILED && node[1].reason == ON_REJ_STARTED, "join after start: %s (%s)", on_state_name(node[1].state), on_reason_name(node[1].reason));
    on_join(&node[1], (OnAddr){77, ON_PORT}); /* nobody there */
    step_ms(7000, true);
    CHECK(node[1].state == ON_FAILED && node[1].reason == ON_REJ_TIMEOUT, "no host: %s", on_reason_name(node[1].reason));
}

/* Leaving a running race: `who` quits at frame 60 (-1: nobody quits, the last guest goes silent instead). The others must learn of it, agree on
 * the frame its input ends at, have every input they still need, and the race must end for everyone back in one lobby */
static void quit_test(int consoles, int who, double loss, uint64_t lat, uint64_t jit) {
    static const char *const ones[8] = {"1", "1", "1", "1", "1", "1", "1", "1"};
    const int delay = 6, silent = who < 0 ? consoles - 1 : -1, out = who < 0 ? consoles - 1 : who;
    printf("quit: %d consoles, %s %d, loss %.0f%%\n", consoles, who < 0 ? "silent" : "leaving", out, loss * 100);
    lobby_test(ones, consoles, loss, lat, jit);
    CHECK(on_host_start(&node[0]), "quit: host starts");
    step_ms(1500, true);
    for (int k = 0; k < nn; k++) on_loaded(&node[k]);
    step_ms(2500, true);
    const int slot = node[out].slot;
    int missing = 0;
    for (int f = 0; f < 240; f++) {
        if (f == 60 && who >= 0) on_quit_race(&node[out]);
        if (f == 60 && silent >= 0) node[silent].state = ON_IDLE; /* (no more timers: its pings stop, as a console switched off) */
        for (int k = 0; k < nn; k++) {
            if ((f >= 60 && k == silent) || !on_in_race(&node[k])) continue;
            OnPad pads[ON_CONSOLE_PADS] = {{{(uint8_t)f}, 0}};
            on_input_local(&node[k], (uint32_t)(f + delay), pads);
        }
        step_ms(16, true); step_ms(1, false);
    }
    step_ms(who < 0 ? 12000 : 1000, true);
    for (int k = 0; k < nn; k++) {
        if (k == out) continue;
        CHECK(on_in_race(&node[k]), "quit: node %d still races (%s)", k, on_state_name(node[k].state));
        CHECK(on_gone(&node[k], slot), "quit: node %d knows console %d left", k, slot);
        CHECK(node[k].gone_from[slot] == node[0].gone_from[slot], "quit: node %d ends its input at %u, the host at %u", k, node[k].gone_from[slot], node[0].gone_from[slot]);
        for (int j = 0; j < nn; j++) /* everyone still in: its input up to the last frame run; the one that left: up to where it ends */
            for (uint32_t f = (uint32_t)delay; f < 200; f++) {
                if (j == silent && f >= node[0].gone_from[slot]) continue;
                if (j == out && f >= node[0].gone_from[slot]) continue;
                OnInput in; bool ex = false;
                if (!on_input_get(&node[k], node[j].slot, f, &in, &ex) || !ex) missing++;
            }
    }
    CHECK(loss > 0 ? missing < 40 : missing == 0, "quit: %d inputs missing", missing);
    if (who >= 0) {
        CHECK(node[out].gone_from[slot] == 0 || out == 0, "quit: a guest keeps no gone list");
        CHECK(!on_in_race(&node[out]), "quit: the leaver is out (%s)", on_state_name(node[out].state));
        if (out) CHECK(node[out].state == ON_LOBBY_CLIENT && node[out].race_live, "quit: the leaver waits in the lobby (%s, race %d)", on_state_name(node[out].state), node[out].race_live);
        else CHECK(node[0].state == ON_RACE, "quit: the host stays the hub (%s)", on_state_name(node[0].state));
    }
    for (int k = 0; k < nn; k++)
        if (k != out) on_end_race(&node[k]);
    step_ms(2000, true);
    for (int k = 0; k < nn; k++) {
        if (k == silent) continue;
        CHECK(node[k].state == (k ? ON_LOBBY_CLIENT : ON_LOBBY_HOST) && !node[k].race_live, "quit: node %d in the lobby after (%s, race %d)", k, on_state_name(node[k].state), node[k].race_live);
    }
}

/* The host ends the race for everyone: in it itself, or after it left (the hub). Every guest hears of it, is back in the lobby, and the next race starts. */
static void end_test(int consoles, bool left_first, double loss, uint64_t lat, uint64_t jit) {
    static const char *const ones[8] = {"1", "1", "1", "1", "1", "1", "1", "1"};
    printf("end: %d consoles, the host %s, loss %.0f%%\n", consoles, left_first ? "in the lobby" : "in the race", loss * 100);
    lobby_test(ones, consoles, loss, lat, jit);
    CHECK(!on_host_end(&node[0]), "end: no race to end in the lobby");
    for (int round = 0; round < 2; round++) {
        CHECK(on_host_start(&node[0]), "end: host starts race %d", round);
        step_ms(1500, true);
        for (int k = 0; k < nn; k++) on_loaded(&node[k]);
        step_ms(2500, true);
        for (int k = 0; k < nn; k++) CHECK(node[k].state == ON_RACE && !on_host_over(&node[k]), "end: node %d races (%s)", k, on_state_name(node[k].state));
        CHECK(!on_host_end(&node[1]), "end: a guest cannot");
        if (left_first) on_quit_race(&node[0]), step_ms(1000, true);
        CHECK(on_host_end(&node[0]) && node[0].state == ON_LOBBY_HOST, "end: the host is in the lobby");
        step_ms(1000, true); /* (well before the 3 s of on_host_over's fallback) */
        for (int k = 1; k < nn; k++) { CHECK(on_host_over(&node[k]), "end: node %d was told", k); on_quit_race(&node[k]); }
        step_ms(2500, true);
        for (int k = 0; k < nn; k++) {
            CHECK(node[k].state == (k ? ON_LOBBY_CLIENT : ON_LOBBY_HOST) && !node[k].race_live, "end: node %d in the lobby (%s)", k, on_state_name(node[k].state));
            OnKart kt = node[k].pl[node[k].slot].k[0];
            on_select(&node[k], &kt, 1, true);
        }
        step_ms(2000, true);
        CHECK(on_all_ready(&node[0]) && on_count(&node[0]) == nn, "end: all ready again (%d in)", on_count(&node[0]));
    }
}

static void sixteen_lobby(void);
/* The race's lockstep as online_game.c runs it: a console sends its input for frame f + delay once, then holds frame f until everyone's input
 * for it is in. `burst`: the whole link is dead for that many ms every 700 ms (a Wi-Fi hiccup). A frame held more than a second is one the game
 * would guess, which parts the consoles for good (2026-12-13: with every console waiting, nobody sent anything again) */
static void lockstep_test(int consoles, double loss, int burst, bool resend) {
    static const char *const ones[8] = {"1", "1", "1", "1", "1", "1", "1", "1"};
    const int delay = 3, frames = 900;
    printf("lockstep: %d consoles, loss %.0f%%, %d ms bursts%s\n", consoles, loss * 100, burst, resend ? "" : ", no resend");
    if (consoles == 16) sixteen_lobby();
    else lobby_test(ones, consoles, 0, 4, 0);
    CHECK(on_host_start(&node[0]), "lockstep: host starts");
    step_ms(1500, true);
    for (int k = 0; k < nn; k++) on_loaded(&node[k]);
    step_ms(2500, true);
    int f[NODES] = {0}, held[NODES] = {0}, sent[NODES], late = 0, done = 0;
    for (int k = 0; k < nn; k++) sent[k] = -1;
    g_lat_ms = 4, g_jit_ms = 3;
    for (int ms = 0; done < nn && ms < 120000; ms++) {
        g_loss = burst && ms % 700 < burst ? 1.0 : loss;
        step_ms(1, true);
        for (int k = 0; k < nn; k++) {
            if (f[k] >= frames || ms % 16 != k) continue;
            if (sent[k] < f[k]) { OnPad pads[ON_CONSOLE_PADS] = {{{(uint8_t)f[k]}, 0}}; on_input_local(&node[k], (uint32_t)(f[k] + delay), pads), sent[k] = f[k]; }
            else if (resend) on_input_resend(&node[k]);
            bool all = true;
            for (int o = 0; o < nn && f[k] >= delay; o++) { OnInput in; bool ex = false; if (o != node[k].slot && !(on_input_get(&node[k], o, (uint32_t)f[k], &in, &ex) && ex)) all = false; }
            if (all || (held[k] += 16) > 1000) {
                late += !all, held[k] = 0;
                if (++f[k] == frames) done++;
            }
        }
    }
    g_loss = 0, g_jit_ms = 0;
    printf("  %d frames guessed\n", late);
    if (resend) CHECK(done == nn && late == 0, "lockstep: %d consoles done, %d frames guessed", done, late);
    else CHECK(late > 0, "lockstep: without resends the bursts should strand a frame (the test tests nothing)");
}

/* Another version of the mode is listed, marked, and says why it cannot be joined (2026-12-14: it was "no answer", or not listed) */
static void version_test(void) {
    printf("another online version\n");
    g_loss = 0, g_lat_ms = 5, g_jit_ms = 0;
    setup(2, 0, -1);
    g_alien = 1;
    on_host(&node[0]);
    on_find(&node[1]);
    step_ms(400, true);
    CHECK(node[1].nfound == 1 && node[1].found[0].other && !strcmp(node[1].found[0].name, "host"), "a lobby of another version: %d listed", node[1].nfound);
    on_join(&node[1], (OnAddr){1, ON_PORT});
    step_ms(600, true);
    CHECK(node[1].state == ON_FAILED && node[1].reason == ON_REJ_VERSION, "joining it: %s, %s", on_state_name(node[1].state), on_reason_name(node[1].reason));
    CHECK(on_count(&node[0]) == 1, "the host took it in: %d consoles", on_count(&node[0]));
    g_alien = -1;
}

/* A second host: nothing of the first one's clock is left, and a new lobby is not taken for the old one */
static void again_test(void) {
    printf("a second lobby\n");
    g_loss = 0, g_lat_ms = 5, g_jit_ms = 0;
    setup(2, 0, -1);
    on_host(&node[0]);
    const uint16_t first = node[0].session;
    on_join(&node[1], (OnAddr){1, ON_PORT});
    step_ms(1500, true);
    CHECK(node[1].offset_ok, "no clock after joining");
    on_leave(&node[1]), on_leave(&node[0]);
    step_ms(100, true);
    on_host(&node[0]);
    CHECK(node[0].session != first, "the second lobby has the first one's session %u", first);
    on_join(&node[1], (OnAddr){1, ON_PORT});
    CHECK(!node[1].offset_ok && !node[1].noff, "the first host's clock is kept");
}

/* what the machine side decides by: the networks to search, staying awake, opening the socket again */
static void machine_test(void) {
    printf("networks, sleep, socket\n");
    /* a search must reach the whole network: the user's /22 (PC .4.34, Switch .4.24) broadcasts on .7.255, not .4.255 */
    CHECK(on_broadcast_of(0xC0A80418u, 0xFFFFFC00u) == 0xC0A807FFu, "broadcast of a /22");
    CHECK(on_broadcast_of(0xC0A80122u, 0xFFFFFF00u) == 0xC0A801FFu, "broadcast of a /24");
    uint32_t out[6], own = 0;
    { /* loopback, a dead adapter's self-assigned address, the real one twice */
        const uint32_t ip[4] = {0x7F000001u, 0xA9FE1234u, 0xC0A80422u, 0xC0A80423u}, mask[4] = {0xFF000000u, 0xFFFF0000u, 0xFFFFFC00u, 0xFFFFFC00u};
        int n = on_broadcast_list(ip, mask, 4, out, 6, &own);
        CHECK(n == 1 && out[0] == 0xC0A807FFu && own == 0xC0A80422u, "one network: %d, %08x, own %08x", n, n ? out[0] : 0, own);
    }
    { /* a LAN party without a router */
        const uint32_t ip[2] = {0x7F000001u, 0xA9FE1234u}, mask[2] = {0xFF000000u, 0xFFFF0000u};
        int n = on_broadcast_list(ip, mask, 2, out, 6, &own);
        CHECK(n == 1 && out[0] == 0xA9FEFFFFu && own == 0xA9FE1234u, "no router: %d, %08x", n, n ? out[0] : 0);
    }
    CHECK(!on_keep_awake(ON_IDLE) && !on_keep_awake(ON_FAILED), "awake outside a session");
    CHECK(on_keep_awake(ON_LOBBY_HOST) && on_keep_awake(ON_LOBBY_CLIENT) && on_keep_awake(ON_RACE) && on_keep_awake(ON_JOINING), "may sleep in a session");
    const uint64_t ms = 1000000ull;
    CHECK(!on_sock_stale(2 * ms, 0, 5, 5) && !on_sock_stale(2 * ms, 0, 5, 0), "a good socket opened again");
    CHECK(on_sock_stale(20000 * ms, 0, 5, 5), "after a sleep");
    CHECK(on_sock_stale(2 * ms, 8, 5, 5), "after failures");
    CHECK(on_sock_stale(2 * ms, 0, 0, 5) && on_sock_stale(2 * ms, 0, 4, 5), "after the network came back or changed");
}

int main(void) {
    machine_test();
    version_test();
    again_test();
    static const char *const three[3] = {"1", "11", "2"};
    static const char *const eight[8] = {"1", "1", "1", "1", "1", "1", "1", "1"};
    static const char *const mixed[4] = {"1111", "22", "1", "2"};
    lobby_test(three, 3, 0, 5, 0);
    race_test(three, 3, 0, 4, 0, 3, true);
    race_test(three, 3, 0.10, 20, 10, 6, false);
    race_test(three, 3, 0.25, 40, 30, 10, false);
    race_test(eight, 8, 0, 4, 0, 3, true);
    race_test(eight, 8, 0.10, 20, 10, 6, false);
    race_test(mixed, 4, 0.10, 20, 10, 6, false);
    rematch_test(three, 3, 0, 4, 0, 3);
    rematch_test(eight, 8, 0.10, 20, 10, 6);
    quit_test(3, 2, 0, 4, 0);
    quit_test(3, 0, 0, 4, 0);
    quit_test(3, 0, 0.10, 20, 10);
    quit_test(8, 3, 0.10, 20, 10);
    quit_test(8, 0, 0.10, 20, 10);
    quit_test(2, 1, 0, 4, 0);
    quit_test(3, -1, 0, 4, 0);
    end_test(3, false, 0, 4, 0);
    end_test(3, true, 0, 4, 0);
    end_test(8, false, 0.10, 20, 10);
    end_test(8, true, 0.10, 20, 10);
    lockstep_test(2, 0.05, 60, false);
    lockstep_test(2, 0.05, 60, true);
    lockstep_test(2, 0.20, 120, true);
    lockstep_test(8, 0.05, 80, true);
    full_test();
    reject_test();
    ride_lobby_test();
    ride_full_test(0);
    ride_full_test(0.10);
    ride_race_test(0, 4, 0);
    ride_race_test(0.10, 20, 10);
    lockstep_test(16, 0.05, 80, true);
    printf(fails ? "\n%d CHECKS FAILED\n" : "\nall checks passed\n", fails);
    return fails != 0;
}
