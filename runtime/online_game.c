/* Online play: the game side. Runs inside PADRead (hle.c H_PAD_READ), the game's once-a-frame input point, so it needs no
 * new hooks into the game's code (and no regeneration): it rewrites the four ports' pads before the game sees them.
 *
 * Race (a Versus race of two players, split screen, one kart per port: kart k is driven by port k):
 *  - barrier: when the race scene is loaded the console says so (on_loaded) and holds inside PADRead until the host's GO
 *    time, so every console's race frame 0 is the same instant (within a frame);
 *  - input: each frame this console's controller (port 0) goes out labelled "frame + delay" and every kart, mine included,
 *    runs from the input recorded for the frame it is on: all consoles run the same inputs on the same frames, so the
 *    karts agree. A frame waits for a late input (both consoles stall, never guess: a wrong guess desyncs for good, 2026-12-11
 *    a 30 ms budget gave up 3 frames and one kart then ran ~9000 units off); only past a second (a dead link) it repeats the last one;
 *  - state: each console sends its own kart's position, velocity and heading every frame; the others compare it with what
 *    their own simulation of that kart had at that frame and move it a fraction (MKDD_ONLINE_CORRECT) of the way, so a
 *    difference (a guess, an item, a float rounding) does not grow.
 * Test start (no menus yet): MKDD_ONLINE=host | join=<ip[:port]> | find, MKDD_ONLINE_NAME, MKDD_ONLINE_DELAY (frames, 3),
 * MKDD_ONLINE_CORRECT (0..1, 0.4), MKDD_ONLINE_PLAYERS (2). Both consoles then play the same two-player Versus race
 * (a person or padrec script picks it in the menus); the host starts the session by itself once everyone is in. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "customtrack.h"
#include "lansel_view.h"
#include "native_impl.h"
#include "online_net.h"
#include "online_ui.h"
#include "coins.h"
#include "plat.h"
#include "rt.h"

volatile uint32_t g_onl_jump_mask, g_onl_jump, g_onl_trick_mask, g_onl_trick; /* the front end merges these over its ports */
volatile uint32_t g_jump_phys, g_trick_phys;                                    /* the front end's own, from the real controllers */
volatile uint32_t g_onl_conn;                                                  /* ports that count as connected while a session is on */
volatile bool g_onl_race;                                                       /* an online race is running */
volatile uint32_t g_onl_ex;
volatile uint32_t g_onl_rules, g_onl_laps, g_onl_tricks, g_onl_jump_pow;       /* rt.h: the session's gameplay rules (the host's) */
volatile int g_onl_arena = -1;
volatile uint32_t g_onl_cpus, g_onl_seed;
volatile bool g_onl_loading;
volatile int g_onl_battle = -1, g_onl_btype;
/* the battle arenas, in the stage page's order (ECourseID MINI_7, MINI_2, MINI_3, MINI_8, MINI_1, MINI_5) */
const uint8_t ONL_ARENA_ID[ONL_ARENAS] = {0x3a, 0x35, 0x36, 0x3b, 0x34, 0x38};
const char *const ONL_ARENA_NAME[ONL_ARENAS] = {"COOKIE LAND", "NINTENDO GAMECUBE", "BLOCK CITY", "PIPE PLAZA", "LUIGI'S MANSION", "TILT-A-KART"};
const char *const ONL_BTYPE_NAME[ONL_BTYPES] = {"BALLOON BATTLE", "SHINE THIEF", "BOB-OMB BLAST"};
static const uint32_t BTYPE_MODE[ONL_BTYPES] = {4, 7, 6}; /* gRaceInfo +8 */
static const uint32_t BSTAT[3] = {0x90, 0xa6, 0xa8};      /* KartChecker: balloons, bomb points, Shine frames left (s16) */

#define HIST 64
#define LBL_RACE 0x100000u /* race frames' input labels start here: the menus' (before the race) are below, and never meet them */
#define RIDERS 16
#define KART_PADS 0x80352808u /* KartGamePad::mPadList: the game's 16 rider pads */
#define KSTATE 44 /* pos x y z, vel x y z, heading x z, the kart's trick points, its battle counts (BSTAT) */
typedef struct { uint32_t frame; float v[8]; uint32_t score; int16_t bs[3]; bool ok; } KSnap;

static struct {
    bool init, on;
    int mode;                  /* 1 host, 2 join, 3 find */
    OnAddr join;
    char name[ON_NAME];
    int delay, players;
    float correct;
    bool p2copy, testpad;
    int testbreak;             /* test: at this race frame, my copy of the other kart is pushed 250 units: the correction must pull it back */
    float err_trace[16]; int err_n;
    uint64_t wait_ns;          /* how long a frame waits for the others' input before it guesses: longer than the silence that drops a console (10 s), so a
                                * hiccup stalls everyone instead of parting them; only a console that talks but runs no frames gets past it */
    int abort_load;            /* test (MKDD_ONLINE_ABORT=host|guest): that console leaves the session while the first race's course loads */
    uint32_t stall_n, stall_late;
    double stall_ms, stall_max;
    uint64_t stall_since;      /* since when the race has been waiting on a console's input (0: it is not): the screen says so */
    int stall_who;             /* that console */
    bool stall_said;
    bool racing;
    uint32_t frame;            /* race frame: PADReads since the barrier */
    uint64_t t_find;
    bool joined_log, started_log, auto_sel;
    KSnap hist[ON_MAX_KARTS][HIST];
    /* stats: inputs per console, kart errors per kart */
    uint32_t in_exact[ON_MAX_SLOTS], in_guess[ON_MAX_SLOTS], st_n[ON_MAX_KARTS], st_snap[ON_MAX_KARTS];
    double st_sum[ON_MAX_KARTS], st_max[ON_MAX_KARTS];
    /* the race's karts (from the lobby at the moment it was set up) and their riders' pads */
    OnSeat seat[ON_MAX_KARTS];
    int nk;                        /* karts, the computer's included */
    int nh;                        /* ... the players': the first nh */
    bool cpus;                     /* host: the empty karts of a race are the computer's */
    uint32_t cpu_seed;             /* host: which drivers it takes: one set for a whole cup */
    bool cfg_stale;                /* host: changed while the lobby could not be told */
    /* leaving a running race */
    bool prompt;                   /* "leave the race?" is up: my kart gets no input, the race goes on */
    int prompt_sel;                /* 0 keep racing, 1 leave, 2 (the host's) end it for everyone */
    uint16_t prompt_prev;          /* my buttons last frame */
    bool want_quit, want_end;
    int end_test;                  /* test (MKDD_ONLINE_END, the host's): 1 its MKDD_ONLINE_QUIT ends the race for everyone; 2 it leaves, and ends it from the lobby 5 s later */
    uint32_t quit_at;              /* test (MKDD_ONLINE_QUIT=frame): my console leaves the first race there, the prompt up 90 frames before */
    bool reset_pending, quit_back; /* the game is to go back to the title screen (its soft reset), and then the lobby page up */
    uint32_t back_frames;          /* title screen frames since */
    uint16_t gone_seen;            /* consoles already announced as gone */
    char note[64];
    uint64_t note_ns;
    int rider0[ON_MAX_KARTS];      /* a kart's first rider (0..15, the game's pad list) */
    int nriders;
    PadStatus rider[RIDERS];       /* this frame's pads, from the network */
    uint8_t rider_extra[RIDERS];   /* ... their jump / trick bits */
    uint32_t last_log, r13;
    /* started from the − menu (online_ui.h) rather than the test environment */
    bool ui;
    char uname[ON_NAME];
    int nlocal;                /* this console's karts */
    bool phys_said;            /* the kart physics line was logged */
    int kpads[ON_CONSOLE_PADS];    /* ... controllers in each (1, or 2 riding together) */
    OuiPick pick[ON_CONSOLE_PADS]; /* ... drivers and kart (the Wi-Fi selection's numbers) */
    uint32_t cup_sig;          /* the karts the cup's points are for */
    bool want_ready;
    uint8_t open[ON_CONSOLE_PADS]; /* this console's karts: what the player has not picked yet (OUI_OPEN_*). Nobody starts with a default, in every lobby anew */
    bool autopick;                 /* test: the scripts have their picks already */
    int course;                /* the lobby's course code (host's choice; clients read it from the lobby's cfg) */
    int cc;                    /* engine class 0..3: 50, 100, 150, Mirror */
    uint32_t ex;               /* coins, drafting, cheats (ONL_EX_*): the host's choice */
    bool any_kart;             /* the lobby lets any drivers take any kart */
    uint32_t go_step, go_t;    /* launch_frame */
    bool trick_on;             /* it set the Trick Style files */
    int laps, tricks, jump;    /* the lobby's rules (host's choice; cfg[2], cfg[3]): laps 0-7 (0 the course's), tricks 0-2, hop jump 0-3 */
    bool finding;
    uint64_t t_findui;
    bool plan_set; int prev_mode, prev_single; /* customtrack.c's plan before the race took it */
    uint32_t ap_i, ap_t, ap_total;             /* the menu autopilot: step, frames in it, frames in all */
    uint32_t round;                            /* races of this session so far (the log shows a line once: every race's lines carry its number) */
    uint32_t phase;                            /* the race director's phase this frame (0x11 running, 0x13 the finish and the results) */
    bool bot;                                  /* test (MKDD_ONLINE_BOT): my kart drives the course route by itself, items and all */
    bool aptest;                               /* test: the autopilot runs at boot, no network */
    bool trace;
    uint32_t trace_from;
    uint32_t torn;                             /* test: times the running race saw a cheat value that is not the lobby's */
    int ride_to;                               /* test (MKDD_ONLINE_RIDE=slot[,kart]): the uitest sits down in that kart (ON_RIDE, 0 none) */
    int uitest;                                /* test: 1 host, 2 guest: the menu's lobby calls made by themselves (MKDD_ONLINE_UITEST) */
    char uijoin[32];
    char reason[48];
    bool returned;                             /* a race of the session just ended: the lobby page should come back up (onlui_take_returned) */
    int rematch;                               /* test (MKDD_ONLINE_REMATCH=n): the uitest plays n more races, the host on the next stock course each time */
    bool dropped;                              /* a session ended by something other than the player */
    /* cups: the host's state (the others read the lobby's cfg). cup_sel -1: single races */
    int cup_sel;
    int cup_code[4], cup_done;                 /* the cup's courses and how many are finished */
    char cup_name[20];
    uint32_t cup_pts[ON_MAX_KARTS], cup_gain[ON_MAX_KARTS];          /* places' points, or in Trick Style the trick points */
    int kind;                                  /* the lobby's mode: ONL_RACE, ONL_TRICK (balloon battles on the trick tracks, scored by tricks), ONL_BATTLE */
    int barena, btype;                         /* a battle: its arena (ONL_ARENA_ID) and type (ONL_BTYPE_NAME) */
    int16_t bfinal[ON_MAX_KARTS][3];                      /* this battle: each kart's counts at the finish */
    uint32_t bfix;                             /* this battle: times another kart's counts were set to what its owner reports */
    uint32_t bend;                             /* test (MKDD_ONLINE_BATTLE_END=frame): the battle is ended at this race frame, the same on every console */
    int arena;                                 /* ... its single battle's track (0 .. TRICK_TRACKS - 1) */
    uint32_t tscore[ON_MAX_KARTS];                        /* this battle: each kart's trick points once the time is up */
    uint32_t score_fix;                        /* this battle: times another kart's points were set to what its owner reports */
    bool cup_again;                            /* between two races of a cup: ready again by itself once on the title screen */
    int place[ON_MAX_KARTS];                              /* this race: each kart's place as the finish has it, 0 not finished */
    bool finished;
    int cup_seen;                              /* guests: the standings already logged (races done) */
    uint32_t botwait;                          /* test (MKDD_ONLINE_BOTWAIT): my bot starts this many frames late every other race, the host in the odd ones: each wins in turn */
} G;

static float rdf(uint32_t a) { uint32_t b = (uint32_t)m_read_be(a, 4); float f; memcpy(&f, &b, 4); return f; }
static void wrf(uint32_t a, float f) { uint32_t b; memcpy(&b, &f, 4); m_write_be(a, 4, b); }
static bool is_ram(uint32_t a) { return (a & 0xFE000000u) == 0x80000000u; }

/* kart k's body (KartCtrl (r13 - 0x4e98) +0xa0 + 4 * k), 0 when there is none */
static const uint8_t ERR_AT[16] = {1, 2, 3, 4, 5, 6, 8, 10, 12, 18, 24, 36, 48, 60, 90, 120}; /* test: frames after the push looked at */
static uint32_t kart_body(uint32_t r13, int k) {
    uint32_t kc = (uint32_t)m_read_be(r13 - 0x4e98, 4);
    if (!is_ram(kc)) return 0;
    uint32_t b = (uint32_t)m_read_be(kc + 0xa0 + 4 * (uint32_t)k, 4);
    return is_ram(b) ? b : 0;
}
/* A kart's position is mPos (+0x23c). The pose matrix (+0x110) carries a copy that the game rebuilds from mPos every frame: a write to the matrix
 * alone is gone a frame later. Both are written, so this frame already sees it. */
static void kart_pos_set(uint32_t body, int axis, float x) {
    wrf(body + 0x23c + 4u * (uint32_t)axis, x), wrf(body + 0x11c + 16u * (uint32_t)axis, x);
}
static bool snap_read(uint32_t body, float v[8]) {
    v[0] = rdf(body + 0x23c), v[1] = rdf(body + 0x240), v[2] = rdf(body + 0x244);
    v[3] = rdf(body + 0x260), v[4] = rdf(body + 0x264), v[5] = rdf(body + 0x268);
    v[6] = rdf(body + 0x118), v[7] = rdf(body + 0x138);
    for (int i = 0; i < 8; i++) if (!isfinite(v[i]) || fabsf(v[i]) > 1e6f) return false;
    return true;
}

/* What two consoles must have the same to race: the build and the disc. Custom tracks may differ: the lobby names a track (track_key). */
static uint32_t content_fp(void) {
    uint64_t h = fnv_bytes(FNV_INIT, g_dol_sha1, strlen(g_dol_sha1));
    uint32_t v = ON_VERSION;
    h = fnv_bytes(h, &v, 4);
    return (uint32_t)h ^ (uint32_t)(h >> 32);
}

/* ---- the lobby's cfg (online.h ON_CFG), written by the host ---- */
#define CFG_COURSE 0   /* s16: the course of the race being set up */
#define CFG_LAPS 2
#define CFG_RULES 3    /* tricks | hop jump << 2 | engine class << 4 (CFG_LAPS: laps | the host's item setting << 4) */
#define CFG_SEED 4     /* u32 */
#define CFG_CUP 8      /* 1: a cup */
#define CFG_DONE 9     /* its races finished */
#define CFG_CODES 10   /* s16 x 4 */
#define CFG_MODE 18    /* ONL_RACE, ONL_TRICK (CFG_COURSE and CFG_CODES are trick tracks), ONL_BATTLE (CFG_COURSE an arena) */
#define CFG_BTYPE 19   /* a battle's type */
#define CFG_CPUS 20    /* 1: the computer drives the karts nobody has */
#define CFG_CPUSEED 24 /* u32: which drivers it takes */
#define CFG_NAME 30    /* 20 bytes */
#define CFG_PTS 52     /* u32 x 8 */
#define CFG_KEYS 116   /* u32 x 5: the custom track behind CFG_COURSE and each of CFG_CODES (track_key; 0: the code itself) */
#define CFG_GAIN 84    /* u32 x 8 */
#define CFG_EX 136     /* u32: coins, drafting, cheats (online_ui.h ONL_EX_*) */
static int cfg_s16(const uint8_t *c, int o) { return (int16_t)(c[o] | c[o + 1] << 8); }
static uint32_t cfg_u32(const uint8_t *c, int o) { return (uint32_t)c[o] | (uint32_t)c[o + 1] << 8 | (uint32_t)c[o + 2] << 16 | (uint32_t)c[o + 3] << 24; }
static void cfg_put32(uint8_t *c, int o, uint32_t v) { for (int i = 0; i < 4; i++) c[o + i] = (uint8_t)(v >> (8 * i)); }
/* A custom track's code is its place in this console's own list, so the lobby also carries what it is: its name and its folder's name. */
static uint32_t track_key(int code) {
    const char *nm = ct_name(code), *dir = ct_dir(code);
    if (!dir) return 0;
    const char *leaf = dir;
    for (const char *p = dir; *p; p++) if ((*p == '/' || *p == '\\') && p[1]) leaf = p + 1;
    uint64_t h = fnv_bytes(fnv_bytes(FNV_INIT, nm, strlen(nm) + 1), leaf, strlen(leaf));
    uint32_t k = (uint32_t)h ^ (uint32_t)(h >> 32);
    return k ? k : 1;
}
/* the lobby's course as this console's code: field 0 the race to come, 1-4 the cup's */
static int cfg_code(const uint8_t *c, int field) {
    uint32_t key = cfg_u32(c, CFG_KEYS + 4 * field);
    if (!key || c[CFG_MODE] != ONL_RACE) return cfg_s16(c, field ? CFG_CODES + 2 * (field - 1) : CFG_COURSE);
    for (int i = 0; i < ct_count(); i++) if (track_key(i) == key) return i;
    return ONL_NOT_HERE;
}
/* a guest without the host's track (any of a cup's): it cannot ready up */
static bool track_missing(const OnNode *n) {
    if (n->host) return false;
    for (int i = 0; i < (n->cfg[CFG_CUP] ? 5 : 1); i++)
        if (cfg_code(n->cfg, i) == ONL_NOT_HERE) return true;
    return false;
}

/* The cups: the game's four (CT_SLOTS is in their order), or the four trick cups. The online mode is the stock game: no custom tracks. */
static const char *const STOCK_CUPS[4] = {"MUSHROOM CUP", "FLOWER CUP", "STAR CUP", "SPECIAL CUP"};
int onlui_cup_count(void) {
    if (G.kind == ONL_BATTLE) return 0;
    return G.kind == ONL_TRICK ? TRICK_CUPS : 4;
}
static void cup_get(int cup, int code[4], char name[20]) {
    if (G.kind == ONL_TRICK) { /* a trick cup: its four tracks */
        cup = cup >= 0 && cup < TRICK_CUPS ? cup : 0;
        for (int k = 0; k < 4; k++) code[k] = cup * 4 + k;
        snprintf(name, 20, "%.19s", TRICK_CUP_NAME[cup]);
        return;
    }
    cup = cup >= 0 && cup < 4 ? cup : 0;
    for (int k = 0; k < 4; k++) code[k] = CT_STOCK(cup * 4 + k);
    snprintf(name, 20, "%s", STOCK_CUPS[cup]);
}
/* the cup from its first race, nobody with points */
void onlui_cup_info(int cup, char name[20], int code[4]) { cup_get(cup, code, name); }
static void cup_restart(void) {
    G.cup_done = 0, G.cup_again = false;
    { uint64_t t = plat_now_ns(); G.cpu_seed = (uint32_t)(t ^ t >> 23 ^ t >> 41) | 1u; }
    memset(G.cup_pts, 0, sizeof G.cup_pts), memset(G.cup_gain, 0, sizeof G.cup_gain);
    if (G.cup_sel >= 0) cup_get(G.cup_sel, G.cup_code, G.cup_name);
}
/* the course of the race to come */
static int single_course(void) { return G.kind == ONL_TRICK ? G.arena : G.kind == ONL_BATTLE ? G.barena : G.course; }
static int next_course(void) { return G.cup_sel >= 0 ? G.cup_code[G.cup_done & 3] : single_course(); }

/* The points of one finished race, by the places (1 first), as the game's Grand Prix gives them; a trick battle's are its trick points. */
static void cup_score(OnNode *n) {
    static const int PTS[8] = {10, 8, 6, 4, 3, 2, 1, 0};
    (void)n;
    memset(G.cup_gain, 0, sizeof G.cup_gain);
    for (int s = 0; s < G.nk; s++) {
        if (G.kind != ONL_TRICK && (G.place[s] < 1 || G.place[s] > 8)) continue;
        G.cup_gain[s] = G.kind == ONL_TRICK ? G.tscore[s] : (uint32_t)PTS[G.place[s] - 1], G.cup_pts[s] += G.cup_gain[s];
    }
    G.cup_done++;
}
static void log_standings(const uint8_t *c) {
    char b[256];
    int o = 0;
    for (int i = 0; i < ON_MAX_KARTS; i++) o += snprintf(b + o, sizeof b - o, " %u", cfg_u32(c, CFG_PTS + 4 * i));
    o += snprintf(b + o, sizeof b - o, ", gained");
    for (int i = 0; i < ON_MAX_KARTS; i++) o += snprintf(b + o, sizeof b - o, " %u", cfg_u32(c, CFG_GAIN + 4 * i));
    rt_log("online: race %u: cup standings after %d of 4: points%s", G.round, c[CFG_DONE], b);
}

/* The kart choices the Wi-Fi selection offers a pair of drivers (the heavier one's karts and the Parade Kart): a choice outside them
 * becomes the first. */
static void pick_fix(OuiPick *p, bool any_kart) {
    LsvPlayer q = {0};
    int list[LSV_KARTS], n;
    p->ch1 %= LSV_CHARS, p->ch2 %= LSV_CHARS;
    q.stage = 2, q.ch[0] = p->ch1, q.ch[1] = p->ch2;
    n = lsv_choices(&q, any_kart, list);
    for (int i = 0; i < n; i++)
        if (list[i] == p->kart) return;
    p->kart = (uint8_t)list[0];
}
/* The computer's karts from..total-1 of a race, the same on every console: drivers nobody has (official pairs first, in an order the
 * seed makes) and one of the heavier one's karts. `used`: a bit per character the players have. */
static void cpu_field(uint32_t seed, uint32_t used, int from, int total, bool any_kart, OuiPick out[ON_MAX_KARTS]) {
    uint32_t x = seed | 1u;
    int order[LSV_CHARS / 2], k = from;
    for (int i = 0; i < LSV_CHARS / 2; i++) order[i] = i;
    for (int i = LSV_CHARS / 2 - 1; i > 0; i--) {
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        int j = (int)(x % (uint32_t)(i + 1)), t = order[i];
        order[i] = order[j], order[j] = t;
    }
    for (int i = 0; i < LSV_CHARS / 2 && k < total; i++) {
        if (used >> (2 * order[i]) & 3) continue;
        used |= 3u << (2 * order[i]);
        out[k++] = (OuiPick){(uint8_t)(2 * order[i]), (uint8_t)(2 * order[i] + 1), 0};
    }
    for (int c = 0; k < total; k++) { /* (pairs broken by the players' picks: any two that are free) */
        int two[2], got = 0;
        for (; c < LSV_CHARS && got < 2; c++)
            if (!(used >> c & 1)) two[got++] = c;
        out[k] = got == 2 ? (OuiPick){(uint8_t)two[0], (uint8_t)two[1], 0} : (OuiPick){0, 1, 0};
    }
    for (int i = from; i < total; i++) {
        LsvPlayer q = {0};
        int list[LSV_KARTS], n;
        q.stage = 2, q.ch[0] = out[i].ch1, q.ch[1] = out[i].ch2;
        n = lsv_choices(&q, any_kart, list);
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        out[i].kart = (uint8_t)list[x % (uint32_t)(n > 1 ? n - 1 : 1)]; /* (the last is the Parade Kart) */
    }
}

/* with: bit p: controller p rides with p - 1. A kart this adds has nothing picked */
static void layout_set(int pads, unsigned with) {
    const int had = G.nlocal;
    pads = pads < 1 ? 1 : pads > ON_CONSOLE_PADS ? ON_CONSOLE_PADS : pads;
    G.nlocal = 0;
    for (int p = 0; p < pads; p++) {
        if (p && (with >> p & 1) && G.kpads[G.nlocal - 1] == 1) G.kpads[G.nlocal - 1] = 2;
        else G.kpads[G.nlocal++] = 1;
    }
    for (int i = had; i < G.nlocal && !G.autopick; i++) G.open[i] = 7;
}
static int my_pads(void) {
    int c = 0;
    for (int i = 0; i < G.nlocal; i++) c += G.kpads[i];
    return c;
}

static void defaults(void) {
    G.cc = 2;
    G.cup_sel = -1;
    G.cpu_seed = (uint32_t)plat_now_ns() | 1u;
    G.delay = 3, G.correct = 0.4f, G.players = 2, G.wait_ns = 12000000000ull, G.course = CT_STOCK(0);
    G.nlocal = 1, G.kpads[0] = 1;
    G.tricks = 1, G.jump = 2, G.cpus = true, G.ex = ONL_EX_COINS | 2u << ONL_EX_DRAFT_AT;
    if (getenv("MKDD_ONLINE_PLAINRULES")) G.tricks = 0, G.jump = 0, G.cpus = false, G.ex = 0; /* test: the scripts set each rule themselves */
    for (int i = 0; i < ON_CONSOLE_PADS; i++) G.pick[i] = (OuiPick){(uint8_t)(2 * i), (uint8_t)(2 * i + 1), (uint8_t)(i == 0 ? 8 : 0)}, pick_fix(&G.pick[i], false), G.open[i] = 7; /* (stand-ins: where the cursor starts, not picks) */
    snprintf(G.uname, sizeof G.uname, "PLAYER%u", (unsigned)(plat_now_ns() / 1000 % 90 + 10)); /* two consoles on one network differ */
}

static void env_init(void) {
    G.init = true;
    defaults();
    const char *nm = getenv("MKDD_ONLINE_NAME"), *dl = getenv("MKDD_ONLINE_DELAY"), *co = getenv("MKDD_ONLINE_CORRECT"), *pl = getenv("MKDD_ONLINE_PLAYERS");
    if (nm && *nm) snprintf(G.uname, sizeof G.uname, "%s", nm);
    if (dl) G.delay = atoi(dl);
    if (G.delay < 0) G.delay = 0;
    if (G.delay > 20) G.delay = 20;
    if (co) G.correct = (float)atof(co);
    if (pl) G.players = atoi(pl);
    if (G.players < 2 || G.players > ON_MAX_SLOTS) G.players = 2;
    G.p2copy = getenv("MKDD_ONLINE_P2COPY") != NULL;
    G.testpad = getenv("MKDD_ONLINE_TESTPAD") != NULL;
    const char *tb = getenv("MKDD_ONLINE_TESTBREAK");
    G.testbreak = tb ? atoi(tb) : 0;
    const char *wt = getenv("MKDD_ONLINE_WAIT_MS");
    if (wt) G.wait_ns = (uint64_t)(atof(wt) * 1000000.0);
    G.bot = getenv("MKDD_ONLINE_BOT") != NULL, g_route_bot = G.bot;
    { const char *bw = getenv("MKDD_ONLINE_BOTWAIT"); G.botwait = bw ? (uint32_t)atoi(bw) : 0; }
    { const char *q = getenv("MKDD_ONLINE_QUIT"); G.quit_at = q ? (uint32_t)atoi(q) : 0; }
    { const char *q = getenv("MKDD_ONLINE_END"); G.end_test = q ? atoi(q) : 0; }
    { const char *cp = getenv("MKDD_ONLINE_CPUS"); if (cp) G.cpus = cp[0] == '1'; }
    { const char *rm = getenv("MKDD_ONLINE_REMATCH"); G.rematch = rm ? atoi(rm) : 0; }
    { const char *tr = getenv("MKDD_ONLINE_TRACE"); G.trace = tr != NULL, G.trace_from = tr ? (uint32_t)atoi(tr) : 0; }
    { const char *ab = getenv("MKDD_ONLINE_ABORT"); G.abort_load = ab ? !strcmp(ab, "host") ? 1 : 2 : 0; }
    {
        { /* test: this console's karts, a digit of controllers each ("11": two players, two karts; "2": two players in one) */
            const char *ly = getenv("MKDD_ONLINE_LAYOUT");
            if (ly && *ly) {
                G.nlocal = 0;
                for (int pads = 0; ly[G.nlocal] && G.nlocal < ON_CONSOLE_PADS; G.nlocal++) {
                    G.kpads[G.nlocal] = ly[G.nlocal] == '2' && pads <= 2 ? 2 : 1;
                    if ((pads += G.kpads[G.nlocal]) >= ON_CONSOLE_PADS) { G.nlocal++; break; }
                }
            }
        }
        const char *ut = getenv("MKDD_ONLINE_UITEST"), *ch = getenv("MKDD_ONLINE_CH"), *cs = getenv("MKDD_ONLINE_COURSE"), *uj = getenv("MKDD_ONLINE_JOIN");
        { const char *rd = getenv("MKDD_ONLINE_RIDE"); int s = 0, l = 0; if (rd && sscanf(rd, "%d,%d", &s, &l) >= 1) G.ride_to = ON_RIDE(s & 15, l & 3); }
        G.uitest = ut ? (!strcmp(ut, "host") ? 1 : 2) : 0;
        /* the test scripts have their picks already (MKDD_ONLINE_NOPICK: a test that wants the player's rule) */
        if ((ut || ch || getenv("MKDD_ONLINE_BOT") || getenv("MKDD_ONLINE_TESTPAD") || getenv("MKDD_PADPLAY")) && !getenv("MKDD_ONLINE_NOPICK")) G.autopick = true, memset(G.open, 0, sizeof G.open);
        if (ch) {
            int a = 0, b = 1;
            sscanf(ch, "%d,%d", &a, &b);
            for (int i = 0; i < ON_CONSOLE_PADS; i++) G.pick[i] = (OuiPick){(uint8_t)((a + 2 * i) % LSV_CHARS), (uint8_t)((b + 2 * i) % LSV_CHARS), G.pick[i].kart}, pick_fix(&G.pick[i], false);
        }
        { const char *md = getenv("MKDD_ONLINE_MODE"); G.kind = md && !strcmp(md, "trick") ? ONL_TRICK : md && !strcmp(md, "battle") ? ONL_BATTLE : ONL_RACE; }
        if (cs) G.course = CT_STOCK(atoi(cs)), G.arena = atoi(cs) & (TRICK_TRACKS - 1), G.barena = atoi(cs) % ONL_ARENAS;
        { const char *bt = getenv("MKDD_ONLINE_BTYPE"), *be = getenv("MKDD_ONLINE_BATTLE_END"); if (bt) G.btype = atoi(bt) % ONL_BTYPES; if (be) G.bend = (uint32_t)atoi(be); }
        { const char *cu = getenv("MKDD_ONLINE_CUP"); if (cu) G.cup_sel = atoi(cu) & 3, cup_restart(); }
        snprintf(G.uijoin, sizeof G.uijoin, "%s", uj ? uj : "127.0.0.1:51910");
    }
    if (getenv("MKDD_TEST_LANPLAY")) g_lan_play = 1, rt_log("online: TEST: as if this console had played LAN mode before");
    { const char *lp = getenv("MKDD_ONLINE_LAPS"), *tk = getenv("MKDD_ONLINE_TRICKS"); if (lp) G.laps = atoi(lp) & 7; if (tk) G.tricks = atoi(tk) % 3; }
    { const char *jp = getenv("MKDD_ONLINE_JUMP"); if (jp) G.jump = atoi(jp) & 3; }
    { const char *cc = getenv("MKDD_ONLINE_CC"); if (cc) G.cc = atoi(cc) & 3; }
    { const char *ex = getenv("MKDD_ONLINE_EX"); if (ex) G.ex = (uint32_t)strtoul(ex, NULL, 16); }
    const char *e = getenv("MKDD_ONLINE");
    if (!e || !*e) return;
    G.mode = !strcmp(e, "host") ? 1 : !strncmp(e, "join=", 5) ? 2 : !strcmp(e, "find") ? 3 : 0;
    if (G.mode == 2) {
        bool ok;
        G.join = onl_parse_addr(e + 5, &ok);
        if (!ok) { rt_log("online: MKDD_ONLINE=%s: join=a.b.c.d[:port]", e); return; }
    }
    if (!G.mode) { rt_log("online: MKDD_ONLINE=%s: host, join=a.b.c.d[:port] or find", e); return; }
    snprintf(G.name, sizeof G.name, "%s", nm && *nm ? nm : G.mode == 1 ? "host" : "guest");
    if (!onl_is_open() && !onl_open(G.name, content_fp())) return;
    onl_lock();
    OnNode *n = onl_node();
    if (G.mode == 1) on_host(n);
    else if (G.mode == 2) on_join(n, G.join);
    onl_unlock();
    G.on = true;
    rt_log("online: %s as \"%s\", input delay %d frames, correction %.2f, %d players", G.mode == 1 ? "hosting" : G.mode == 2 ? "joining" : "finding a host", G.name, G.delay, (double)G.correct, G.players);
}

static void put_cfg(OnNode *n, int course, uint32_t seed);
static void push_choice(OnNode *n);
static void any_kart_sync(OnNode *n);
static uint32_t scene_now(void) { return (uint32_t)m_read_be(0x803C9CE0u, 4); } /* SequenceApp::msScene */
/* A cup in the lobby, once a frame of the game or of the menu (which holds the game): ready again between two races, a
 * cup that lost its second player starts over, guests log the standings they are told. */
static uint32_t kart_sig(const OnNode *n) { /* which karts are in: a cup's points are theirs */
    OnSeat seat[ON_MAX_KARTS];
    int nk = on_karts(n, seat);
    uint32_t h = (uint32_t)nk;
    for (int i = 0; i < nk; i++) h = h * 31u + seat[i].console * 4u + seat[i].local + 1u + (on_shared(&seat[i]) ? 97u * (seat[i].rcon[1] + 1u) : 0u);
    return h;
}
/* a seat's drivers and kart. A shared kart has a driver of each console, picked apart: a kart those two cannot take becomes their first */
static OuiPick seat_pick(const OnNode *n, const OnSeat *s, bool any_kart) {
    const OnKart k = on_seat_kart(n, s);
    OuiPick p = {k.driver[0], k.driver[1], k.kart};
    if (on_shared(s)) {
        if (p.ch1 % LSV_CHARS == p.ch2 % LSV_CHARS) p.ch2 = (uint8_t)(p.ch1 % LSV_CHARS ^ 1); /* (both picked the same one: the passenger is that driver's partner) */
        pick_fix(&p, any_kart);
    }
    return p;
}
/* a race needs a second kart, a player's or the computer's */
static bool field_ok(const OnNode *n) {
    OnSeat seat[ON_MAX_KARTS];
    return on_karts(n, seat) >= 2 || n->cfg[CFG_CPUS];
}
static void cup_lobby(OnNode *n) {
    if (n->state != ON_LOBBY_HOST && n->state != ON_LOBBY_CLIENT) return;
    if (G.cup_again && scene_now() == 0) G.cup_again = false, G.want_ready = true, push_choice(n);
    if (n->state == ON_LOBBY_HOST && G.cup_done && kart_sig(n) != G.cup_sig)
        cup_restart(), put_cfg(n, next_course(), 0), rt_log("online: race %u: cup over, the karts changed", G.round);
    if (n->state == ON_LOBBY_CLIENT && n->cfg[CFG_CUP] && n->cfg[CFG_DONE] != G.cup_seen) {
        G.cup_seen = n->cfg[CFG_DONE];
        if (G.cup_seen) log_standings(n->cfg);
    }
}
static void stats_reset(void) {
    G.stall_n = G.stall_late = 0, G.stall_ms = G.stall_max = 0;
    G.stall_since = 0, G.stall_said = false;
    memset(G.in_exact, 0, sizeof G.in_exact), memset(G.in_guess, 0, sizeof G.in_guess);
    memset(G.st_n, 0, sizeof G.st_n), memset(G.st_snap, 0, sizeof G.st_snap);
    memset(G.st_sum, 0, sizeof G.st_sum), memset(G.st_max, 0, sizeof G.st_max);
}
static void log_stats(OnNode *n) {
    char b[2000];
    int o = 0;
    o += snprintf(b + o, sizeof b - o, "online: frame %u, rtt %.1f ms, clock offset %.1f ms, rx %llu tx %llu bad %llu;", G.frame,
                  (double)n->rtt_ns_best / 1e6, (double)n->offset_ns / 1e6, (unsigned long long)n->rx, (unsigned long long)n->tx, (unsigned long long)n->rx_bad);
    for (int s = 0; s < G.nk; s++) {
        int c = G.seat[s].console;
        uint32_t tot = G.in_exact[c] + G.in_guess[c];
        o += snprintf(b + o, sizeof b - o, " slot %d: input %u/%u exact", s, G.in_exact[c], tot);
        if (G.st_n[s]) o += snprintf(b + o, sizeof b - o, ", kart error avg %.1f max %.1f units (%u samples, %u snapped)", G.st_sum[s] / G.st_n[s], G.st_max[s], G.st_n[s], G.st_snap[s]);
        o += snprintf(b + o, sizeof b - o, ";");
    }
    rt_log("%s", b); /* (two lines: eight karts do not fit in one log line) */
    o = snprintf(b, sizeof b, "online: frame %u, karts:", G.frame);
    for (int s = 0; s < G.nk; s++) {
        const KSnap *k = &G.hist[s][(G.frame - 1) % HIST];
        if (k->ok) o += snprintf(b + o, sizeof b - o, " kart%d at %.0f,%.0f,%.0f speed %.1f;", s, k->v[0], k->v[1], k->v[2], hypotf(k->v[3], k->v[5]));
    }
    /* the game's six random generators (stRandom, table 0x803532d0): their states at this frame (they draw apart between two race frames' resyncs) */
    for (int r = 0; r < 6; r++) {
        uint32_t rp = (uint32_t)m_read_be(0x803532D0u + 4u * r, 4);
        o += snprintf(b + o, sizeof b - o, " rng%d %08x;", r, rp ? (unsigned)m_read_be(rp, 4) : 0u);
    }
    /* which karts collide with course objects and items on this console (GeographyObjManager, r13 - 0x5560, +0x3e5): every one in an online race */
    uint32_t om = (uint32_t)m_read_be(G.r13 - 0x5560u, 4);
    if (is_ram(om)) {
        o += snprintf(b + o, sizeof b - o, " collide ");
        for (int s = 0; s < G.nk; s++) o += snprintf(b + o, sizeof b - o, "%u", (unsigned)m_read_be(om + 0x3e5u + (uint32_t)s, 1));
        o += snprintf(b + o, sizeof b - o, ";");
    }
    if (coins_racing()) { /* every console must count the same coins in every kart */
        o += snprintf(b + o, sizeof b - o, " coins ");
        for (int s = 0; s < G.nk; s++) o += snprintf(b + o, sizeof b - o, "%x", (unsigned)coins_held(s));
        o += snprintf(b + o, sizeof b - o, ";");
    }
    o += snprintf(b + o, sizeof b - o, " race %u;", G.round); /* (the log prints a repeated line once: a later race's line must not equal an earlier one, the tests pair them up) */
    o += snprintf(b + o, sizeof b - o, " trick points %u/%u;", (unsigned)g_trick_score[0], (unsigned)g_trick_score[1]);
    o += snprintf(b + o, sizeof b - o, " waits %u (avg %.1f max %.1f ms), %u gave up; %u torn;", G.stall_n, G.stall_n ? G.stall_ms / G.stall_n : 0.0, G.stall_max, G.stall_late, G.torn);
    rt_log("%s", b);
    stats_reset();
}

static void end_race(OnNode *n) {
    G.racing = false;
    g_onl_race = false;
    G.prompt = G.want_quit = G.want_end = false;
    g_onl_jump_mask = g_onl_jump = g_onl_trick_mask = g_onl_trick = 0;
    if (!on_gone(n, n->slot)) on_end_race(n); /* (the host that left: its node stays in the race, for the others) */
    rt_log("online: race %u over after %u frames", G.round, G.frame);
    if (G.finished) {
        char pl[200], tk[200], bt[300];
        int a = 0, b = 0, c = 0;
        pl[0] = tk[0] = bt[0] = 0;
        for (int k = 0; k < G.nk; k++) {
            a += snprintf(pl + a, sizeof pl - a, " %d", G.place[k]);
            b += snprintf(tk + b, sizeof tk - b, " %u", G.tscore[k]);
            c += snprintf(bt + c, sizeof bt - c, " %d/%d/%d", G.bfinal[k][0], G.bfinal[k][1], G.bfinal[k][2]);
        }
        if (g_onl_battle >= 0) rt_log("online: race %u battle: balloons/bomb points/shine frames%s (%u set from their owner)", G.round, bt, G.bfix);
        if (g_onl_arena < 0) rt_log("online: race %u places:%s", G.round, pl);
        else rt_log("online: race %u trick points:%s (%u set from their owner)", G.round, tk, G.score_fix);
    }
    if (G.ui && G.cup_sel >= 0 && n->state == ON_LOBBY_HOST && G.finished) { /* the host scores it and tells the others */
        cup_score(n);
        put_cfg(n, next_course(), 0);
        log_standings(n->cfg);
    }
    G.finished = false;
    if (G.ui && (n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT)) {
        G.returned = true, G.want_ready = false; /* back in the lobby: ready again for the next one */
        G.cup_again = n->cfg[CFG_CUP] && n->cfg[CFG_DONE] < (n->host ? 4 : 3); /* within a cup: ready by itself (a guest's cfg is still the race's: the last one is 3) */
    }
}

/* Leaves the running race: the others are told (online_core.c), the game goes back to the title screen and the lobby page comes up. */
static void leave_race(OnNode *n, const char *why) {
    rt_log("online: race %u: leaving at frame %u (%s)", G.round, G.frame, why ? why : "chosen here");
    on_quit_race(n);
    G.finished = false;
    end_race(n);
    G.returned = false, G.want_ready = false, G.cup_again = false;
    G.reset_pending = G.quit_back = true, G.back_frames = 0;
    if (why) snprintf(G.reason, sizeof G.reason, "%.47s", why);
}

/* people (controllers) still in the race; without me: as if I had left */
static int people_in(const OnNode *n, bool without_me) {
    int c = 0;
    for (int k = 0; k < G.nh; k++)
        for (int r = 0; r < G.seat[k].pads; r++) c += !on_gone(n, G.seat[k].rcon[r]) && !(without_me && G.seat[k].rcon[r] == n->slot);
    return c;
}
static bool leaving_ends(const OnNode *n) { return people_in(n, true) < 2; }

/* Who has left: announced once each; with fewer than two people left to race, the ones still in it go back too. */
static void check_gone(OnNode *n) {
    for (int s = 0; s < ON_MAX_SLOTS; s++) {
        if (!on_gone(n, s) || (G.gone_seen >> s & 1) || s == n->slot || G.finished) continue;
        G.gone_seen |= (uint16_t)(1u << s);
        snprintf(G.note, sizeof G.note, "%.15s LEFT THE RACE", n->pl[s].name);
        for (char *c = G.note; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
        G.note_ns = plat_now_ns();
        rt_log("online: race %u: console %d left (frame %u, its input ends at %u)", G.round, s, G.frame, n->gone_from[s]);
    }
    if (G.finished || !G.gone_seen) return;
    if (people_in(n, false) < 2) leave_race(n, G.note);
}

/* The barrier: the race scene is loaded; tell the host, wait for GO and its time. Called with the lock held; it is dropped while waiting. */
static bool barrier(OnNode *n) {
    on_input_reset(n);
    on_loaded(n);
    uint64_t t0 = plat_now_ns();
    rt_log("online: race %u: scene loaded, waiting for the others", G.round + 1);
    if (getenv("MKDD_ONLINE_DUMP")) /* test: the setup the race starts from (gRaceInfo), to diff between consoles */
        for (uint32_t o = 0; o < 0x400; o += 32) {
            char h[160]; int k = 0;
            for (uint32_t i = 0; i < 32; i += 4) k += snprintf(h + k, sizeof h - k, " %08x", (unsigned)m_read_be(0x803B145Cu + o + i, 4));
            rt_log("onl-dump %03x:%s", (unsigned)o, h);
        }
    for (;;) {
        if (n->state == ON_FAILED || n->state == ON_IDLE || n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT) return false;
        if (n->got_go && on_race_frame(n, plat_now_ns(), NULL) >= 0) break;
        if (plat_now_ns() - t0 > 60000000000ull) { rt_log("online: the others did not come: race not synchronised"); return false; }
        onl_unlock();
        plat_sleep_ns(500000);
        onl_lock();
    }
    G.frame = 0, G.last_log = 0, G.racing = true, g_onl_race = true, G.round++;
    G.prompt = G.want_quit = G.want_end = false, G.gone_seen = 0, G.note[0] = 0, G.reason[0] = 0, G.quit_back = G.reset_pending = false;
    G.prompt_prev = 0xFFFF; /* (a button held into the race is not a press) */
    G.finished = false, memset(G.place, 0, sizeof G.place);
    memset(G.tscore, 0, sizeof G.tscore), G.score_fix = 0, G.torn = 0;
    memset(G.bfinal, 0, sizeof G.bfinal), G.bfix = 0;
    memset(G.hist, 0, sizeof G.hist);
    stats_reset(); /* (what the race before gathered after its last line is not this one's) */
    memset(G.rider, 0, sizeof G.rider), memset(G.rider_extra, 0, sizeof G.rider_extra);
    rt_log("online: race frame 0 of race %u (waited %.2f s), I am slot %d of %d, %d karts %d riders", G.round, (double)(plat_now_ns() - t0) / 1e9, n->slot, on_count(n), G.nk, G.nriders);
    rt_log("online: race %u rules: laps %u, tricks %u, hop jump %u, extras %x", G.round, (unsigned)g_onl_laps, (unsigned)g_onl_tricks, (unsigned)g_onl_jump_pow, (unsigned)g_onl_ex);
    rt_log("online: race %u: the game's lap override is %u (the host's laps %u)", G.round, (unsigned)m_read_be(0x803CB7ECu, 2), (unsigned)g_onl_laps);
    if (g_onl_arena >= 0) rt_log("online: race %u: Trick Style on track %d, %s", G.round, g_onl_arena + 1, TRICK_TRACK_NAME[g_onl_arena]);
    if (g_onl_battle >= 0) rt_log("online: race %u: %s on %s", G.round, ONL_BTYPE_NAME[g_onl_btype], ONL_ARENA_NAME[g_onl_battle]);
    return true;
}

/* kart k's KartChecker (RaceMgr (r13 - 0x5c38) +0x48), 0 when there is none */
static uint32_t kart_chk(uint32_t r13, int k) {
    uint32_t rm = (uint32_t)m_read_be(r13 - 0x5c38, 4);
    if (!is_ram(rm)) return 0;
    uint32_t chk = (uint32_t)m_read_be(rm + 0x48 + 4 * (uint32_t)k, 4);
    return is_ram(chk) ? chk : 0;
}

/* Rewrites the ports for the race, from PADRead. p: the four ports as the front end has them (port 0 the real controller). */
/* Result2D::mResultSelector (0x803CB72C): the results menu's line, 1 RETRY, 3 CHANGE COURSE, 4 CHANGE CHARACTERS, 6 the menu screens (the character page), 8 QUIT (trick.c). An online race
 * ends in the lobby: the others of the four lines would start a race on one console's own (RETRY draws a seed from its clock), so QUIT is the
 * line it stands on, from the finish on; the same on every console, on the same frame. */
#define R2D_SELECTOR 0x803CB72Cu
#define RESET_STATE 0x803CBE80u /* ResetAgent::msState; msForceMenu +8, msInvalid +9 */
#define PHASE_FINISH 0x13u

/* The other console's next kart report this console can compare: one for a frame already run here. A console a few frames
 * ahead reports frames this one has not reached, and only the latest report is kept by the network core, so one of them
 * is held until it is due (2026-12-12: they were dropped, and one console could go hundreds of frames without comparing). */
static bool report_due(OnNode *n, int s, uint32_t F, uint32_t *f, uint8_t *raw, int *len) {
    static struct { bool has; uint32_t f; int len; uint8_t d[ON_STATE_MAX]; } held[ON_MAX_KARTS];
    if (F == 0) held[s].has = false; /* (a new race counts from 0 again) */
    if (held[s].has && held[s].f <= F) {
        *f = held[s].f, *len = held[s].len, held[s].has = false;
        memcpy(raw, held[s].d, (size_t)*len);
        return true;
    }
    if (!on_state_get(n, s, f, raw, len)) return false;
    if (*f <= F) return true;
    if (!held[s].has) held[s].has = true, held[s].f = *f, held[s].len = *len, memcpy(held[s].d, raw, (size_t)*len);
    return false;
}

/* that console's input counts for this label: it started the race and has not left it by then */
static bool console_live(const OnNode *n, int s, uint32_t label) { return (n->rused >> s & 1) && !(on_gone(n, s) && label >= n->gone_from[s]); }

#define STALL_SAY_NS 1500000000ull /* a race held up this long says who for: a frozen screen looks like a crash */
static void race_frame(OnNode *n, PadStatus p[4], uint32_t r13) {
    uint32_t F = G.frame++;
    bool tbattle = g_onl_arena >= 0, over = tbattle && g_trick_ended; /* a trick battle, its time up */
    if (G.phase == PHASE_FINISH || over) m_write_be(R2D_SELECTOR, 4, tbattle ? 6 : 8); /* (a trick battle's menu: its fifth line, 6, is QUIT: trick.c) */
    if (over) { /* the scores are final */
        for (int k = 0; k < G.nk; k++) G.tscore[k] = g_trick_score[k];
        if (!G.finished) rt_log("online: race %u: finished at frame %u", G.round, G.frame);
        G.finished = true;
    }
    if (G.phase == PHASE_FINISH && !tbattle) { /* the places: RaceMgr (r13 - 0x5c38) +0x48 KartChecker[8], +0x88 its rank (hud.c) */
        uint32_t rm = (uint32_t)m_read_be(r13 - 0x5c38, 4);
        for (int k = 0; k < G.nk && is_ram(rm); k++) {
            uint32_t chk = (uint32_t)m_read_be(rm + 0x48 + 4 * (uint32_t)k, 4);
            G.place[k] = is_ram(chk) ? (int)m_read_be(chk + 0x88, 4) : 0;
        }
        if (!G.finished) rt_log("online: race %u: finished at frame %u", G.round, G.frame);
        G.finished = true;
    }
    G.r13 = r13;
    if (G.bot) { /* test: the cheats are applied on another thread (cheats_apply): this one must never see a value in between */
        const uint32_t ex = g_onl_ex, coins = ex & ONL_EX_COINS, draft = ex >> ONL_EX_DRAFT_AT & 3, start = (ex & ONL_EX_START) != 0, special = ex & ONL_EX_SPECIAL ? SPECIAL_ANY : 0;
        for (int i = 0; i < 20000; i++)
            if (g_coins != coins || g_draft != draft || g_perfect_start != start || g_special[1] != special) G.torn++;
    }
    /* The game's six random generators (stRandom, table 0x803532d0; each object's state is its first word, a JMath::TRandom_fast_) are also
     * drawn from by what a console draws (effects, what is on screen), which differs per console: their states part within seconds, and the
     * computer drivers' choices and then the karts with them. Every race frame every console starts all six from the same value. */
    for (int r = 0; r < 6; r++) {
        uint32_t rp = (uint32_t)m_read_be(0x803532D0u + 4u * (uint32_t)r, 4);
        if (!is_ram(rp)) continue;
        uint32_t x = (F * 6u + (uint32_t)r) * 2654435761u ^ g_onl_seed;
        x ^= x >> 16, x *= 0x85ebca6bu, x ^= x >> 13;
        m_write_be(rp, 4, x);
    }
#if defined(_WIN32) && !defined(__SWITCH__)
    { /* test (MKDD_ONLINE_DUMP_AT=frame): the host's drawn frames at that race frame and every 75 after (8 in all) as text and as pictures, logs/race_dump_N.txt / .ppm (gx_dump_frame) */
        static int at = -1;
        if (at < 0) { const char *e = getenv("MKDD_ONLINE_DUMP_AT"); at = e ? atoi(e) : 0; }
        uint32_t k = (F - (uint32_t)at) / 75;
        if (at > 0 && n->host && F >= (uint32_t)at && (F - (uint32_t)at) % 75 == 0 && k < 8) {
            static char txt[64], pic[64];
            snprintf(txt, sizeof txt, "logs/race_dump_%u.txt", (unsigned)k), snprintf(pic, sizeof pic, "logs/race_dump_%u.ppm", (unsigned)k);
            extern bool gx_dump_frame(const char *path);
            extern void render_capture(const char *path);
            rt_log("online: TEST: frame dump at race frame %u: %s", F, gx_dump_frame(txt) ? "written" : "FAILED");
            render_capture(pic);
        }
    }
#endif
    int me = n->slot;
#define MINE(k) (on_reporter(n, k) == me) /* (a shared kart: its owner, the other one once the owner has left) */
    /* 1. kart states: mine out, the others' history, and what arrived compared with it */
    for (int s = 0; s < G.nk; s++) {
        uint32_t body = kart_body(r13, s);
        KSnap *h = &G.hist[s][F % HIST];
        h->ok = body && snap_read(body, h->v), h->frame = F;
        h->score = tbattle && s < 8 ? g_trick_score[s] : 0;
        uint32_t chk = g_onl_battle >= 0 ? kart_chk(r13, s) : 0;
        for (int i = 0; i < 3; i++) h->bs[i] = chk ? (int16_t)m_read_be(chk + BSTAT[i], 2) : 0;
        if (chk && G.phase == PHASE_FINISH) memcpy(G.bfinal[s], h->bs, sizeof h->bs);
        if (MINE(s) && h->ok) {
            uint8_t out[KSTATE];
            memcpy(out, h->v, 32), memcpy(out + 32, &h->score, 4);
            memset(out + 36, 0, 8), memcpy(out + 36, h->bs, sizeof h->bs);
            on_state_local(n, s, F, out, KSTATE);
        }
    }
    for (int s = 0; s < G.nk; s++) {
        uint32_t f;
        float v[8];
        int len;
        uint8_t raw[ON_STATE_MAX];
        while (!MINE(s) && report_due(n, s, F, &f, raw, &len)) {
            if (len != KSTATE) continue;
            uint32_t theirs;
            memcpy(v, raw, 32), memcpy(&theirs, raw + 32, 4);
            KSnap *h = &G.hist[s][f % HIST];
            uint32_t body = kart_body(r13, s);
            if (!body || !h->ok || h->frame != f || F - f >= HIST) continue;
            if (tbattle && theirs != h->score) { /* the trick points are the owner's: the difference their frame shows */
                uint32_t d = theirs - h->score;
                g_trick_score[s] += d;
                for (uint32_t g = f; g <= F; g++) { /* (F's too: it was read before this) */
                    KSnap *hg = &G.hist[s][g % HIST];
                    if (hg->ok && hg->frame == g) hg->score += d;
                }
                if (G.score_fix++ < 8) rt_log("online: race %u: kart %d trick points set to %u (were %u) at frame %u", G.round, s, theirs, theirs - d, f);
            }
            uint32_t chk = g_onl_battle >= 0 ? kart_chk(r13, s) : 0;
            if (chk) { /* balloons, bomb points, Shine time: the owner's, as the trick points */
                int16_t bs[3];
                memcpy(bs, raw + 36, sizeof bs);
                for (int i = 0; i < 3; i++) {
                    int d = bs[i] - h->bs[i];
                    if (!d) continue;
                    m_write_be(chk + BSTAT[i], 2, (uint16_t)((int16_t)m_read_be(chk + BSTAT[i], 2) + d));
                    for (uint32_t g = f; g <= F; g++) {
                        KSnap *hg = &G.hist[s][g % HIST];
                        if (hg->ok && hg->frame == g) hg->bs[i] = (int16_t)(hg->bs[i] + d);
                    }
                    if (G.bfix++ < 8) rt_log("online: race %u: kart %d battle count %d set to %d (was %d) at frame %u", G.round, s, i, bs[i], bs[i] - d, f);
                }
            }
            double err = hypot(hypot(v[0] - h->v[0], v[1] - h->v[1]), v[2] - h->v[2]);
            G.st_n[s]++, G.st_sum[s] += err, G.st_max[s] = err > G.st_max[s] ? err : G.st_max[s];
            while (G.testbreak && G.err_n < 16 && f >= (uint32_t)G.testbreak + ERR_AT[G.err_n]) G.err_trace[G.err_n++] = (float)err;
            if (G.correct <= 0 || F < 5) continue;
            /* the other console's report may be a jump (a respawn, a cannon): all the way, but only once it has been that far twice running */
            static int far_run[ON_MAX_KARTS];
            far_run[s] = err > 400.0 ? far_run[s] + 1 : 0;
            if (err > 400.0 && far_run[s] < 2) continue;
            float t = err > 400.0 ? 1.0f : G.correct;
            if (t >= 1.0f) G.st_snap[s]++;
            float cur[8];
            if (!snap_read(body, cur)) continue;
            for (int i = 0; i < 6; i++) { /* position and velocity: this frame's own plus the difference the owner's frame shows */
                float d = v[i] - h->v[i];
                if (i < 3) kart_pos_set(body, i, cur[i] + t * d);
                else wrf(body + 0x260 + 4u * (uint32_t)(i - 3), cur[i] + t * d);
                /* the frames in between already happened: they carry the same shift, or the next report would ask for it again */
                for (uint32_t g = f + 1; g <= F; g++) {
                    KSnap *hg = &G.hist[s][g % HIST];
                    if (hg->ok && hg->frame == g) hg->v[i] += t * d;
                }
            }
        }
    }
    if (G.trace && F >= G.trace_from && F < G.trace_from + 900) { /* test (MKDD_ONLINE_TRACE=frame): every kart, every frame, to find where two consoles first differ */
        char t[1900];
        int o = 0;
        for (int s = 0; s < G.nk; s++) {
            const KSnap *k = &G.hist[s][F % HIST];
            uint32_t kb = kart_body(r13, s); /* (the hit and drive flags: what differs when the speed does) */
            uint32_t im = (uint32_t)m_read_be(r13 - 0x54e0, 4), ik = is_ram(im) && s < 8 ? (uint32_t)m_read_be(im + 0x24c + 16u * (uint32_t)s, 4) : 0; /* (the stocked item kind) */
            o += snprintf(t + o, sizeof t - o, " k%d %.2f %.2f %.2f v %.3f %.3f c%u f%x/%x i%u;", s, (double)k->v[0], (double)k->v[1], (double)k->v[2], (double)k->v[3], (double)k->v[5], coins_racing() ? (unsigned)coins_held(s) : 0u, kb ? (unsigned)m_read_be(kb + 0x570, 4) : 0u, kb ? (unsigned)m_read_be(kb + 0x574, 4) : 0u, ik);
        }
        rt_log("onl-trace %u:%s", F, t);
    }
    { /* test (MKDD_ONLINE_MEM=frame): the whole main memory to onl-mem-<frame>.bin, to find what differs between two consoles' copies */
        static int mem_at = -1;
        if (mem_at < 0) { const char *d = getenv("MKDD_ONLINE_MEM"); mem_at = d ? atoi(d) : 0; }
        if (mem_at > 0 && F == (uint32_t)mem_at) {
            char nm[64];
            snprintf(nm, sizeof nm, "onl-mem-%u.bin", F);
            FILE *mf = fopen(nm, "wb");
            for (uint32_t a = 0x80000000u; mf && a < 0x81800000u; a += 4) {
                uint8_t w[4];
                uint32_t v = (uint32_t)m_read_be(a, 4);
                w[0] = (uint8_t)(v >> 24), w[1] = (uint8_t)(v >> 16), w[2] = (uint8_t)(v >> 8), w[3] = (uint8_t)v;
                fwrite(w, 1, 4, mf);
            }
            if (mf) fclose(mf);
        }
    }
    { /* test (MKDD_ONLINE_DUMP=frame): kart 1's body, word by word, on two frames, to diff the consoles' copies field by field */
        static int dump_at = -1;
        if (dump_at < 0) { const char *d = getenv("MKDD_ONLINE_DUMP"); dump_at = d ? atoi(d) : 0; }
        uint32_t kb = dump_at > 0 && (F == (uint32_t)dump_at || F == (uint32_t)dump_at + 1) ? kart_body(r13, getenv("MKDD_ONLINE_DUMPK") ? atoi(getenv("MKDD_ONLINE_DUMPK")) : 1) : 0;
        for (uint32_t w = 0; kb && w < 0x900; w += 0x20) {
            char t[400];
            int o = 0;
            for (uint32_t i = 0; i < 0x20; i += 4) o += snprintf(t + o, sizeof t - o, " %08x", (unsigned)m_read_be(kb + w + i, 4));
            rt_log("onl-dump %u %03x:%s", F, w, t);
        }
    }
    if (G.testbreak && F == (uint32_t)G.testbreak && me >= 0) { /* test: push my copy of the other kart */
        int other = 0;
        while (other < G.nk - 1 && MINE(other)) other++;
        uint32_t body = kart_body(r13, other);
        if (body) kart_pos_set(body, 0, rdf(body + 0x23c) + 250.0f), rt_log("online: TEST: pushed my copy of kart %d by 250 units at frame %u", other, F);
        if (tbattle) g_trick_score[other] += 500, rt_log("online: TEST: added 500 trick points to my copy of kart %d at frame %u", other, F);
        uint32_t chk = g_onl_battle >= 0 ? kart_chk(r13, other) : 0;
        if (chk) { /* my copy of its counts goes wrong: balloons one fewer, a bomb point and 100 Shine frames more */
            static const int OFF[3] = {-1, 1, 100};
            int i = g_onl_btype == 0 ? 0 : g_onl_btype == 1 ? 2 : 1;
            m_write_be(chk + BSTAT[i], 2, (uint16_t)((int16_t)m_read_be(chk + BSTAT[i], 2) + OFF[i]));
            rt_log("online: TEST: changed my copy of kart %d's battle count %d at frame %u", other, i, F);
        }
    }
    if (g_onl_battle >= 0 && G.bend && F == G.bend) { /* test: the battle's end, written the same on every console (the same frame) */
        for (int k = 2; g_onl_btype == 0 && k < G.nk; k++) { /* (computer karts: out too, or the battle goes on) */
            uint32_t o = kart_chk(r13, k);
            if (o) m_write_be(o + 0x90, 2, 0), m_write_be(o + 0x8c, 2, m_read_be(o + 0x8c, 2) | 4), m_write_be(o + 0x94, 4, F);
        }
        uint32_t chk = kart_chk(r13, g_onl_btype == 0 ? 1 : 0);
        if (chk && g_onl_btype == 0) m_write_be(chk + 0x90, 2, 0), m_write_be(chk + 0x8c, 2, m_read_be(chk + 0x8c, 2) | 4), m_write_be(chk + 0x94, 4, F);
        else if (chk && g_onl_btype == 1) m_write_be(chk + 0xa8, 2, 0);
        else if (chk) m_write_be(chk + 0xa6, 2, 4);
        rt_log("online: TEST: ended the battle at frame %u", F);
    }
    /* "Leave the race?" on + (Start): the race is not paused (it cannot be), my kart just gets no input while the question is up */
    {
        uint16_t held = 0;
        for (int j = 0, pads = my_pads(); j < pads && j < 4; j++) {
            held |= p[j].button & (PAD_START | PAD_A | PAD_B | PAD_UP | PAD_DOWN);
            held |= p[j].stick_y > 50 ? PAD_UP : p[j].stick_y < -50 ? PAD_DOWN : 0;
        }
        uint16_t press = held & (uint16_t)~G.prompt_prev;
        G.prompt_prev = held;
        if (G.quit_at && G.round == 1) {
            if (F + 90 == G.quit_at) G.prompt = true, G.prompt_sel = G.end_test == 1 && n->host ? 2 : 1, rt_log("online: TEST: the leave question at frame %u", F);
            if (F == G.quit_at) G.want_quit = true, G.want_end = G.prompt_sel == 2;
        }
        if (G.finished) G.prompt = false;
        else if (press & PAD_START) G.prompt = !G.prompt, G.prompt_sel = 0;
        else if (G.prompt) {
            const bool ends = leaving_ends(n);
            const int rows = n->host && !ends ? 3 : 2; /* keep racing; only I leave; the host: end it for everyone */
            if (G.prompt_sel >= rows) G.prompt_sel = rows - 1;
            if (press & (PAD_UP | PAD_DOWN)) G.prompt_sel = (G.prompt_sel + (press & PAD_UP ? rows - 1 : 1)) % rows;
            if (press & PAD_B) G.prompt = false;
            else if (press & PAD_A) G.want_quit = G.prompt_sel != 0, G.want_end = G.prompt_sel == 2 || (G.prompt_sel && ends && n->host), G.prompt = false;
        }
    }
    /* 2. my controllers: out labelled F + delay, and kept */
    OnPad out[ON_CONSOLE_PADS] = {0};
    for (int k = 0; k < G.nh; k++) {
        for (int r = 0; r < G.seat[k].pads; r++) {
            if (G.seat[k].rcon[r] != me) continue;
            const int j = G.seat[k].rpad[r] % ON_CONSOLE_PADS;
            PadStatus loc = p[j];
            uint32_t jphys = g_jump_phys >> j & 1, tphys = (g_trick_phys >> 4 * j & 15), sig = g_trick_phys >> (TRICK_SIG_BIT + j) & 1;
            bool drives = r == 0 || (on_shared(&G.seat[k]) && on_gone(n, G.seat[k].rcon[0])); /* (the test drivers steer with the kart's first rider, or the one left in it) */
            if (G.bot && !G.testpad) {
                memset(&loc, 0, sizeof loc), loc.connected = true;
                if (drives && !(F < G.botwait && (G.round & 1) == (me == 0) && G.phase != PHASE_FINISH) && !padrec_bot(&loc, r13, k, F, G.phase == PHASE_FINISH) && (tbattle || g_onl_battle >= 0)) {
                    /* an arena has no course line for the bot: it wanders, in a battle using its item now and then; A is pressed again and again on the results */
                    loc.button = PAD_A, loc.stick_x = (int8_t)(60.0 * sin((double)(F + 90u * (uint32_t)k) / 70.0)), loc.stick_y = 0;
                    if (g_onl_battle >= 0 && (F + 45u * (uint32_t)k) % 90 < 4) loc.button |= PAD_X;
                    if (g_onl_battle >= 0 && G.phase == PHASE_FINISH) loc.button = F % 32 < 4 ? PAD_A : 0, loc.stick_x = 0;
                }
                if (!drives && on_shared(&G.seat[k])) { PadStatus q = {0}; padrec_bot(&q, r13, k, F, false); } /* (it follows the course from the start: taking over later it knows the way) */
                if (!drives && on_shared(&G.seat[k]) && G.phase == PHASE_FINISH) loc.button = F % 32 < 4 ? PAD_A : 0; /* (the passenger's console has its own results to pass) */
                if (tbattle) { /* test: the bot tries tricks too, and passes the results by */
                    uint32_t t = F + 37u * (uint32_t)(G.rider0[k] + r);
                    jphys = (t % 61) < 4;
                    tphys = (t % 47) < 6 ? 1u << (t / 47 % 4) : 0;
                    if (over) loc.button = F % 32 < 4 ? PAD_A : 0;
                }
            }
            if (G.testpad) { /* test: a repeatable pattern of steering, hops, jumps and trick buttons, different for each rider */
                uint32_t t = F + 37u * (uint32_t)(G.rider0[k] + r);
                loc.stick_x = (int8_t)(80.0 * sin((double)t / 45.0));
                loc.stick_y = 0;
                loc.button = PAD_A | ((t % 311) < 14 ? PAD_TRIGGER_R : 0) | ((t % 523) < 3 ? PAD_B : 0);
                jphys = (t % 197) < 6;
                tphys = (t % 101) < 5 ? (1u << (t / 101 % 4)) : 0;
            }
            if (G.prompt) memset(&loc, 0, sizeof loc), jphys = tphys = sig = 0;
            out[j].d[0] = (uint8_t)(loc.button & ~PAD_START), out[j].d[1] = (uint8_t)(loc.button >> 8);
            out[j].d[2] = (uint8_t)loc.stick_x, out[j].d[3] = (uint8_t)loc.stick_y;
            out[j].extra = (uint8_t)((jphys & 1) | (tphys & 15) << 1 | (sig & 1) << 5);
        }
    }
    on_input_local(n, LBL_RACE + F + (uint32_t)G.delay, out);
    /* Wait for the others' input for this frame (they sent it `delay` frames ago): the consoles then cannot drift apart by more
     * than the delay, each keeping to the slowest. Past the budget the frame goes on with a guess (late input, a lost packet). */
    uint64_t w0 = plat_now_ns(), sent = w0;
    for (;;) {
        bool all = true;
        int who = -1;
        for (int s = 0; s < ON_MAX_SLOTS; s++) {
            OnInput in;
            bool ex = false;
            if (F >= (uint32_t)G.delay /* nobody sends for the first frames: the labels start at frame + delay */ && s != me && console_live(n, s, LBL_RACE + F) && !(on_input_get(n, s, LBL_RACE + F, &in, &ex) && ex)) all = false, who = s;
        }
        uint64_t w = plat_now_ns() - w0;
        /* who is being waited for, until a frame has everyone's again (frames given up on do not end it) */
        if (all || G.finished || n->state != ON_RACE) G.stall_since = 0, G.stall_said = false;
        else {
            if (!G.stall_since) G.stall_since = w0;
            G.stall_who = who;
            if (!G.stall_said && plat_now_ns() - G.stall_since > STALL_SAY_NS) G.stall_said = true, rt_log("online: race %u: waiting for console %d (frame %u)", G.round, who, F);
        }
        if (all || G.finished || n->state != ON_RACE || on_host_over(n) || w > G.wait_ns) {
            if (w > 500000) G.stall_n++, G.stall_ms += (double)w / 1e6, G.stall_max = (double)w / 1e6 > G.stall_max ? (double)w / 1e6 : G.stall_max;
            if (!all && !G.finished) G.stall_late++; /* (a race that is over waits for nobody) */
            break;
        }
        if (plat_now_ns() - sent > 20000000ull) on_input_resend(n), sent = plat_now_ns(); /* (the others may be waiting on what was lost) */
        onl_unlock();
        plat_sleep_ns(150000);
        onl_lock();
    }
    /* 2b. the kart physics the game picks by how many screens THIS console has. Found 2026-12-15 (Ricky's two-controller PC): a console with
     * two screens gives every kart bump / wall values of (-140, 480, 13) at body +0x354 / +0x4e4 / +0x4e8, one screen (-120, 400, 20), so a kart
     * that touched a wall or a boost pad at the same frame went on differently on the two (kart error from frame ~1150 of the test race).
     * Every console runs the one-screen values. (Other counts: logged once, to learn them.) */
    for (int k = 0; k < G.nk; k++) {
        uint32_t b = kart_body(r13, k);
        if (!b) continue;
        float p0 = rdf(b + 0x354), p1 = rdf(b + 0x4e4), p2 = rdf(b + 0x4e8);
        if (p0 == -140.0f && p1 == 480.0f && p2 == 13.0f) wrf(b + 0x354, -120.0f), wrf(b + 0x4e4, 400.0f), wrf(b + 0x4e8, 20.0f);
        else if (!(p0 == -120.0f && p1 == 400.0f && p2 == 20.0f) && !G.phys_said) G.phys_said = true, rt_log("online: kart %d physics %g %g %g (not the one-screen or two-screen values)", k, (double)p0, (double)p1, (double)p2);
    }
    { /* test (MKDD_TOSS_TEST=frame): this console's first kart is "thrown about" (body +0x574 bit 0x80000, as a hit sets it) for 120 frames from there, to see
       * that no trick, jump or rear view goes through meanwhile (trick.c / camera.c log it) */
        static int toss_at = -1;
        if (toss_at < 0) { const char *t = getenv("MKDD_TOSS_TEST"); toss_at = t ? atoi(t) : 0; }
        uint32_t b = toss_at > 0 && F >= (uint32_t)toss_at && F < (uint32_t)toss_at + 120 && G.nk > 0 ? kart_body(r13, 0) : 0; /* (every console sets it, so the karts stay alike) */
        if (b) m_write_be(b + 0x574, 4, (uint32_t)m_read_be(b + 0x574, 4) | 0x80000u);
    }
    /* 3. every rider's pad for this frame: the game reads them through online_pad_status; the four ports carry the first four riders (what else reads a port sees the same on every console) */
    OnInput got[ON_MAX_SLOTS];
    bool have[ON_MAX_SLOTS] = {false};
    for (int s = 0; s < ON_MAX_SLOTS; s++) {
        bool ex = false;
        if (!console_live(n, s, LBL_RACE + F)) continue; /* (a console that left: its karts get no input) */
        have[s] = on_input_get(n, s, LBL_RACE + F, &got[s], &ex);
        if (have[s]) ex ? G.in_exact[s]++ : G.in_guess[s]++;
    }
    for (int k = 0; k < G.nh; k++)
        for (int r = 0; r < G.seat[k].pads; r++) {
            int rd = G.rider0[k] + r, c = G.seat[k].rcon[r], pd = G.seat[k].rpad[r];
            /* one of two consoles left the kart they shared: the player still in it has both seats, so it is driven on whoever is at the wheel
             * (the same on every console: it is that player's input) */
            if (on_shared(&G.seat[k]) && !console_live(n, c, LBL_RACE + F) && console_live(n, G.seat[k].rcon[!r], LBL_RACE + F)) c = G.seat[k].rcon[!r], pd = G.seat[k].rpad[!r];
            PadStatus q = {0};
            uint8_t extra = 0;
            q.connected = true;
            if (!have[c] && !console_live(n, c, LBL_RACE + F) && r == 0 && !G.finished && g_onl_arena < 0 && g_onl_battle < 0)
                padrec_bot(&q, r13, k, F, false); /* a console that left: its kart is driven on along the course by the computer (the same on every console: it reads the shared state). The game ends a race only when every person's kart has finished, so a kart left standing kept the others racing with no end (2026-12-15, the host quit with two guests still racing) */
            if (have[c]) {
                const OnPad *in = &got[c].p[pd % ON_CONSOLE_PADS];
                q.button = (uint16_t)((in->d[0] | in->d[1] << 8) & ~PAD_START); /* no pause: it would stop one console's race only */
                q.stick_x = (int8_t)in->d[2], q.stick_y = (int8_t)in->d[3];
                q.trigger_l = q.button & PAD_TRIGGER_L ? 255 : 0, q.trigger_r = q.button & PAD_TRIGGER_R ? 255 : 0;
                extra = in->extra;
            }
            G.rider[rd] = q, G.rider_extra[rd] = extra;
        }
    uint32_t jump = 0, trick = 0, jmask = 0xF, tmask = 0xF | 0xFu << TRICK_SIG_BIT;
    /* A race that is over is each console's own: its results answer to the controllers here. (Through the network, port 1 is the
     * host's: a console a moment behind when the host left the results could never leave them, and a cup stopped there.) */
    PadStatus mine = {0};
    mine.connected = true;
    for (int j = 0; j < ON_CONSOLE_PADS; j++) mine.button |= (uint16_t)(out[j].d[0] | out[j].d[1] << 8);
    if (out[0].d[2] || out[0].d[3]) mine.stick_x = (int8_t)out[0].d[2], mine.stick_y = (int8_t)out[0].d[3];
    for (int port = 0; port < 4; port++) {
        PadStatus q = {0};
        q.connected = true;
        if (port < G.nriders) {
            q = G.rider[port];
            jump |= (uint32_t)(G.rider_extra[port] & 1) << port;
            trick |= (uint32_t)(G.rider_extra[port] >> 1 & 15) << (4 * port) | (uint32_t)(G.rider_extra[port] >> 5 & 1) << (TRICK_SIG_BIT + port);
        }
        p[port] = G.finished && port == 0 ? mine : q;
    }
    g_onl_jump_mask = jmask, g_onl_jump = jump, g_onl_trick_mask = tmask, g_onl_trick = trick;
    g_jump_held = (g_jump_held & ~jmask) | jump;
    g_trick_pad = (g_trick_pad & ~tmask) | trick;
    if (G.err_n == 16) { /* test: the error after the push, every 6 frames */
        char t[200];
        int o = 0;
        for (int i = 0; i < 16; i++) o += snprintf(t + o, sizeof t - o, " %.0f", G.err_trace[i]);
        rt_log("online: TEST: error of my copy of the other kart after the push (1..6, 8, 10, 12, 18, 24, 36, 48, 60, 90, 120 frames):%s", t);
        G.err_n = 99;
    }
    if (F - G.last_log >= 300 && F) G.last_log = F, log_stats(n);
#undef MINE
}

/* ---- the race ----
 * The lobby holds everything a race needs, so no menu of the game is visited: from the title screen the race is written
 * into gRaceInfo the way the game's Wi-Fi mode does, the course is loaded and the race app is started, as the title
 * screen's own demo does (launch_frame below). */
#define AP_A 0x100
#define AP_START 0x1000
#define RACEINFO 0x803B145Cu

static void launch_reset(void) { G.go_step = G.go_t = 0; }
static void plan_restore(void);
static void abort_race(OnNode *n);

/* The race, built the way the game's Wi-Fi mode builds one (LANEntry::setRaceInfo, 0x801e5918), every console's karts, each rider on one of the game's 16 rider pads
 * (fed by online_pad_status), and a screen for each of this console's karts only. */
static const uint8_t CHAR_ID[LSV_CHARS] = {7, 8, 5, 6, 11, 12, 1, 2, 17, 18, 4, 3, 13, 14, 15, 16, 9, 10, 20, 19}; /* (lansel_view.c's) */
static const uint8_t KART_ID[LSV_KARTS] = {5, 13, 3, 11, 9, 15, 16, 17, 0, 8, 4, 12, 2, 10, 14, 6, 1, 7, 19, 18, 20};
#define FN_SET_RACE 0x8018c878u
#define FN_SET_KART 0x8018c904u
#define FN_SET_SCREEN 0x8018c548u
#define FN_SET_LEVEL 0x8018c994u
#define FN_UNUSED_SCREEN 0x8018caacu
#define FN_COMPRESS 0x801d1074u /* KartGamePad::compress(PADStatus, KartPadData) */

static bool race_setup(Ctx *c, uint8_t *M, OnNode *n, uint32_t mode, uint32_t level) {
    (void)M;
    OnSeat seat[ON_MAX_KARTS]; /* as at START: a console that drops while the course loads must not change one console's field and not another's */
    int nk = n->rnk, me = n->slot, mine[ON_CONSOLE_PADS], nmine = 0, riders = 0;
    memcpy(seat, n->rseat, sizeof seat);
    if (nk < 1 || (nk < 2 && !n->cfg[CFG_CPUS])) { rt_log("online: %d karts in the lobby: no race", nk); return false; }
    const bool any = (cfg_u32(n->cfg, CFG_EX) & ONL_EX_ANYKART) != 0;
    for (int k = 0; k < nk; k++) {
        G.seat[k] = seat[k], G.rider0[k] = riders, riders += seat[k].pads;
        if ((seat[k].console == me || seat[k].rcon[1] == me) && nmine < ON_CONSOLE_PADS) mine[nmine++] = k; /* (my screen: my kart, or the one I ride in) */
    }
    int nh = nk;
    OuiPick cpu[ON_MAX_KARTS];
    if (n->cfg[CFG_CPUS] && nk < ON_MAX_KARTS) { /* the karts past the players' are the computer's (a battle's: battle.c drives them) */
        uint32_t used = 0;
        for (int k = 0; k < nh; k++) {
            const OuiPick kt = seat_pick(n, &seat[k], any);
            used |= 1u << (kt.ch1 % LSV_CHARS) | 1u << (kt.ch2 % LSV_CHARS);
        }
        nk = ON_MAX_KARTS;
        cpu_field(cfg_u32(n->cfg, CFG_CPUSEED), used, nh, nk, any, cpu);
        for (int k = nh; k < nk; k++) G.seat[k] = (OnSeat){0}, G.rider0[k] = riders; /* (no riders' pads; the host reports them) */
    }
    G.nk = nk, G.nh = nh, G.nriders = riders;
    int screens = nmine == 3 ? 4 : nmine < 1 ? 1 : nmine; /* (three views: the fourth quarter has its own camera, as LANPlayInfo::getDisplayNum) */
    uint32_t sp = ctx_gpr(c, 1), r3 = ctx_gpr(c, 3);
    ctx_set_gpr(c, 1, sp - 0x40);
    m_write_be(sp - 0x40, 4, sp);
    {
        const uint32_t a[6] = {RACEINFO, mode, (uint32_t)nk, (uint32_t)nh, (uint32_t)screens, (uint32_t)nmine};
        ctx_call_guest(c, FN_SET_RACE, a, 6);
    }
    for (int k = nh; k < nk; k++) {
        const uint32_t a[7] = {RACEINFO, (uint32_t)k, KART_ID[cpu[k].kart % LSV_KARTS], CHAR_ID[cpu[k].ch1 % LSV_CHARS], 0, CHAR_ID[cpu[k].ch2 % LSV_CHARS], 0};
        ctx_call_guest(c, FN_SET_KART, a, 7);
        rt_log("online: kart %d: computer: %s + %s in the %s", k, LSV_CHAR_NAMES[cpu[k].ch1 % LSV_CHARS], LSV_CHAR_NAMES[cpu[k].ch2 % LSV_CHARS], LSV_KART_NAMES[cpu[k].kart % LSV_KARTS]);
    }
    for (int k = 0; k < nh; k++) {
        const OuiPick kt = seat_pick(n, &seat[k], any);
        uint32_t pad1 = (uint32_t)m_read_be(KART_PADS + 4u * (uint32_t)G.rider0[k], 4);
        uint32_t pad2 = seat[k].pads == 2 ? (uint32_t)m_read_be(KART_PADS + 4u * (uint32_t)(G.rider0[k] + 1), 4) : 0;
        const uint32_t a[7] = {RACEINFO, (uint32_t)k, KART_ID[kt.kart % LSV_KARTS], CHAR_ID[kt.ch1 % LSV_CHARS], pad1, CHAR_ID[kt.ch2 % LSV_CHARS], pad2};
        ctx_call_guest(c, FN_SET_KART, a, 7);
        rt_log("online: kart %d: %s (%s, %d rider%s): %s + %s in the %s", k, n->pl[seat[k].console].name, seat[k].console == me ? "here" : "away", seat[k].pads, seat[k].pads == 2 ? "s" : "",
               LSV_CHAR_NAMES[kt.ch1 % LSV_CHARS], LSV_CHAR_NAMES[kt.ch2 % LSV_CHARS], LSV_KART_NAMES[kt.kart % LSV_KARTS]);
        if (on_shared(&seat[k])) rt_log("online: kart %d is shared: %s drives, %s (console %d) is the passenger", k, n->pl[seat[k].console].name, n->pl[seat[k].rcon[1]].name, seat[k].rcon[1]);
    }
    for (int i = 0; i < screens; i++) {
        const uint32_t a[4] = {RACEINFO, (uint32_t)i, (uint32_t)(i < nmine ? mine[i] : 0), i < nmine ? 0u : 1u};
        ctx_call_guest(c, FN_SET_SCREEN, a, 4);
        if (i >= nmine) {
            const uint32_t b[2] = {RACEINFO, (uint32_t)i};
            ctx_call_guest(c, FN_UNUSED_SCREEN, b, 2);
        }
    }
    ctx_set_gpr(c, 1, sp), ctx_set_gpr(c, 3, r3);
    {
        const uint32_t a[2] = {RACEINFO, level}; /* RaceInfo::setRaceLevel: 0 50cc, 1 100cc, 2 150cc, 3 Mirror */
        ctx_call_guest(c, FN_SET_LEVEL, a, 2);
    }
    rt_log("online: race set up: %d karts, %d riders, %d screen%s here (race seed now %08x)", nk, riders, screens, screens == 1 ? "" : "s", (unsigned)m_read_be(RACEINFO + 4, 4));
    return true;
}

/* PadMgr::getPadData(rider, source, out): in an online race every rider's pad is the network's, packed by the game's own code */
uint64_t i_getPadData__6PadMgrFUcQ26PadMgr12KartPadInputP11KartPadData(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    (void)M;
    uint32_t rider = (uint32_t)a0 & 0xff, out = (uint32_t)a2;
    if (!g_onl_race || rider >= RIDERS) {
        ctx_call_orig(c, g_native_addr[NAT_getPadData__6PadMgrFUcQ26PadMgr12KartPadInputP11KartPadData]);
        return 0;
    }
    PadStatus q = G.rider[rider]; /* (written by race_frame, on this thread) */
    uint32_t sp = ctx_gpr(c, 1);
    ctx_set_gpr(c, 1, sp - 0x40);
    m_write_be(sp - 0x40, 4, sp);
    uint32_t st = sp - 0x20; /* a PADStatus of 12 bytes on the guest's stack */
    for (int i = 0; i < 12; i += 4) m_write_be(st + (uint32_t)i, 4, 0);
    m_write_be(st, 2, q.button);
    m_write_be(st + 2, 1, (uint8_t)q.stick_x), m_write_be(st + 3, 1, (uint8_t)q.stick_y);
    m_write_be(st + 6, 1, q.trigger_l), m_write_be(st + 7, 1, q.trigger_r);
    const uint32_t a[2] = {st, out};
    ctx_call_guest(c, FN_COMPRESS, a, 2);
    ctx_set_gpr(c, 1, sp);
    return 0;
}

/* ---- the title menu's network entry ----
 * The title menu (SceneTitle, cursor at +0x168) has a fourth entry, the game's network mode, with an adapter (+0x16c == 1).
 * It is always offered here: A on it opens the chooser (switch/menu_online.inc), the game's own mode or the online party.
 * Choosing the game's own hands the A back to the title menu.
 * The title menu asks BBAMgr::getState every frame (r13 - 0x55b8; state at +4: 0 no adapter, 1 or 2 an adapter) and sets +0x16c from
 * it, so with LAN mode off the entry was not there at all (2026-12-14: only LAN users could reach the online mode). The manager is
 * given an adapter for that one call, and put back. */
#define BBA_MGR_R13 0x55b8u
#define TITLE_NET 3
#define PAD_ALL 0x803B4410u /* the merged pads: +0x1c the buttons just pressed */
static volatile uint64_t s_title_ns;
static volatile bool s_title_sel, s_title_open, s_title_classic;
uint64_t i_titleMenu__10SceneTitleFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    (void)M;
    uint32_t t = (uint32_t)a0;
    bool busy = m_read_be(t + 0x169, 1) != 0; /* a memory card message is up */
    if (!busy) {
        m_write_be(t + 0x16c, 4, 1);
        uint32_t pressed = (uint32_t)m_read_be(PAD_ALL + 0x1c, 4);
        if (s_title_classic) {
            s_title_classic = false;
            m_write_be(t + 0x168, 1, TITLE_NET), m_write_be(PAD_ALL + 0x1c, 4, pressed | 0x100u);
        } else if (m_read_be(t + 0x168, 1) == TITLE_NET && (pressed & 0x1100u)) {
            static unsigned nth; /* (numbered: the log drops a line it has printed before) */
            s_title_open = true, rt_log("online: the network entry chosen on the title screen (%u)", ++nth);
            return 0;
        }
    }
    const uint32_t mgr = (uint32_t)m_read_be((uint32_t)RD(c, REG_R13, 4) - BBA_MGR_R13, 4);
    const bool lend = !g_lan_on && is_ram(mgr) && m_read_be(mgr + 4, 4) == 0;
    const uint32_t was0 = lend ? (uint32_t)m_read_be(mgr, 4) : 0;
    if (lend) m_write_be(mgr + 4, 4, 1), g_eth_probe = 1;
    ctx_call_orig(c, g_native_addr[NAT_titleMenu__10SceneTitleFv]);
    if (lend) g_eth_probe = 0, m_write_be(mgr, 4, was0), m_write_be(mgr + 4, 4, 0);
    s_title_sel = m_read_be(t + 0x168, 1) == TITLE_NET, s_title_ns = plat_now_ns();
    return 0;
}
bool onlui_title_item(bool *selected) {
    *selected = s_title_sel;
    return s_title_ns && plat_now_ns() - s_title_ns < 100000000ull; /* (the title menu ran in the last tenth of a second) */
}
bool onlui_title_take_open(void) {
    bool o = s_title_open;
    s_title_open = false;
    return o;
}
void onlui_title_classic(void) { s_title_classic = true; }

/* the rider on one of the game's pads (trick.c, hle.c: their jump and trick buttons), false outside an online race */
bool online_rider(uint32_t pad, uint32_t *extra, uint16_t *buttons) {
    if (!g_onl_race || !is_ram(pad)) return false;
    for (int r = 0; r < G.nriders && r < RIDERS; r++)
        if ((uint32_t)m_read_be(KART_PADS + 4u * (uint32_t)r, 4) == pad) {
            *extra = G.rider_extra[r], *buttons = G.rider[r].button;
            return true;
        }
    return false;
}

/* The starting grid: SceneCourseSelect::setStartNo (0x8016c598) shuffles the karts' start numbers (gRaceInfo +0xf0, a u16 each) when the course
 * is picked, from a random generator each console seeds from its own clock: two consoles put the karts on different slots (2026-12-11: karts 0 and 1
 * swapped columns, error ~500 units from the first frame, then drift). Every menu frame the numbers are put back in the order the race's seed makes
 * (a shuffle of 0..karts-1), the same on every console, and the race is built from them. Only while they are a permutation (the game has set them). */
static void fix_start_order(uint32_t seed) {
    uint32_t karts = (uint16_t)m_read_be(RACEINFO + 0x1c, 2);
    if (karts < 2 || karts > 8) return;
    uint16_t cur[8], mine[8];
    unsigned seen = 0;
    for (uint32_t i = 0; i < karts; i++) {
        cur[i] = (uint16_t)m_read_be(RACEINFO + 0xf0 + 2 * i, 2);
        if (cur[i] >= karts || (seen >> cur[i] & 1)) return; /* not set (yet): leave it */
        seen |= 1u << cur[i];
        mine[i] = (uint16_t)i;
    }
    uint32_t x = seed * 2654435761u + 12345u;
    for (uint32_t i = karts - 1; i > 0; i--) { /* Fisher-Yates */
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        uint16_t t = mine[i], j = (uint16_t)(x % (i + 1));
        mine[i] = mine[j], mine[j] = t;
    }
    bool same = true;
    for (uint32_t i = 0; i < karts; i++) same &= cur[i] == mine[i];
    if (same) return;
    static uint32_t logged;
    if (logged++ < 6) rt_log("online: start order %u,%u.. was the game's own, set to %u,%u.. from the seed", cur[0], cur[1], mine[0], mine[1]);
    for (uint32_t i = 0; i < karts; i++) m_write_be(RACEINFO + 0xf0 + 2 * i, 2, mine[i]);
}

/* The launch, once a frame of the title screen (SceneTitle::calc, before the game's own) while a start is on. The course
 * loads in the background behind the fade, as the demo's does; the race app is started when it is in. Returns true once
 * the race is under way: the title screen then takes no more input. */
#define FN_SEQINFO_INIT 0x8013FB04u
#define FN_ARC_DONE 0x801CEE1Cu   /* ResMgr::isFinishLoadingArc(ArchiveId) */
#define FN_ALL_DONE 0x801D9944u   /* SequenceApp::checkFinishAllLoading() */
#define FN_BGM_FADE 0x801168D0u   /* the title music out over n frames */
#define FN_RACE_APP 0x801CCEE0u   /* AppMgr::setNextApp(RaceApp) */
#define SEQINFO 0x803B0F34u
#define ITEM_SETTING 0x803BC1C9u  /* the save's item setting, copied to gRaceInfo +0x14 */
#define TRICK_SLOT_ID 0x3a        /* the trick tracks are played on Cookie Land's slot (trick.c) */

/* A race that was being loaded will not be run (the host left, or nobody came): the screen is faded out for it and the course half in, so the
 * game goes back to the title by its soft reset and the lobby page comes up. */
static void abort_race(OnNode *n) {
    if (!G.ui) return;
    if (on_in_race(n)) on_end_race(n);
    rt_log("online: race %u: given up while it loaded (%s)", G.round + 1, n->state == ON_FAILED ? on_reason_name(n->reason) : G.reason);
    if (n->state == ON_FAILED && !G.reason[0]) snprintf(G.reason, sizeof G.reason, "%s", on_reason_name(n->reason));
    launch_reset();
    G.reset_pending = G.quit_back = true, G.back_frames = 0;
    G.returned = G.want_ready = G.cup_again = false;
}
static bool launch_lost(const OnNode *n) { return G.go_step && !G.racing && n->state != ON_LOADING && n->state != ON_RACE; }

static bool launch_frame(Ctx *c, uint8_t *M, OnNode *n) {
    uint32_t r13 = ctx_gpr(c, 13);
    if (G.go_step == 2) return true;
    if (G.go_step == 1) {
        if (G.abort_load && G.go_t == 4 && G.abort_load == (n->host ? 1 : 2) && G.round == 0) {
            rt_log("online: TEST: leaving while the course loads");
            G.abort_load = 0, on_leave(n);
            return true;
        }
        if (++G.go_t < 16) return true;
        uint32_t sp = ctx_gpr(c, 1);
        ctx_set_gpr(c, 1, sp - 0x40);
        m_write_be(sp - 0x40, 4, sp);
        const uint32_t arc[1] = {3}, seq[1] = {(uint32_t)m_read_be(r13 - 0x5600, 4)};
        ctx_call_guest(c, FN_ARC_DONE, arc, 1);
        bool in = (ctx_gpr(c, 3) & 0xff) != 0;
        if (in) ctx_call_guest(c, FN_ALL_DONE, seq, 1), in = (ctx_gpr(c, 3) & 0xff) != 0;
        if (in) {
            m_write_be(r13 - 0x566c, 4, (uint32_t)m_read_be(r13 - 0x566c, 4) | 1u);
            ctx_call_guest(c, FN_RACE_APP, seq, 0);
            G.go_step = 2;
            rt_log("online: race %u: course loaded after %u frames, starting it", G.round + 1, G.go_t);
        } else if (G.go_t > 1800) {
            snprintf(G.reason, sizeof G.reason, "THE COURSE DID NOT LOAD");
            rt_log("online: race %u: the course did not load", G.round + 1);
            on_leave(n);
        }
        ctx_set_gpr(c, 1, sp);
        return true;
    }
    if (track_missing(n)) { /* (the host changed course and started before this console's "not ready" reached it) */
        snprintf(G.reason, sizeof G.reason, "YOU DON'T HAVE THE HOST'S TRACK");
        rt_log("online: the host's custom track is not on this console: leaving");
        on_leave(n);
        return false;
    }
    uint32_t seed = (uint32_t)n->cfg[4] | (uint32_t)n->cfg[5] << 8 | (uint32_t)n->cfg[6] << 16 | (uint32_t)n->cfg[7] << 24;
    seed = (seed ? seed : 0x4d4b4f00u ^ ((uint32_t)n->session << 12)) | 1u;
    g_onl_seed = seed, g_onl_cpus = n->cfg[CFG_CPUS] != 0; /* (before the course loads: battle.c, route.c) */
    bool battle = g_onl_battle >= 0, trick = g_onl_arena >= 0;
    uint32_t mode = battle ? BTYPE_MODE[g_onl_btype] : trick ? 4u : 3u;
    uint32_t level = (uint32_t)(n->cfg[CFG_RULES] >> 4 & 3);
    if (trick) level = level < 2 ? 2 : level; /* (the tracks are built for 150cc) */
    uint32_t sp = ctx_gpr(c, 1), r3 = ctx_gpr(c, 3), r4 = ctx_gpr(c, 4);
    ctx_set_gpr(c, 1, sp - 0x40);
    m_write_be(sp - 0x40, 4, sp);
    trick_comp_set(c, M, trick);
    G.trick_on = trick;
    if (trick) g_trick_pick = (uint32_t)g_onl_arena, trick_pick(c, M, g_onl_arena);
    {
        const uint32_t a[1] = {SEQINFO};
        ctx_call_guest(c, FN_SEQINFO_INIT, a, 1);
    }
    bool ok = race_setup(c, M, n, mode, level);
    if (ok) {
        m_write_be(RACEINFO + 4, 4, seed);
        fix_start_order(seed);
        m_write_be(RACEINFO + 0x14, 4, (uint32_t)(n->cfg[CFG_LAPS] >> 4 & 3));
        uint32_t id, order = 2;
        if (battle) id = ONL_ARENA_ID[g_onl_battle % ONL_ARENAS];
        else if (trick) id = TRICK_SLOT_ID;
        else {
            int code = (int16_t)cfg_code(n->cfg, 0);
            id = CT_SLOTS[CT_IS_STOCK(code) ? CT_STOCK_SLOT(code) : 0].id; /* a custom track: customtrack.c loads it in place of the slot's */
            if (!G.plan_set) G.plan_set = true, G.prev_mode = g_ct_mode, G.prev_single = g_ct_single;
            g_ct_mode = 1, g_ct_single = code;
            int per[ON_MAX_SLOTS] = {0}; /* split screen on any console: the lower-detail copy on all of them (the same course everywhere) */
            for (int k = 0; k < n->rnk; k++)
                if (++per[n->rseat[k].console] >= 2) order = 1;
        }
        const uint32_t audio[2] = {(uint32_t)m_read_be(r13 - 0x5dc8, 4), 15};
        ctx_call_guest(c, FN_BGM_FADE, audio, 2);
        uint32_t fader = (uint32_t)m_read_be((uint32_t)m_read_be(r13 - 0x56b0, 4) + 4, 4);
        if (is_ram(fader)) {
            const uint32_t a[2] = {fader, 15};
            ctx_call_guest(c, (uint32_t)m_read_be((uint32_t)m_read_be(fader, 4) + 0x10, 4), a, 2);
        }
        ctx_set_gpr(c, 3, id), ctx_set_gpr(c, 4, order);
        i_loadCourseData__6ResMgrF9ECourseIDQ26ResMgr11CourseOrder(c, M, id, order, 0, 0, 0, 0, 0, 0);
        G.go_step = 1, G.go_t = 0;
        rt_log("online: race %u: launching mode %u, class %u, course 0x%x (order %u), seed %08x", G.round + 1, mode, level, id, order, seed);
    } else {
        snprintf(G.reason, sizeof G.reason, "NOT ENOUGH KARTS");
        on_leave(n);
    }
    ctx_set_gpr(c, 1, sp), ctx_set_gpr(c, 3, r3), ctx_set_gpr(c, 4, r4);
    return ok;
}

/* The online screens' sounds: asked for by the menu (the main thread), played here (the game thread) as the game's menus play theirs */
volatile bool g_onl_menu;
static uint32_t s_se[8], s_se_in, s_se_out;
void onlui_sound(uint32_t id) {
    const uint32_t in = s_se_in;
    if (in - __atomic_load_n(&s_se_out, __ATOMIC_ACQUIRE) >= 8) return;
    s_se[in & 7] = id;
    __atomic_store_n(&s_se_in, in + 1, __ATOMIC_RELEASE);
}
static void sounds_play(Ctx *c) {
    while (s_se_out != __atomic_load_n(&s_se_in, __ATOMIC_ACQUIRE)) {
        const uint32_t id = s_se[s_se_out & 7];
        __atomic_store_n(&s_se_out, s_se_out + 1, __ATOMIC_RELEASE);
        const uint32_t audio = (uint32_t)m_read_be((uint32_t)ctx_gpr(c, 13) - 0x5dc8, 4);
        if (!is_ram(audio)) continue;
        const uint32_t sp = (uint32_t)ctx_gpr(c, 1), r3 = (uint32_t)ctx_gpr(c, 3), r4 = (uint32_t)ctx_gpr(c, 4);
        const uint32_t a[2] = {audio, id};
        ctx_set_gpr(c, 1, sp - 0x40);
        ctx_call_guest(c, 0x80115E74u, a, 2); /* GameAudio::Main::startSystemSe */
        ctx_set_gpr(c, 1, sp), ctx_set_gpr(c, 3, r3), ctx_set_gpr(c, 4, r4);
        rt_log("online: menu sound %05x", id);
    }
}

uint64_t i_calc__10SceneTitleFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    (void)M;
    bool going = false;
    sounds_play(c);
    if (G.on) {
        onl_lock();
        OnNode *n = onl_node();
        if (n->state == ON_LOADING) going = launch_frame(c, M, n);
        else {
            if (launch_lost(n)) abort_race(n);
            launch_reset();
            if (G.trick_on) G.trick_on = false, trick_comp_set(c, M, false); /* back on the title: the game's stages again */
            if (G.quit_back && !G.reset_pending && ++G.back_frames > 30) G.quit_back = false, G.returned = true, rt_log("online: back on the title screen after leaving");
        }
        onl_unlock();
    }
    { /* (tools/lan_menu_test.ps1 looks for this line: the title must go on once the online screens are closed) */
        static bool held;
        static unsigned nth;
        if (g_onl_menu) held = true;
        else if (held) held = false, rt_log("online: the title screen runs again (%u)", ++nth);
    }
    if (!going && !g_onl_menu) ctx_call_orig(c, g_native_addr[NAT_calc__10SceneTitleFv]); /* (behind the online screens: no attract demo) */
    return 0;
}

static void plan_restore(void) {
    if (!G.plan_set) return;
    g_ct_mode = G.prev_mode, g_ct_single = G.prev_single, G.plan_set = false;
}

/* a race of this session, as launch_frame made it (not the title's attract demo, which runs a race scene with no players) */
static bool our_race(uint32_t phase) {
    if (!phase) return false;
    uint32_t mode = g_onl_battle >= 0 ? BTYPE_MODE[g_onl_btype] : g_onl_arena >= 0 ? 4 : 3; /* the battle, a balloon battle on a trick track, a Versus race */
    return (uint32_t)m_read_be(RACEINFO + 8, 4) == mode && (uint16_t)m_read_be(RACEINFO + 0x1e, 2) >= 1; /* (one: two consoles in one kart against the computer) */
}

/* Test (MKDD_ONLINE_UITEST=host|guest): what a player does in the lobby page, by itself: open or join, ready up once on the title screen, the host
 * starts when everyone is. Called without the lock (the menu's calls take it). */
static void uitest_frame(void) {
    static uint32_t frames, title, retry;
    static bool readied, started, inrace;
    static int round;
    frames++;
    OnlUi u;
    onlui_get(&u);
    if (u.state == OUI_STARTING || u.state == OUI_RACING) inrace = true;
    if (u.state == OUI_LOBBY && inrace) { /* back from a race: the next round (a rematch) or done */
        inrace = false, readied = started = false, round++;
        if (round > G.rematch) readied = started = true; /* no more: stay in the lobby */
        else if (G.uitest == 1 && G.cup_sel < 0) onlui_set_course(G.kind != ONL_RACE ? round : CT_STOCK(round)), rt_log("online: uitest: rematch %d, course %d", round, round);
    }
    if (G.end_test == 2 && u.host && u.race_live && u.state == OUI_LOBBY) { /* test: the host that left ends the others' race too */
        static uint32_t since;
        if (++since == 300) onlui_end_race();
    }
    title = u.at_title ? title + 1 : 0;
    if (G.uitest == 1 && u.state == OUI_IDLE && frames > 30) onlui_host();
    if (G.uitest == 2 && (u.state == OUI_IDLE || u.state == OUI_FAILED) && frames > 30 && frames > retry) {
        retry = frames + 120;
        if (u.state == OUI_FAILED) onlui_leave();
        onlui_join_addr(G.uijoin);
    }
    if (G.ride_to && u.state == OUI_LOBBY && !u.riding) { /* sit down in that kart as soon as it is there, then ready up */
        onl_lock();
        if (on_ride(onl_node(), (uint8_t)G.ride_to)) rt_log("online: uitest: riding with console %d, kart %d", ON_RIDE_SLOT(G.ride_to), ON_RIDE_LOCAL(G.ride_to));
        onl_unlock();
        return;
    }
    if (u.state == OUI_LOBBY && !readied && title > 240) readied = true, onlui_ready(true), rt_log("online: uitest: ready");
    { /* test (MKDD_ONLINE_LAPSLATE=n): the host picks n laps in the lobby after the others joined (a player does it by the menu), a second before the start */
        static int late = -1;
        static uint32_t late_at;
        if (late < 0) { const char *e = getenv("MKDD_ONLINE_LAPSLATE"); late = e ? atoi(e) & 7 : 0; if (late) G.laps = 0; }
        if (late > 0 && u.state == OUI_LOBBY && u.host && u.count >= G.players && !late_at) onlui_set_rules(late, G.tricks, G.jump), late_at = frames, rt_log("online: uitest: laps %d picked in the lobby", late);
        if (late > 0 && (!late_at || frames < late_at + 60)) goto no_start;
    }
    if (u.state == OUI_LOBBY && u.host && u.can_start && u.count >= G.players && !started) started = true, onlui_start();
no_start:
    if (u.state == OUI_IDLE) readied = started = false;
}

/* Once a PADRead. phase: the race director's phase (0: no race scene), r13: the guest's small data base */
/* Test (MKDD_ONLINE_TITLETEST=1): Start on the title screen, down to the network entry, A. */
static void title_test(PadStatus *p0) {
    static int on = -1; /* frames to sit on the menu first (screen captures) */
    static uint32_t f;
    if (on < 0) { const char *e = getenv("MKDD_ONLINE_TITLETEST"); on = e ? atoi(e) : 0; }
    static bool done; /* opened once: the autopilot drives the title screen afterwards */
    if (G.racing) done = true; /* (in a race + asks to leave it: no more scripted presses) */
    if (!on || done) return;
    ++f;
    p0->connected = true;
    bool sel, menu = onlui_title_item(&sel);
    if (!menu && f >= 600 && f % 120 < 8 && f < 2400) p0->button |= AP_START; /* (until the title menu is up) */
    static uint32_t t;
    if (!menu || f < 700) return;
    if (++t < (uint32_t)on) return;
    if (t % 40 < 6 && !sel && t < (uint32_t)on + 400) p0->stick_y = -100;
    static bool pressed;
    if (sel && t % 40 >= 20 && t % 40 < 26) p0->button |= AP_A, pressed = true;
    else if (pressed) done = true;
}

void online_pad_frame(PadStatus p[4], uint32_t phase, uint32_t r13) {
    if (!G.init) env_init();
    if (G.uitest) uitest_frame();
    title_test(&p[0]);
    if (!G.on) return;
    onl_lock();
    OnNode *n = onl_node();
    uint64_t t = plat_now_ns();
    { /* the gameplay rules of the session: the host's (its lobby's cfg), the game's own outside one; the settings of this console's own menu do not count */
        bool sess = n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT || n->state == ON_LOADING || n->state == ON_RACE;
        bool theirs = G.ui && (!n->host || n->state == ON_LOADING || n->state == ON_RACE); /* (a race runs by what it was started with) */
        g_onl_rules = sess;
        /* LAN mode played earlier in this run of the app: its flag stays on, and with it the laps, tricks, coins and cheats were the game's own
         * here and the host's on the others (2026-12-15: 1 lap on the host, 3 on the guests). LAN mode sets it again if it is played again (eth.c). */
        if (sess && g_lan_play) g_lan_play = 0, rt_log("online: LAN mode was played before this session: its hold on the gameplay rules is off");
        g_onl_cpus = sess && n->cfg[CFG_CPUS]; /* (the host's own cfg too: battle.c must see the same on every console) */
        g_onl_laps = theirs ? (uint32_t)(n->cfg[2] & 7) : (uint32_t)G.laps;
        { /* test (MKDD_TEST_LAPS=n): this console runs n laps whatever the host chose: its race goes on after the host's has ended */
            static int tl = -1;
            if (tl < 0) { const char *e = getenv("MKDD_TEST_LAPS"); tl = e ? atoi(e) & 7 : 0; }
            if (tl) g_onl_laps = (uint32_t)tl;
        }
        g_onl_tricks = theirs ? (uint32_t)(n->cfg[3] & 3) % 3 : (uint32_t)G.tricks;
        g_onl_jump_pow = theirs ? (uint32_t)(n->cfg[3] >> 2 & 3) : (uint32_t)G.jump;
        g_onl_ex = !sess ? 0 : theirs ? cfg_u32(n->cfg, CFG_EX) : G.ex;
        if (sess) any_kart_sync(n);
    }
    { /* Trick Style: the battle's track, for the menus on the way to it and the battle itself */
        bool going = on_in_race(n);
        g_onl_arena = going && n->cfg[CFG_MODE] == ONL_TRICK ? cfg_s16(n->cfg, CFG_COURSE) & (TRICK_TRACKS - 1) : -1;
        g_onl_battle = going && n->cfg[CFG_MODE] == ONL_BATTLE ? (cfg_s16(n->cfg, CFG_COURSE) & 0x7fff) % ONL_ARENAS : -1;
        g_onl_btype = n->cfg[CFG_BTYPE] % ONL_BTYPES;
        g_onl_loading = G.ui && n->state == ON_LOADING;
    }
    { /* GeographyObjManager::calc skips a computer kart's collisions with course objects and most items when it is farther than this from
       * every human kart (ObjUtility::chkAvailableEnemyByDistande, the threshold at r13 - 0x76c8). The distances are between the karts' model
       * matrices, which a console works out for what it draws, so the consoles skipped different karts and a shell hit on one only. In an
       * online race nothing is skipped; the game's own value comes back after. */
        static uint32_t game_dist;
        uint32_t at = r13 - 0x76c8u, huge = 0x7149f2cau /* 1e30f */, now = (uint32_t)m_read_be(at, 4);
        if (on_in_race(n)) {
            if (now != huge) game_dist = now, m_write_be(at, 4, huge);
        } else if (game_dist && now == huge) m_write_be(at, 4, game_dist), game_dist = 0;
    }
    /* (the menus on the way are the 2 player Versus ones; in the race, a port for each of the first four riders) */
    g_onl_conn = G.racing && G.nriders > 2 ? (1u << (G.nriders < 4 ? G.nriders : 4)) - 1 : on_in_race(n) ? 3u : 0u;
    if (G.quit_back) /* the screen is covered on the way back (onlui_returning): no press may reach the title behind it */
        for (int i = 0; i < 4; i++) p[i].button = 0, p[i].stick_x = p[i].stick_y = 0;
    if (launch_lost(n)) abort_race(n);
    if (G.reset_pending) { /* the game's own soft reset (as lanpause.c's QUIT): the race is dropped, the title screen comes up */
        if (!m_read_be(RESET_STATE, 4) && !m_read_be(RESET_STATE + 9, 1)) {
            m_write_be(RESET_STATE + 8, 1, 0), m_write_be(RESET_STATE, 4, 1);
            G.reset_pending = false;
            rt_log("online: race %u: soft reset, back to the title screen", G.round);
        }
    }
    if (G.cfg_stale && n->state == ON_LOBBY_HOST) G.cfg_stale = false, put_cfg(n, next_course(), 0);
    if (G.mode == 3 && n->state == ON_IDLE && t - G.t_find > 1000000000ull) {
        G.t_find = t;
        on_find(n);
        if (n->nfound) on_join(n, n->found[0].addr), rt_log("online: found \"%s\", joining", n->found[0].name);
    }
    if (n->state == ON_FAILED) {
        static bool said;
        if (!said) rt_log("online: failed: %s", on_reason_name(n->reason)), said = true;
    }
    if (!G.ui && (n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT) && !G.auto_sel) {
        G.want_ready = true, push_choice(n); /* the test start: ready at once */
        G.auto_sel = true;
    }
    if (n->state == ON_LOBBY_CLIENT && !G.joined_log) G.joined_log = true, rt_log("online: joined as slot %d", n->slot);
    cup_lobby(n);
    if (G.ui && (n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT) && n->slot >= 0) push_choice(n); /* my choices into the lobby (nothing is sent unless they changed) */
    if (!G.ui && n->state == ON_LOBBY_HOST && !G.started_log && on_count(n) >= G.players && on_all_ready(n)) {
        G.started_log = true;
        rt_log("online: %d players in, starting the session", on_count(n));
        put_cfg(n, next_course(), 0);
        on_host_start(n);
    }
    if (G.racing) {
        if ((n->state == ON_FAILED || n->state == ON_IDLE) && phase != 0 && !G.finished) { /* the session went under me: not to race on alone */
            leave_race(n, "THE HOST LEFT");
        } else if (on_host_over(n) && phase != 0 && (!G.finished || n->ended)) { /* the host's race ended and it went back to its lobby with mine still running: nobody is left to wait for (2026-12-15: the guests froze here) */
            leave_race(n, "THE HOST ENDED THE RACE");
        } else if (phase == 0 || n->state != ON_RACE) end_race(n);
        else {
            if (G.want_quit && G.want_end && on_host_end(n)) rt_log("online: race %u: the host ends it for everyone at frame %u", G.round, G.frame);
            if (G.want_quit) leave_race(n, NULL);
            else check_gone(n);
            if (G.racing) G.phase = phase, race_frame(n, p, r13);
        }
    } else if (n->state == ON_LOADING) {
        if (our_race(phase)) {
            if (barrier(n)) launch_reset(), G.phase = phase, race_frame(n, p, r13);
            else {
                if (n->state != ON_FAILED) snprintf(G.reason, sizeof G.reason, "THE OTHERS DID NOT COME");
                if (G.ui) abort_race(n);
                else on_end_race(n), launch_reset();
                plan_restore();
            }
        } else if (G.ui && phase != 0 && !G.go_step) { /* the title's demo race is playing: end it, the launch is the title screen's */
            static uint32_t demo;
            if (++demo % 40 < 6) p[0].button |= AP_START;
        }
    } else if (G.plan_set) plan_restore();
    onl_unlock();
}

/* ---- the − menu's side (online_ui.h) ---- */
static bool ui_open(void) {
    if (!G.init) env_init();
    if (G.mode) return false; /* the test environment owns the session */
    if (!onl_is_open() && !onl_open(G.uname, content_fp())) {
        snprintf(G.reason, sizeof G.reason, "NO NETWORK");
        return false;
    }
    G.ui = G.on = true;
    return true;
}
/* my choices into the lobby: ready only on the title screen (the start must be able to reach the race) */
/* ANY KART on or off in the lobby: this console's karts fitted to it and sent again */
/* a kart the player picked that its drivers cannot take: to pick again, not swapped for another one unasked */
static void kart_lost(int i) { if (!G.autopick) G.open[i] |= OUI_OPEN_KART; }
/* a new lobby: nothing is picked */
static void picks_clear(void) { if (!G.autopick) { static unsigned nth; memset(G.open, 7, sizeof G.open), rt_log("online: a new lobby (%u): no drivers or karts picked", ++nth); } } /* (numbered: the log leaves out a line said before) */
/* what is left to pick on my kart i: riding along, only the passenger (this console's first driver); with another console's passenger, not that one */
static unsigned open_left(const OnNode *n, int i) {
    if (n->slot < 0) return G.open[i];
    if (n->pl[n->slot].ride) return G.open[0] & OUI_OPEN_DRIVER;
    for (int r = 0; r < ON_MAX_SLOTS; r++)
        if (n->pl[r].used && n->pl[r].ride == ON_RIDE(n->slot, i)) return G.open[i] & (OUI_OPEN_DRIVER | OUI_OPEN_KART);
    return G.open[i];
}
static bool all_chosen(const OnNode *n) {
    for (int i = 0; i < G.nlocal; i++) if (open_left(n, i)) return false;
    return true;
}
static void any_kart_sync(OnNode *n) {
    if (n->state != ON_LOBBY_HOST && n->state != ON_LOBBY_CLIENT) return;
    bool any = ((n->host ? G.ex : cfg_u32(n->cfg, CFG_EX)) & ONL_EX_ANYKART) != 0;
    if (any == G.any_kart) return;
    G.any_kart = any;
    for (int i = 0; i < ON_CONSOLE_PADS; i++) {
        uint8_t was = G.pick[i].kart;
        pick_fix(&G.pick[i], any);
        if (was != G.pick[i].kart) kart_lost(i);
        if (i < G.nlocal && was != G.pick[i].kart) G.want_ready = false;
    }
    if (G.ui) push_choice(n);
}
static void push_choice(OnNode *n) {
    OnKart k[ON_CONSOLE_PADS] = {{0}};
    if (!n->sel_pending) { /* the seats as the host has them: one player when I ride along, and no second one of mine in a kart that has a passenger */
        const OnPlayer *q = &n->pl[n->slot];
        if (q->ride && my_pads() != 1) layout_set(1, 0);
        for (int i = 0; !q->ride && i < G.nlocal && i < q->nk; i++)
            if (G.kpads[i] == 2 && q->k[i].pads == 1 && !on_seat_open(n, ON_RIDE(n->slot, i), -1)) G.kpads[i] = 1; /* (not open: somebody sits there) */
    }
    for (int i = 0; i < G.nlocal; i++) k[i] = (OnKart){(uint8_t)G.kpads[i], {G.pick[i].ch1, G.pick[i].ch2}, G.pick[i].kart, G.open[i]};
    on_select(n, k, G.nlocal, G.want_ready && (!G.ui || all_chosen(n)) && !track_missing(n) && (!G.ui || scene_now() == 0)); /* (ready only on the title screen: the start must reach this console) */
}
static void put_cfg(OnNode *n, int course, uint32_t seed) {
    uint8_t cfg[ON_CFG] = {0};
    cfg[CFG_COURSE] = (uint8_t)course, cfg[CFG_COURSE + 1] = (uint8_t)((uint16_t)course >> 8);
    cfg[CFG_LAPS] = (uint8_t)(G.laps | (m_read_be(ITEM_SETTING, 1) & 3) << 4), cfg[CFG_RULES] = (uint8_t)(G.tricks | G.jump << 2 | G.cc << 4);
    cfg_put32(cfg, CFG_SEED, seed);
    cfg_put32(cfg, CFG_EX, G.ex);
    cfg[CFG_MODE] = (uint8_t)G.kind, cfg[CFG_BTYPE] = (uint8_t)G.btype;
    cfg[CFG_CPUS] = G.cpus;
    cfg_put32(cfg, CFG_CPUSEED, G.cpu_seed);
    if (G.kind == ONL_RACE) cfg_put32(cfg, CFG_KEYS, track_key(course));
    if (G.cup_sel >= 0) {
        cfg[CFG_CUP] = 1, cfg[CFG_DONE] = (uint8_t)G.cup_done;
        for (int i = 0; i < ON_MAX_KARTS; i++) cfg_put32(cfg, CFG_PTS + 4 * i, G.cup_pts[i]), cfg_put32(cfg, CFG_GAIN + 4 * i, G.cup_gain[i]);
        for (int i = 0; i < 4; i++) {
            cfg[CFG_CODES + 2 * i] = (uint8_t)G.cup_code[i], cfg[CFG_CODES + 2 * i + 1] = (uint8_t)((uint16_t)G.cup_code[i] >> 8);
            if (G.kind == ONL_RACE) cfg_put32(cfg, CFG_KEYS + 4 + 4 * i, track_key(G.cup_code[i]));
        }
        snprintf((char *)cfg + CFG_NAME, 20, "%s", G.cup_name);
    }
    on_set_cfg(n, cfg);
}

void onlui_host(void) {
    if (!ui_open()) return;
    onl_lock();
    OnNode *n = onl_node();
    if (n->state != ON_LOBBY_HOST && n->state != ON_LOBBY_CLIENT) {
        G.reason[0] = 0, G.finding = false, G.want_ready = false, G.cup_again = false;
        picks_clear();
        on_host(n);
        cup_restart();
        put_cfg(n, next_course(), 0);
        push_choice(n);
    }
    onl_unlock();
}
void onlui_find(void) {
    if (!ui_open()) return;
    onl_lock();
    OnNode *n = onl_node();
    if (n->state == ON_IDLE || n->state == ON_FAILED) {
        n->state = ON_IDLE, G.finding = true, G.reason[0] = 0, G.t_findui = 0;
        n->nfound = 0;
    }
    onl_unlock();
}
void onlui_stop(void) { G.finding = false; }
bool onlui_take_returned(void) { bool r = G.returned && !G.uitest && scene_now() == 0; if (r || G.uitest) G.returned = false; return r; } /* (waits for the title screen: a menu up before it would hold the game on its way there) */ /* (the test calls the lobby itself: an open menu would stop the game) */
void onlui_join(int i) {
    if (!ui_open()) return;
    onl_lock();
    OnNode *n = onl_node();
    if (i >= 0 && i < n->nfound && (n->state == ON_IDLE || n->state == ON_FAILED)) {
        G.finding = false, G.reason[0] = 0, G.want_ready = false;
        picks_clear();
        on_join(n, n->found[i].addr);
    }
    onl_unlock();
}
bool onlui_join_addr(const char *text) {
    bool ok;
    OnAddr a = onl_parse_addr(text, &ok);
    if (!ok) return false;
    if (!ui_open()) return true;
    onl_lock();
    OnNode *n = onl_node();
    if (n->state == ON_IDLE || n->state == ON_FAILED) G.finding = false, G.reason[0] = 0, G.want_ready = false, picks_clear(), on_join(n, a);
    onl_unlock();
    return true;
}
void onlui_leave(void) {
    G.finding = false;
    if (!G.ui || !onl_is_open()) return;
    onl_lock();
    OnNode *n = onl_node();
    if (G.racing) end_race(n);
    bool loading = G.go_step && !G.racing; /* a course half loaded and the screen faded out: only the soft reset gets back from there */
    on_leave(n);
    n->state = ON_IDLE;
    G.reason[0] = 0, G.want_ready = false, G.cup_again = false, G.cup_seen = 0;
    if (loading) abort_race(n);
    plan_restore(), launch_reset();
    onl_unlock();
}
static void choice_out(void) {
    if (!G.ui || !onl_is_open()) return;
    onl_lock();
    OnNode *n = onl_node();
    if (n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT) push_choice(n);
    onl_unlock();
}
static bool riding(void) {
    if (!G.ui || !onl_is_open()) return false;
    onl_lock();
    OnNode *n = onl_node();
    bool r = n->slot >= 0 && n->pl[n->slot].ride;
    onl_unlock();
    return r;
}
int onlui_free_seats(uint8_t *code, char (*name)[OUI_NAME], int max) {
    int c = 0;
    if (!G.ui || !onl_is_open() || my_pads() != 1) return 0;
    onl_lock();
    OnNode *n = onl_node();
    if ((n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT) && n->slot >= 0)
        for (int i = 1; i <= ON_MAX_SLOTS * ON_CONSOLE_PADS && c < max; i++) {
            if (!on_seat_open(n, (uint8_t)i, n->slot)) continue;
            const char *nm = n->pl[ON_RIDE_SLOT(i)].name;
            if (ON_RIDE_LOCAL(i)) snprintf(name[c], OUI_NAME, "%.12s %d", nm, ON_RIDE_LOCAL(i) + 1); /* (a console's second kart) */
            else snprintf(name[c], OUI_NAME, "%.15s", nm);
            code[c++] = (uint8_t)i;
        }
    onl_unlock();
    return c;
}
bool onlui_ride(uint8_t code) {
    if (!G.ui || !onl_is_open() || my_pads() != 1) return false;
    onl_lock();
    OnNode *n = onl_node();
    bool ok = false;
    if ((n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT) && n->slot >= 0 && (code ? on_seat_open(n, code, n->slot) : on_kart_room(n, n->slot))) ok = on_ride(n, code);
    if (ok) G.want_ready = false, rt_log("online: seat: %s", code ? n->pl[ON_RIDE_SLOT(code)].name : "a kart of my own");
    onl_unlock();
    return ok;
}
void onlui_choose(int kart, const OuiPick *pick, unsigned got) {
    if (kart < 0 || kart >= ON_CONSOLE_PADS) return;
    const uint8_t had = G.pick[kart].kart;
    if (kart == 0 && riding()) { /* the passenger is mine to pick: it goes out as this console's first driver (its second, for a kart of its own later, is another one) */
        G.pick[0].ch1 = pick->ch2;
        if (G.pick[0].ch2 == G.pick[0].ch1) G.pick[0].ch2 = (uint8_t)(G.pick[0].ch1 ^ 1);
        got = got & OUI_OPEN_PASSENGER ? OUI_OPEN_DRIVER : 0;
    } else G.pick[kart] = *pick;
    pick_fix(&G.pick[kart], G.any_kart), G.want_ready = false;
    G.open[kart] &= (uint8_t)~got;
    if (!(got & OUI_OPEN_KART) && G.pick[kart].kart != had) kart_lost(kart);
    rt_log("online: kart %d of this console picks drivers %d and %d, kart %d (left to pick: %x)", kart, G.pick[kart].ch1, G.pick[kart].ch2, G.pick[kart].kart, (unsigned)G.open[kart]);
    choice_out();
}
void onlui_seats(int pads, unsigned with) {
    layout_set(pads, with), G.want_ready = false;
    rt_log("online: %d players here, in %d karts (riding along: %x)", my_pads(), G.nlocal, with);
    choice_out();
}
void onlui_swap(int kart) {
    if (kart < 0 || kart >= ON_CONSOLE_PADS) return;
    OuiPick pk = G.pick[kart];
    const uint8_t t = pk.ch1, o = G.open[kart];
    pk.ch1 = pk.ch2, pk.ch2 = t;
    G.open[kart] = (uint8_t)((o & OUI_OPEN_KART) | (o & 1) << 1 | (o >> 1 & 1));
    onlui_choose(kart, &pk, 0);
}
void onlui_ready(bool ready) {
    if (ready && onl_is_open()) { /* (the menu says so; this is the rule itself) */
        onl_lock();
        if (!all_chosen(onl_node())) ready = false, rt_log("online: ready refused: drivers and kart not picked yet (left on the first kart: %x, %d karts)", (unsigned)G.open[0], G.nlocal);
        onl_unlock();
    }
    G.want_ready = ready, choice_out();
}
static void host_cfg(void) { /* the host changed something: out to the lobby */
    if (!G.ui || !onl_is_open()) return;
    onl_lock();
    OnNode *n = onl_node();
    if (n->state == ON_LOBBY_HOST) put_cfg(n, next_course(), 0);
    else if (n->host) G.cfg_stale = true;
    onl_unlock();
}
void onlui_set_ex(uint32_t ex) {
    G.ex = ex;
    host_cfg();
}
void onlui_set_cpus(bool on) {
    G.cpus = on;
    cup_restart(); /* (another field: a cup's points would not be theirs) */
    host_cfg();
}
bool onlui_quit_prompt(int *sel, bool *host, bool *ends) {
    *sel = G.prompt_sel;
    if (!G.racing || !G.prompt) return false;
    onl_lock();
    *host = onl_node()->host, *ends = leaving_ends(onl_node());
    if (*ends && *sel > 1) *sel = 1;
    onl_unlock();
    return true;
}
bool onlui_end_race(void) {
    if (!G.ui || !onl_is_open()) return false;
    onl_lock();
    OnNode *n = onl_node();
    const bool ok = n->state == ON_RACE && !on_in_race(n) && on_host_end(n);
    if (ok) rt_log("online: race %u: the host ends it for everyone from the lobby", G.round);
    onl_unlock();
    return ok;
}
void onlui_set_course(int code) {
    if (G.kind == ONL_TRICK) G.arena = code & (TRICK_TRACKS - 1);
    else if (G.kind == ONL_BATTLE) G.barena = (code & 0x7fff) % ONL_ARENAS;
    else G.course = code;
    G.cup_sel = -1;
    cup_restart();
    host_cfg();
}
void onlui_set_cup(int cup) {
    if (G.kind == ONL_BATTLE) return;
    G.cup_sel = cup >= 0 && cup < onlui_cup_count() ? cup : 0;
    cup_restart();
    host_cfg();
}
int onlui_cup_now(void) { return G.cup_sel; }
void onlui_set_btype(int type) {
    G.btype = (type % ONL_BTYPES + ONL_BTYPES) % ONL_BTYPES;
    host_cfg();
}
void onlui_set_mode(int mode) {
    G.kind = (mode % ONL_MODES + ONL_MODES) % ONL_MODES, G.cup_sel = -1;
    cup_restart();
    host_cfg();
}
void onlui_set_cc(int cc) {
    G.cc = cc & 3;
    host_cfg();
}
void onlui_set_rules(int laps, int tricks, int jump) {
    G.laps = laps & 7, G.tricks = tricks < 0 ? 0 : tricks % 3, G.jump = jump & 3;
    host_cfg();
}
static bool start_race(bool force) {
    if (!G.ui || !onl_is_open()) return false;
    onl_lock();
    OnNode *n = onl_node();
    bool ok = n->state == ON_LOBBY_HOST && field_ok(n) && (force ? on_count(n) >= 2 : on_all_ready(n)) && scene_now() == 0;
    if (ok) {
        uint64_t t = plat_now_ns();
        uint32_t seed = (uint32_t)(t ^ t >> 29 ^ t >> 43) | 1u;
        { static unsigned nth; const char *fx = getenv("MKDD_ONLINE_SEED"); if (fx) seed = ((uint32_t)strtoul(fx, NULL, 16) + 0x10000u * nth++) | 1u; } /* test: the same race each run */
        if (G.cup_sel >= 0 && G.cup_done >= 4) cup_restart(); /* the last one is over: a new one */
        if (!G.cup_done) G.cup_sig = kart_sig(n);
        put_cfg(n, next_course(), seed);
        launch_reset();
        ok = force ? on_host_force(n) : on_host_start(n);
        if (force) rt_log("online: force start: %d consoles in the lobby", on_count(n));
        rt_log("online: start: course %d, seed %08x, cup %d race %d, %s", next_course(), seed, G.cup_sel, G.cup_sel < 0 ? 0 : G.cup_done + 1, ok ? "ok" : "refused");
    }
    onl_unlock();
    return ok;
}
bool onlui_start(void) { return start_race(false); }
bool onlui_force_start(void) { return start_race(true); }
/* From leaving a race (its soft reset to the title) or a finished race reaching the title, until the lobby page is up: the title
 * screen is not to be seen on the way. At most 15 s: a game that does not get there is shown as it is. */
bool onlui_returning(void) {
    static uint64_t since;
    if (!G.ui || !(G.quit_back || (G.returned && scene_now() == 0))) return since = 0, false;
    if (!since) since = plat_now_ns(), rt_log("online: the title screen covered on the way back to the lobby (%u)", G.round);
    return plat_now_ns() - since < 15000000000ull;
}
bool onlui_starting(void) {
    if (!G.ui || !onl_is_open()) return false;
    onl_lock();
    bool r = on_in_race(onl_node());
    onl_unlock();
    return r;
}
void onlui_tick(void) {
    if (!G.ui || !onl_is_open()) return;
    onl_lock();
    OnNode *n = onl_node();
    uint64_t t = plat_now_ns();
    if (G.finding && n->state == ON_IDLE && t - G.t_findui > 1000000000ull) G.t_findui = t, on_find(n);
    cup_lobby(n);
    any_kart_sync(n);
    /* a lobby the host closed or lost: say so once */
    if (n->state == ON_FAILED && !G.reason[0]) snprintf(G.reason, sizeof G.reason, "%s", on_reason_name(n->reason));
    onl_unlock();
}
void onlui_get(OnlUi *u) {
    memset(u, 0, sizeof *u);
    snprintf(u->name, sizeof u->name, "%s", G.uname);
    u->my_nk = G.nlocal, u->my_pads = my_pads();
    int pad = 0;
    for (int i = 0; i < G.nlocal; i++) {
        u->my[i] = G.pick[i], u->my_open[i] = G.open[i];
        if (G.kpads[i] == 2) u->my_with |= (uint8_t)(1u << (pad + 1));
        pad += G.kpads[i];
    }
    u->course = single_course();
    u->mode = G.kind, u->btype = G.btype;
    u->at_title = scene_now() == 0;
    snprintf(u->reason, sizeof u->reason, "%s", G.reason);
    if (!G.ui || !onl_is_open()) return;
    onl_lock();
    OnNode *n = onl_node();
    switch (n->state) {
    case ON_IDLE: u->state = G.finding ? OUI_FINDING : OUI_IDLE; break;
    case ON_JOINING: u->state = OUI_JOINING; break;
    case ON_LOBBY_HOST: case ON_LOBBY_CLIENT: u->state = OUI_LOBBY; break;
    case ON_LOADING: u->state = OUI_STARTING; break;
    case ON_RACE: u->state = on_in_race(n) ? OUI_RACING : OUI_LOBBY; break;
    default:
        u->state = OUI_FAILED;
        if (!u->reason[0]) snprintf(u->reason, sizeof u->reason, "%s", on_reason_name(n->reason));
        break;
    }
    u->host = n->host, u->slot = n->slot, u->count = on_count(n);
    {
        OnSeat seat[ON_MAX_KARTS];
        const bool any = ((n->host ? G.ex : cfg_u32(n->cfg, CFG_EX)) & ONL_EX_ANYKART) != 0;
        u->nkarts = on_karts(n, seat), u->people = on_people(n);
        for (int i = 0; i < u->nkarts && i < OUI_MAX; i++) {
            const OnPlayer *q = &n->pl[seat[i].console];
            const OuiPick k = seat_pick(n, &seat[i], any);
            OuiPlayer *o = &u->pl[i];
            o->used = true, o->ready = q->ready, o->me = seat[i].console == n->slot, o->ch1 = k.ch1, o->ch2 = k.ch2, o->kart = k.kart, o->riders = seat[i].pads, o->ping_ms = q->ping_ms;
            o->open = on_seat_kart(n, &seat[i]).open;
            snprintf(o->name, sizeof o->name, "%s", q->name);
            if (!on_shared(&seat[i])) continue;
            const OnPlayer *q2 = &n->pl[seat[i].rcon[1]];
            snprintf(o->name2, sizeof o->name2, "%s", q2->name);
            o->ready = q->ready && q2->ready, o->ping_ms = q2->ping_ms > q->ping_ms ? q2->ping_ms : q->ping_ms;
            if (seat[i].rcon[1] == n->slot) o->me = u->riding = true, u->my[0] = k, u->my_open[0] = o->open, snprintf(u->partner, sizeof u->partner, "%s", q->name);
            else if (o->me) u->my_shared |= (uint8_t)(1u << seat[i].local), u->my[seat[i].local & 3] = k, u->my_open[seat[i].local & 3] = o->open, snprintf(u->partner, sizeof u->partner, "%s", q2->name);
        }
    }
    for (int i = 0; i < n->nfound && i < OUI_MAX; i++) {
        OuiFound *f = &u->found[u->nfound++];
        snprintf(f->name, sizeof f->name, "%s", n->found[i].name);
        onl_addr_str(n->found[i].addr, f->addr);
        f->players = n->found[i].players, f->max = n->found[i].max, f->other = n->found[i].other;
    }
    if (n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT) {
        u->course = cfg_code(n->cfg, 0);
        if (n->host) u->course = single_course();
        else u->mode = n->cfg[CFG_MODE] % ONL_MODES, u->btype = n->cfg[CFG_BTYPE] % ONL_BTYPES;
    }
    if (n->cfg[CFG_CUP] && (n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT || n->state == ON_LOADING || n->state == ON_RACE)) {
        u->cup = true, u->cup_done = n->cfg[CFG_DONE];
        for (int i = 0; i < 4; i++) u->cup_next[i] = cfg_code(n->cfg, 1 + i);
        for (int i = 0; i < OUI_MAX; i++) u->cup_points[i] = cfg_u32(n->cfg, CFG_PTS + 4 * i), u->cup_gain[i] = cfg_u32(n->cfg, CFG_GAIN + 4 * i);
        snprintf(u->cup_name, sizeof u->cup_name, "%.19s", (const char *)n->cfg + CFG_NAME);
    }
    u->laps = G.laps, u->tricks = G.tricks, u->jump = G.jump, u->cc = G.cc;
    if (!n->host && (n->state == ON_LOBBY_CLIENT || n->state == ON_LOADING || n->state == ON_RACE)) u->laps = n->cfg[2] & 7, u->tricks = (n->cfg[3] & 3) % 3, u->jump = n->cfg[3] >> 2 & 3, u->cc = n->cfg[3] >> 4 & 3;
    u->ex = !n->host && (n->state == ON_LOBBY_CLIENT || n->state == ON_LOADING || n->state == ON_RACE) ? cfg_u32(n->cfg, CFG_EX) : G.ex;
    u->race_live = n->state == ON_LOBBY_CLIENT ? n->race_live : n->state == ON_RACE && !on_in_race(n);
    u->cpus = n->host || n->state == ON_IDLE || n->state == ON_FAILED ? G.cpus : n->cfg[CFG_CPUS] != 0;
    if (u->cpus && u->nkarts < ON_MAX_KARTS && (n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT || n->state == ON_RACE)) {
        uint32_t used = 0;
        OuiPick cpu[ON_MAX_KARTS];
        for (int i = 0; i < u->nkarts; i++) used |= 1u << (u->pl[i].ch1 % LSV_CHARS) | 1u << (u->pl[i].ch2 % LSV_CHARS);
        cpu_field(n->host ? G.cpu_seed : cfg_u32(n->cfg, CFG_CPUSEED), used, u->nkarts, ON_MAX_KARTS, (u->ex & ONL_EX_ANYKART) != 0, cpu);
        for (int i = u->nkarts; i < ON_MAX_KARTS; i++) u->pl[i] = (OuiPlayer){.cpu = true, .ready = true, .ch1 = cpu[i].ch1, .ch2 = cpu[i].ch2, .kart = cpu[i].kart, .riders = 2, .name = "CPU"};
    }
    u->picked = all_chosen(n);
    u->want_ready = G.want_ready && u->picked && !track_missing(n);
    u->can_start = n->state == ON_LOBBY_HOST && on_all_ready(n) && field_ok(n) && u->at_title;
    if (n->host) {
        OnAddr me = {onl_local_ip(), onl_port()};
        onl_addr_str(me, u->addr);
    }
    onl_unlock();
}
/* The session's link for the FPS overlay: this console's round trip to the host (the host: the slowest console's), 0 when there is none yet. */
unsigned onlui_ping_ms(int *consoles) {
    unsigned ms = 0;
    if (consoles) *consoles = 0;
    if (!G.on || !onl_is_open()) return 0;
    onl_lock();
    OnNode *n = onl_node();
    if (n->state == ON_LOBBY_HOST || n->state == ON_LOBBY_CLIENT || n->state == ON_LOADING || n->state == ON_RACE) {
        for (int s = 0; s < ON_MAX_SLOTS; s++) {
            if (!n->pl[s].used) continue;
            if (consoles) ++*consoles;
            if (n->host ? s > 0 : s == n->slot) ms = n->pl[s].ping_ms > ms ? n->pl[s].ping_ms : ms;
        }
    }
    onl_unlock();
    return ms;
}
const char *onlui_banner(void) {
    static char b[64];
    if (!G.on || !onl_is_open()) return NULL;
    onl_lock();
    OnNode *n = onl_node();
    const char *r = NULL;
    if (G.note[0] && plat_now_ns() - G.note_ns < 4000000000ull) snprintf(b, sizeof b, "%s", G.note), r = b;
    static uint64_t since; /* the handoff itself takes under a second: a line only when a console is keeping the others waiting */
    if (n->state != ON_LOADING) since = 0;
    else if (!since) since = plat_now_ns();
    else if (plat_now_ns() - since > 4000000000ull) snprintf(b, sizeof b, "WAITING FOR THE OTHER PLAYERS..."), r = b;
    if (G.racing && n->state == ON_RACE && G.stall_since && plat_now_ns() - G.stall_since > STALL_SAY_NS && G.stall_who >= 0 && G.stall_who < ON_MAX_SLOTS) {
        snprintf(b, sizeof b, "WAITING FOR %.15s...", n->pl[G.stall_who].name);
        for (char *c = b; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
        r = b;
    }
    onl_unlock();
    return r;
}
