/* The LAN MODE selection page's state, read from the patch's objects once a frame (lansel_view.h). */
#include "lansel_view.h"
#include <stdlib.h>
#include <string.h>
#include "rt.h"

#define NETGATE_APP 0x803CBE28u /* NetGateApp's instance (r13 - 0x55f8) */
#define NETGATE_VT 0x80352B84u
#define RES_MGR 0x803CBE78u     /* r13 - 0x55a8: +0x94 character pictures, +0xe8 kart pictures */
#define KART_INFO 0x803B148Cu   /* 0x18 a player: +0 kart, +8 driver 1, +0x10 driver 2 */

LanselView g_lsv;
int g_lansel;

const char *const LSV_CHAR_NAMES[LSV_CHARS] = {"MARIO", "LUIGI", "PEACH", "DAISY", "YOSHI", "BIRDO", "BABY MARIO", "BABY LUIGI", "TOAD",
    "TOADETTE", "KOOPA", "PARATROOPA", "DONKEY KONG", "DIDDY KONG", "BOWSER", "BOWSER JR.", "WARIO", "WALUIGI", "PETEY PIRANHA", "KING BOO"};
const char *const LSV_KART_NAMES[LSV_KARTS] = {"GOO-GOO BUGGY", "RATTLE BUGGY", "KOOPA DASHER", "PARA-WING", "BARREL TRAIN", "BULLET BLASTER",
    "TOAD KART", "TOADETTE KART", "RED FIRE", "GREEN FIRE", "HEART COACH", "BLOOM COACH", "TURBO YOSHI", "TURBO BIRDO", "WALUIGI RACER",
    "WARIO CAR", "DK JUMBO", "KOOPA KING", "PIRANHA PIPES", "BOO PIPES", "PARADE KART"};
/* the patch's numbers -> the game's character and kart IDs (its own tables) */
static const uint8_t CHAR_ID[LSV_CHARS] = {7, 8, 5, 6, 11, 12, 1, 2, 17, 18, 4, 3, 13, 14, 15, 16, 9, 10, 20, 19};
static const uint8_t KART_ID[LSV_KARTS] = {5, 13, 3, 11, 9, 15, 16, 17, 0, 8, 4, 12, 2, 10, 14, 6, 1, 7, 19, 18, 20};
static const uint8_t WEIGHT[LSV_CHARS] = {1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 2, 1, 2, 2};

int lsv_choices(const LsvPlayer *p, bool free_karts, int *out) {
    int n = 0;
    if (p->stage < 2) {
        for (int i = 0; i < LSV_CHARS; i++) out[n++] = i;
    } else if (free_karts) {
        for (int i = 0; i < LSV_KARTS; i++) out[n++] = i;
    } else { /* the heavier driver's karts, and the Parade Kart */
        static const int LO[3] = {0, 8, 15}, HI[3] = {7, 14, 19};
        int w = WEIGHT[p->ch[0]] > WEIGHT[p->ch[1]] ? WEIGHT[p->ch[0]] : WEIGHT[p->ch[1]];
        for (int i = LO[w]; i <= HI[w]; i++) out[n++] = i;
        out[n++] = LSV_KARTS - 1;
    }
    return n;
}

int lsv_cols(int n) { return n > 20 ? 11 : n > 10 ? 10 : n; }

static int clampi(uint32_t v, int n) { return v < (uint32_t)n ? (int)v : 0; }
static uint32_t mem1(uint32_t a) { return a >= 0x80000000u && a - 0x80000000u < RAM_SIZE - 0x40 ? a : 0; }

const uint8_t *lsv_picture(uint32_t at, size_t *avail) {
    size_t n = RAM_SIZE - (at - 0x80000000u);
    *avail = n < (1u << 20) ? n : 1u << 20;
    return g_ram + (at - 0x80000000u);
}

static void pictures(void) {
    uint32_t res = mem1((uint32_t)m_read_be(RES_MGR, 4));
    for (int i = 0; i < LSV_CHARS; i++) g_lsv.icon_char[i] = res ? mem1((uint32_t)m_read_be(res + 0x94 + 4u * CHAR_ID[i], 4)) : 0;
    for (int i = 0; i < LSV_KARTS; i++) g_lsv.icon_kart[i] = res ? mem1((uint32_t)m_read_be(res + 0xE8 + 4u * KART_ID[i], 4)) : 0;
}

void lsv_load_pictures(void) { pictures(); } /* (the online screen draws the same icons) */

/* the console player i sits at, and how many players that console has */
static uint32_t console_of(uint32_t e, int i, int *count) {
    uint32_t mask = (uint32_t)m_read_be(e + 0x14, 1);
    int at = 0;
    for (uint32_t con = 0; con < 8; con++) {
        if (!(mask >> con & 1)) continue;
        int k = (int)m_read_be(e + 0x15 + con, 1);
        if (i < at + k) { *count = k; return con; }
        at += k;
    }
    *count = 1;
    return 8;
}

/* the selection while it is taking picks, 0 otherwise (*state: its state, 0 without one) */
static uint32_t entry_now(uint32_t *state) {
    uint32_t app = mem1((uint32_t)m_read_be(NETGATE_APP, 4)), e = 0;
    if (app && m_read_be(app, 4) == NETGATE_VT && m_read_be(app + 0xC, 4) == 5) e = mem1((uint32_t)m_read_be(app + 0x28, 4));
    *state = e ? (uint32_t)m_read_be(e, 4) : 0;
    return e;
}

/* What the patch's own input lacks, run at the start of its tick (generated code calls it, tools/gen_c.py):
 * up / down in the choices, and player 1's B leaving while others have picks. Only the game's pads (which
 * every console gets alike over the link) and game memory, so the consoles stay in step. */
void lansel_input(Ctx *c) {
    uint32_t state, e = entry_now(&state);
    if (!g_lansel || !e || !(state == 7 || (g_lansel == 2 && state == 8))) return;
    uint32_t total = (uint32_t)m_read_be(e + 8, 4);
    if (total > LSV_PLAYERS) return;
    bool free_karts = m_read_be(e + 0x339, 1) == 1;
    /* player 1 on the first driver pressing B: the patch leaves only when nobody has a pick, so clear them */
    uint32_t pad = mem1((uint32_t)m_read_be(KART_INFO + 4, 4));
    if (pad && !m_read_be(e + 0x304, 1) && (m_read_be(pad + 0x30, 4) & 0x200))
        for (uint32_t i = 0; i < total; i++) m_write_be(e + 0x304 + i, 1, 0);
    for (uint32_t i = 0; i < total; i++) {
        LsvPlayer p;
        uint32_t o = KART_INFO + 0x18u * i;
        p.stage = (int)m_read_be(e + 0x304 + i, 1);
        if (p.stage > 2) continue;
        p.ch[0] = clampi((uint32_t)m_read_be(o + 8, 4), LSV_CHARS);
        p.ch[1] = clampi((uint32_t)m_read_be(o + 0x10, 4), LSV_CHARS);
        p.kart = clampi((uint32_t)m_read_be(o, 4), LSV_KARTS);
        /* the controllers that pick at this stage (the patch's rule): driver 1's, driver 2's, either */
        uint32_t dir = 0, one = mem1((uint32_t)m_read_be(o + 4, 4)), two = mem1((uint32_t)m_read_be(o + 0xC, 4));
        uint32_t pads[2] = {(p.stage + 1) & 1 ? one : 0, (p.stage + 1) & 2 ? two ? two : one : 0};
        for (int j = 0; j < 2; j++) {
            if (!pads[j]) continue;
            uint32_t trig = (uint32_t)m_read_be(pads[j] + 0x1C, 4); /* high byte: the stick */
            dir |= (trig | trig >> 24 | (uint32_t)m_read_be(pads[j] + 0x30, 4)) & 0xC; /* 4 down, 8 up */
        }
        if (dir != 4 && dir != 8) continue;
        int ch[LSV_KARTS], n = lsv_choices(&p, free_karts, ch), at = 0, count;
        int cur = p.stage == 2 ? p.kart : p.ch[p.stage];
        for (int k = 0; k < n; k++)
            if (ch[k] == cur) at = k;
        uint32_t con = console_of(e, (int)i, &count);
        int to, down = dir == 4, cols = count == 1 ? lsv_cols(n) : n;
        if (cols < n) { /* the grid: a row up or down, around the ends */
            int rows = (n + cols - 1) / cols;
            to = (at / cols + (down ? 1 : rows - 1)) % rows * cols + at % cols;
            if (to >= n) to = n - 1;
        } else if (count > 1) to = (at + (down ? 1 : n - 1)) % n; /* a strip: as left / right */
        else continue; /* one row */
        if (p.stage == 1 && !free_karts && ch[to] == p.ch[0]) to = (to + 1) % n; /* not the partner */
        m_write_be(o + (p.stage == 0 ? 8u : p.stage == 1 ? 0x10u : 0u), 4, (uint32_t)ch[to]);
        if (con == (uint32_t)m_read_be(e + 0x11, 1)) { /* this console's player: the cursor's sound */
            static uint8_t keep[REG_BYTES]; /* 64 KiB: not on the stack */
            memcpy(keep, c->regs, sizeof keep);
            uint32_t args[2] = {(uint32_t)m_read_be(ctx_gpr(c, 13) - 0x5DC8u, 4), 0x20000u};
            ctx_call_guest(c, 0x80115E74u, args, 2);
            memcpy(c->regs, keep, sizeof keep);
        }
    }
}

/* tests: MKDD_LANSEL_DEMO=<players>[,<local>] shows the page over any screen with made-up picks */
static bool demo(void) {
    static int n = -1, local;
    if (n < 0) {
        const char *s = getenv("MKDD_LANSEL_DEMO");
        n = s ? atoi(s) : 0;
        local = s && strchr(s, ',') ? atoi(strchr(s, ',') + 1) : 1;
    }
    if (n <= 0) return false;
    static uint32_t t;
    t++;
    if (!g_lsv.on) g_lsv.open++;
    g_lsv.on = 1, g_lsv.t = t, g_lsv.n = n > LSV_PLAYERS ? LSV_PLAYERS : n, g_lsv.fade = 0;
    pictures();
    for (int i = 0; i < g_lsv.n; i++) {
        LsvPlayer *p = &g_lsv.p[i];
        p->local = i < local;
        p->stage = (int)(t / 240 + (uint32_t)i) % 4;
        p->ch[0] = (2 + i * 4) % LSV_CHARS, p->ch[1] = (3 + i * 4) % LSV_CHARS;
        int c[LSV_KARTS], stage = p->stage;
        p->stage = 2;
        lsv_choices(p, false, c);
        p->stage = stage, p->kart = c[2];
    }
    return true;
}

void lansel_view_frame(void) {
    if (demo()) return;
    if (!g_lansel) return;
    uint32_t state, e = entry_now(&state);
    /* v1.0: 7 picking, 8 starting, 9 leaving; RTGP's: 7 / 8 picking, 9 starting, 10 leaving */
    bool rtgp = g_lansel == 2, picking = rtgp ? state == 7 || state == 8 : state == 7;
    bool leaving = rtgp ? state == 9 || state == 10 : state == 8 || state == 9;
    if (!picking && !(leaving && g_lsv.on)) { g_lsv.on = 0; return; }
    if (!g_lsv.on) g_lsv.open++, g_lsv.t = 0;
    g_lsv.on = 1, g_lsv.t++, g_lsv.rtgp = rtgp;
    g_lsv.fade = picking ? 0 : g_lsv.fade < LSV_FADE ? g_lsv.fade + 1 : LSV_FADE;
    if (!picking) return; /* the picks are turned into the game's pointers on the way out */
    uint32_t total = (uint32_t)m_read_be(e + 8, 4);
    g_lsv.n = total <= LSV_PLAYERS ? (int)total : LSV_PLAYERS;
    g_lsv.free_karts = m_read_be(e + 0x339, 1) == 1;
    uint32_t own = (uint32_t)m_read_be(e + 0x11, 1), mask = (uint32_t)m_read_be(e + 0x14, 1);
    int i = 0;
    for (uint32_t con = 0; con < 8 && i < g_lsv.n; con++) { /* the players, console by console */
        if (!(mask >> con & 1)) continue;
        for (uint32_t k = (uint32_t)m_read_be(e + 0x15 + con, 1); k && i < g_lsv.n; k--, i++) g_lsv.p[i].local = con == own;
    }
    for (i = 0; i < g_lsv.n; i++) {
        LsvPlayer *p = &g_lsv.p[i];
        uint32_t o = KART_INFO + 0x18u * (uint32_t)i;
        p->stage = clampi((uint32_t)m_read_be(e + 0x304 + (uint32_t)i, 1), 4);
        p->ch[0] = clampi((uint32_t)m_read_be(o + 8, 4), LSV_CHARS);
        p->ch[1] = clampi((uint32_t)m_read_be(o + 0x10, 4), LSV_CHARS);
        p->kart = clampi((uint32_t)m_read_be(o, 4), LSV_KARTS);
    }
    pictures();
}
