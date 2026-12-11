/* The custom rows' own pages (2026-12-06), in the game's menu look (drawn by switch/menu.c menu_ct_pick over the game's page):
 *  - the mode page's SINGLE RACE and CUSTOM CUP rows (battle.c xrow_a) both decide Grand Prix (g_cp.kind 1 or 2);
 *    a single race is a Grand Prix of one race (ct_pick_pad starts it at its last stage). The character page is the game's.
 *  - over the course page (SceneCourseSelect, msScene 3) while the row is decided (g_ct_row), in place of the
 *    game's cups and courses: SINGLE COURSE's tiles (every course, a picture and its name), or the cups: NEW CUP
 *    first, then the cups made (each one's picture its first course's); a cup: PLAY, EDIT, DELETE. NEW CUP and EDIT:
 *    the cup's page (its name on a keyboard, its four courses from the tiles, SAVE). A course or a cup picked is
 *    the plan (customtrack.c plays it on the course loaded) and A is pressed for the game until its page goes on;
 *    B on the first page: B for the game, back to the characters.
 * The game sees no buttons while a page is up. From PADRead (hle.c), as trick.c's picker. */
#include "native_impl.h"
#include <stdio.h>
#include <string.h>
#include "customtrack.h"
#include "rt.h"

CtPick g_cp = {.slot = -1, .kind = 1};
const char CP_KEYCHARS[41] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ'!-.0123456789";
#define KEY_SPACE 40
#define KEY_DEL 41
#define KEY_OK 42
#define GRID_ROWS 3 /* tile rows on screen (menu.c draws as many) */

int cp_tracks(void) { return CT_SLOTS_N + ct_count(); }
int cp_code(int i) { return i < CT_SLOTS_N ? CT_STOCK(i) : i - CT_SLOTS_N; }
int cp_index(int code) { return CT_IS_STOCK(code) ? CT_STOCK_SLOT(code) : code >= 0 && code < ct_count() ? code + CT_SLOTS_N : 0; }
bool cp_cup_full(const CtCup *c) { return c->e[0] != CT_NONE && c->e[1] != CT_NONE && c->e[2] != CT_NONE && c->e[3] != CT_NONE; }

static void notice(const char *s) {
    snprintf(g_cp.notice, sizeof g_cp.notice, "%s", s);
    g_cp.notice_t = 150;
}
/* the tiles: the cursor's row kept on screen */
static void grid_at(int i) {
    int n = cp_tracks();
    g_cp.sel = i < 0 ? 0 : i >= n ? n - 1 : i;
    int r = g_cp.sel / CP_GRID_COLS;
    if (r < g_cp.top) g_cp.top = r;
    if (r >= g_cp.top + GRID_ROWS) g_cp.top = r - GRID_ROWS + 1;
}
static void grid_open(int slot, int code) {
    g_cp.page = CP_GRID, g_cp.slot = slot, g_cp.top = 0;
    grid_at(code != CT_NONE ? cp_index(code) : 0);
}
static void edit_open(int cup) { /* cup: 0 a new one, else g_ct_cups[cup - 1] */
    g_cp.is_new = !cup;
    if (cup) g_cp.edit = g_ct_cups[cup - 1];
    else {
        memset(&g_cp.edit, 0, sizeof g_cp.edit);
        snprintf(g_cp.edit.name, sizeof g_cp.edit.name, "CUP %d", g_ct_ncups + 1);
        for (int i = 0; i < 4; i++) g_cp.edit.e[i] = CT_NONE;
    }
    g_cp.page = CP_EDIT, g_cp.esel = cup ? 5 : 1;
}

/* held directions repeat (after 20 frames, every 5) */
static uint16_t input(const PadStatus p[4], uint16_t *held_out) {
    static uint16_t was[4], hold;
    static uint32_t hold_t;
    uint16_t held, press = pad_press(p, was, &held);
    uint16_t dirs = held & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT);
    if (dirs && dirs == hold) {
        if (++hold_t >= 20 && (hold_t - 20) % 5 == 0) press |= dirs;
    } else hold = dirs, hold_t = 0;
    *held_out = held;
    return press;
}

/* returns 1 (a pick: A for the game), 2 (B for the game) or 0 */
static int grid_page(uint16_t press) {
    if (press & PAD_LEFT) grid_at(g_cp.sel - 1);
    if (press & PAD_RIGHT) grid_at(g_cp.sel + 1);
    if (press & PAD_UP) grid_at(g_cp.sel - CP_GRID_COLS);
    if (press & PAD_DOWN) grid_at(g_cp.sel + CP_GRID_COLS);
    int code = cp_code(g_cp.sel);
    if (press & PAD_A) {
        if (g_cp.slot < 0) {
            g_ct_single = code, g_ct_mode = 1, g_cp.page = CP_NONE;
            rt_log("custom: single course %s", ct_name(code));
            return 1;
        }
        g_cp.edit.e[g_cp.slot] = code, g_cp.page = CP_EDIT;
        int next = 0;
        while (next < 4 && g_cp.edit.e[next] != CT_NONE) next++;
        g_cp.esel = next < 4 ? next + 1 : 5;
    } else if (press & PAD_B) {
        if (g_cp.slot >= 0) g_cp.page = CP_EDIT;
        else return g_cp.page = CP_NONE, rt_log("custom: back to the characters"), 2;
    }
    return 0;
}

static int cups_page(uint16_t press) {
    int n = g_ct_ncups + 1;
    if (press & PAD_LEFT) g_cp.cup = (g_cp.cup + n - 1) % n;
    if (press & PAD_RIGHT) g_cp.cup = (g_cp.cup + 1) % n;
    if (press & PAD_A) {
        if (g_cp.cup) g_cp.page = CP_ACT, g_cp.sel = cp_cup_full(&g_ct_cups[g_cp.cup - 1]) ? 0 : 1;
        else if (g_ct_ncups >= CT_CUPS) notice("24 CUPS AT MOST: DELETE ONE FIRST");
        else edit_open(0);
    } else if (press & PAD_B) return g_cp.page = CP_NONE, rt_log("custom: back to the characters"), 2;
    return 0;
}

static int act_page(uint16_t press) {
    if (press & (PAD_UP | PAD_LEFT)) g_cp.sel = (g_cp.sel + 2) % 3;
    if (press & (PAD_DOWN | PAD_RIGHT)) g_cp.sel = (g_cp.sel + 1) % 3;
    CtCup *c = &g_ct_cups[g_cp.cup - 1];
    if (press & PAD_A) {
        if (g_cp.sel == 0 && cp_cup_full(c)) {
            g_ct_cup = g_cp.cup - 1, g_ct_mode = 2, g_cp.page = CP_NONE;
            rt_log("custom: cup %s", c->name);
            return 1;
        }
        if (g_cp.sel == 0) notice("PICK ALL 4 COURSES FIRST: EDIT");
        else if (g_cp.sel == 1) edit_open(g_cp.cup);
        else g_cp.page = CP_DEL, g_cp.sel = 1;
    } else if (press & PAD_B) g_cp.page = CP_CUPS;
    return 0;
}

static void del_page(uint16_t press) {
    if (press & (PAD_LEFT | PAD_RIGHT | PAD_UP | PAD_DOWN)) g_cp.sel ^= 1;
    if ((press & PAD_A) && g_cp.sel == 0) {
        int i = g_cp.cup - 1;
        rt_log("custom: cup %s deleted", g_ct_cups[i].name);
        if (g_ct_cup == i && g_ct_mode == 2) g_ct_mode = 0;
        if (g_ct_cup > i) g_ct_cup--;
        memmove(&g_ct_cups[i], &g_ct_cups[i + 1], (size_t)(g_ct_ncups - i - 1) * sizeof g_ct_cups[0]);
        g_ct_ncups--;
        ct_cups_save();
        if (g_cp.cup > g_ct_ncups) g_cp.cup = g_ct_ncups;
        g_cp.page = CP_CUPS;
        notice("CUP DELETED");
    } else if (press & (PAD_A | PAD_B)) g_cp.page = CP_ACT, g_cp.sel = 2;
}

/* the cup's page: 0 the name, 1-4 its courses, 5 SAVE, 6 CANCEL */
static void edit_page(uint16_t press) {
    int s = g_cp.esel;
    if (press & PAD_UP) s = s == 0 ? 5 : s <= 4 ? 0 : 1;
    if (press & PAD_DOWN) s = s == 0 ? 1 : s <= 4 ? 5 : 0;
    if (press & PAD_LEFT) s = s >= 2 && s <= 4 ? s - 1 : s == 1 ? 4 : s == 6 ? 5 : s == 5 ? 6 : s;
    if (press & PAD_RIGHT) s = s >= 1 && s <= 3 ? s + 1 : s == 4 ? 1 : s == 5 ? 6 : s == 6 ? 5 : s;
    g_cp.esel = s;
    if (press & PAD_A) {
        if (s == 0) g_cp.page = CP_KEYS, g_cp.sel = 0;
        else if (s <= 4) grid_open(s - 1, g_cp.edit.e[s - 1] != CT_NONE ? g_cp.edit.e[s - 1] : s > 1 ? g_cp.edit.e[s - 2] : CT_NONE);
        else if (s == 5 && !cp_cup_full(&g_cp.edit)) notice("PICK ALL 4 COURSES FIRST");
        else if (s == 5) {
            if (!g_cp.edit.name[0]) snprintf(g_cp.edit.name, sizeof g_cp.edit.name, "CUP %d", g_cp.is_new ? g_ct_ncups + 1 : g_cp.cup);
            if (g_cp.is_new) g_ct_cups[g_ct_ncups++] = g_cp.edit, g_cp.cup = g_ct_ncups;
            else g_ct_cups[g_cp.cup - 1] = g_cp.edit;
            ct_cups_save();
            rt_log("custom: cup %s saved (%s, %s, %s, %s)", g_cp.edit.name, ct_name(g_cp.edit.e[0]), ct_name(g_cp.edit.e[1]),
                   ct_name(g_cp.edit.e[2]), ct_name(g_cp.edit.e[3]));
            g_cp.page = CP_CUPS;
            notice("CUP SAVED");
        } else g_cp.page = CP_CUPS;
    } else if (press & PAD_B) g_cp.page = CP_CUPS;
}

/* the name's keyboard: 4 rows of 10 keys (CP_KEYCHARS), then SPACE, DELETE, OK. A types, B deletes, START is OK */
static void keys_page(uint16_t press) {
    int k = g_cp.sel, row = k < 40 ? k / CP_KEYS_COLS : 4, col = k < 40 ? k % CP_KEYS_COLS : k == KEY_SPACE ? 1 : k == KEY_DEL ? 5 : 8;
    if (press & PAD_UP) row = (row + 4) % 5;
    if (press & PAD_DOWN) row = (row + 1) % 5;
    if (row == 4 && (press & (PAD_UP | PAD_DOWN))) k = col < 4 ? KEY_SPACE : col < 7 ? KEY_DEL : KEY_OK;
    else if (press & (PAD_UP | PAD_DOWN)) k = row * CP_KEYS_COLS + col;
    if (press & (PAD_LEFT | PAD_RIGHT)) {
        int d = press & PAD_LEFT ? -1 : 1;
        if (k >= 40) k = 40 + (k - 40 + 3 + d) % 3;
        else k = row * CP_KEYS_COLS + (col + CP_KEYS_COLS + d) % CP_KEYS_COLS;
    }
    g_cp.sel = k;
    char *nm = g_cp.edit.name;
    size_t len = strlen(nm);
    if (press & PAD_START) g_cp.page = CP_EDIT;
    else if (press & PAD_A) {
        if (k == KEY_OK) g_cp.page = CP_EDIT;
        else if (k == KEY_DEL) { if (len) nm[len - 1] = 0; }
        else if (len < CP_NAME_MAX && (k < 40 || len)) nm[len] = k < 40 ? CP_KEYCHARS[k] : ' ', nm[len + 1] = 0;
    } else if (press & PAD_B) {
        if (len) nm[len - 1] = 0;
        else g_cp.page = CP_EDIT;
    }
    if (g_cp.page == CP_EDIT) { /* no spaces left at the end */
        len = strlen(nm);
        while (len && nm[len - 1] == ' ') nm[--len] = 0;
    }
}

/* A pick goes straight on to the race: what SceneCourseSelect::buttonA (US main.dol 0x8016B128) does for the
 * page's final A, with no button pressed (no clicks, the game's cups and courses never shown): the course of the
 * cursor's cup (Grand Prix: its first; customtrack.c's loadCourseData hook plays the pick on it) is loaded, the
 * music faded, and the page goes to course_end (state 2, 15 frames), then nextRace (4). Time Trial too: its ghost
 * page (nextScene, state 3, scene 7) is skipped as the game does without a ghost to save (GameFlag 0x803BC1C0 & 8);
 * a custom race keeps no records. Only while the page sits in its course state (1), picking (+0x384 0) or on its
 * OK prompt with that one's animation done (+0x384 2, +0x44 at r2-0x6014): false = not yet (or another main.dol).
 * PADRead is a call: r0, r3-r12 are the caller's to lose. */
#define CS_PAGE 0x334u  /* 1 cups (Grand Prix), 2 courses (Time Trial, Versus) */
#define CS_STATE 0x338u /* +0x33c the last, +0x340 the next after course_end, +0x344 its frame count */
static bool course_exit(Ctx *c, uint8_t *M) {
    if (ld32(c, M, 0x8016B128u) != 0x9421FFF0u || ld32(c, M, 0x8016B12Cu) != 0x7C0802A6u || ld32(c, M, 0x8016B530u) != 0x9421FFF0u) return false;
    uint32_t seq = ld32(c, M, 0x803CBE20u), cs = ram_ptr(seq) ? ld32(c, M, seq + 0x10 + 3 * 4) : 0; /* SequenceApp mScenes[3] */
    uint32_t r2 = ctx_gpr(c, 2), r13 = ctx_gpr(c, 13);
    uint32_t sub = ram_ptr(cs) ? ld32(c, M, cs + 0x384) : 1; /* 0 picking, 1 on its way to the OK prompt, 2 the prompt (+0x44 its animation) */
    if (!ram_ptr(cs) || ld32(c, M, cs + CS_STATE) != 1 || sub == 1 || (sub == 2 && ld32(c, M, cs + 0x44) != ld32(c, M, r2 - 0x6014))) return false;
    const uint32_t RI = 0x803B145Cu, SI = 0x803B0F34u; /* gRaceInfo, gSequenceInfo */
    uint32_t mode = ld32(c, M, RI + 8), cup = ld32(c, M, r13 - 0x5c78), crs = ld32(c, M, r13 - 0x5c74); /* mCup, mCourse */
    uint32_t page = mode == 2 ? 1 : 2;
    if (cup > 4 || crs > 3) return false;
    if (page == 1) crs = 0;
    { /* the menu music out over 15 frames */
        uint32_t a = ld32(c, M, r13 - 0x56b0), o = ram_ptr(a) ? ld32(c, M, a + 4) : 0;
        if (ram_ptr(o)) {
            const uint32_t args[2] = {o, 15};
            ctx_call_guest(c, ld32(c, M, ld32(c, M, o) + 0x10), args, 2);
        }
        const uint32_t args[2] = {ld32(c, M, r13 - 0x5dc8), 15};
        ctx_call_guest(c, 0x801168D0u, args, 2);
    }
    mst(c, M, cs + CS_PAGE, 4, page);
    mst(c, M, cs + 0x340, 4, 4);
    mst(c, M, cs + CS_STATE, 4, 2), mst(c, M, cs + 0x33c, 4, 1), mst(c, M, cs + 0x344, 4, 0);
    mst(c, M, cs + 0x384, 4, 2);
    const uint32_t la[2] = {ld32(c, M, 0x803322E8u + cup * 0x30 + crs * 0xc), (int16_t)ld16(c, M, RI + 0x22) < 2 ? 2u : 1u};
    ctx_call_guest(c, 0x801CEC6Cu, la, 2); /* ResMgr::loadCourseData */
    mst(c, M, SI + 0x90, 4, cup), mst(c, M, SI + 0x94, 4, crs);
    rt_log("custom: straight to the race (cup %u course %u, mode %u)", cup, crs, mode);
    return true;
}

/* A one player SINGLE RACE's end: in place of the Grand Prix's AWARD CEREMONY / REPLAY, our own menu (CP_END). Its
 * picks are the game's own pause choices (RaceMgr acts on them as for a Versus or Time Trial race): 1 retry, 2 the
 * course page, 7 replay, 8 quit to the title. They are handed over as PauseManager::exec does for the results' A
 * (US main.dol): the choice, its count down started (+0x34), the results fading (Result2D +0x1980). While the menu
 * is up the game's results are not drawn (Result2D::mDrawFlag off), so its two options don't show behind ours. Back
 * from a replay the results come again, and so does the menu. 2 players: the game goes to the awards with no menu. */
static bool s_resumed; /* CHOOSE COURSE: the course page comes from the race */
static bool end_menu(Ctx *c, uint8_t *M, PadStatus p[4]) {
    static const int CHOICE[CP_END_N] = {1, 2, 7, 8};
    static bool eat;
    const uint32_t RI = 0x803B145Cu, SI = 0x803B0F34u;
    uint32_t r13 = ctx_gpr(c, 13), pm = 0, res = 0;
    bool up = g_ct_row && g_cp.kind == 1 && !g_lan_play && ld32(c, M, 0x803C9CE0u) == 11 && ld32(c, M, RI + 8) == 2 &&
              ld32(c, M, 0x801271A0u) == 0x9421FFF0u; /* PauseManager::getPauseChoice: this main.dol */
    if (up) {
        pm = ld32(c, M, r13 - 23880);
        res = ram_ptr(pm) ? ld32(c, M, pm + 0x20) : 0;
        uint32_t mgr = ld32(c, M, r13 - 23608); /* RaceMgr, +0x2c bit 0: a replay */
        up = ram_ptr(res) && ram_ptr(mgr) && (mld(c, M, r13 - 23800, 1) || g_cp.page == CP_END) && ld32(c, M, r13 - 23792) == 2 && /* the results on their menu */
             (mld(c, M, pm + 0xe, 1) || (ld16(c, M, mgr + 0x2c) & 1)) && !mld(c, M, pm + 0xf, 1) && ld32(c, M, SI + 0x94) >= 4;
    }
    if (!up) {
        if (g_cp.page == CP_END) g_cp.page = CP_NONE;
        return false;
    }
    if (g_cp.page != CP_END) {
        g_cp.page = CP_END, g_cp.sel = 0, g_cp.t = 0, g_cp.notice_t = 0, eat = true;
        rt_log("custom: single race over, its menu");
    }
    mst(c, M, r13 - 23800, 1, 0); /* the game's own options not drawn */
    g_cp.t++;
    uint16_t held, press = input(p, &held);
    if (eat) press = 0, eat = held != 0; /* the A that brought the menu */
    if (press & PAD_UP) g_cp.sel = (g_cp.sel + CP_END_N - 1) % CP_END_N;
    if (press & PAD_DOWN) g_cp.sel = (g_cp.sel + 1) % CP_END_N;
    if (press & PAD_A) {
        int choice = CHOICE[g_cp.sel];
        uint32_t audio = ld32(c, M, r13 - 24008);
        const uint32_t se[2] = {audio, 0x20002}, sec[2] = {audio, 2}, fade[2] = {audio, 40};
        ctx_call_guest(c, 0x80115E74u, se, 2); /* the decide sound, as the results' A */
        ctx_call_guest(c, 0x80115040u, sec, 2);
        ctx_call_guest(c, 0x801168D0u, fade, 2);
        if (choice != 7) /* not the replay: the next race starts from no points (SequenceInfo +0x98 each race's, +0x298 on) */
            for (uint32_t a = 0x98; a < 0x318; a += 4) mst(c, M, SI + a, 4, 0);
        if (choice == 1) mst(c, M, SI + 0x94, 4, 3); /* again: still the cup's last race */
        /* the course page resumes at the cup and course played: the counter is past the cup's four courses, a course
         * that isn't one (a black screen that never goes on) */
        if (choice == 2) mst(c, M, SI + 0x94, 4, 0);
        s_resumed = choice == 2;
        mst(c, M, r13 - 23796, 4, choice); /* Result2D::mResultSelector */
        mst(c, M, r13 - 23864, 4, choice); /* PauseManager::mPauseChoice */
        mst(c, M, pm + 0x34, 4, 1), mst(c, M, pm + 0x38, 1, 0), mst(c, M, res + 0x1980, 4, 1);
        g_cp.page = CP_NONE; /* gone at once; the results stay off (drawn off, so not opened again) */
        rt_log("custom: single race menu, choice %d", choice);
    }
    pad_none(p);
    return true;
}

void ct_pick_pad(Ctx *c, uint8_t *M, PadStatus p[4]) {
    if (end_menu(c, M, p)) return;
    static bool eat;
    static int go; /* 1: the course page's exit (course_exit, else A for the game) until it goes, 2: B (back to the characters) */
    static uint32_t go_t;
    static bool exited; /* course_exit took */
    uint32_t scene = ld32(c, M, 0x803C9CE0u); /* SequenceApp::msScene: 1 the menus, 3 the course page */
    bool course = g_ct_row && scene == 3 && !g_lan_play;
    if (!course) {
        if (g_cp.page != CP_NONE) rt_log("custom: pages closed");
        g_cp.page = CP_NONE;
        if (g_cp.cover && go == 1 && g_cp.kind == 1 && ld32(c, M, 0x803B145Cu + 8) == 2) /* SINGLE RACE: the Grand Prix's last stage, */
            mst(c, M, 0x803B145Cu + 0x26, 2, 3), mst(c, M, 0x803B0F34u + 0x94, 4, 3); /* and the cup's last course: one race ends it */
        if (g_cp.cover) rt_log("custom: cover held %d frames, scene %u, Grand Prix stage %d%s", g_cp.cover_t, scene, (int16_t)ld16(c, M, 0x803B145Cu + 0x26),
                               g_cp.kind == 1 && ld32(c, M, 0x803B145Cu + 8) == 2 && ld16(c, M, 0x803B145Cu + 0x26) != 3 ? " (SINGLE RACE: not its last, BUG)" : "");
        go = 0, g_cp.cover = 0;
    } else if (g_cp.page == CP_NONE && !go) { /* the course page came: CUSTOM's in its place */
        g_cp.t = 0, eat = true, g_cp.notice_t = 0;
        if (g_cp.kind == 2) g_cp.page = CP_CUPS, g_cp.cup = g_ct_cup >= 0 && g_ct_cup < g_ct_ncups ? g_ct_cup + 1 : g_ct_ncups ? 1 : 0;
        else grid_open(-1, g_ct_single);
        rt_log("custom: %s page (%d tracks, %d cups)", g_cp.kind == 2 ? "cups" : "courses", cp_tracks(), g_ct_ncups);
    }
    /* from a race the page starts on its way to the OK prompt (+0x384 1), a way a Grand Prix never finishes: back to
     * picking, as from the characters, so the pick and B both work */
    if (s_resumed && course) {
        uint32_t sq = ld32(c, M, 0x803CBE20u), cs = ram_ptr(sq) ? ld32(c, M, sq + 0x10 + 3 * 4) : 0;
        if (ram_ptr(cs) && ld32(c, M, cs + CS_STATE) == 1 && ld32(c, M, cs + 0x384) == 1) {
            mst(c, M, cs + 0x384, 4, 0);
            s_resumed = false;
        }
    }
    if (g_cp.page == CP_NONE && !go) return;
    g_cp.t++;
    if (g_cp.notice_t > 0) g_cp.notice_t--;
    uint16_t held, press = input(p, &held);
    if (eat) press = 0, eat = held != 0; /* the A that opened the page */
    int r = 0, was = g_cp.page;
    switch (g_cp.page) {
    case CP_GRID: r = grid_page(press); break;
    case CP_CUPS: r = cups_page(press); break;
    case CP_ACT: r = act_page(press); break;
    case CP_DEL: del_page(press); break;
    case CP_EDIT: edit_page(press); break;
    case CP_KEYS: keys_page(press); break;
    default: break;
    }
    if (r) go = r, go_t = 0, exited = false, g_cp.cover = was; /* hide the game's cup page while it's pressed through */
    pad_none(p);
    if (go) {
        uint32_t t = go_t++;
        g_cp.cover_t = (int)go_t;
        if (go == 1 && !exited) exited = course_exit(c, M); /* then the page goes out by itself */
        if (!exited && t >= (go == 2 ? 6u : 60u) && t % 16 < 3) p[0].button = go == 1 ? PAD_A : PAD_B; /* B, or A if the exit never took */
        if (t > 900) go = 0, g_cp.cover = 0, rt_log("custom: the course page didn't go on");
    }
}
