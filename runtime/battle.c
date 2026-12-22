/* Single player battle mode (the − menu's MODS > SINGLE PLAYER BATTLE MODE): battles get computer
 * karts up to 4, which drive the arena's route (route.c) and play: item boxes, chasing, items, the
 * Shine, running away. The hooks here are natives (native.h NATIVE_LIST), called like native.c's. */
#include "native_impl.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "charpack.h"
#include "drivers.h"
#include "customtrack.h"
#include "coins.h"
#include "route.h"
#include "trickfx.h"
#include "rt.h"

/* the AI's decisions in the log: only with LOGGING on GAME + BATTLE AI (two thirds of a battle's lines otherwise) */
#define BAI_LOGGING (g_log_mask & LOG_BATTLE)

/* RaceInfo::setRace(mode, karts, players, consoles, status) (FUN_8018c878, from
 * SceneMenu::setRaceData; the same code in Plus and RTGP). A battle (modes 4-7) gets one kart per
 * player. In single player battle mode (g_battle_cpus): 4 karts, and setRaceData's loop after the
 * players' karts (while fewer than gRaceInfo +0x1c) fills the rest with computer karts, as it does
 * for a Grand Prix. A Versus (mode 3) gets its karts from versus.c (VERSUS CPUS), the same way. */
volatile uint32_t g_battle_cpus;
volatile uint32_t g_battle_karts = 4;
volatile uint32_t g_bomb_hits = 4;
volatile int g_bt_kind = -1, g_bt_starts;
/* A Wi-Fi (LAN) race: every console must run the game's own (rt.h g_lan_play), so no computer karts.
 * After Wi-Fi mode was entered a race with one player on one console is still this console's own:
 * single player battle mode stays on for those. Set by each setRace, read for the race. */
static bool s_net;
/* An online session's battle: computers only as the host's lobby says (online_game.c sets the field's
 * size), whatever this console's own settings; they must then do the same on every console (g_onl_seed). */
static bool battle_on(void) { return g_onl_rules ? g_onl_cpus != 0 : g_battle_cpus && !s_net; }
uint64_t i_FUN_8018c878(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    s_net = g_lan_play && ((int32_t)a3 != 1 || (int32_t)a4 > 1);
    if (battle_on() && !g_onl_rules && a1 == 4 && g_trick_comp && (int32_t)a2 < 8) { /* Trick Style with 2-4 players: a field of 8 too */
        rt_log("battle cpus: trick battle, %d players, 8 karts", (int)(int32_t)a3);
        ctx_set_gpr(c, 5, 8);
    } else if (battle_on() && !g_onl_rules && a1 >= 4 && a1 <= 7 && (int32_t)a2 < 4) {
        rt_log("battle cpus: mode %u, %d players, 4 karts", (unsigned)a1, (int)(int32_t)a3);
        ctx_set_gpr(c, 5, 4);
    } else if (a1 == 1 && !s_net && (int32_t)a3 == 1 && ct_single_on()) { /* SINGLE COURSE: a Time Trial runs as a race against CPUs */
        int karts = g_vs_karts >= 4 && g_vs_karts <= 8 ? (int)g_vs_karts : 8;
        rt_log("tracks: single course, a Time Trial made a Versus race of %d karts", karts);
        ctx_set_gpr(c, 4, 3), ctx_set_gpr(c, 5, (uint32_t)karts);
    } else if (a1 == 3) {
        int karts = versus_karts((int32_t)a2, (int32_t)a3, s_net);
        if (karts) ctx_set_gpr(c, 5, (uint32_t)karts);
    }
    ctx_call_orig(c, g_native_addr[NAT_FUN_8018c878]);
    return 0;
}

/* Course::loadCrsData (the same in Plus and RTGP): Course +0x4dc the CrsData, its +4 the course's
 * BOL. Each race tells route.c its course (ID +0x19, a hash of the 0x7c byte header). In single
 * player battle mode, with a route for this arena (route.c) and none of its own (+0x1a CL point count 0):
 * CrsData reads a copy of the header in our pool instead, its section offsets (+0x40..+0x6c, from
 * the header) moved to still reach the original's sections, with the route as its CL points
 * (0x20 each, after the header): CL groups (route.c), a loop or networks of them, one network for
 * each computer's kart (below), never joined. s_route_cpus then lets the computer's karts drive it
 * (FUN_802b1f60). */
#define RACE_INFO 0x803B145Cu /* gRaceInfo: +0x1c karts, +0x1e players */
#define RACE_MODE 0x803B1464u /* gRaceInfo +8 */
#define BOL_HEAD 0x7c
#define ROUTE_WIDTH 600.0f /* CL point scale: how far either side of the line the karts keep */
static bool s_route_cpus;
/* g_split_objects (rt.h): BOL header +0x1E the object count, +0x54 the objects' offset; each object
 * 0x40 bytes, +0x2D its presence (bit 0 single player, bit 1 split screen). The game leaves out
 * objects without bit 1 with 2 or more players; those with only bit 0 get bit 1 here, before
 * loadCrsData reads them. The BOL stays loaded between races of the same course, so the bytes changed
 * last time are put back first (when it is the same BOL), and the option off then means the
 * game's own objects again. */
volatile uint32_t g_split_objects;
#define SOLO_MAX 256
/* An object the course has twice, a single player copy (bit 0 only) and a split screen copy (bit 1 only, its
 * cheaper stand-in: Bowser's statue's fire in Bowser's Castle), would be there twice with the single player
 * one added: the split screen copies of an ID added here are left out (presence 0) instead. */
static uint32_t s_solo_bol, s_solo_hash, s_solo_n, s_solo_at[SOLO_MAX];
static uint8_t s_solo_was[SOLO_MAX], s_solo_now[SOLO_MAX];
static void solo_objects(Ctx *c, uint8_t *M, uint32_t bol, uint32_t hash, int players) {
    if (s_solo_bol == bol && s_solo_hash == hash)
        for (uint32_t i = 0; i < s_solo_n; i++)
            if (mld(c, M, s_solo_at[i], 1) == s_solo_now[i]) mst(c, M, s_solo_at[i], 1, s_solo_was[i]);
    s_solo_bol = 0, s_solo_n = 0;
    if (!g_split_objects || players < 2) return;
    uint32_t n = ld16(c, M, bol + 0x1e), off = ld32(c, M, bol + 0x54);
    if (!n || n > 4096 || !off || off > 0x200000 || !ram_ptr(bol + off) || !ram_ptr(bol + off + 0x40 * n - 1)) return;
    uint32_t added = 0, dropped = 0;
    for (uint32_t i = 0; i < n && s_solo_n < SOLO_MAX; i++) {
        uint32_t o = bol + off + 0x40 * i, pr = (uint32_t)mld(c, M, o + 0x2d, 1);
        if (pr != 1) continue;
        rt_log("split objects: object %u (id %#x) at %.0f %.0f %.0f, single player only: placed in split screen too", i,
               ld16(c, M, o + 0x24), (double)ldf(c, M, o), (double)ldf(c, M, o + 4), (double)ldf(c, M, o + 8));
        mst(c, M, o + 0x2d, 1, 3);
        s_solo_at[s_solo_n] = o + 0x2d, s_solo_was[s_solo_n] = 1, s_solo_now[s_solo_n++] = 3;
        added++;
    }
    for (uint32_t i = 0; i < n && s_solo_n < SOLO_MAX; i++) {
        uint32_t o = bol + off + 0x40 * i, id = ld16(c, M, o + 0x24);
        if (mld(c, M, o + 0x2d, 1) != 2) continue;
        bool twin = false;
        for (uint32_t k = 0; k < s_solo_n && !twin; k++)
            twin = s_solo_now[k] == 3 && ld16(c, M, s_solo_at[k] - 0x2d + 0x24) == id;
        if (!twin) continue;
        rt_log("split objects: object %u (id %#x) at %.0f %.0f %.0f, split screen only: left out for its single player copy", i, id,
               (double)ldf(c, M, o), (double)ldf(c, M, o + 4), (double)ldf(c, M, o + 8));
        mst(c, M, o + 0x2d, 1, 0);
        s_solo_at[s_solo_n] = o + 0x2d, s_solo_was[s_solo_n] = 2, s_solo_now[s_solo_n++] = 0;
        dropped++;
    }
    if (s_solo_n) s_solo_bol = bol, s_solo_hash = hash;
    rt_log("split objects: %u players, %u of the course's %u objects added, %u split screen copies left out", players, added, n, dropped);
}
/* A kart's start in a battle is the BOL's with its number as ID (+0x25), and the game reads through
 * what it finds, so an arena needs one for every kart (the game's, Plus's and RTGP's have 8). One
 * with too few gets a table of its own in our pool: its starts, then one for each missing kart, a
 * copy of its first (0x18 the direction * 10000) on the route point farthest from all the others,
 * heading along the route; with no route, in a ring around its first. */
#define BOL_STARTS 16
static float dist3(const float *a, const float *b);
#define BOL_START_MEM (0x80 + 0x20 * ROUTE_POINTS)
static bool starts_short(Ctx *c, uint8_t *M, uint32_t bol, int karts, int have) {
    uint32_t tab = bol + ld32(c, M, bol + 0x58);
    for (int id = 0; id < karts; id++) {
        bool found = false;
        for (int i = 0; i < have && !found; i++) found = mld(c, M, tab + 0x28 * (uint32_t)i + 0x25, 1) == (uint32_t)id;
        if (!found) return true;
    }
    return false;
}
static void starts_add(Ctx *c, uint8_t *M, uint32_t bol, uint32_t mem, int karts, int have, float (*pts)[3], int npts) {
    uint32_t from = bol + ld32(c, M, bol + 0x58), tab = mem + BOL_START_MEM;
    int n = 0;
    bool used[8] = {false};
    float at[BOL_STARTS][3];
    for (int i = 0; i < have && n < 8; i++, n++) {
        for (uint32_t k = 0; k < 0x28; k += 4) mst(c, M, tab + 0x28 * (uint32_t)n + k, 4, ld32(c, M, from + 0x28 * (uint32_t)i + k));
        uint32_t id = mld(c, M, tab + 0x28 * (uint32_t)n + 0x25, 1);
        if (id < 8) used[id] = true;
        for (uint32_t k = 0; k < 3; k++) at[n][k] = ldf(c, M, tab + 0x28 * (uint32_t)n + 4 * k);
    }
    int first = n;
    for (int id = 0; id < karts && id < 8 && n < BOL_STARTS; id++) {
        if (used[id]) continue;
        uint32_t e = tab + 0x28 * (uint32_t)n;
        for (uint32_t k = 0; k < 0x28; k += 4) mst(c, M, e + k, 4, ld32(c, M, tab + k));
        if (npts > 0) {
            int best = 0;
            float far = -1;
            for (int i = 0; i < npts; i++) {
                float near = 1e30f;
                for (int j = 0; j < n; j++) {
                    float d = dist3(pts[i], at[j]);
                    if (d < near) near = d;
                }
                if (near > far) far = near, best = i;
            }
            memcpy(at[n], pts[best], sizeof at[n]);
            int to = best + 1 < npts ? best + 1 : best - 1; /* (a network's next or last point: close by, or not it) */
            float d = to >= 0 ? dist3(pts[best], pts[to]) : 0, sign = to > best ? 1.0f : -1.0f;
            if (d > 1.0f && d < 2000.0f) {
                mst(c, M, e + 0x18, 2, (uint32_t)(int32_t)(sign * (pts[to][0] - pts[best][0]) / d * 10000.0f) & 0xffff);
                mst(c, M, e + 0x1c, 2, (uint32_t)(int32_t)(sign * (pts[to][2] - pts[best][2]) / d * 10000.0f) & 0xffff);
            }
        } else {
            float a = 6.2831853f * (float)(n - first) / 8.0f;
            at[n][0] = at[0][0] + 900.0f * cosf(a), at[n][1] = at[0][1], at[n][2] = at[0][2] + 900.0f * sinf(a);
        }
        for (uint32_t k = 0; k < 3; k++) stf(c, M, e + 4 * k, at[n][k]);
        mst(c, M, e + 0x25, 1, (uint32_t)id);
        rt_log("battle cpus: start %d added at (%.0f %.0f %.0f)", id, at[n][0], at[n][1], at[n][2]);
        n++;
    }
    mst(c, M, mem + 0x3b, 1, (uint32_t)n);
    mst(c, M, mem + 0x58, 4, BOL_START_MEM);
}
/* GameApp::GameApp(size, name, mem): an app's heap, JKRExpHeap::create(mem, size) when mem is given, else
 * size bytes of the system heap (SDA -0x56ac). RaceApp asks for 6 MB (0x600000): enough for the split
 * screen's L copy of a course, not for the full course and its single player objects (g_split_objects)
 * on the bigger courses, where it ran out by the third race of a cup and Result2D got no pictures for
 * some rows (the GP results with rows and digits missing). In split screen with g_split_objects RaceApp
 * gets up to RACE_HEAP_WANT bytes of the system heap instead, as much as its largest free block allows
 * (less RACE_HEAP_SPARE for what the race allocates there itself). It stays in MEM1: the game's DMA (ARAM
 * to main RAM) does not reach the pool's addresses above 32 MB. */
#define RACE_HEAP_GAME 0x600000u
#define RACE_HEAP_WANT (12u << 20)
#define RACE_HEAP_SPARE (1u << 20)
uint64_t i___ct__7GameAppFUlPCcPv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    char name[8] = {0};
    for (uint32_t i = 0; i < 7 && ram_ptr((uint32_t)a2 + i); i++) name[i] = (char)mld(c, M, (uint32_t)a2 + i, 1);
    int players = (int16_t)ld16(c, M, RACE_INFO + 0x1e);
    if (g_split_objects && players >= 2 && (uint32_t)a1 == RACE_HEAP_GAME && !(uint32_t)a3 && !strncmp(name, "Race", 4)) {
        uint32_t sys = ld32(c, M, ctx_gpr(c, 13) - 0x56ac);
        uint32_t big = IS_RAM(sys) ? sel_call(c, 0x80014D3Cu, sys, 0, 0, 0, 0) : 0; /* JKRHeap::getFreeSize: an ExpHeap's largest free block */
        uint32_t size = big > RACE_HEAP_SPARE ? big - RACE_HEAP_SPARE : 0;
        if (size > RACE_HEAP_WANT) size = RACE_HEAP_WANT;
        size &= ~0xFFFFu;
        /* (sel_call ran guest code: the arguments set again) */
        ctx_set_gpr(c, 3, (uint32_t)a0);
        ctx_set_gpr(c, 4, size > RACE_HEAP_GAME ? size : RACE_HEAP_GAME);
        ctx_set_gpr(c, 5, (uint32_t)a2);
        ctx_set_gpr(c, 6, 0);
    }
    ctx_call_orig(c, g_native_addr[NAT___ct__7GameAppFUlPCcPv]);
    return (uint32_t)ctx_gpr(c, 3);
}
/* the route's CL points (s_cl_n, their file data from s_cl_mem + 0x80), its networks (s_nets,
 * network k from point s_net_start[k]) and each kart's: computers' karts one each, in turn
 * (kart players + i: network i, sharing only when there are fewer networks), -1 a player's.
 * s_cl_base: the game's CLPoint array (0x2c each), found from the first one seen. */
static float s_cl_pts[ROUTE_POINTS][3];
static int s_net_start[ROUTE_NETS + 1], s_nets, s_kart_net[8], s_cl_n;
static uint32_t s_cl_mem, s_cl_base;
static void bai_reset(void);
static void bai_graph(const int16_t *grp);
uint64_t i_loadCrsData__6CourseFb(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t crs = ld32(c, M, (uint32_t)a0 + 0x4dc), bol = ram_ptr(crs) ? ld32(c, M, crs + 4) : 0;
    uint32_t mode = ld32(c, M, RACE_MODE);
    bool battle = mode >= 4 && mode <= 7;
    s_route_cpus = false, s_nets = 0, s_cl_n = 0, s_cl_base = 0;
    bai_reset();
    uint32_t bol_hash = 0;
    static unsigned races; /* (its number: rt_log drops repeated lines) */
    if (ram_ptr(bol)) g_trick_music = (uint32_t)mld(c, M, bol + 0x19, 1), g_trick_newrace = 1; /* (the BOL's music id) */
    if (ram_ptr(bol)) rt_log("race %u: mode %u, course %#x, %u karts, %u players, level %d", ++races, mode, (unsigned)mld(c, M, bol + 0x19, 1), ld16(c, M, RACE_INFO + 0x1c), ld16(c, M, RACE_INFO + 0x1e), (int)ld32(c, M, RACE_INFO + 0x10));
    if (ram_ptr(bol) && ram_ptr(bol + BOL_HEAD)) {
        uint32_t h = 2166136261u;
        for (uint32_t i = 0; i < BOL_HEAD; i++) h = (h ^ mld(c, M, bol + i, 1)) * 16777619u;
        bol_hash = h;
        route_course(mld(c, M, bol + 0x19, 1), h, battle);
        fx_course(mld(c, M, bol + 0x19, 1), h); /* the trick tracks' spring pads, geysers, tornadoes (trickfx.c) */
        float (*pts)[3] = s_cl_pts;
        static int16_t grp[ROUTE_POINTS];
        static uint32_t mem;
        int karts = (int16_t)ld16(c, M, RACE_INFO + 0x1c), players = (int16_t)ld16(c, M, RACE_INFO + 0x1e);
        solo_objects(c, M, bol, h, players);
        int want = karts - players < 1 ? 1 : karts - players > ROUTE_NETS ? ROUTE_NETS : karts - players;
        int n = battle_on() && battle && ld16(c, M, bol + 0x1a) == 0 ? route_load(pts, grp, ROUTE_POINTS, want, s_net_start, &s_nets) : 0;
        int have = (int)mld(c, M, bol + 0x3b, 1);
        if (g_bt_starts > 0 && have > g_bt_starts) have = g_bt_starts;
        bool few = (battle_on() || g_onl_rules) && battle && karts > 4 && (have < 1 || starts_short(c, M, bol, karts, have));
        if (few && have < 1) {
            rt_log("battle cpus: an arena with no start of its own, left as it is");
            few = false;
        }
        if ((n || few) && !mem) mem = charpack_reserve(BOL_START_MEM + 0x28 * BOL_STARTS);
        if ((n || few) && mem) {
            for (uint32_t i = 0; i < BOL_HEAD; i += 4) mst(c, M, mem + i, 4, ld32(c, M, bol + i));
            for (uint32_t o = 0x40; o <= 0x6c; o += 4) mst(c, M, mem + o, 4, ld32(c, M, bol + o) + bol - mem);
            mst(c, M, crs + 4, 4, mem);
        }
        if (few && mem) starts_add(c, M, bol, mem, karts, have, pts, n);
        if (n && mem) {
            s_cl_mem = mem, s_cl_n = n;
            for (int k = 0; k < 8; k++) {
                s_kart_net[k] = k >= players && k < karts && s_nets ? (k - players) % s_nets : -1;
                if (s_kart_net[k] >= 0) rt_log("battle cpus: kart %d drives network %d of the %d loaded", k, s_kart_net[k] + 1, s_nets);
            }
            mst(c, M, mem + 0x1a, 2, (uint32_t)n);
            mst(c, M, mem + 0x44, 4, 0x80);
            int group = -1;
            bool start = false;
            for (int i = 0; i < n; i++) {
                uint32_t p = mem + 0x80 + 0x20 * (uint32_t)i;
                for (uint32_t k = 0; k < 0x20; k += 4) mst(c, M, p + k, 4, 0);
                stf(c, M, p, pts[i][0]), stf(c, M, p + 4, pts[i][1]), stf(c, M, p + 8, pts[i][2]);
                mst(c, M, p + 0xe, 2, (uint16_t)grp[i]); /* groupID: a group's first and last points, -1 between */
                stf(c, M, p + 0x10, ROUTE_WIDTH);
                if (grp[i] >= 0 && (start = !start)) group++; /* (the game's own count: a group ID opens a group, the next closes it) */
                mst(c, M, p + 0x16, 1, (uint32_t)group & 0xff); /* uniqueGroupID */
            }
            s_route_cpus = true;
            bai_graph(grp);
            rt_log("battle cpus: course %#x gets a route of %d points", (unsigned)mld(c, M, bol + 0x19, 1), n);
        }
    }
    ctx_call_orig(c, g_native_addr[NAT_loadCrsData__6CourseFb]);
    /* (every course: Bullet Bill in items.c steers by these points too) */
    padrec_course(ram_ptr(crs) ? ld32(c, M, crs + 4) : 0); /* tests: the route driver's CL points */
    coins_course(c, M, ram_ptr(bol + BOL_HEAD) ? bol : 0, bol_hash, mode);
    return 0;
}
/* KartCtrl::IsMiniGame (battle modes 4-7). A battle sets up no computer drivers (RivalKart) and
 * no route targets (KartTarget). With a route (s_route_cpus) the kart setup and reset
 * (FUN_8029f660, FUN_8029fb84) and KartTarget's Init, DoSearchTarget and DoSearchRescueTarget
 * (FUN_802be4cc, FUN_802be518, FUN_802be8d4) are told it is not one, by their call's return
 * address; everything else (handling, camera, respawn, balloons) still sees the battle. */
static bool lr_in(uint32_t lr, uint32_t f, uint32_t size) { return lr - f < size; }
uint64_t i_FUN_802b1f60(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t lr = (uint32_t)RD(c, 0x1020, 4);
    ctx_call_orig(c, g_native_addr[NAT_FUN_802b1f60]);
    uint32_t r = ctx_gpr(c, 3);
    if (r && s_route_cpus &&
        (lr_in(lr, 0x8029F660u, 1316) || lr_in(lr, 0x8029FB84u, 444) || lr_in(lr, 0x802BE4CCu, 76) ||
         lr_in(lr, 0x802BE518u, 956) || lr_in(lr, 0x802BE8D4u, 64)))
        r = 0;
    return r;
}

/* One network for each computer's kart (s_kart_net). The game puts a kart on the route where its
 * KartTarget (KartCtrl +0x1c0 [kart], +0 the CL point it is at) is: set up on the route's first
 * point (network 0's) by KartTarget::Init, given out by GetKartCenterPtr (to the kart's
 * RivalBodyCtrl, which steers from it), moved on to a neighbouring point (so it stays on the
 * network it is on) and set by DoSearchRescueTarget on a respawn, with RivalBodyCtrl's
 * comebackRescure. Each of those is kept on the kart's network: another network's point becomes
 * the nearest of the kart's own to the kart (KartCtrl +0xa0 [kart] the body, its matrix's w column
 * the position) or, on a respawn, to that point. */
static int cl_index(Ctx *c, uint8_t *M, uint32_t cl) {
    if (!ram_ptr(cl)) return -1;
    uint32_t d = ld32(c, M, cl + 4) - (s_cl_mem + 0x80);
    return d % 0x20 == 0 && d / 0x20 < (uint32_t)s_cl_n ? (int)(d / 0x20) : -1;
}
/* any: the nearest point even when cl is on the kart's network already (the start) */
static uint32_t net_point(Ctx *c, uint8_t *M, int kart, uint32_t cl, const float *ref, bool any) {
    if (!s_route_cpus || s_nets < 1 || kart < 0 || kart > 7 || s_kart_net[kart] < 0) return cl;
    int i = cl_index(c, M, cl), k = s_kart_net[kart];
    if (i < 0 || (!any && i >= s_net_start[k] && i < s_net_start[k + 1])) return cl;
    if (!s_cl_base) s_cl_base = cl - 0x2c * (uint32_t)i;
    const float *p = ref ? ref : s_cl_pts[i];
    int best = -1;
    float bd = 0;
    for (int j = s_net_start[k]; j < s_net_start[k + 1]; j++) {
        float x = s_cl_pts[j][0] - p[0], y = s_cl_pts[j][1] - p[1], z = s_cl_pts[j][2] - p[2], d = x * x + y * y + z * z;
        if (best < 0 || d < bd) best = j, bd = d;
    }
    uint32_t to = s_cl_base + 0x2c * (uint32_t)best;
    if (best < 0 || cl_index(c, M, to) != best) return cl; /* not the array it should be: left alone */
    if (to == cl) return cl;
    rt_log("battle cpus: kart %d onto network %d at point %d", kart, k + 1, best);
    return to;
}
static void kart_pos(Ctx *c, uint8_t *M, uint32_t kc, int kart, float p[3]) {
    uint32_t body = ld32(c, M, kc + 0xa0 + 4 * (uint32_t)kart);
    p[0] = ldf(c, M, body + 0x11c), p[1] = ldf(c, M, body + 0x12c), p[2] = ldf(c, M, body + 0x13c);
}
static int target_kart(Ctx *c, uint8_t *M, uint32_t kc, uint32_t target) {
    for (int k = 0; k < 8; k++)
        if (ld32(c, M, kc + 0x1c0 + 4 * (uint32_t)k) == target) return k;
    return -1;
}
/* KartTarget's point kept on its kart's network */
static void target_fix(Ctx *c, uint8_t *M, uint32_t kc, int kart, uint32_t target, bool any) {
    if (kart < 0 || !ram_ptr(target)) return;
    float p[3];
    kart_pos(c, M, kc, kart, p);
    uint32_t cl = ld32(c, M, target), to = net_point(c, M, kart, cl, isfinite(p[0]) && isfinite(p[1]) && isfinite(p[2]) ? p : NULL, any);
    if (to != cl) mst(c, M, target, 4, to);
}
/* KartCtrl::GetKartCenterPtr(kart) */
uint64_t i_FUN_802b2174(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t kc = (uint32_t)a0, kart = (uint32_t)a1, target = ld32(c, M, kc + 0x1c0 + 4 * kart);
    if (s_route_cpus && s_nets > 1 && kart < 8) target_fix(c, M, kc, (int)kart, target, false);
    return ld32(c, M, target);
}
/* KartTarget::Init */
uint64_t i_FUN_802be4cc(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    ctx_call_orig(c, g_native_addr[NAT_FUN_802be4cc]);
    if (s_route_cpus && s_nets > 0) { /* (one network too: a trick track's single loop, its starts spread round it) */
        uint32_t kc = ld32(c, M, (uint32_t)ctx_gpr(c, 13) - 0x4e98);
        target_fix(c, M, kc, target_kart(c, M, kc, (uint32_t)a0), (uint32_t)a0, true); /* every kart from its nearest point, not network 0's first */
    }
    return 0;
}
/* KartTarget::DoSearchRescueTarget(point) */
uint64_t i_FUN_802be8d4(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    if (s_route_cpus && s_nets > 1) {
        uint32_t kc = ld32(c, M, (uint32_t)ctx_gpr(c, 13) - 0x4e98);
        ctx_set_gpr(c, 4, net_point(c, M, target_kart(c, M, kc, (uint32_t)a0), (uint32_t)a1, NULL, false));
    }
    ctx_call_orig(c, g_native_addr[NAT_FUN_802be8d4]);
    return 0;
}
/* RivalBodyCtrl::comebackRescure(point, b) (+4 RivalKart, +0x38 the kart) */
uint64_t i_comebackRescure__13RivalBodyCtrlFP7CLPointb(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    if (s_route_cpus && s_nets > 1) {
        uint32_t rival = ld32(c, M, (uint32_t)a0 + 4);
        ctx_set_gpr(c, 4, net_point(c, M, ram_ptr(rival) ? (int)ld32(c, M, rival + 0x38) : -1, (uint32_t)a1, NULL, false));
    }
    ctx_call_orig(c, g_native_addr[NAT_comebackRescure__13RivalBodyCtrlFP7CLPointb]);
    return 0;
}

/* The battle as the computer's karts see it (bai_tick, each frame; bai_state). With LOGGING on GAME +
 * BATTLE AI it is also logged: every BAI_EVERY frames, and each item change.
 * RaceMgr (r13 - 0x5c38): +0x38 RaceInfo (+0x1c karts, +0x1e players: karts 0.. are the players'),
 * +0x48 KartChecker[8]: +0x2 kart number, +0x5c position, +0x8c flags (4: out of the battle),
 * +0x90 balloons, +0xa6 bomb points, +0xa8 Shine frames left to win.
 * GeoRabbitMarkSupervisor (r13 - 0x5b3c): +0x3c the Shine (+0x4 position, +0x1ae holder, -1 none).
 * ItemObjMgr (r13 - 0x54e0): +0x2cc the item each kart's driver holds (ItemObj *[8][2], +0x7c kind).
 * Item boxes (GeoItemBox, from their calc): +0x4 position, +0x17c mode (doMode: 0, 1, 3 run
 * something, 2 nothing). */
#define BAI_EVERY 120
#define BAI_BOXES 48
static struct { uint32_t obj, seen; float p[3]; int mode; } s_box[BAI_BOXES];
static int s_nbox, s_bai_item[8][2];
static uint32_t s_bai_frame;
static bool s_bai_boxes_said;
static const char *const ITEM_NAME[22] = {"green", "biggreen", "red", "banana", "bigbanana", "mushroom", "star", "chomp",
                                          "bomb", "fireball", "lightning", "egg", "goldmush", "spiny", "heart", "fakebox",
                                          "16", "3green", "3mush", "3red", "bombs", "fireballs"};
static const char *item_name(int k) { return k == -1 ? "-" : k >= 0 && k < 22 ? ITEM_NAME[k] : "?"; }
static float bai_rand(void);
static void bai_state(Ctx *c, uint8_t *M, uint32_t mode, uint32_t rm, int karts, int players, uint32_t shine);
void bai_tick(Ctx *c, uint8_t *M) {
    uint32_t mode = ld32(c, M, RACE_MODE), r13 = (uint32_t)ctx_gpr(c, 13);
    if (g_trick_comp && mode == 4) {
        uint32_t rm = ld32(c, M, r13 - 0x5c38), info = ram_ptr(rm) ? ld32(c, M, rm + 0x38) : 0;
        if (ram_ptr(info)) trick_battle_tick(c, M, rm, (int16_t)ld16(c, M, info + 0x1c));
    }
    if (!battle_on() || mode < 4 || mode > 7) return;
    uint32_t rm = ld32(c, M, r13 - 0x5c38), info = ram_ptr(rm) ? ld32(c, M, rm + 0x38) : 0;
    if (!ram_ptr(info)) return;
    int karts = (int16_t)ld16(c, M, info + 0x1c), players = (int16_t)ld16(c, M, info + 0x1e);
    if (karts < 1 || karts > 8) return;
    uint32_t sup = ld32(c, M, r13 - 0x5b3c), shine = ram_ptr(sup) ? ld32(c, M, sup + 0x3c) : 0;
    uint32_t items = ld32(c, M, r13 - 0x54e0), now = ++s_bai_frame;
    bai_state(c, M, mode, rm, karts, players, shine);
    if (!BAI_LOGGING) return; /* the rest only logs */
    bool all = now % BAI_EVERY == 0;
    if (all) {
        int modes[4] = {0}, live = 0;
        for (int i = 0; i < s_nbox; i++)
            if (now - s_box[i].seen < 4) live++, modes[s_box[i].mode & 3]++;
        char sh[64] = "";
        if (ram_ptr(shine))
            snprintf(sh, sizeof sh, ", shine holder %d at (%.0f %.0f %.0f)", (int16_t)ld16(c, M, shine + 0x1ae), ldf(c, M, shine + 4),
                     ldf(c, M, shine + 8), ldf(c, M, shine + 0xc));
        rt_log("battle ai: frame %u, mode %u, %d karts (%d players), boxes %d (modes %d %d %d %d)%s", (unsigned)now, (unsigned)mode,
               karts, players, live, modes[0], modes[1], modes[2], modes[3], sh);
        if (!s_bai_boxes_said && s_nbox) {
            s_bai_boxes_said = true;
            for (int i = 0; i < s_nbox; i++)
                rt_log("battle ai: box %d at (%.0f %.0f %.0f) mode %d", i, s_box[i].p[0], s_box[i].p[1], s_box[i].p[2], s_box[i].mode);
        }
    }
    for (int k = 0; k < karts; k++) {
        uint32_t chk = ld32(c, M, rm + 0x48 + 4 * (uint32_t)k);
        if (!ram_ptr(chk)) continue;
        int held[2];
        for (uint32_t d = 0; d < 2; d++) {
            uint32_t it = ram_ptr(items) ? ld32(c, M, items + 0x2cc + 8 * (uint32_t)k + 4 * d) : 0;
            held[d] = ram_ptr(it) ? (int)ld32(c, M, it + 0x7c) : -1;
            if (held[d] != s_bai_item[k][d])
                rt_log("battle ai: frame %u, kart %d driver %u: %s -> %s", (unsigned)now, k, (unsigned)d, item_name(s_bai_item[k][d]),
                       item_name(held[d]));
            s_bai_item[k][d] = held[d];
        }
        if (all)
            rt_log("battle ai:   kart %d%s no %d at (%.0f %.0f %.0f) balloons %d bomb points %d shine left %d flags %#x items %s %s", k,
                   k < players ? " (player)" : "", (int16_t)ld16(c, M, chk + 2), ldf(c, M, chk + 0x5c), ldf(c, M, chk + 0x60),
                   ldf(c, M, chk + 0x64), (int16_t)ld16(c, M, chk + 0x90), (int16_t)ld16(c, M, chk + 0xa6),
                   (int16_t)ld16(c, M, chk + 0xa8), (unsigned)ld16(c, M, chk + 0x8c), item_name(held[0]), item_name(held[1]));
    }
}
/* GeoItemBox::calc, each box each frame: where the boxes are and their state */
uint64_t i_calc__10GeoItemBoxFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    ctx_call_orig(c, g_native_addr[NAT_calc__10GeoItemBoxFv]);
    uint32_t box = (uint32_t)a0;
    if (!battle_on() || !ram_ptr(box)) return 0;
    int i = 0;
    while (i < s_nbox && s_box[i].obj != box) i++;
    if (i == s_nbox) {
        if (s_nbox == BAI_BOXES) return 0;
        s_nbox++;
    }
    s_box[i].obj = box, s_box[i].seen = s_bai_frame, s_box[i].mode = (int)ld32(c, M, box + 0x17c);
    ldfn(c, M, box + 4, s_box[i].p, 3);
    return 0;
}
/* FUN_80226f1c(controller, CL point, random): which of the point's next points (its index) a
 * controller goes to, at random among those not marked as a shortcut. From
 * CLPointControllerRivalKart::findNextPointNo (a computer's kart: controller +0x28 RivalBodyCtrl,
 * its +4 RivalKart, +0x38 the kart's number): logged. CLPoint +4 its file data (position first),
 * +0x18 the next points. */
static char s_why[96]; /* bai_branch's reason, for the log */
static int bai_branch(Ctx *c, uint8_t *M, int kart, uint32_t pt, int game);
uint64_t i_FUN_80226f1c(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t lr = (uint32_t)RD(c, 0x1020, 4);
    ctx_call_orig(c, g_native_addr[NAT_FUN_80226f1c]);
    uint32_t r = (uint32_t)ctx_gpr(c, 3), pt = (uint32_t)a1;
    if (!battle_on() || !s_route_cpus || !lr_in(lr, 0x802462E4u, 88) || !ram_ptr(pt)) return r;
    uint32_t body = ld32(c, M, (uint32_t)a0 + 0x28), rival = ram_ptr(body) ? ld32(c, M, body + 4) : 0;
    int kart = ram_ptr(rival) ? (int)ld32(c, M, rival + 0x38) : -1, ways = 0;
    for (uint32_t i = 0; i < 4; i++) ways += ld32(c, M, pt + 0x18 + 4 * i) != 0;
    if (ways < 2 || r >= 4) return r;
    int pick = bai_branch(c, M, kart, pt, (int)r);
    uint32_t data = ld32(c, M, pt + 4), next = ld32(c, M, pt + 0x18 + 4 * (uint32_t)pick);
    uint32_t nd = ram_ptr(next) ? ld32(c, M, next + 4) : 0;
    if (ram_ptr(data) && ram_ptr(nd))
        if (BAI_LOGGING) rt_log("battle ai: frame %u, kart %d at %d (%.0f %.0f %.0f): %d ways, game %u, took %d to (%.0f %.0f %.0f):%s", (unsigned)s_bai_frame,
               kart, cl_index(c, M, pt), ldf(c, M, data), ldf(c, M, data + 4), ldf(c, M, data + 8), ways, (unsigned)r, pick, ldf(c, M, nd),
               ldf(c, M, nd + 4), ldf(c, M, nd + 8), s_why);
    return (uint64_t)pick;
}

/* Goals: each computer's kart has one each frame (bai_tick): Shine Thief (mode 7) the free
 * Shine, its holder, or away from the others while it holds it; Balloon Battle and Bob-omb Blast
 * (4, 6) the nearest item box nobody took lately while it has no item, else the nearest kart. At a
 * junction (FUN_80226f1c) it takes the part leading there soonest along its network (s_jd: each
 * network's shortest junction-to-junction distances, s_part: its parts), or when fleeing the part
 * keeping furthest from the others; at times (1 - its focus) the game's random pick instead.
 * Kart positions and forward: KartCtrl +0xa0 [kart] the body, its matrix's w and z columns. Dead:
 * KartChecker +0x8c bit 4. */
#define BAI_J 64          /* junctions a network may have (route.c NET_JUNCTIONS) */
#define BAI_INF 1e30f
#define BAI_BOX_GONE 360  /* frames a box counts as taken after a kart came within BAI_BOX_NEAR */
#define BAI_BOX_NEAR 400.0f
enum { GOAL_NONE, GOAL_CHASE, GOAL_FLEE };
static struct { int16_t s, e; uint8_t a, b; float len; } s_part[ROUTE_POINTS / 2];
static int s_nparts;
static int16_t s_pt_part[ROUTE_POINTS];
static float s_pt_off[ROUTE_POINTS];
static float s_jd[ROUTE_NETS][BAI_J][BAI_J];
static bool s_net_graph[ROUTE_NETS];
static struct { int kind, target; float p[3]; } s_goal[8];
static float s_kpos[8][3], s_kfw[8][3], s_focus[8];
static bool s_alive[8];
static int s_balloons[8];
static int s_karts_now, s_players_now, s_shine_holder = -1;
static uint32_t s_mode_now; /* gRaceInfo +8 this frame: 4 balloons, 6 Bob-omb, 7 Shine Thief */
/* Shine Thief, kart k without the Shine: after it (the Shine or its holder) all out. At junctions
 * it always takes the best way, it leaves the route for it from further and at wider angles
 * (BAI_HUNT, BAI_HUNT_KEEP), keeps its shells for the holder and boosts to catch either. */
static bool bai_hunt(int k) { return s_mode_now == 7 && s_goal[k].kind == GOAL_CHASE; }
static uint32_t s_box_gone[BAI_BOXES];
static uint64_t s_bai_rnd = 0x9e3779b97f4a7c15ull;
static float bai_rand(void) { /* 0 to 1 */
    s_bai_rnd ^= s_bai_rnd << 13, s_bai_rnd ^= s_bai_rnd >> 7, s_bai_rnd ^= s_bai_rnd << 17;
    return (float)(s_bai_rnd >> 40) / (float)(1u << 24);
}
static float dist3(const float *a, const float *b) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}
/* each network's parts (a junction's ID on a part's first and last points, route.c) and the
 * shortest distances between its junctions, parts driven one way */
static void bai_graph(const int16_t *grp) {
    s_nparts = 0;
    for (int k = 0; k < s_nets && k < ROUTE_NETS; k++) {
        bool ok = true;
        int base = BAI_J * k, first = s_nparts;
        for (int i = s_net_start[k]; ok && i < s_net_start[k + 1];) {
            int j = i + 1;
            while (j < s_net_start[k + 1] && grp[j] < 0) j++;
            int a = grp[i] - base, b = j < s_net_start[k + 1] ? grp[j] - base : -1;
            if (a < 0 || a >= BAI_J || b < 0 || b >= BAI_J || s_nparts == ROUTE_POINTS / 2) { ok = false; break; }
            float len = 0;
            for (int q = i; q <= j; q++) {
                if (q > i) len += dist3(s_cl_pts[q], s_cl_pts[q - 1]);
                s_pt_part[q] = (int16_t)s_nparts, s_pt_off[q] = len;
            }
            s_part[s_nparts].s = (int16_t)i, s_part[s_nparts].e = (int16_t)j, s_part[s_nparts].a = (uint8_t)a,
            s_part[s_nparts].b = (uint8_t)b, s_part[s_nparts].len = len, s_nparts++;
            i = j + 1;
        }
        s_net_graph[k] = ok;
        if (!ok) { s_nparts = first; continue; } /* not a network (a loop): the game's pick there */
        float (*d)[BAI_J] = s_jd[k];
        for (int x = 0; x < BAI_J; x++)
            for (int y = 0; y < BAI_J; y++) d[x][y] = x == y ? 0 : BAI_INF;
        for (int p = first; p < s_nparts; p++)
            if (s_part[p].len < d[s_part[p].a][s_part[p].b]) d[s_part[p].a][s_part[p].b] = s_part[p].len;
        for (int m = 0; m < BAI_J; m++)
            for (int x = 0; x < BAI_J; x++)
                if (d[x][m] < BAI_INF)
                    for (int y = 0; y < BAI_J; y++)
                        if (d[x][m] + d[m][y] < d[x][y]) d[x][y] = d[x][m] + d[m][y];
        rt_log("battle ai: network %d: %d parts", k + 1, s_nparts - first);
    }
}
/* the point of network k nearest p */
static int bai_nearest(int k, const float *p) {
    int best = -1;
    float bd = BAI_INF;
    for (int j = s_net_start[k]; j < s_net_start[k + 1]; j++) {
        float d = dist3(s_cl_pts[j], p);
        if (d < bd) bd = d, best = j;
    }
    return best;
}
/* which of CL point pt's next points (0-3) kart takes: game the game's own pick. s_why: how it
 * chose, for the log (no goal, not a network, the random share, the goal off the network, or
 * each next point's index:score, x one not starting a part of the kart's network) */
static int bai_branch(Ctx *c, uint8_t *M, int kart, uint32_t pt, int game) {
    snprintf(s_why, sizeof s_why, "no goal");
    if (kart < 0 || kart > 7 || s_kart_net[kart] < 0 || s_goal[kart].kind == GOAL_NONE) return game;
    int k = s_kart_net[kart];
    snprintf(s_why, sizeof s_why, "%s", k < ROUTE_NETS && s_net_graph[k] ? "random" : "no map");
    if (k >= ROUTE_NETS || !s_net_graph[k] || (!bai_hunt(kart) && bai_rand() > s_focus[kart])) return game;
    int gi = s_goal[kart].kind == GOAL_CHASE ? bai_nearest(k, s_goal[kart].p) : -1;
    snprintf(s_why, sizeof s_why, "goal off");
    if (s_goal[kart].kind == GOAL_CHASE && (gi < 0 || s_pt_part[gi] < 0)) return game;
    s_why[0] = 0;
    int best = game;
    float bscore = s_goal[kart].kind == GOAL_CHASE ? BAI_INF : -1;
    for (int i = 0; i < 4; i++) {
        uint32_t np = ld32(c, M, pt + 0x18 + 4 * (uint32_t)i);
        if (!np) continue;
        int ci = cl_index(c, M, np), pc = ci >= s_net_start[k] && ci < s_net_start[k + 1] ? s_pt_part[ci] : -1;
        size_t w = strlen(s_why);
        if (pc < 0 || s_part[pc].s != ci) {
            snprintf(s_why + w, sizeof s_why - w, " %d:x", ci);
            continue;
        }
        float score;
        if (s_goal[kart].kind == GOAL_CHASE) {
            int pg = s_pt_part[gi];
            score = pc == pg ? s_pt_off[gi] : s_part[pc].len + s_jd[k][s_part[pc].b][s_part[pg].a] + s_pt_off[gi];
            snprintf(s_why + w, sizeof s_why - w, " %d:%.0f", ci, score);
            if (score < bscore) bscore = score, best = i;
        } else { /* away: the part's middle and end, furthest from the nearest of the others */
            const float *mid = s_cl_pts[(s_part[pc].s + s_part[pc].e) / 2], *end = s_cl_pts[s_part[pc].e];
            score = BAI_INF;
            for (int o = 0; o < s_karts_now; o++)
                if (o != kart && s_alive[o]) {
                    float d = fminf(dist3(mid, s_kpos[o]), dist3(end, s_kpos[o]));
                    if (d < score) score = d;
                }
            snprintf(s_why + w, sizeof s_why - w, " %d:away %.0f", ci, score);
            if (score > bscore) bscore = score, best = i;
        }
    }
    return best;
}
/* the nearest living kart to kart, -1 none */
static int bai_nearest_kart(int kart, float *dist) {
    int best = -1;
    float bd = BAI_INF;
    for (int o = 0; o < s_karts_now; o++)
        if (o != kart && s_alive[o]) {
            float d = dist3(s_kpos[o], s_kpos[kart]);
            if (d < bd) bd = d, best = o;
        }
    if (dist) *dist = bd;
    return best;
}
/* each computer's kart's goal this frame (from bai_tick: s_kpos, s_alive, s_box up to date) */
static void bai_goals(uint32_t mode, uint32_t now) {
    for (int k = s_players_now; k < s_karts_now; k++) {
        s_goal[k].kind = GOAL_NONE, s_goal[k].target = -1;
        if (!s_alive[k] || s_kart_net[k] < 0) continue;
        if (mode == 7) {
            int h = s_shine_holder;
            if (h == k) s_goal[k].kind = GOAL_FLEE;
            else if (h >= 0 && h < s_karts_now) s_goal[k].kind = GOAL_CHASE, s_goal[k].target = h, memcpy(s_goal[k].p, s_kpos[h], 12);
            else if (h < 0 && isfinite(s_goal[k].p[0])) s_goal[k].kind = GOAL_CHASE; /* p: the Shine, set by bai_tick */
            continue;
        }
        bool empty = s_bai_item[k][0] < 0 && s_bai_item[k][1] < 0;
        if (mode == 4 && empty && s_balloons[k] == 1) { /* the last balloon, nothing to fight with: away from a kart close by */
            float od;
            if (bai_nearest_kart(k, &od) >= 0 && od < 2500) {
                s_goal[k].kind = GOAL_FLEE;
                continue;
            }
        }
        int box = -1;
        float bd = BAI_INF;
        for (int i = 0; empty && i < s_nbox; i++)
            if (now - s_box[i].seen < 4 && (int32_t)(s_box_gone[i] - now) <= 0) {
                float d = dist3(s_box[i].p, s_kpos[k]);
                if (d < bd) bd = d, box = i;
            }
        if (box >= 0) {
            s_goal[k].kind = GOAL_CHASE, memcpy(s_goal[k].p, s_box[box].p, 12);
            continue;
        }
        int o = bai_nearest_kart(k, NULL);
        if (o >= 0) s_goal[k].kind = GOAL_CHASE, s_goal[k].target = o, memcpy(s_goal[k].p, s_kpos[o], 12);
    }
}

/* Using items on purpose: RivalItemCtrl (+4 RivalKart, +0x38 the kart) runs the item its kart's
 * driver holds (doItemCtrl: +0x34 bit 2 one being run, +0x3c it, ItemObj +0x7c its kind) through
 * that kind's useItem function: it waits until +0x30 (frames, counted up each call) passes +0x38
 * (a random wait), then throws forward with +0x34 bit 4 (setThrowFlg's random pick), else drops it
 * behind once another kart is near or +0x30 passes 360 (+0x40: a triple's at once); mushrooms and
 * Stars on a straight bit of the route. For each computer's kart in a battle, before the game's
 * own: an item waits (+0x38 held high) for a kart in front in range (bit 4 set, the wait ended),
 * one close behind (bit 4 clear, +0x30 past 360), or, a boost, its chase target ahead or a kart
 * closing in; BAI_HOLD frames without one, the game's own timing again. */
#define BAI_HOLD 600
#define BAI_REACT 20 /* frames an item is held at least */
#define BAI_WAIT 100000u
static uint32_t s_hold_item[8], s_hold_frames[8];
/* the nearest living kart in kart's cone (cos of its half angle; < 0: behind) within range */
static int bai_in_cone(int kart, float cone, float range, float *dist) {
    int best = -1;
    float bd = range;
    for (int o = 0; o < s_karts_now; o++) {
        if (o == kart || !s_alive[o]) continue;
        float d[3] = {s_kpos[o][0] - s_kpos[kart][0], s_kpos[o][1] - s_kpos[kart][1], s_kpos[o][2] - s_kpos[kart][2]};
        float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l < 1 || l >= bd) continue;
        float cs = (d[0] * s_kfw[kart][0] + d[1] * s_kfw[kart][1] + d[2] * s_kfw[kart][2]) / l;
        if (cone >= 0 ? cs > cone : cs < cone) bd = l, best = o;
    }
    if (dist) *dist = bd;
    return best;
}
static void bai_item(Ctx *c, uint8_t *M, uint32_t ctrl, int k) {
    uint32_t flags = ld32(c, M, ctrl + 0x34), item = ld32(c, M, ctrl + 0x3c);
    if (!(flags & 2) || !ram_ptr(item)) { s_hold_item[k] = 0; return; }
    if (item != s_hold_item[k]) s_hold_item[k] = item, s_hold_frames[k] = 0;
    uint32_t held = ++s_hold_frames[k];
    if (held > BAI_HOLD) {
        if (held == BAI_HOLD + 1) mst(c, M, ctrl + 0x38, 4, 0); /* the game's own from now */
        return;
    }
    int kind = (int)ld32(c, M, item + 0x7c), front = -1, back = -1;
    float fd = 0, bd = 0;
    bool boost = false, drop = false;
    switch (kind) {
    case 0: case 1: case 9: case 17: case 21: /* green shells (Bowser's, triple), fireballs */
        front = bai_in_cone(k, 0.97f, 3500, &fd), back = bai_in_cone(k, -0.85f, 2000, &bd); break;
    case 2: case 11: case 19: /* red shells, triple reds, Yoshi's egg: they home in */
        front = bai_in_cone(k, 0.75f, 7000, &fd), back = bai_in_cone(k, -0.85f, 1500, &bd); break;
    case 8: case 20: /* bob-omb (Bob-omb Blast's: 20): lands a way ahead */
        front = bai_in_cone(k, 0.9f, 2500, &fd), back = bai_in_cone(k, -0.85f, 1200, &bd); break;
    case 3: case 4: case 15: /* bananas, fake box: mostly dropped */
        front = bai_in_cone(k, 0.95f, 1500, &fd), back = bai_in_cone(k, -0.8f, 1800, &bd), drop = true; break;
    case 5: case 6: case 12: case 18: /* mushrooms, Star: catch the target or get away */
        boost = true; break;
    default: return; /* lightning, Chain Chomp, Spiny, heart: the game's own */
    }
    if (held < BAI_REACT) { mst(c, M, ctrl + 0x38, 4, BAI_WAIT); return; }
    const char *use = NULL;
    int at = -1;
    float ad = 0;
    int holder = bai_hunt(k) ? s_goal[k].target : -1; /* the Shine's holder: shells for it only */
    if (holder >= 0 && !boost && !drop) {
        if (front != holder) front = -1;
        if (back != holder) back = -1;
    }
    if (boost) {
        int t = s_goal[k].target, near = bai_in_cone(k, -0.7f, 1500, &bd);
        float d[3], l = 0;
        bool free_shine = bai_hunt(k) && t < 0 && isfinite(s_goal[k].p[0]); /* the Shine on the ground */
        if ((t >= 0 && s_alive[t]) || free_shine) {
            const float *q = free_shine ? s_goal[k].p : s_kpos[t];
            for (int i = 0; i < 3; i++) d[i] = q[i] - s_kpos[k][i], l += d[i] * d[i];
            l = sqrtf(l);
        }
        bool ahead = ((t >= 0 && s_alive[t]) || free_shine) && l > 1 && l < 3000 &&
                     (d[0] * s_kfw[k][0] + d[1] * s_kfw[k][1] + d[2] * s_kfw[k][2]) / l > 0.9f;
        if (ahead) use = "catch", at = t, ad = l;
        else if (near >= 0 && (s_goal[k].kind == GOAL_FLEE || kind == 6)) use = "escape", at = near, ad = bd;
        if (use) mst(c, M, ctrl + 0x38, 4, 0);
    } else if (front >= 0 && (!drop || back < 0)) {
        use = "forward", at = front, ad = fd;
        mst(c, M, ctrl + 0x34, 4, flags | 4), mst(c, M, ctrl + 0x38, 4, 0), mst(c, M, ctrl + 0x40, 1, 0);
    } else if (back >= 0) {
        use = "back", at = back, ad = bd;
        mst(c, M, ctrl + 0x34, 4, flags & ~4u), mst(c, M, ctrl + 0x38, 4, 0), mst(c, M, ctrl + 0x30, 4, 400), mst(c, M, ctrl + 0x40, 1, 0);
    }
    if (!use) { mst(c, M, ctrl + 0x38, 4, BAI_WAIT); return; }
    if (BAI_LOGGING) rt_log("battle ai: frame %u, kart %d %s %s at kart %d, %.0f away (held %u)", (unsigned)s_bai_frame, k, item_name(kind), use, at, ad,
           (unsigned)held);
    s_hold_frames[k] = 0; /* a triple's next one waits again */
}
/* RivalItemCtrl::doItemCtrl */
uint64_t i_doItemCtrl__13RivalItemCtrlFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t ctrl = (uint32_t)a0, mode = ld32(c, M, RACE_MODE);
    if (battle_on() && s_route_cpus && mode >= 4 && mode <= 7 && ram_ptr(ctrl) && s_karts_now) {
        uint32_t rival = ld32(c, M, ctrl + 4);
        int k = ram_ptr(rival) ? (int)ld32(c, M, rival + 0x38) : -1;
        if (k >= s_players_now && k < s_karts_now && k < 8 && s_alive[k]) bai_item(c, M, ctrl, k);
    }
    ctx_call_orig(c, g_native_addr[NAT_doItemCtrl__13RivalItemCtrlFv]);
    return 0;
}

/* KartChecker::setBombEvent(event, item) (FUN_8018712c, with incMyBombPoint and incYourBombPoint inlined):
 * +0xa6 the kart's points, +0x9c the kart behind each point, +2 the kart, +0x8c bit 2 points fixed. Event 1 a
 * Bob-omb hit it (item +0x120 the thrower: not itself, that kart +1 and this one -1), 3 Lakitu (-1). A kart with
 * the win score (r13 - 0x7976, its stars) ends the battle. Race2D's HUD has 4 places a screen with no room for
 * more, so a 1-player battle with more hits to win (g_bomb_hits) keeps the stars: its hits are counted here, and a
 * kart has the points its share of them comes to (hits * win / g_bomb_hits). The game does each event; where the points
 * shouldn't change yet they are put back. */
static int s_bomb_hits[8];
int battle_bomb_hits(int kart) { return kart >= 0 && kart < 8 ? s_bomb_hits[kart] : 0; } /* hud.c's SCORE */
/* The battle page's text ("The first player to get 3 points wins!"): SceneMenu::changeText puts the 2-player win
 * score (r13 - 0x7974, 3; 3-4 players: r13 - 0x7972) into the text's number (a message parameter, not the score the
 * game plays by). A 1-player battle (SceneMenu +0x20fc: players - 1) plays to g_bomb_hits: swapped in around the call. */
uint64_t i_changeText__9SceneMenuFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t at = (uint32_t)ctx_gpr(c, 13) - 0x7974, keep = ld16(c, M, at);
    bool one = battle_on() && !g_onl_rules && ram_ptr((uint32_t)a0) && ld32(c, M, (uint32_t)a0 + 0x20fc) == 0;
    if (one) mst(c, M, at, 2, g_bomb_hits);
    ctx_call_orig(c, g_native_addr[NAT_changeText__9SceneMenuFv]);
    if (one) mst(c, M, at, 2, keep);
    return 0;
}
/* A battle's end: Goal2D::setVSMGRank copies each player's place (KartChecker +0x88, 1-8) into the result table
 * (0x803B0F34 +4 + 4 * kart, 0 a win) only when it is within the number of players: 1st or 2nd of 2. With one player
 * and computer karts, any place but 1st was dropped and the stale 0 showed WIN. One screen: always the real place. */
#define RESULT_RANK 0x803B0F38u
#define STATUS2KART 0x803B0EC4u /* status2kart[screen] */
uint64_t i_setVSMGRank__6Goal2DFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    ctx_call_orig(c, g_native_addr[NAT_setVSMGRank__6Goal2DFv]);
    uint32_t rm = ld32(c, M, (uint32_t)ctx_gpr(c, 13) - 0x5c38), ri = ram_ptr(rm) ? ld32(c, M, rm + 0x38) : 0;
    /* (online with computer karts: each of this console's screens, its place may be beyond the players too) */
    uint32_t screens = ram_ptr(ri) ? ld16(c, M, ri + 0x22) : 0;
    if (!battle_on() || g_trick_comp || screens < 1 || screens > 4 || (screens != 1 && !g_onl_rules)) return 0; /* a trick battle: its own results */
    for (uint32_t s = 0; s < screens; s++) {
        uint32_t k = ld32(c, M, STATUS2KART + 4 * s), chk = k < 8 ? ld32(c, M, rm + 0x48 + 4 * k) : 0;
        uint32_t place = ram_ptr(chk) ? ld32(c, M, chk + 0x88) : 0;
        if (place >= 1 && place <= 8) {
            mst(c, M, RESULT_RANK + 4 * k, 4, place - 1);
            rt_log("result: player kart %u placed %u", k, place);
        }
    }
    return 0;
}
uint64_t i_FUN_8018712c(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t self = (uint32_t)a0, ev = (uint32_t)a1, item = (uint32_t)a2, need = g_bomb_hits;
    uint32_t rm = ld32(c, M, (uint32_t)ctx_gpr(c, 13) - 0x5c38), win = ld16(c, M, (uint32_t)ctx_gpr(c, 13) - 0x7976);
    bool on = battle_on() && win >= 1 && win <= 4 && need > win && need <= 20 && ld32(c, M, RACE_MODE) == 6 && ram_ptr(self) && ram_ptr(rm) && ld16(c, M, RACE_INFO + 0x1e) == 1 &&
              (ev == 1 || ev == 3) && (int16_t)ld16(c, M, self + 0xa6) < (int16_t)ld16(c, M, (uint32_t)ctx_gpr(c, 13) - 0x7976);
    int me = on ? (int16_t)ld16(c, M, self + 2) : -1, thrower = on && ev == 1 && ram_ptr(item) ? (int)ld32(c, M, item + 0x120) : -1;
    if (me < 0 || me > 7 || (ev == 1 && thrower == me) || (ev == 1 && (thrower < 0 || thrower > 7))) {
        ctx_call_orig(c, g_native_addr[NAT_FUN_8018712c]);
        return 0;
    }
    int who[2] = {me, ev == 1 ? thrower : -1}, d[2] = {-1, 1};
    uint32_t chk[2], was[2], tab[2][3];
    for (int i = 0; i < 2; i++) {
        chk[i] = who[i] >= 0 ? ld32(c, M, rm + 0x48 + 4 * (uint32_t)who[i]) : 0;
        if (!ram_ptr(chk[i])) { chk[i] = 0; continue; }
        was[i] = ld16(c, M, chk[i] + 0xa6);
        for (uint32_t k = 0; k < 3; k++) tab[i][k] = ld32(c, M, chk[i] + 0x9c + 4 * k);
    }
    ctx_call_orig(c, g_native_addr[NAT_FUN_8018712c]);
    for (int i = 0; i < 2; i++) {
        if (!chk[i] || (mld(c, M, chk[i] + 0x8c, 2) & 2)) continue;
        int *h = &s_bomb_hits[who[i]];
        *h += d[i];
        if (*h < 0) *h = 0;
        if (*h > (int)need) *h = (int)need;
        if ((uint32_t)*h * win / need == was[i]) { /* no change of points yet */
            mst(c, M, chk[i] + 0xa6, 2, was[i]);
            for (uint32_t k = 0; k < 3; k++) mst(c, M, chk[i] + 0x9c + 4 * k, 4, tab[i][k]);
        }
        rt_log("bomb hits: kart %d has %d of %u, %u of %u points", who[i], *h, need, ld16(c, M, chk[i] + 0xa6), win);
    }
    return 0;
}
/* BombStart2D (Bob-omb Blast's start banner) has layouts for 2 and 3-4 screens only: for one
 * (a SINGLE PLAYER BATTLE MODE Bob-omb Blast) the constructor sets up an empty J2DScreen, whose
 * own white fill then covers the screen while the banner shows (the countdown's 3 and 2), and
 * leaves its three animations stale heap words that init/calc/start write frames through. With
 * one screen it is built as for two (RaceMgr +0x38 its RaceInfo, +0x20 the screens; all the
 * layouts are in Race2D.arc) and its screen hidden (J2DPane +0xb0). */
uint64_t i___ct__11BombStart2DFP7JKRHeap(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t self = (uint32_t)a0, rm = ld32(c, M, (uint32_t)ctx_gpr(c, 13) - 0x5c38), ri = ram_ptr(rm) ? ld32(c, M, rm + 0x38) : 0;
    bool one = ram_ptr(ri) && ld16(c, M, ri + 0x20) == 1;
    if (one) mst(c, M, ri + 0x20, 2, 2);
    ctx_call_orig(c, g_native_addr[NAT___ct__11BombStart2DFP7JKRHeap]);
    if (one) {
        mst(c, M, ri + 0x20, 2, 1);
        uint32_t scr = ld32(c, M, self + 0x1c);
        if (ram_ptr(scr)) mst(c, M, scr + 0xb0, 1, 0);
        rt_log("bomb start banner: one screen, built as two and hidden");
    }
    ctx_set_gpr(c, 3, self);
    return self;
}
/* Leaving the route for a close target: RivalBodyCtrl::doSterrCtrl (+4 RivalKart, +0x38 the kart)
 * steers at +0x58, the point it drives to (the direction to it, flat, through its virtual
 * doRotPosSterr), and moves on along the route as the kart passes its points. A computer's kart
 * chasing a kart, a box or the Shine close by (BAI_DIRECT, BAI_DIRECT_KEEP once on), in front and
 * on its level, steers at the target itself instead, for that call only (+0x58 put back after).
 * Only where the way there along the kart's network is not much longer than the straight line:
 * a target the network goes round to is behind a wall or a drop. A change either way holds for
 * BAI_DIRECT_HOLD frames (it flipped back within a few frames a third of the time: a wobble), but
 * never keeps it steering at a target that is gone. */
#define BAI_DIRECT 2000.0f
#define BAI_DIRECT_KEEP 2600.0f
#define BAI_DIRECT_HOLD 20u
#define BAI_HUNT 4000.0f
#define BAI_HUNT_KEEP 5000.0f
#define BAI_FREE_NEAR 1500.0f
static bool s_direct[8];
static uint32_t s_direct_at[8]; /* s_bai_frame of s_direct's last change */
/* network k's way between points i and j (either way round), BAI_INF when unknown */
static float bai_path(int k, int i, int j) {
    int pi = i >= 0 ? s_pt_part[i] : -1, pj = j >= 0 ? s_pt_part[j] : -1;
    if (pi < 0 || pj < 0 || !s_net_graph[k]) return BAI_INF;
    if (pi == pj) return fabsf(s_pt_off[j] - s_pt_off[i]);
    float a = s_part[pi].len - s_pt_off[i] + s_jd[k][s_part[pi].b][s_part[pj].a] + s_pt_off[j];
    float b = s_part[pj].len - s_pt_off[j] + s_jd[k][s_part[pj].b][s_part[pi].a] + s_pt_off[i];
    return fminf(a, b);
}
static bool bai_direct(int k) {
    int n = s_kart_net[k];
    if (s_goal[k].kind != GOAL_CHASE || n < 0 || n >= ROUTE_NETS || !s_net_graph[n] || !isfinite(s_goal[k].p[0])) return false;
    const float *t = s_goal[k].p, *p = s_kpos[k], *f = s_kfw[k];
    bool hunt = bai_hunt(k), on_ground = hunt && s_goal[k].target < 0; /* on_ground: the Shine on the ground, its centre sFootLength (200) up */
    float d[3] = {t[0] - p[0], t[1] - (on_ground ? 200 : 0) - p[1], t[2] - p[2]}, l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1) return s_direct[k];
    float range = hunt ? (s_direct[k] ? BAI_HUNT_KEEP : BAI_HUNT) : s_direct[k] ? BAI_DIRECT_KEEP : BAI_DIRECT;
    if (l > range || fabsf(d[1]) > 300) return false;
    /* a free Shine close by: whichever way the kart faces (it turns round for it) */
    if (!(on_ground && l < BAI_FREE_NEAR) && (d[0] * f[0] + d[1] * f[1] + d[2] * f[2]) / l < (s_direct[k] ? (hunt ? -0.6f : -0.3f) : (hunt ? -0.3f : 0.0f)))
        return false;
    int ik = bai_nearest(n, p), it = bai_nearest(n, t);
    if (ik < 0 || it < 0 || dist3(s_cl_pts[ik], p) > 800) return false;
    /* a free Shine can lie off the network (it bounces off where it was dropped): the way to the
     * network's point nearest it, then straight on */
    float off = dist3(s_cl_pts[it], t);
    if (off > (on_ground ? BAI_FREE_NEAR : 800)) return false;
    return bai_path(n, ik, it) + (on_ground ? off : 0) <= 1.5f * l + 500;
}
/* Getting unstuck. The game's own wall handling (doColWallCtrl: a kart against a wall, slow, for a
 * while) turns the kart in place (RivalBodyCtrl +0x84 state 3) toward its next point (+0x28), then
 * drives on. In a battle that point is often past the wall (the kart was knocked off its route or
 * chased a target into it), and objects don't count as walls, so a kart can sit there. Here a
 * computer's kart that has moved less than STUCK_MOVE in STUCK_FRAMES is stuck, whatever holds it:
 * it is turned the same way (state 3) toward a place it drove through a moment ago (its trail, a
 * point every CRUMB_GAP, at least ESCAPE_FROM away: reachable, it came from there), drives there
 * (steering at it, as for a target), then rejoins its network at the point nearest it, as after
 * Lakitu (comebackRescure). Stuck again soon after: an older place on the trail. */
#define STUCK_MOVE 250.0f
#define STUCK_FRAMES 90u
#define CRUMBS 16
#define CRUMB_GAP 300.0f
#define ESCAPE_FROM 700.0f
#define ESCAPE_NEAR 350.0f  /* close enough to the place: back on the network */
#define ESCAPE_FRAMES 150u  /* at most, from the start */
#define ESCAPE_AGAIN 360u   /* stuck again within this: the trail further back */
static struct stuck {
    float anchor[3], last[3], crumb[CRUMBS][3], esc[3];
    uint32_t at, esc_at;
    int ncrumb, tries;
    bool armed, escaping;
} s_stuck[8];
static uint32_t s_rejoin_at[8]; /* a trick battle's computer is put on the loop at its nearest point at this frame (its start, after Lakitu); 0 none */
static uint32_t s_lost[8]; /* frames a trick battle's computer has steered at a point off the loop */
#define TRICK_LOST 45
/* each frame (bai_state), a computer's kart k at p: how long it has stayed put, its trail. busy: hit,
 * spinning, tumbling (KartBody +0x570 status, the bits doColWallCtrl leaves alone: r13 - 0x6f98,
 * - 0x6f94), not stuck */
static void bai_track(int k, const float *p, uint32_t now, bool busy) {
    struct stuck *st = &s_stuck[k];
    if (!s_alive[k] || !st->ncrumb || dist3(p, st->last) > 1500) { /* out, starting, or put back by Lakitu */
        memcpy(st->anchor, p, 12), memcpy(st->last, p, 12), st->at = now, st->escaping = false;
        st->ncrumb = s_alive[k];
        memcpy(st->crumb[0], p, 12);
        return;
    }
    memcpy(st->last, p, 12);
    if (busy && !st->escaping) memcpy(st->anchor, p, 12), st->at = now;
    if (dist3(p, st->anchor) > STUCK_MOVE) {
        memcpy(st->anchor, p, 12), st->at = now, st->armed = true; /* (armed: it has driven, past the countdown) */
        if (now - st->esc_at > ESCAPE_AGAIN) st->tries = 0;
    }
    if (!st->escaping && dist3(p, st->crumb[(st->ncrumb - 1) % CRUMBS]) > CRUMB_GAP) memcpy(st->crumb[st->ncrumb++ % CRUMBS], p, 12);
}
/* kart k is stuck: turn it toward a place on its trail */
static void bai_escape(Ctx *c, uint8_t *M, uint32_t bc, int k) {
    struct stuck *st = &s_stuck[k];
    const float *p = s_kpos[k], *to = NULL;
    int skip = 2 * st->tries, n = st->ncrumb < CRUMBS ? st->ncrumb : CRUMBS;
    for (int i = 1; i <= n && !to; i++) {
        const float *q = st->crumb[(st->ncrumb - i) % CRUMBS];
        if (dist3(q, p) >= ESCAPE_FROM && skip-- <= 0) to = q;
    }
    if (!to && n) to = st->crumb[(st->ncrumb - n) % CRUMBS]; /* the oldest */
    st->at = s_bai_frame;
    if (!to || dist3(to, p) < STUCK_MOVE) return;
    memcpy(st->esc, to, 12), st->escaping = true, st->esc_at = s_bai_frame, st->tries++;
    mst(c, M, bc + 0x84, 4, 3);
    for (int i = 0; i < 3; i++) stf(c, M, bc + 0x28 + 4 * (uint32_t)i, to[i]);
    rt_log("battle cpus: kart %d stuck at (%.0f %.0f %.0f): backs out to (%.0f %.0f %.0f), try %d", k, p[0], p[1], p[2], to[0], to[1], to[2],
           st->tries);
}
/* a trick battle: the loop's point nearest kart k that lies ahead of it along the loop's way (its heading
 * with the loop there), the nearest of all when it faces none */
static int trick_nearest_ahead(int n, int k) {
    int best = -1, a = s_net_start[n], len = s_net_start[n + 1] - a;
    float bd = BAI_INF;
    for (int j = a; j < a + len; j++) {
        const float *p = s_cl_pts[j], *q = s_cl_pts[a + (j - a + 1) % len];
        float dx = q[0] - p[0], dz = q[2] - p[2], tx = p[0] - s_kpos[k][0], tz = p[2] - s_kpos[k][2];
        if (dx * s_kfw[k][0] + dz * s_kfw[k][2] <= 0 || tx * dx + tz * dz <= 0) continue; /* the loop runs against it there, or the point is behind */
        float d = dist3(p, s_kpos[k]);
        if (d < bd) bd = d, best = j;
    }
    return best >= 0 ? best : bai_nearest(n, s_kpos[k]);
}
/* the place reached (or time up): kart k rejoins its network at the point nearest it */
static void bai_rejoin(Ctx *c, uint8_t *M, uint32_t bc, int k) {
    s_stuck[k].escaping = false, s_stuck[k].at = s_bai_frame;
    uint32_t ctrl = ld32(c, M, bc + 0x24), cur = ram_ptr(ctrl) ? ld32(c, M, ctrl + 4) : 0;
    int n = s_kart_net[k], i = cl_index(c, M, cur), best = n >= 0 && n < s_nets ? (g_trick_comp ? trick_nearest_ahead(n, k) : bai_nearest(n, s_kpos[k])) : -1;
    if (ld32(c, M, bc + 0x84) == 3) mst(c, M, bc + 0x84, 4, 0);
    if (best < 0 || (i < 0 && !s_cl_base)) return;
    /* (after Lakitu's rescue in a trick battle its point is none of the route's: from the array's start instead) */
    uint32_t to = i >= 0 ? cur - 0x2c * (uint32_t)i + 0x2c * (uint32_t)best : s_cl_base + 0x2c * (uint32_t)best;
    if (cl_index(c, M, to) != best) {
        if (BAI_LOGGING || g_trick_comp) rt_log("battle cpus: kart %d not put back on network %d (its point %#x)", k, n + 1, cur);
        return;
    }
    ctx_set_gpr(c, 3, bc), ctx_set_gpr(c, 4, to), ctx_set_gpr(c, 5, 0);
    i_comebackRescure__13RivalBodyCtrlFP7CLPointb(c, M, bc, to, 0, 0, 0, 0, 0, 0);
    uint32_t kc = ld32(c, M, (uint32_t)ctx_gpr(c, 13) - 0x4e98);
    if (ram_ptr(kc)) target_fix(c, M, kc, k, ld32(c, M, kc + 0x1c0 + 4 * (uint32_t)k), true);
    rt_log("battle cpus: kart %d back on network %d at point %d", k, n + 1, best);
}
/* A trick battle's computers steer at a point TRICK_AHEAD further along the loop than the game's (its points are
 * about 700 apart: steering at the next one, they weaved from side to side); the game's own point is put back. */
#define TRICK_AHEAD 2000.0f
static bool trick_lookahead(Ctx *c, uint8_t *M, uint32_t bc, int k) {
    int n = s_kart_net[k];
    float keep[3] = {ldf(c, M, bc + 0x58), ldf(c, M, bc + 0x5c), ldf(c, M, bc + 0x60)};
    if (n < 0 || n >= s_nets || !isfinite(keep[0]) || !isfinite(keep[1]) || !isfinite(keep[2])) return false;
    int i = bai_nearest(n, keep), a = s_net_start[n], len = s_net_start[n + 1] - a;
    if (i < 0 || len < 3 || dist3(s_cl_pts[i], keep) > 4000.0f) { /* not near the loop (the game's point is one of the loop's, moved up to the route's width to a side) */
        /* Lakitu's rescue sets the steering from the respawn point (Cookie Land's slot links none to the route): it
         * drove off the track into a corner. Off the loop for TRICK_LOST frames: back on it */
        if (++s_lost[k] >= TRICK_LOST && !s_rejoin_at[k]) s_rejoin_at[k] = s_bai_frame, s_lost[k] = 0;
        return false;
    }
    s_lost[k] = 0;
    float to[3], walked = 0;
    int j = i;
    for (int q = 0; q < len && walked < TRICK_AHEAD; q++) {
        int nx = a + (j - a + 1) % len;
        walked += dist3(s_cl_pts[nx], s_cl_pts[j]);
        j = nx;
    }
    memcpy(to, s_cl_pts[j], 12);
    for (int q = 0; q < 3; q++) stf(c, M, bc + 0x58 + 4 * (uint32_t)q, to[q]);
    ctx_call_orig(c, g_native_addr[NAT_doSterrCtrl__13RivalBodyCtrlFv]);
    bool moved = false; /* the game moved on to its next point meanwhile: that one stays */
    for (int q = 0; q < 3; q++) moved |= ldf(c, M, bc + 0x58 + 4 * (uint32_t)q) != to[q];
    if (!moved)
        for (int q = 0; q < 3; q++) stf(c, M, bc + 0x58 + 4 * (uint32_t)q, keep[q]);
    return true;
}
uint64_t i_doSterrCtrl__13RivalBodyCtrlFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t bc = (uint32_t)a0, mode = ld32(c, M, RACE_MODE), rival = ram_ptr(bc) ? ld32(c, M, bc + 4) : 0;
    int k = ram_ptr(rival) ? (int)ld32(c, M, rival + 0x38) : -1;
    bool can = battle_on() && s_route_cpus && mode >= 4 && mode <= 7 && k >= s_players_now && k < s_karts_now && k < 8 && s_alive[k];
    if (can && g_trick_comp && s_rejoin_at[k] && s_bai_frame >= s_rejoin_at[k]) {
        /* the steering's own CL point starts on the route's first point (KartTarget's is moved to the nearest by
         * KartTarget::Init above), and Lakitu's rescue sets it from the respawn point (Cookie Land's slot links
         * none): a computer drove across the arena to the route's start, or into a corner */
        s_rejoin_at[k] = 0;
        bai_rejoin(c, M, bc, k);
        ctx_set_gpr(c, 3, bc);
    }
    if (can) {
        struct stuck *st = &s_stuck[k];
        if (st->escaping && (dist3(s_kpos[k], st->esc) < ESCAPE_NEAR || s_bai_frame - st->esc_at > ESCAPE_FRAMES)) bai_rejoin(c, M, bc, k);
        else if (!st->escaping && st->armed && s_bai_frame - st->at > STUCK_FRAMES) bai_escape(c, M, bc, k);
        ctx_set_gpr(c, 3, bc); /* (their calls left their own, and the game's doSterrCtrl below reads it) */
        if (st->escaping) {
            s_direct[k] = false, s_direct_at[k] = s_bai_frame;
            if (ld32(c, M, bc + 0x84) == 3) { /* turning in place (doColWallCtrl), toward the place */
                for (int i = 0; i < 3; i++) stf(c, M, bc + 0x28 + 4 * (uint32_t)i, st->esc[i]);
                return 0;
            }
            float keep[3] = {ldf(c, M, bc + 0x58), ldf(c, M, bc + 0x5c), ldf(c, M, bc + 0x60)};
            for (int i = 0; i < 3; i++) stf(c, M, bc + 0x58 + 4 * (uint32_t)i, st->esc[i]);
            ctx_call_orig(c, g_native_addr[NAT_doSterrCtrl__13RivalBodyCtrlFv]);
            for (int i = 0; i < 3; i++) stf(c, M, bc + 0x58 + 4 * (uint32_t)i, keep[i]);
            return 0;
        }
    }
    bool on = can && !g_trick_comp && bai_direct(k); /* a trick battle's computers keep to the loop over the ramps */
    if (k >= 0 && k < 8 && on != s_direct[k] && s_bai_frame - s_direct_at[k] < BAI_DIRECT_HOLD &&
        (on || (can && s_goal[k].kind == GOAL_CHASE && isfinite(s_goal[k].p[0]))))
        on = s_direct[k];
    if (k >= 0 && k < 8 && on != s_direct[k]) {
        s_direct[k] = on, s_direct_at[k] = s_bai_frame;
        if (BAI_LOGGING) rt_log("battle ai: frame %u, kart %d %s (target %d at %.0f)", (unsigned)s_bai_frame, k, on ? "leaves the route for its target" : "back on the route",
               s_goal[k].target, dist3(s_goal[k].p, s_kpos[k]));
    }
    if (!on && can && g_trick_comp && trick_lookahead(c, M, bc, k)) return 0;
    if (!on) {
        ctx_call_orig(c, g_native_addr[NAT_doSterrCtrl__13RivalBodyCtrlFv]);
        return 0;
    }
    float keep[3] = {ldf(c, M, bc + 0x58), ldf(c, M, bc + 0x5c), ldf(c, M, bc + 0x60)};
    for (int i = 0; i < 3; i++) stf(c, M, bc + 0x58 + 4 * (uint32_t)i, s_goal[k].p[i]);
    ctx_call_orig(c, g_native_addr[NAT_doSterrCtrl__13RivalBodyCtrlFv]);
    for (int i = 0; i < 3; i++) stf(c, M, bc + 0x58 + 4 * (uint32_t)i, keep[i]);
    return 0;
}
/* a battle's start: the boxes are found again, each computer's kart's focus (how often it takes the
 * best way rather than the game's random one: 0.6 to 0.9) drawn anew */
static void bai_reset(void) {
    memset(s_bomb_hits, 0, sizeof s_bomb_hits);
    s_nbox = 0, s_bai_frame = 0, s_bai_boxes_said = false, s_karts_now = s_players_now = 0, s_shine_holder = -1;
    for (int k = 0; k < 8; k++) {
        s_bai_item[k][0] = s_bai_item[k][1] = -1, s_hold_item[k] = s_hold_frames[k] = 0, s_alive[k] = false, s_direct[k] = false, s_direct_at[k] = 0;
        s_goal[k].kind = GOAL_NONE, s_goal[k].target = -1, s_goal[k].p[0] = NAN;
        s_focus[k] = 0.6f + 0.3f * bai_rand();
        memset(&s_stuck[k], 0, sizeof s_stuck[k]);
        s_rejoin_at[k] = 1, s_lost[k] = 0;
    }
    for (int i = 0; i < BAI_BOXES; i++) s_box_gone[i] = 0;
    if (!(s_bai_rnd & 0xffff)) s_bai_rnd ^= plat_now_ns() | 1;
    s_bai_rnd ^= plat_now_ns() << 1;
    if (g_onl_rules) s_bai_rnd = g_onl_seed * 0x9e3779b97f4a7c15ull; /* (online: the same choices on every console) */
    if (!s_bai_rnd) s_bai_rnd = 1;
    trick_cpu_seed(g_onl_rules ? g_onl_seed : 0);
    if (g_onl_rules) for (int k = 0; k < 8; k++) s_focus[k] = 0.6f + 0.3f * bai_rand(); /* (drawn above from the old state) */
}
/* the pause's RETRY (lanpause.c): the battle again without a course load; the computers' state from the last one
 * was kept (their goals, stuck counts, a trick battle's start on the loop) */
void battle_restart(void) { bai_reset(); }
/* the karts this frame (bai_tick): positions, forward, living; the boxes taken; the goals */
static void bai_state(Ctx *c, uint8_t *M, uint32_t mode, uint32_t rm, int karts, int players, uint32_t shine) {
    uint32_t kc = ld32(c, M, (uint32_t)ctx_gpr(c, 13) - 0x4e98), now = s_bai_frame;
    s_karts_now = 0;
    if (!ram_ptr(kc) || karts > 8) return;
    for (int k = 0; k < karts; k++) {
        uint32_t body = ld32(c, M, kc + 0xa0 + 4 * (uint32_t)k), chk = ld32(c, M, rm + 0x48 + 4 * (uint32_t)k);
        s_alive[k] = false;
        if (!ram_ptr(body) || !ram_ptr(chk)) continue;
        float p[3] = {ldf(c, M, body + 0x11c), ldf(c, M, body + 0x12c), ldf(c, M, body + 0x13c)};
        float f[3] = {ldf(c, M, body + 0x118), ldf(c, M, body + 0x128), ldf(c, M, body + 0x138)};
        if (!isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2]) || !isfinite(f[0]) || !isfinite(f[1]) || !isfinite(f[2])) continue;
        memcpy(s_kpos[k], p, 12), memcpy(s_kfw[k], f, 12);
        s_alive[k] = !(ld16(c, M, chk + 0x8c) & 4), s_balloons[k] = (int16_t)ld16(c, M, chk + 0x90);
        if (k >= players) {
            uint32_t r13 = (uint32_t)ctx_gpr(c, 13);
            bool busy = (ld32(c, M, body + 0x570) & ld32(c, M, r13 - 0x6f98)) | (ld32(c, M, body + 0x574) & ld32(c, M, r13 - 0x6f94));
            bai_track(k, p, now, busy);
        }
    }
    s_karts_now = karts, s_players_now = players, s_mode_now = mode;
    for (int i = 0; i < s_nbox; i++)
        for (int k = 0; k < karts; k++)
            if (s_alive[k] && dist3(s_box[i].p, s_kpos[k]) < BAI_BOX_NEAR) s_box_gone[i] = now + BAI_BOX_GONE;
    s_shine_holder = -1;
    if (mode == 7 && ram_ptr(shine)) {
        float sp[3] = {ldf(c, M, shine + 4), ldf(c, M, shine + 8), ldf(c, M, shine + 0xc)};
        s_shine_holder = (int16_t)ld16(c, M, shine + 0x1ae);
        for (int k = players; k < karts; k++)
            if (isfinite(sp[0]) && isfinite(sp[1]) && isfinite(sp[2])) memcpy(s_goal[k].p, sp, 12);
            else s_goal[k].p[0] = NAN;
    }
    bai_goals(mode, now);
    if (now % BAI_EVERY == 0)
        for (int k = players; k < karts; k++)
            if (s_goal[k].kind != GOAL_NONE)
                if (BAI_LOGGING) rt_log("battle ai:   kart %d %s %d (%.0f %.0f %.0f), focus %.2f", k, s_goal[k].kind == GOAL_FLEE ? "flees" : "chases",
                       s_goal[k].target, s_goal[k].p[0], s_goal[k].p[1], s_goal[k].p[2], s_focus[k]);
}

/* 1-player battles (single player battle mode): the 1-player mode page (SceneMenu +0x20fc karts - 1 and
 * +0x20f4 players - 1 both 0) offers Grand Prix, Time Trial and Battle (+0x2100 mode 0, 2, 3) in
 * the 2-player page's three rows (selectmode.blo N_Mode2: Grand Prix, Versus, Battle), Time Trial
 * in Versus's row. The page's entries are {anim, pane, frame} (pane + 0xb0 visible, + 4 the
 * pane's index into the page's .bck, + 0x10 its tag); a pane takes another's place by taking its
 * index. The 1-player page's code runs the page (Battle, which it lacks, shown to it as Grand Prix
 * until decided) and its Time Trial panes (MNtaP11, MtamN) stay, now in Versus's place; its other
 * panes are hidden. Then the 2-player page's code, with its input and timers held, runs again
 * for the three rows' frames (Time Trial as Versus). A on Battle decides as on that page (the
 * battle type page, the character page, the arena), and setRaceData, which has no 1-kart battle,
 * gets its setRace from here. */
#define SM_KARTS 0x20fc
#define SM_PLAYERS 0x20f4
#define SM_MODE 0x2100
#define SM_DECIDED 0x2108
#define SM_SAVING 0x210a   /* u8: the memory card's turn */
#define SM_TIMERS 0x210c   /* three s32 timers: input waits while any runs */
#define SM_MODE2 0xc10     /* N_Mode2: the three rows */
#define SM_VS_PIC 0xc4c    /* MNvsP21 */
#define SM_VS_TITLE 0xcc4  /* MvsN */
#define SM_PW_VS 0xd48     /* N_Pw_vs: Versus's engine class */
#define SM_MODE1 0xd9c     /* N_Mode1: the two rows */
#define SM_TA_PIC 0xdd8    /* MNtaP11 */
#define SM_TA_TITLE 0xe38  /* MtamN */
#define MENU_PAD 0x803527F8u /* the menu's JUTGamePad: +0x1c buttons pressed, +0x30 repeat */
#define MENU_A 0x100u
#define MENU_UP (0x08000000u | 0x0008u)   /* the stick or the D-pad: the 1-player rows' moves take either */
#define MENU_DOWN (0x04000000u | 0x0004u)
/* the two-row panes hidden on the three-row page: M4crsr4, M4crsr5, MNgpP11, MgpmN2, N_Mode12,
 * N_Pw_gp1; the 2-player page's own that it has no use for: MNvsP21, MvsN, N_Pw_vs */
static const uint32_t SM_HIDE[] = {0xda8, 0xdb4, 0xdcc, 0xe20, 0xe50, 0xeec, SM_VS_PIC, SM_VS_TITLE, SM_PW_VS};
static const uint32_t SM_ROWS2[] = {SM_MODE2, 0xc1c, 0xc28, 0xc34, 0xcf4}; /* N_Mode2, M4crsr1-3, N_Pw_gp2 */
static bool s_three;
static uint16_t s_ta_id[2];
static bool solo_menu(Ctx *c, uint8_t *M, uint32_t m) {
    return g_battle_cpus && ram_ptr(m) && ld32(c, M, m + SM_KARTS) == 0 && ld32(c, M, m + SM_PLAYERS) == 0 &&
           ram_ptr(ld32(c, M, m + SM_MODE2)) && ram_ptr(ld32(c, M, m + SM_VS_PIC)) && ram_ptr(ld32(c, M, m + SM_VS_TITLE)) &&
           ram_ptr(ld32(c, M, m + SM_TA_PIC)) && ram_ptr(ld32(c, M, m + SM_TA_TITLE));
}
/* the 2-player mode page (two karts: Grand Prix 0, Versus 1, Battle 3 in N_Mode2's own rows): TRICKS as row 4 there
 * too. Not the 3-4 player page (Versus and Battle only, other panes), nor Wi-Fi races (the game's own) */
static bool multi_menu(Ctx *c, uint8_t *M, uint32_t m) {
    uint32_t karts = ram_ptr(m) ? ld32(c, M, m + SM_KARTS) : 0;
    return g_battle_cpus && !g_lan_play && karts == 1 && ram_ptr(ld32(c, M, m + SM_MODE2)) &&
           ram_ptr(ld32(c, M, m + SM_VS_PIC)) && ram_ptr(ld32(c, M, m + SM_PW_VS));
}
static void pane_show(Ctx *c, uint8_t *M, uint32_t p, bool on) {
    if (ram_ptr(p)) mst(c, M, p + 0xb0, 1, on);
}
/* N_Mode1's child M4bar4 or M4bar5 (not on the page's list): its JSUTree at +0xdc, links' +0 the
 * pane, +0xc the next */
static uint32_t mode1_bar(Ctx *c, uint8_t *M, uint32_t m, char n) {
    uint32_t parent = ld32(c, M, m + SM_MODE1), link = ram_ptr(parent) ? ld32(c, M, parent + 0xdc) : 0;
    for (int i = 0; i < 64 && ram_ptr(link); i++, link = ld32(c, M, link + 0xc)) {
        uint32_t p = ld32(c, M, link);
        if (ram_ptr(p) && ld32(c, M, p + 0x10) == 0x00004d34u /* "M4" */ && ld32(c, M, p + 0x14) == (0x62617200u | (uint8_t)n))
            return p;
    }
    return 0;
}
/* ---- the extra rows: TRICKS (row 4), SINGLE RACE (row 5) and CUSTOM CUP (row 6) ----
 * The trick competition's menu.arc (mods/trick, built from the disc's by the trick tools: menu4.py) has the
 * Battle row's panes cloned twice: row 4 (M4crsr6, M4bar6, MNtrP21, MtrickN; children Q*) and row 5 (M4crsr7,
 * M4bar7, MNcuP21, McustN; children R*) and row 6 (M4crsr8, M4bar8, MNccP21, McupN; children S*), and bones
 * appended to selectmode.bck: 134.. the three rows moved up to make room (given to their panes here), 147.. row 4's,
 * 153.. row 5's, 158.. row 6's. An older menu.arc has fewer rows: only the rows found are shown. The game knows three rows: with an extra row picked it is told Battle
 * (its panes animate as picked) and the picked look moves to that row: its clones take the Battle panes'
 * animations (pane +0xf8, the transform animation; +4 the pane's bone), the Battle panes a still row's (not
 * picked), the bars swap materials (their light is a colour animation of the material). The bars have no
 * transform animation of their own: they get N_Mode2's for their bones.
 * TRICKS' A decides Battle (a trick battle, its picked look kept). SINGLE RACE's A decides Grand Prix (a one-race
 * Grand Prix against CPUs: ctpick.c makes its race the last), CUSTOM CUP's Grand Prix
 * (the course and the cup are picked on the custom pages over the course page, ctpick.c; customtrack.c plays
 * them); decided, the row takes
 * the decided row's look and the engine class panes come beside it. */
#define BONE_SOLO 134u
#define BONE_TRICK_PW 151u /* the engine class panes beside row 4 */
#define BONE_VS_PW 152u    /* Versus's engine class panes (N_Pw_vs), moved up with its row (the 2-4 player page) */
#define BONE_SR_PW 157u    /* Grand Prix's engine class panes (N_Pw_gp2) beside row 5 */
#define BONE_CU_PW 162u    /* Grand Prix's (N_Pw_gp2) beside row 6 */
#define SM_ANIM(e) ((e) - 4) /* an entry's animation, before its pane */
/* the rows' panes (entries), in the order of menu4.py's SOLO_BONES */
static const uint32_t ROW_PANES[13] = {0xc1c, 0xf94, 0xc40, 0xcac, 0xcf4, 0xc28, 0xfa0, 0xc4c, 0xcc4, 0xc34, 0xfac, 0xc70, 0xcdc};
#define ROW_BARS(i) ((i) == 1 || (i) == 6 || (i) == 10)
enum { TR_CRSR, TR_BAR, TR_PIC, TR_TITLE, TR_COUNT };
enum { XR_TRICK, XR_SINGLE, XR_CUP, XR_N }; /* the extra rows */
static const char *const XR_TAGS[XR_N][TR_COUNT] = {
    {"M4crsr6", "M4bar6", "MNtrP21", "MtrickN"}, {"M4crsr7", "M4bar7", "MNcuP21", "McustN"}, {"M4crsr8", "M4bar8", "MNccP21", "McupN"}};
static const char *const XR_TITLE_KID[XR_N] = {"Qmini", "Rmini", "Smini"}; /* the row titles' pictures (their own texture: never swapped) */
static const uint32_t TR_SRC[TR_COUNT] = {0xc34, 0xfac, 0xc70, 0xcdc}; /* Battle's: M4crsr3, M4bar3, MNminP21, MminiN */
static const uint32_t TR_GP[TR_COUNT] = {0xc1c, 0xf94, 0xc40, 0xcac};  /* Grand Prix's */
static const int TR_ROW[TR_COUNT] = {9, 10, 11, 12};                   /* Battle's places in ROW_PANES */
static const int GP_ROW[TR_COUNT] = {0, 1, 2, 3};                      /* Grand Prix's */
static const int VS_ROW[TR_COUNT] = {5, 6, 7, 8};                      /* Versus's (Time Trial's on the 1-player page) */
#define KID_MAX 8
static struct {
    bool on, picked, decided;
    int nx, row;                    /* the extra rows there are (1 to 3), the picked one */
    uint32_t dmode;                 /* a custom row decided as: 0 Grand Prix, 1 Versus, 2 Time Trial */
    uint32_t pulse;                 /* frames since SINGLE RACE decided Time Trial (its initials page is A'd through) */
    uint32_t cur, prev, age;        /* the mode the game is told, the one before, frames since */
    uint32_t pane[XR_N][TR_COUNT], xkid[XR_N][KID_MAX], bkid[KID_MAX], kid_anim[KID_MAX]; /* clones' children, Battle's */
    int kids;
    uint32_t kid_src[KID_MAX][4], kid_cp[KID_MAX][4]; /* Battle's children's material animations, their still copies */
    uint32_t kid_tcp[KID_MAX];                        /* the still copies of their transform animations */
    uint32_t xmat[XR_N][KID_MAX], bmat[KID_MAX]; /* the children pictures' own materials, Battle's (0: not swapped) */
    uint16_t idx[13], pw_vs_idx;
    uint32_t anim[13], mat_off, bar_mat[4]; /* the bars' materials: Battle's, -, Grand Prix's, Versus's (Time Trial's) */
    uint16_t icon_idx[XR_N];                /* SINGLE RACE's wheel's and CUSTOM CUP's trophy's bones (0xffff: not placed here) */
    float icon_t[XR_N], icon_a[XR_N];       /* their motion: frames lit, the angle (radians) */
} s_tr;
/* a new SceneMenu (after a race): the panes s_tr and the three-row page knew are gone, so their set-up
 * is redone on the new page (nothing written to the old panes) */
void battle_menu_new(void) {
    s_tr.on = s_tr.picked = s_tr.decided = false;
    s_three = false;
}
static void tag_of(const char *s, uint32_t *hi, uint32_t *lo) {
    uint8_t b[8] = {0};
    size_t n = strlen(s);
    for (size_t i = 0; i < n && i < 8; i++) b[8 - n + i] = (uint8_t)s[i];
    *hi = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
    *lo = (uint32_t)b[4] << 24 | (uint32_t)b[5] << 16 | (uint32_t)b[6] << 8 | b[7];
}
static uint32_t pane_kid(Ctx *c, uint8_t *M, uint32_t parent, int n) { /* the n-th child */
    uint32_t link = ram_ptr(parent) ? ld32(c, M, parent + 0xdc) : 0;
    for (int i = 0; i < 64 && ram_ptr(link); i++, link = ld32(c, M, link + 0xc))
        if (i == n) return ld32(c, M, link);
    return 0;
}
static uint32_t pane_find(Ctx *c, uint8_t *M, uint32_t parent, uint32_t hi, uint32_t lo, int depth) {
    if (!ram_ptr(parent) || depth > 6) return 0;
    for (int i = 0; i < 64; i++) {
        uint32_t p = pane_kid(c, M, parent, i);
        if (!ram_ptr(p)) break;
        if (ld32(c, M, p + 0x10) == hi && ld32(c, M, p + 0x14) == lo) return p;
        uint32_t q = pane_find(c, M, p, hi, lo, depth + 1);
        if (q) return q;
    }
    return 0;
}
/* the pane's children in preorder, appended to out from n, at most KID_MAX in all */
static int pane_kids(Ctx *c, uint8_t *M, uint32_t p, uint32_t *out, int n, int depth) {
    for (int i = 0; i < 16 && n < KID_MAX && depth < 4; i++) {
        uint32_t k = pane_kid(c, M, p, i);
        if (!ram_ptr(k)) break;
        out[n++] = k;
        n = pane_kids(c, M, k, out, n, depth + 1);
    }
    return n;
}
/* a picture's material pointer: the word where the two bars differ and the two cursors (one material) don't */
static uint32_t find_mat_off(Ctx *c, uint8_t *M, uint32_t bar_a, uint32_t bar_b, uint32_t crsr_a, uint32_t crsr_b) {
    for (uint32_t o = 0x100; o < 0x1a0; o += 4) {
        uint32_t ba = ld32(c, M, bar_a + o), bb = ld32(c, M, bar_b + o), ca = ld32(c, M, crsr_a + o);
        if (ram_ptr(ba) && ram_ptr(bb) && ba != bb && ram_ptr(ca) && ca == ld32(c, M, crsr_b + o) && ba != bar_a && bb != bar_b) return o;
    }
    return 0;
}
/* The clones' children pictures' materials (menu4.py) have no animations: their J2DMaterialAnmPointer
 * (material +0x84, 0x44 bytes; freed by the material's destructor) is made here with the game's
 * operator new, a copy of Battle's, its animations (colour, texture SRT, pattern, TEV registers)
 * copies of Battle's kept in the exception vectors' unused tail (0x80001800-0x80003000; nothing of
 * the game's frees them) whose frames follow Battle's while Battle is not lit: the not-lit look. Both
 * extra rows share the copies (a row not lit looks the same on either). */
#define TR_SCRATCH 0x80001800u
#define TR_SCRATCH_END 0x80003000u
#define TR_ANM_COPY 0x100u /* bytes per animation copy (J2DAnm* objects are smaller) */
#define MAT_ANM 0x84u
#define ANM_PTR_SIZE 0x44u
static void guest_copy(Ctx *c, uint8_t *M, uint32_t dst, uint32_t src, uint32_t n) {
    for (uint32_t o = 0; o < n; o += 4) mst(c, M, dst + o, 4, ld32(c, M, src + o));
}
static uint32_t guest_new(Ctx *c, uint8_t *M, uint32_t size) { /* operator new (the current heap) */
    const uint32_t args[1] = {size};
    uint32_t old_sp = frame_push(c, M, 0x20);
    uint32_t r = ctx_call_guest(c, 0x800155A8u, args, 1);
    frame_pop(c, old_sp);
    return ram_ptr(r) ? r : 0;
}
static void kid_anims(Ctx *c, uint8_t *M, bool battle_lit) {
    uint32_t at = TR_SCRATCH;
    for (int i = 0; i < s_tr.kids; i++) { /* the transform animations' still copies: a row not lit stands still */
        s_tr.kid_tcp[i] = 0;
        if (!ram_ptr(s_tr.kid_anim[i])) continue;
        guest_copy(c, M, at, s_tr.kid_anim[i], TR_ANM_COPY);
        if (battle_lit) mst(c, M, at + 8, 4, 0);
        s_tr.kid_tcp[i] = at, at += TR_ANM_COPY;
    }
    for (int i = 0; i < s_tr.kids; i++) {
        memset(s_tr.kid_src[i], 0, sizeof s_tr.kid_src[i]), memset(s_tr.kid_cp[i], 0, sizeof s_tr.kid_cp[i]);
        uint32_t mb = s_tr.bmat[i];
        if (!mb) continue;
        uint32_t bp = ld32(c, M, mb + MAT_ANM);
        if (!ram_ptr(bp)) continue;
        for (int k = 0; k < 4; k++) {
            uint32_t src = ld32(c, M, bp + 4 * k);
            if (!ram_ptr(src) || at + TR_ANM_COPY > TR_SCRATCH_END) continue;
            guest_copy(c, M, at, src, TR_ANM_COPY);
            if (battle_lit) mst(c, M, at + 8, 4, 0); /* frame 0: not lit */
            s_tr.kid_src[i][k] = src, s_tr.kid_cp[i][k] = at;
            at += TR_ANM_COPY;
        }
        for (int r = 0; r < s_tr.nx; r++) {
            uint32_t ma = s_tr.xmat[r][i], ap = ma ? ld32(c, M, ma + MAT_ANM) : 0;
            if (!ma) continue;
            if (!ram_ptr(ap)) {
                ap = guest_new(c, M, ANM_PTR_SIZE);
                if (!ap) continue;
                mst(c, M, ma + MAT_ANM, 4, ap);
            }
            guest_copy(c, M, ap, bp, ANM_PTR_SIZE);
            for (int k = 0; k < 4; k++) mst(c, M, ap + 4 * k, 4, s_tr.kid_cp[i][k]);
        }
    }
}
/* ---- SINGLE RACE's and CUSTOM CUP's icons ----
 * The custom rows' children are Battle's clones: lit, they took Battle's animations, which swing its three icons
 * round the ring. These rows have one icon (the middle one, xMinP21), so it stays where it rests: the icon group
 * and the icons always have the still copies (kid_tcp). The icon itself is placed here, each frame: its bone set to
 * 0xffff (J2DPane::updateTransform, 0x8002A8A8, leaves it), its still pose read from the still copy
 * (J2DAnmTransform::getTransform, vtable +0x10) into the pane (scale +0xcc, angles +0xb8 / +0xbc / +0xc0, offset
 * +0xd4) and its matrix (+0x50) made (calcMtx, vtable +0x2c), then turned about its middle: the wheel steers left
 * and right while SINGLE RACE is lit, the trophy turns round its upright axis while CUSTOM CUP is lit (drawn flat,
 * the turn is its width), each easing back to rest when not. The trophy's material is a copy of the Grand Prix
 * flag's (menu4.py: two light streaks over the texture); it is given the flag's texture SRT animation (cup_shine),
 * so the flag's moving shine crosses it too. */
#define XK_GROUP 1 /* the custom rows' children: xNminP22 (the icon group), then the three icons */
#define XK_ICON 4  /* xMinP21, the middle icon */
#define WHEEL_TURN 0.75f   /* the wheel's furthest turn, radians (43 degrees) */
#define WHEEL_FRAMES 96.0f /* frames for a turn left, right and back */
#define CUP_FRAMES 150.0f  /* frames for one turn of the trophy */
#define J2D_MAT_ANM 0x84u  /* J2DMaterial: its J2DMaterialAnmPointer */
#define J2D_MAT_TEXMTX 0x4cu /* J2DMaterial: J2DTexGenBlock's texture matrices (8 pointers) */
static uint32_t xr_icon_pane(Ctx *c, uint8_t *M, int r) {
    if (r == XR_TRICK || r >= s_tr.nx || s_tr.kids <= XK_ICON) return 0;
    uint32_t q = s_tr.xkid[r][XK_ICON], hi, lo;
    tag_of(r == XR_SINGLE ? "RMinP21" : "SMinP21", &hi, &lo);
    return ram_ptr(q) && ld32(c, M, q + 0x10) == hi && ld32(c, M, q + 0x14) == lo ? q : 0;
}
/* CUSTOM CUP's trophy: the Grand Prix flag's (Mgpb1) texture SRT animation on its material, the flag's colour and TEV
 * register animations not (the trophy keeps its material's own colours). Only a material with the flag's texture
 * matrices takes it (an older menu.arc's trophy has none). */
static void cup_shine(Ctx *c, uint8_t *M, uint32_t m) {
    uint32_t q = xr_icon_pane(c, M, XR_CUP), hi, lo;
    if (!q || !s_tr.mat_off) return;
    tag_of("Mgpb1", &hi, &lo);
    uint32_t flag = pane_find(c, M, ld32(c, M, m + TR_GP[TR_PIC]), hi, lo, 0);
    uint32_t mq = ram_ptr(q) ? ld32(c, M, q + s_tr.mat_off) : 0, mg = ram_ptr(flag) ? ld32(c, M, flag + s_tr.mat_off) : 0;
    uint32_t ag = ram_ptr(mg) ? ld32(c, M, mg + J2D_MAT_ANM) : 0;
    if (!ram_ptr(mq) || !ram_ptr(ag) || !ram_ptr(ld32(c, M, ag + 4))) {
        rt_log("menu: CUSTOM CUP icon: no shine (flag %08x, materials %08x %08x)", (unsigned)flag, (unsigned)mq, (unsigned)mg);
        return;
    }
    int n = 0;
    for (int k = 0; k < 8; k++) {
        if (ld16(c, M, ag + 0x12 + 2 * k) == 0xffff) continue;
        if (!ram_ptr(ld32(c, M, mq + J2D_MAT_TEXMTX + 4 * k))) {
            rt_log("menu: CUSTOM CUP icon: no shine (its material has no texture matrix %d)", k);
            return;
        }
        n++;
    }
    uint32_t aq = ld32(c, M, mq + J2D_MAT_ANM);
    if (!ram_ptr(aq)) {
        aq = guest_new(c, M, ANM_PTR_SIZE);
        if (!aq) return;
        mst(c, M, mq + J2D_MAT_ANM, 4, aq);
    }
    guest_copy(c, M, aq, ag, ANM_PTR_SIZE);
    mst(c, M, aq, 4, 0), mst(c, M, aq + 0xc, 4, 0); /* no colour, no TEV registers: the SRT (+4) only */
    s_tr.xmat[XR_CUP][XK_ICON] = 0; /* its own material always (never Battle's lit one) */
    rt_log("menu: CUSTOM CUP icon: the Grand Prix flag's shine (%d texture matrices)", n);
}
static void xr_icons_setup(Ctx *c, uint8_t *M, uint32_t m) {
    for (int r = 0; r < XR_N; r++) {
        uint32_t q = xr_icon_pane(c, M, r);
        s_tr.icon_idx[r] = q ? (uint16_t)ld16(c, M, q + 4) : 0xffff;
        s_tr.icon_t[r] = s_tr.icon_a[r] = 0;
    }
    cup_shine(c, M, m);
}
static void xr_icons_off(Ctx *c, uint8_t *M) {
    for (int r = 0; r < XR_N; r++) {
        uint32_t q = xr_icon_pane(c, M, r);
        if (q && s_tr.icon_idx[r] != 0xffff) mst(c, M, q + 4, 2, s_tr.icon_idx[r]);
        s_tr.icon_idx[r] = 0xffff;
    }
}
/* one custom row's icon this frame (lit: its row is the picked one, not yet decided) */
static void xr_icon(Ctx *c, uint8_t *M, int r, bool lit) {
    uint32_t q = xr_icon_pane(c, M, r), anim = s_tr.kids > XK_ICON ? s_tr.kid_tcp[XK_ICON] : 0;
    if (!q || s_tr.icon_idx[r] == 0xffff || !ram_ptr(anim)) return;
    const float pi = 3.14159265f;
    float *t = &s_tr.icon_t[r], *a = &s_tr.icon_a[r];
    if (r == XR_SINGLE) { /* steering: left, right, back, as long as it is lit */
        if (lit) *t += 1, *a = WHEEL_TURN * sinf(2 * pi * *t / WHEEL_FRAMES);
        else *t = 0, *a *= 0.8f;
    } else { /* the trophy: round and round, then back to facing front (or its back: the same picture) */
        if (lit) *a += 2 * pi / CUP_FRAMES;
        else *a -= (*a - pi * roundf(*a / pi)) * 0.2f;
        if (*a > 2 * pi) *a -= 2 * pi;
    }
    /* the still pose, as the game's animation would set it */
    mst(c, M, q + 4, 2, 0xffff);
    uint32_t old_sp = frame_push(c, M, 0x60), info = (uint32_t)ctx_gpr(c, 1) + 0x20;
    const uint32_t args[3] = {anim, s_tr.icon_idx[r], info};
    ctx_call_guest(c, ld32(c, M, ld32(c, M, anim) + 0x10), args, 3);
    float sx = ldf(c, M, info), sy = ldf(c, M, info + 8), ox = ldf(c, M, info + 0x14), oy = ldf(c, M, info + 0x1c);
    float ang[3] = {(float)(int16_t)ld16(c, M, info + 0xc), (float)(int16_t)ld16(c, M, info + 0x10), (float)(int16_t)ld16(c, M, info + 0xe)};
    frame_pop(c, old_sp);
    stf(c, M, q + 0xcc, sx), stf(c, M, q + 0xd0, sy), stf(c, M, q + 0xd4, ox), stf(c, M, q + 0xd8, oy);
    for (int k = 0; k < 3; k++) stf(c, M, q + 0xb8 + 4 * k, ang[k] * (180.0f / 32768.0f));
    const uint32_t self[1] = {q};
    old_sp = frame_push(c, M, 0x20);
    ctx_call_guest(c, ld32(c, M, ld32(c, M, q) + 0x2c), self, 1); /* calcMtx */
    frame_pop(c, old_sp);
    /* then turned about its middle (its box, +0x20): matrix * (T(c) A T(-c)) */
    float b[4], P[12], A[6];
    ldfn(c, M, q + 0x20, b, 4);
    ldfn(c, M, q + 0x50, P, 12);
    float cx = (b[0] + b[2]) * 0.5f, cy = (b[1] + b[3]) * 0.5f;
    if (r == XR_SINGLE) {
        float cs = cosf(*a), sn = sinf(*a);
        A[0] = cs, A[1] = -sn, A[2] = cx - cs * cx + sn * cy, A[3] = sn, A[4] = cs, A[5] = cy - sn * cx - cs * cy;
    } else {
        float k = fabsf(cosf(*a));
        if (k < 0.04f) k = 0.04f; /* edge on: a sliver, never nothing */
        A[0] = k, A[1] = 0, A[2] = cx - k * cx, A[3] = 0, A[4] = 1, A[5] = 0;
    }
    for (int i = 0; i < 3; i++) {
        float p0 = P[4 * i], p1 = P[4 * i + 1];
        P[4 * i] = p0 * A[0] + p1 * A[3];
        P[4 * i + 1] = p0 * A[1] + p1 * A[4];
        P[4 * i + 3] += p0 * A[2] + p1 * A[5];
    }
    stfn(c, M, q + 0x50, P, 12);
}
static void four_rows(Ctx *c, uint8_t *M, uint32_t m, bool on) {
    if (on == s_tr.on) return;
    if (on) {
        uint32_t root = ld32(c, M, m + SM_MODE2);
        for (int i = 0; i < TR_COUNT; i++)
            if (!ram_ptr(ld32(c, M, m + TR_SRC[i]))) return;
        s_tr.nx = 0;
        for (int r = 0; r < XR_N && s_tr.nx == r; r++) {
            bool all = true;
            for (int i = 0; i < TR_COUNT; i++) {
                uint32_t hi, lo;
                tag_of(XR_TAGS[r][i], &hi, &lo);
                s_tr.pane[r][i] = pane_find(c, M, root, hi, lo, 0);
                all = all && s_tr.pane[r][i];
            }
            if (all) s_tr.nx = r + 1;
        }
        if (!s_tr.nx) return; /* the game's own menu.arc: three rows */
        uint32_t kb[KID_MAX], ka[KID_MAX];
        int nb = pane_kids(c, M, ld32(c, M, m + TR_SRC[TR_PIC]), kb, 0, 0);
        int nt = pane_kids(c, M, ld32(c, M, m + TR_SRC[TR_TITLE]), kb, nb, 0);
        s_tr.kids = nt;
        for (int r = 0; r < s_tr.nx; r++) {
            int na = pane_kids(c, M, s_tr.pane[r][TR_PIC], ka, 0, 0), na2 = pane_kids(c, M, s_tr.pane[r][TR_TITLE], ka, na, 0);
            if (na != nb || na2 != nt) s_tr.kids = 0;
            for (int i = 0; i < na2 && i < KID_MAX; i++) s_tr.xkid[r][i] = ka[i];
        }
        for (int i = 0; i < s_tr.kids; i++) s_tr.bkid[i] = kb[i], s_tr.kid_anim[i] = ld32(c, M, kb[i] + 0xf8);
        uint32_t n2anim = ld32(c, M, m + SM_ANIM(SM_MODE2));
        for (int i = 0; i < 13; i++) {
            uint32_t p = ld32(c, M, m + ROW_PANES[i]);
            if (!ram_ptr(p)) continue;
            s_tr.idx[i] = (uint16_t)ld16(c, M, p + 4), s_tr.anim[i] = ld32(c, M, p + 0xf8);
            mst(c, M, p + 4, 2, BONE_SOLO + (uint32_t)i);
            if (ROW_BARS(i)) mst(c, M, p + 0xf8, 4, n2anim);
        }
        for (int r = 0; r < s_tr.nx; r++) mst(c, M, s_tr.pane[r][TR_BAR] + 0xf8, 4, n2anim);
        uint32_t pwv = ld32(c, M, m + SM_PW_VS);
        if (ram_ptr(pwv)) s_tr.pw_vs_idx = (uint16_t)ld16(c, M, pwv + 4), mst(c, M, pwv + 4, 2, BONE_VS_PW);
        uint32_t bar3 = ld32(c, M, m + TR_SRC[TR_BAR]);
        s_tr.mat_off = find_mat_off(c, M, bar3, s_tr.pane[0][TR_BAR], ld32(c, M, m + TR_SRC[TR_CRSR]), s_tr.pane[0][TR_CRSR]);
        if (s_tr.mat_off) {
            s_tr.bar_mat[0] = ld32(c, M, bar3 + s_tr.mat_off), s_tr.bar_mat[1] = 0;
            s_tr.bar_mat[2] = ld32(c, M, ld32(c, M, m + TR_GP[TR_BAR]) + s_tr.mat_off);
            s_tr.bar_mat[3] = ld32(c, M, ld32(c, M, m + ROW_PANES[6]) + s_tr.mat_off);
        }
        /* the clones' children pictures have materials of their own (menu4.py), unlit: Battle's while their row is lit */
        uint32_t pic_vt = ld32(c, M, s_tr.pane[0][TR_BAR]);
        for (int i = 0; i < s_tr.kids; i++) {
            uint32_t b = s_tr.bkid[i], mb = s_tr.mat_off ? ld32(c, M, b + s_tr.mat_off) : 0;
            uint32_t bp = ram_ptr(mb) ? ld32(c, M, mb + MAT_ANM) : 0; /* only the lit-coloured ones (colour, TEV registers) swap */
            bool lights = s_tr.mat_off && ld32(c, M, b) == pic_vt && ram_ptr(bp) && (ld32(c, M, bp) || ld32(c, M, bp + 0xc));
            s_tr.bmat[i] = 0;
            for (int r = 0; r < s_tr.nx; r++) {
                uint32_t a = s_tr.xkid[r][i], qhi, qlo;
                tag_of(XR_TITLE_KID[r], &qhi, &qlo);
                uint32_t ma = lights && ld32(c, M, a) == pic_vt && !(ld32(c, M, a + 0x10) == qhi && ld32(c, M, a + 0x14) == qlo)
                                  ? ld32(c, M, a + s_tr.mat_off) : 0;
                s_tr.xmat[r][i] = ram_ptr(ma) && ma != mb ? ma : 0;
                if (s_tr.xmat[r][i]) s_tr.bmat[i] = mb;
            }
        }
        xr_icons_setup(c, M, m); /* before kid_anims: the trophy's material is left out of the swaps */
        kid_anims(c, M, ld32(c, M, m + SM_MODE) == 3);
        int nm = 0;
        for (int i = 0; i < s_tr.kids; i++) nm += s_tr.bmat[i] != 0;
        rt_log("menu: %d rows (%d children, %d with own materials, bar material at +%x)", 3 + s_tr.nx, s_tr.kids, nm, (unsigned)s_tr.mat_off);
        s_tr.picked = s_tr.decided = false, s_tr.row = 0;
        s_tr.cur = s_tr.prev = ld32(c, M, m + SM_MODE), s_tr.age = 1000;
        s_tr.on = true;
    } else {
        xr_icons_off(c, M);
        for (int i = 0; i < 13; i++) {
            uint32_t p = ld32(c, M, m + ROW_PANES[i]);
            if (ram_ptr(p)) mst(c, M, p + 4, 2, s_tr.idx[i]), mst(c, M, p + 0xf8, 4, s_tr.anim[i]);
        }
        uint32_t pwv = ld32(c, M, m + SM_PW_VS);
        if (ram_ptr(pwv) && s_tr.pw_vs_idx) mst(c, M, pwv + 4, 2, s_tr.pw_vs_idx);
        for (int i = 0; i < s_tr.kids; i++) {
            mst(c, M, s_tr.bkid[i] + 0xf8, 4, s_tr.kid_anim[i]);
            if (s_tr.bmat[i]) mst(c, M, s_tr.bkid[i] + s_tr.mat_off, 4, s_tr.bmat[i]);
        }
        if (s_tr.mat_off) {
            mst(c, M, ld32(c, M, m + TR_SRC[TR_BAR]) + s_tr.mat_off, 4, s_tr.bar_mat[0]);
            mst(c, M, ld32(c, M, m + TR_GP[TR_BAR]) + s_tr.mat_off, 4, s_tr.bar_mat[2]);
            mst(c, M, ld32(c, M, m + ROW_PANES[6]) + s_tr.mat_off, 4, s_tr.bar_mat[3]);
        }
        for (int r = 0; r < s_tr.nx; r++)
            for (int i = 0; i < TR_COUNT; i++) pane_show(c, M, s_tr.pane[r][i], false);
        s_tr.on = s_tr.picked = s_tr.decided = false;
    }
}
/* after the game's frame: the picked look on the picked extra row, else kept off both. Picked and not yet
 * decided the game is told Battle (its panes animate as picked); a custom row decided, the decided row (Grand Prix,
 * Versus or Time Trial, the engine class panes moved beside row 5). The row whose look moved takes a still row's
 * animations (not picked), the clones its. */
static void four_rows_look(Ctx *c, uint8_t *M, uint32_t m) {
    if (!s_tr.on) return;
    /* TRICKS' A decides Battle (trick battles): decided keeps the picked look, the game's Battle animations */
    bool pk = s_tr.picked, dec = pk && s_tr.decided && s_tr.row != XR_TRICK;
    uint32_t mode = ld32(c, M, m + SM_MODE);
    if (mode != s_tr.cur) s_tr.prev = s_tr.cur, s_tr.cur = mode, s_tr.age = 0;
    else if (s_tr.age < 1000) s_tr.age++;
    /* a row not picked and not just left: its animations stand still (not picked) */
    uint32_t left = s_tr.age < 90 ? s_tr.prev : mode;
    uint32_t row2 = s_three ? 2 : 1; /* Time Trial on the 1-player page, Versus on the 2-4 player one */
    int still = mode != 0 && left != 0 ? 0 : mode != row2 && left != row2 ? 5 : 9;
    const int *drow = !dec ? NULL : s_tr.dmode == 0 ? GP_ROW : VS_ROW; /* decided: the row the game lights */
    for (int i = 0; i < TR_COUNT; i++) {
        if (i == TR_BAR) continue;
        uint32_t bat = ld32(c, M, m + TR_SRC[i]), gp = ld32(c, M, m + TR_GP[i]), vs = ld32(c, M, m + ROW_PANES[VS_ROW[i]]);
        uint32_t bat_a = s_tr.anim[TR_ROW[i]], still_a = s_tr.anim[still + i];
        for (int r = 0; r < s_tr.nx; r++)
            mst(c, M, s_tr.pane[r][i] + 0xf8, 4, pk && r == s_tr.row ? (dec ? s_tr.anim[drow[i]] : bat_a) : still_a);
        mst(c, M, bat + 0xf8, 4, pk ? still_a : bat_a); /* decided too: the game has left Battle, its leaving frames are not shown (a flicker on the row above) */
        mst(c, M, gp + 0xf8, 4, dec && drow == GP_ROW ? still_a : s_tr.anim[GP_ROW[i]]);
        if (ram_ptr(vs)) mst(c, M, vs + 0xf8, 4, dec && drow == VS_ROW ? still_a : s_tr.anim[VS_ROW[i]]);
    }
    if (mode != 3 && left != 3) /* Battle not lit: the still copies take its frames */
        for (int i = 0; i < s_tr.kids; i++)
            for (int k = 0; k < 4; k++)
                if (s_tr.kid_cp[i][k]) mst(c, M, s_tr.kid_cp[i][k] + 8, 4, ld32(c, M, s_tr.kid_src[i][k] + 8));
    if (mode != 3 && left != 3)
        for (int i = 0; i < s_tr.kids; i++)
            if (s_tr.kid_tcp[i]) mst(c, M, s_tr.kid_tcp[i] + 8, 4, ld32(c, M, s_tr.kid_anim[i] + 8));
    bool lit_any = pk && !dec;
    for (int i = 0; i < s_tr.kids; i++) {
        for (int r = 0; r < s_tr.nx; r++) {
            bool lit = lit_any && r == s_tr.row, held = r != XR_TRICK && i >= XK_GROUP && i <= XK_ICON; /* the custom rows' icons: never Battle's swing */
            mst(c, M, s_tr.xkid[r][i] + 0xf8, 4, lit && !held ? s_tr.kid_anim[i] : s_tr.kid_tcp[i]);
            if (s_tr.xmat[r][i]) mst(c, M, s_tr.xkid[r][i] + s_tr.mat_off, 4, lit ? s_tr.bmat[i] : s_tr.xmat[r][i]);
        }
        mst(c, M, s_tr.bkid[i] + 0xf8, 4, pk ? s_tr.kid_tcp[i] : s_tr.kid_anim[i]);
        if (s_tr.bmat[i]) {
            uint32_t own = s_tr.xmat[s_tr.row][i]; /* Battle takes the lit row's unlit material */
            mst(c, M, s_tr.bkid[i] + s_tr.mat_off, 4, lit_any && own ? own : s_tr.bmat[i]);
        }
    }
    for (int r = XR_SINGLE; r < s_tr.nx; r++) xr_icon(c, M, r, lit_any && r == s_tr.row);
    if (s_tr.mat_off) { /* bars share materials (lit or not by the game's colour animations): the picked row takes
                         * the lit one (its row an unlit one), the others an unlit one */
        uint32_t bar3 = ld32(c, M, m + TR_SRC[TR_BAR]), bar1 = ld32(c, M, m + TR_GP[TR_BAR]), bar2 = ld32(c, M, m + ROW_PANES[6]);
        const uint32_t *bm = s_tr.bar_mat;
        /* decided on Grand Prix, the game has just left Battle (picked, it was told Battle) and fades Battle's own bar out
         * over some frames: shown, that is the lit look flickering on the row above the custom row. Battle's bar and the
         * unlit ones take the still unlit material (the Versus bar's: the game is not on Versus) meanwhile. */
        bool gp_dec = dec && s_tr.dmode == 0;
        uint32_t unlit = mode == 3 || gp_dec ? bm[3] : bm[0], lit = !dec ? bm[0] : s_tr.dmode == 0 ? bm[2] : bm[3];
        for (int r = 0; r < s_tr.nx; r++) mst(c, M, s_tr.pane[r][TR_BAR] + s_tr.mat_off, 4, pk && r == s_tr.row ? lit : unlit);
        mst(c, M, bar3 + s_tr.mat_off, 4, pk && !dec ? bm[3] : gp_dec ? bm[3] : bm[0]);
        mst(c, M, bar1 + s_tr.mat_off, 4, dec && s_tr.dmode == 0 ? bm[0] : bm[2]);
        if (ram_ptr(bar2)) mst(c, M, bar2 + s_tr.mat_off, 4, dec && s_tr.dmode != 0 ? bm[0] : bm[3]);
    }
    uint32_t pw = ld32(c, M, m + ROW_PANES[4]); /* N_Pw_gp2: the engine class, beside the decided row */
    if (ram_ptr(pw)) mst(c, M, pw + 4, 2, dec && s_tr.dmode == 0 ? (s_tr.row == XR_CUP ? BONE_CU_PW : BONE_SR_PW) : BONE_SOLO + 4);
    uint32_t pwv = ld32(c, M, m + SM_PW_VS);
    if (!s_three && ram_ptr(pwv)) mst(c, M, pwv + 4, 2, BONE_VS_PW);
    for (int r = 0; r < s_tr.nx; r++)
        for (int i = 0; i < TR_COUNT; i++) pane_show(c, M, s_tr.pane[r][i], true);
    if (dec && s_tr.dmode != 2) { /* the engine class is beside the custom row: the decided row keeps its picture, the custom row has none */
        pane_show(c, M, ld32(c, M, m + (s_tr.dmode == 0 ? TR_GP[TR_PIC] : ROW_PANES[VS_ROW[TR_PIC]])), true);
        pane_show(c, M, s_tr.pane[s_tr.row][TR_PIC], false);
    }
}

static void menu_se(Ctx *c, uint8_t *M, uint32_t id) { /* GameAudio's system sound (the mode page's cursor: 0x20000) */
    uint32_t audio = ld32(c, M, (uint32_t)ctx_gpr(c, 13) - 0x5dc8);
    if (!ram_ptr(audio)) return;
    const uint32_t args[2] = {audio, id};
    uint32_t old_sp = frame_push(c, M, 0x20);
    ctx_call_guest(c, 0x80115E74u, args, 2);
    frame_pop(c, old_sp);
}
static void three_rows(Ctx *c, uint8_t *M, uint32_t m, bool on) {
    four_rows(c, M, m, on);
    uint32_t ta[2] = {ld32(c, M, m + SM_TA_PIC), ld32(c, M, m + SM_TA_TITLE)};
    uint32_t vs[2] = {ld32(c, M, m + SM_VS_PIC), ld32(c, M, m + SM_VS_TITLE)};
    if (on && !s_three)
        for (int i = 0; i < 2; i++) s_ta_id[i] = (uint16_t)ld16(c, M, ta[i] + 4);
    for (int i = 0; i < 2; i++) mst(c, M, ta[i] + 4, 2, on ? ld16(c, M, vs[i] + 4) : s_ta_id[i]);
    if (on) {
        for (size_t i = 0; i < sizeof SM_HIDE / sizeof *SM_HIDE; i++) pane_show(c, M, ld32(c, M, m + SM_HIDE[i]), false);
    } else { /* the panes the game never shows itself */
        pane_show(c, M, ld32(c, M, m + 0xe20), true), pane_show(c, M, vs[0], true), pane_show(c, M, vs[1], true);
    }
    pane_show(c, M, mode1_bar(c, M, m, '4'), !on), pane_show(c, M, mode1_bar(c, M, m, '5'), !on);
    s_three = on;
}
/* run fn (mode_init or mode) as the 2-player page for the three rows: Time Trial as Versus (1),
 * input and the timers held (one at 1: input waits, none runs out), the memory card left alone */
static void as_two_rows(Ctx *c, uint8_t *M, uint32_t m, uint32_t fn) {
    uint32_t mode = ld32(c, M, m + SM_MODE), saving = mld(c, M, m + SM_SAVING, 1), t[3];
    for (int i = 0; i < 3; i++) t[i] = ld32(c, M, m + SM_TIMERS + 4 * i);
    mst(c, M, m + SM_KARTS, 4, 1), mst(c, M, m + SM_MODE, 4, mode == 2 ? 1 : mode);
    mst(c, M, m + SM_SAVING, 1, 0), mst(c, M, m + SM_TIMERS, 4, 1), mst(c, M, m + SM_TIMERS + 4, 4, 0), mst(c, M, m + SM_TIMERS + 8, 4, 0);
    ctx_set_gpr(c, 3, m);
    ctx_call_orig(c, fn);
    mst(c, M, m + SM_KARTS, 4, 0), mst(c, M, m + SM_MODE, 4, mode), mst(c, M, m + SM_SAVING, 1, saving);
    for (int i = 0; i < 3; i++) mst(c, M, m + SM_TIMERS + 4 * i, 4, t[i]);
}
/* an extra row decided (on) or undecided: TRICKS starts/ends a trick battle; a custom row's plan holds only while
 * the row is decided */
static void xrow_decide(Ctx *c, uint8_t *M, bool on) {
    if (s_tr.row == XR_TRICK) trick_comp_set(c, M, on);
    else if (!on && g_ct_row) g_ct_row = 0, g_ct_mode = 0;
    else if (on) g_ct_row = 1;
}
/* the mode page again: the custom plan ends (picked again with the row's A) */
static void ct_row_end(void) {
    if (g_ct_row) g_ct_row = 0, g_ct_mode = 0;
}
/* the picked extra row's A this frame: TRICKS passes it to the game (decides Battle); SINGLE RACE and CUSTOM CUP give
 * the game an A on Grand Prix (*mode 0): a race against CPUs, a single race being a Grand Prix of one race. The course or the cup is picked over the course page (ctpick.c).
 * Returns the buttons the game must not see this frame; *a: give it an A. */
static uint32_t xrow_a(uint32_t press, bool solo, uint32_t *mode, bool *a) {
    *a = false;
    if (s_tr.row == XR_TRICK || s_tr.decided || !(press & MENU_A)) return 0;
    if (g_lan_play) return 0xffffffffu; /* custom races are not played over LAN */
    bool cup = s_tr.row == XR_CUP;
    g_cp.kind = cup ? 2 : 1;
    *mode = 0; /* both are a Grand Prix against CPUs: a single race is a one-race one (ctpick.c) */
    (void)solo;
    *a = true;
    rt_log("menu: %s -> %s", cup ? "CUSTOM CUP" : "SINGLE RACE", *mode == 0 ? "Grand Prix" : *mode == 1 ? "Versus" : "Time Trial");
    return 0;
}
/* up/down on a picked extra row, not decided: the next extra row, or off them (out: the mode the game is told,
 * Battle above them, Grand Prix below) */
static bool xrow_move(uint32_t rep, uint32_t *out) {
    int nr = s_tr.row + (rep & MENU_UP ? -1 : 1);
    if (nr < 0 || nr >= s_tr.nx) {
        s_tr.picked = false;
        *out = nr < 0 ? 3 : 0;
        return true;
    }
    s_tr.row = nr, *out = 3;
    return false;
}
static void tricks_cc(Ctx *c, uint8_t *M, uint32_t m) {
    /* 150cc to start with (SceneMenu +0x2104: the engine class cursor, 0 50cc .. 3 mirror), the first
     * time this session; after that the game keeps what the player picked (its init reads the race's) */
    static bool cc_set;
    if (!cc_set) cc_set = true, mst(c, M, m + 0x2104, 4, 2);
}
uint64_t i_mode_init__9SceneMenuFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t m = (uint32_t)a0;
    bool solo = solo_menu(c, M, m), bat = solo && ld32(c, M, m + SM_MODE) == 3;
    if (solo) { /* first: its last call (+0x20ec, the intro's count, at 15) ends the intro (count 0,
                 * page state +0x20e0 to the mode page, the old in +0x20e4), the 1-player call's to do */
        static const uint32_t keep[3] = {0x20e0, 0x20e4, 0x20ec};
        uint32_t st[3];
        for (int i = 0; i < 3; i++) st[i] = ld32(c, M, m + keep[i]);
        as_two_rows(c, M, m, g_native_addr[NAT_mode_init__9SceneMenuFv]);
        for (int i = 0; i < 3; i++) mst(c, M, m + keep[i], 4, st[i]);
    }
    if (bat) mst(c, M, m + SM_MODE, 4, 0); /* back from the battle type page: set up as Grand Prix */
    ctx_set_gpr(c, 3, m); /* the call above left its own r3 */
    ctx_call_orig(c, g_native_addr[NAT_mode_init__9SceneMenuFv]);
    if (bat) mst(c, M, m + SM_MODE, 4, 3);
    bool page = solo || multi_menu(c, M, m);
    if (solo) three_rows(c, M, m, true);
    else {
        if (s_three && ram_ptr(m)) three_rows(c, M, m, false);
        if (page) four_rows(c, M, m, true); /* the 2-4 player page: the extra rows as on the 1-player page, the page's own three rows */
        else if (s_tr.on && ram_ptr(m)) four_rows(c, M, m, false);
    }
    if (page) {
        /* the page starts undecided (a trick battle or a custom race before: quit, or B from the character page),
         * the cursor on the row played */
        s_tr.decided = false;
        if (g_onl_loading) { /* online: the autopilot's moves are counted from Grand Prix, whatever this console played last */
            s_tr.picked = false, g_ct_row = 0;
            trick_comp_set(c, M, false);
            mst(c, M, m + SM_MODE, 4, 0);
        }
        int ct_row = g_cp.kind == 2 ? XR_CUP : XR_SINGLE;
        if (g_trick_comp && s_tr.on) s_tr.picked = true, s_tr.row = XR_TRICK;
        else if (g_ct_row && s_tr.on && s_tr.nx > ct_row) s_tr.picked = true, s_tr.row = ct_row;
        if (s_tr.picked) mst(c, M, m + SM_MODE, 4, 3);
        four_rows_look(c, M, m);
    }
    trick_comp_set(c, M, false);
    ct_row_end();
    return 0;
}
/* the 2-4 player page's frame: the extra rows below Battle (the game is told Battle while one is picked; TRICKS' A
 * decides Battle: a trick battle; SINGLE RACE and CUSTOM CUP the row xrow_a says), Grand Prix below them */
static uint64_t mode_multi(Ctx *c, uint8_t *M, uint32_t m) {
    uint32_t pad = ld32(c, M, MENU_PAD), m0 = ld32(c, M, m + SM_MODE);
    uint32_t press = ram_ptr(pad) ? ld32(c, M, pad + 0x1c) : 0, rep = ram_ptr(pad) ? ld32(c, M, pad + 0x30) : 0;
    bool decided = mld(c, M, m + SM_DECIDED, 1);
    if (s_tr.picked) {
        if (s_tr.decided && !decided) s_tr.decided = false, xrow_decide(c, M, false);
        bool cu = s_tr.row != XR_TRICK, inj;
        uint32_t tmode = 3, hold = xrow_a(press, false, &tmode, &inj);
        bool go = !s_tr.decided && !hold && (cu ? inj : (press & MENU_A) != 0);
        uint32_t keep = hold ? 0xffffffffu : cu && s_tr.decided ? 0 : MENU_UP | MENU_DOWN | (go || s_tr.decided ? 0 : MENU_A);
        if (ram_ptr(pad)) mst(c, M, pad + 0x1c, 4, (press | (inj ? MENU_A : 0)) & ~keep), mst(c, M, pad + 0x30, 4, rep & ~keep);
        mst(c, M, m + SM_MODE, 4, !cu ? 3 : s_tr.decided ? s_tr.dmode : inj ? tmode : 3);
        ctx_set_gpr(c, 3, m);
        ctx_call_orig(c, g_native_addr[NAT_mode__9SceneMenuFv]);
        if (ram_ptr(pad)) mst(c, M, pad + 0x1c, 4, press), mst(c, M, pad + 0x30, 4, rep);
        if (go && mld(c, M, m + SM_DECIDED, 1)) {
            s_tr.decided = true;
            if (cu) s_tr.dmode = tmode;
            xrow_decide(c, M, true);
            if (!cu) tricks_cc(c, M, m);
            rt_log("menu: %s (%u players)", cu ? (s_tr.row == XR_CUP ? "CUSTOM CUP" : "SINGLE RACE") : "TRICKS", (unsigned)ld32(c, M, m + SM_PLAYERS) + 1);
        } else if (!s_tr.decided && !hold && !mld(c, M, m + SM_DECIDED, 1) && (rep & (MENU_UP | MENU_DOWN))) {
            uint32_t to;
            xrow_move(rep, &to);
            mst(c, M, m + SM_MODE, 4, to);
            menu_se(c, M, 0x20000);
        } else if (!(cu && s_tr.decided)) mst(c, M, m + SM_MODE, 4, 3);
        four_rows_look(c, M, m);
        return 0;
    }
    /* an extra row from Battle (down: the first) or Grand Prix (up: the last): the game doesn't see the move */
    bool to4 = !decided && !(press & MENU_A) && ram_ptr(pad) && ((m0 == 3 && (rep & MENU_DOWN)) || (m0 == 0 && (rep & MENU_UP)));
    if (to4) mst(c, M, pad + 0x1c, 4, press & ~(MENU_UP | MENU_DOWN)), mst(c, M, pad + 0x30, 4, rep & ~(MENU_UP | MENU_DOWN));
    ctx_set_gpr(c, 3, m);
    ctx_call_orig(c, g_native_addr[NAT_mode__9SceneMenuFv]);
    if (to4) {
        mst(c, M, pad + 0x1c, 4, press), mst(c, M, pad + 0x30, 4, rep);
        s_tr.picked = true, s_tr.row = m0 == 3 ? 0 : s_tr.nx - 1;
        mst(c, M, m + SM_MODE, 4, 3);
        menu_se(c, M, 0x20000);
    }
    four_rows_look(c, M, m);
    return 0;
}
uint64_t i_mode__9SceneMenuFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t m = (uint32_t)a0;
    bool solo = solo_menu(c, M, m) && s_three;
    if (!solo && s_tr.on && multi_menu(c, M, m)) return mode_multi(c, M, m);
    if (solo && g_bt_kind >= 0) mst(c, M, m + SM_MODE, 4, 3);
    uint32_t pad = ld32(c, M, MENU_PAD), m0 = solo ? ld32(c, M, m + SM_MODE) : 0;
    uint32_t press = ram_ptr(pad) ? ld32(c, M, pad + 0x1c) : 0, rep = ram_ptr(pad) ? ld32(c, M, pad + 0x30) : 0;
    bool decided = solo && mld(c, M, m + SM_DECIDED, 1);
    if (solo && s_tr.on && s_tr.picked) {
        /* an extra row: the 1-player code sees Grand Prix with up/down (and A, until decided) held back; TRICKS' A
         * decides Battle, SINGLE RACE and CUSTOM CUP the row xrow_a says, whose engine class is then the game's */
        if (s_tr.decided && !decided) { /* B on the engine class: back to the row */
            s_tr.decided = false;
            xrow_decide(c, M, false);
        }
        bool cu = s_tr.row != XR_TRICK, inj;
        uint32_t tmode = 0, hold = xrow_a(press, true, &tmode, &inj);
        bool go = !s_tr.decided && !hold && (cu ? inj : (press & MENU_A) != 0);
        /* SINGLE RACE as Time Trial: the initials page (a Time Trial's records; a custom race keeps none) is A'd through */
        if (cu && s_tr.decided && s_tr.dmode == 2) inj = s_tr.pulse++ % 6 == 0;
        uint32_t keep = hold ? 0xffffffffu : cu && s_tr.decided ? 0 : s_tr.decided ? MENU_UP | MENU_DOWN : (go ? 0 : MENU_A) | MENU_UP | MENU_DOWN;
        if (ram_ptr(pad)) mst(c, M, pad + 0x1c, 4, (press | (inj ? MENU_A : 0)) & ~keep), mst(c, M, pad + 0x30, 4, rep & ~keep);
        mst(c, M, m + SM_MODE, 4, cu ? (s_tr.decided ? s_tr.dmode : inj ? tmode : 0) : go || s_tr.decided ? 3 : 0);
        ctx_set_gpr(c, 3, m);
        ctx_call_orig(c, g_native_addr[NAT_mode__9SceneMenuFv]);
        if (ram_ptr(pad)) mst(c, M, pad + 0x1c, 4, press), mst(c, M, pad + 0x30, 4, rep);
        uint32_t m1 = 3;
        if (go && mld(c, M, m + SM_DECIDED, 1)) { /* TRICKS: the trick competition, a balloon battle on the trick arenas */
            s_tr.decided = true;
            if (cu) s_tr.dmode = tmode, s_tr.pulse = 1;
            xrow_decide(c, M, true);
            if (!cu) tricks_cc(c, M, m);
            rt_log("menu: %s", cu ? (s_tr.row == XR_CUP ? "CUSTOM CUP" : "SINGLE RACE") : "TRICKS");
        } else if (!s_tr.decided && !hold && (rep & (MENU_UP | MENU_DOWN))) {
            xrow_move(rep, &m1);
            menu_se(c, M, 0x20000);
        }
        if (cu && s_tr.decided && s_tr.picked) m1 = s_tr.dmode;
        mst(c, M, m + SM_MODE, 4, m1);
        as_two_rows(c, M, m, g_native_addr[NAT_mode__9SceneMenuFv]);
        four_rows_look(c, M, m);
        return 0;
    }
    /* on Battle, not yet decided: the 1-player code sees Grand Prix (its A decides any mode the same) */
    bool as_gp = solo && m0 == 3 && !decided && !(press & MENU_A);
    /* the moves the 1-player code lacks (up from Grand Prix, down from Time Trial or Battle) are made
     * here, the code not seeing them: it would start the wrong row's animations. 4 + r: extra row r */
    uint32_t to = 0xffffffffu;
    if (solo && !decided && !(press & MENU_A) && ram_ptr(pad)) {
        if (m0 == 0 && (rep & MENU_UP)) to = s_tr.on ? 4 + (uint32_t)s_tr.nx - 1 : 3;
        else if (m0 == 2 && (rep & MENU_DOWN)) to = 3;
        else if (m0 == 3 && (rep & MENU_DOWN)) to = s_tr.on ? 4 : 0;
    }
    if (to != 0xffffffffu) mst(c, M, pad + 0x1c, 4, press & ~(MENU_UP | MENU_DOWN)), mst(c, M, pad + 0x30, 4, rep & ~(MENU_UP | MENU_DOWN));
    if (as_gp) mst(c, M, m + SM_MODE, 4, 0);
    ctx_call_orig(c, g_native_addr[NAT_mode__9SceneMenuFv]);
    if (to != 0xffffffffu) mst(c, M, pad + 0x1c, 4, press), mst(c, M, pad + 0x30, 4, rep);
    if (!solo) return 0;
    uint32_t m1 = ld32(c, M, m + SM_MODE); /* the 1-player code goes 0 <-> 2 */
    if (to != 0xffffffffu) {
        menu_se(c, M, 0x20000);
        if (to >= 4) s_tr.picked = true, s_tr.row = (int)(to - 4); /* an extra row: the game sees Battle */
        m1 = to >= 4 ? 3 : to;
    } else if (as_gp) m1 = m1 == 2 ? 2 : 3; /* up from Battle: Time Trial */
    mst(c, M, m + SM_MODE, 4, m1);
    as_two_rows(c, M, m, g_native_addr[NAT_mode__9SceneMenuFv]);
    four_rows_look(c, M, m);
    return 0;
}
uint64_t i_mode_end__9SceneMenuFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t m = (uint32_t)a0;
    ctx_call_orig(c, g_native_addr[NAT_mode_end__9SceneMenuFv]);
    trick_type_skip(c, M, m);
    if (!s_three || !ram_ptr(m)) return 0;
    /* the three rows leave with the two: N_Mode2 as N_Mode1, N_Pw_gp2 fading as N_Pw_gp1 */
    stf(c, M, m + SM_MODE2 + 4, ldf(c, M, m + SM_MODE1 + 4));
    stf(c, M, m + 0xcf8, ldf(c, M, m + 0xef0));
    uint32_t rows = ld32(c, M, m + SM_MODE1);
    if (ram_ptr(rows) && !mld(c, M, rows + 0xb0, 1)) { /* the page is gone */
        for (size_t i = 0; i < sizeof SM_ROWS2 / sizeof *SM_ROWS2; i++) pane_show(c, M, ld32(c, M, m + SM_ROWS2[i]), false);
        three_rows(c, M, m, false);
    }
    return 0;
}
/* setRaceData sets up a battle only for 2-4 karts: a 1-player battle gets setRace(mode, its karts
 * (MODS > BATTLE KARTS; Wi-Fi never over 4), 1 player, 1 screen) here first (the battle type +0x2118: 0 balloons, 1 Shine Thief, 2 Bob-omb);
 * the call from here runs the recompiled setRace, not i_FUN_8018c878. */
static uint8_t s_cpu_taken[20];
uint64_t i_setRaceData__9SceneMenuFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t m = (uint32_t)a0, kind = solo_menu(c, M, m) && ld32(c, M, m + SM_MODE) == 3 ? ld32(c, M, m + 0x2118) : 3;
    memset(s_cpu_taken, 0, sizeof s_cpu_taken);
    if (kind < 3 && g_bt_kind >= 0) kind = (uint32_t)g_bt_kind % 3;
    if (kind < 3) {
        static const uint32_t race_mode[3] = {4, 7, 6};
        uint32_t karts = g_lan_play || g_battle_karts < 4 ? 4 : g_battle_karts > 8 ? 8 : g_battle_karts;
        if (g_trick_comp && !g_lan_play) karts = 8; /* Trick Style: always a full field of 8 */
        const uint32_t args[6] = {0x803B145Cu /* gRaceInfo */, race_mode[kind], karts, 1, 1, 1};
        uint32_t old_sp = frame_push(c, M, 0x20);
        rt_log("1-player battle: mode %u, %u karts", race_mode[kind], karts);
        ctx_call_guest(c, g_native_addr[NAT_FUN_8018c878], args, 6);
        frame_pop(c, old_sp);
        ctx_set_gpr(c, 3, m);
    }
    ctx_call_orig(c, g_native_addr[NAT_setRaceData__9SceneMenuFv]);
    /* a trick battle has no engine class of its own (the game gives a battle 50cc, 1 player too, logs of
     * 2026-11-11): 150cc at least (gRaceInfo +0x10 the level, +0x2c mirror; a higher class or Mirror kept) */
    if (g_trick_comp && !g_lan_play && ld32(c, M, RACE_MODE) == 4 && (int)ld32(c, M, RACE_INFO + 0x10) < 2) {
        rt_log("trick battle: %u players, level %d -> 150cc", ld16(c, M, RACE_INFO + 0x1e), (int)ld32(c, M, RACE_INFO + 0x10));
        mst(c, M, RACE_INFO + 0x10, 4, 2);
        mst(c, M, RACE_INFO + 0x2c, 1, 0);
    }
    return 0;
}
/* SceneMenu::getCharSel(&a, &b): setRaceData's two cells for each computer's kart, from the cells
 * still free (+0x22a0 + cell, 1 free: the players' and the locked ones cleared), each taken as it
 * is chosen. The game seeds from OSGetTime on each call and (at its level 0, a battle's) keeps
 * official partners together. A single player battle mode battle (gRaceInfo +8 modes 4-7, set before) draws any
 * two free cells from a seed of its own instead; the kart is still the heavier one's (setRaceData).
 * With more than 4 karts (one player, BATTLE KARTS) it draws from all 20 cells but the player's
 * (+0x2138, +0x213c per player, 0x1c each, the slot's +0x2130 -1 when empty), locked or not: the
 * save's unlocks only hide them from the player. */
uint64_t i_getCharSel__9SceneMenuFRiRi(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t m = (uint32_t)a0, mode = ld32(c, M, RACE_MODE);
    if (!battle_on() || mode < 4 || mode > 7 || !ram_ptr(m) || !ram_ptr((uint32_t)a1) || !ram_ptr((uint32_t)a2)) {
        ctx_call_orig(c, g_native_addr[NAT_getCharSel__9SceneMenuFRiRi]);
        return 0;
    }
    static uint64_t s;
    if (!s) s = plat_now_ns() | 1;
    bool any = ld16(c, M, RACE_INFO + 0x1c) > 4;
    int cell[2];
    for (int k = 0; k < 2; k++) {
        int free_[20], n = 0;
        for (int i = 0; i < 20; i++) {
            bool can = mld(c, M, m + 0x22a0 + (uint32_t)i, 1);
            if (any) {
                can = !s_cpu_taken[i];
                for (uint32_t p = 0; p < 4 && can; p++)
                    if (ld32(c, M, m + 0x2130 + 0x1c * p) != 0xffffffffu)
                        can = ld32(c, M, m + 0x2138 + 0x1c * p) != (uint32_t)i && ld32(c, M, m + 0x213c + 0x1c * p) != (uint32_t)i;
            }
            if (can) free_[n++] = i;
        }
        if (!n) { /* nothing left (cannot happen: 8 karts use 16 of the 20): the game's own */
            ctx_call_orig(c, g_native_addr[NAT_getCharSel__9SceneMenuFRiRi]);
            return 0;
        }
        s ^= s << 13, s ^= s >> 7, s ^= s << 17;
        cell[k] = free_[s % (uint64_t)n];
        mst(c, M, m + 0x22a0 + (uint32_t)cell[k], 1, 0);
        s_cpu_taken[cell[k]] = 1;
    }
    mst(c, M, (uint32_t)a1, 4, (uint32_t)cell[0]), mst(c, M, (uint32_t)a2, 4, (uint32_t)cell[1]);
    char n0[16] = "?", n1[16] = "?";
    for (int k = 0; k < 2; k++) { /* the cell's ECharID (+0xc + 12 * cell), DriverLoader's names by ECharID - 1 */
        uint32_t id = ld32(c, M, m + 0xc + 12 * (uint32_t)cell[k]);
        if (id >= 1 && id <= 20) guest_str(c, M, ld32(c, M, CP_DRIVER_NAMES + 4 * (id - 1)), k ? n1 : n0, 16);
    }
    rt_log("battle cpus: computer team %s + %s (cells %d, %d)", n0, n1, cell[0], cell[1]);
    return 0;
}
/* The balloons (FUN_801f1cf4, GeographyObjManager's: a TBalloonManager at +0x328 + 4k for each
 * kart k below gRaceInfo +0x1e, the player count): in single player battle mode the computer's karts get
 * theirs too (the count at +0x1c for the call). */
#define RACE_INFO 0x803B145Cu
uint64_t i_FUN_801f1cf4(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t players = ld16(c, M, RACE_INFO + 0x1e), karts = ld16(c, M, RACE_INFO + 0x1c);
    bool all = battle_on() && ld32(c, M, RACE_MODE) == 4 && karts > players && karts <= 8;
    if (all) mst(c, M, RACE_INFO + 0x1e, 2, karts);
    ctx_call_orig(c, g_native_addr[NAT_FUN_801f1cf4]);
    if (all) mst(c, M, RACE_INFO + 0x1e, 2, players);
    return 0;
}
