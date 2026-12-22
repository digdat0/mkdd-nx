/* The online screen (runtime/online_ui.h), part of switch/menu.c (included there, after the card and picture helpers it
 * draws with). Its own full screen, not a page of the − menu: the game's title leads to a chooser (the classic network mode
 * or the online party), the party has a rail of sections on the left and cards on the right. Everything a race needs is
 * picked here: drivers, karts, mode, track or cup, rules. */

enum { OR_HOST, OR_JOIN, OR_BACK, OR_LOBBY, OR_DRIVERS, OR_RACE, OR_READY, OR_START, OR_LEAVE, OR_COUNT };
static const char *const OR_NAME[OR_COUNT] = {"HOST", "JOIN", "BACK", "PLAYERS", "DRIVERS", "RACE SETUP", "READY", "START", "LEAVE"};
#define ON_CHAR_COLS 10
#define ON_KART_COLS 7
#define ON_TRACK_COLS 4

static struct {
    int scr;
    int choose;        /* the chooser's card */
    int rail;          /* the rail's row */
    bool in;           /* the cursor is in the section, not on the rail */
    int cur;           /* the section's cursor */
    bool grid;         /* DRIVERS: in the grid of the slot */
    int gcur;
    int which;         /* the kart of this console being picked */
    bool picker;       /* RACE SETUP: the track picker (step 2) is up */
    int step;          /* RACE SETUP: 0 the mode, 1 the track (picker), 2 the rules */
    int tab, pcur;     /* what it picks (0 a track, 1 a cup: the race type) and its cursor */
    int cup;           /* the cup picked last (RACE TYPE goes back to it) */
    bool cheats;       /* RACE: the cheats are up */
    int ccur;          /* their row */
    bool leaving;      /* B asked once in a lobby */
    int last;          /* onl_group of the state seen last */
    int pend;          /* START asked: frames left to wait for everyone's READY (the host's own is made on the press) */
    bool ending;       /* START asked once to end the race the others are still in (the host left it) */
    int ask;           /* a question over the page (OA_*), its row, and whose seat (controller) */
    int ask_sel, ask_pad;
    bool asked;        /* START found someone not ready and said so: the next START goes without them */
} s_on;

enum { OA_NONE, OA_TEAM, OA_SEAT };

/* the states that share a rail: looking around, in a lobby, waiting */
static int onl_group(OuiState s) { return s == OUI_LOBBY ? 1 : s == OUI_JOINING || s == OUI_STARTING || s == OUI_RACING ? 2 : 0; }

static void onl_open_screen(int scr) {
    memset(&s_on, 0, sizeof s_on);
    s_on.scr = scr;
    s_notice[0] = 0;
}

static int onl_rail(int *ids) {
    int n = 0;
    switch (s_ou.state) {
    case OUI_LOBBY:
        ids[n++] = OR_LOBBY, ids[n++] = OR_DRIVERS, ids[n++] = OR_RACE, ids[n++] = OR_READY;
        if (s_ou.host) ids[n++] = OR_START;
        ids[n++] = OR_LEAVE;
        break;
    case OUI_JOINING: case OUI_STARTING: case OUI_RACING: ids[n++] = OR_LEAVE; break;
    default: ids[n++] = OR_HOST, ids[n++] = OR_JOIN, ids[n++] = OR_BACK; break;
    }
    return n;
}

static int onl_tracks(void) { return s_ou.mode == ONL_TRICK ? TRICK_TRACKS : s_ou.mode == ONL_BATTLE ? ONL_ARENAS : CT_SLOTS_N; } /* (the stock game: no custom tracks) */
static const char *onl_course_name(int code) {
    if (code == ONL_NOT_HERE) return "NOT INSTALLED HERE";
    return s_ou.mode == ONL_TRICK ? TRICK_TRACK_NAME[code & (TRICK_TRACKS - 1)] : s_ou.mode == ONL_BATTLE ? ONL_ARENA_NAME[(code & 0x7fff) % ONL_ARENAS] : ct_name(code);
}
/* RACE SETUP's last step: one list of rules, then OK */
enum { RI_BTYPE, RI_RTYPE, RI_CC, RI_LAPS, RI_CPUS, RI_COINS, RI_DRAFT, RI_TRICKS, RI_JUMP, RI_CHEATS, RI_OK };
#define RI_MAX 11
static int onl_rules(int *ids) {
    const bool race = s_ou.mode == ONL_RACE; /* (the game layer has laps, coins and drafting in races only; a trick battle has its own coins) */
    int n = 0;
    ids[n++] = s_ou.mode == ONL_BATTLE ? RI_BTYPE : RI_RTYPE;
    ids[n++] = RI_CC;
    if (race) ids[n++] = RI_LAPS;
    ids[n++] = RI_CPUS;
    if (race) ids[n++] = RI_COINS, ids[n++] = RI_DRAFT;
    ids[n++] = RI_TRICKS, ids[n++] = RI_JUMP, ids[n++] = RI_CHEATS, ids[n++] = RI_OK;
    return n;
}

/* a page of its own, without the rail: the drivers and the race setup, once entered */
static bool onl_full_page(int sec) { return s_ou.state == OUI_LOBBY && s_on.in && (sec == OR_DRIVERS || sec == OR_RACE); }
static void onl_open_picker(void) {
    s_on.step = 1, s_on.picker = true; /* (tab: what the mode page chose) */
    if (s_ou.mode == ONL_BATTLE || !onlui_cup_count()) s_on.tab = 0;
    if (s_ou.cup && onlui_cup_now() >= 0) s_on.cup = onlui_cup_now(); /* (the lobby's, not the last one picked here: a race closes the screen) */
    s_on.pcur = s_on.tab ? s_on.cup : s_ou.course < 0 ? 0 : s_ou.mode == ONL_RACE ? (CT_IS_STOCK(s_ou.course) ? CT_STOCK_SLOT(s_ou.course) : 0) : s_ou.course % onl_tracks();
}
/* the cursor from the rail into a section */
static void onl_enter(int sec) {
    s_on.in = true, s_on.cur = 0, s_on.grid = false;
    if (sec == OR_DRIVERS) {
        if (s_on.which >= s_ou.my_nk) s_on.which = 0;
        s_on.cur = s_ou.riding ? 1 : 0; /* (the passenger of somebody's kart picks that seat only) */
        s_on.grid = true, s_on.gcur = s_ou.riding ? s_ou.my[0].ch2 : s_ou.my[s_on.which].ch1;
    } else if (sec == OR_RACE) {
        s_on.step = s_ou.host ? 0 : 2; /* (the others only look: the rules, with what is picked over them) */
        s_on.cur = s_ou.host ? s_ou.mode : 0;
        s_on.tab = s_ou.cup ? 1 : 0;
        rt_log("menu: online: race setup step %d", s_on.step);
    }
}

static uint32_t s_said; /* lines said: a new one is a "no" */
static bool s_voiced;   /* this press spoke already */
static void onl_say(const char *s) { s_said++, snprintf(s_notice, sizeof s_notice, "%s", s), rt_log("menu: online: %s", s); }
/* each driver's voice line, in LSV_CHAR_NAMES' order, after ONL_SE_VOICE (the game's own order) */
static const uint8_t ONL_VOICE[LSV_CHARS] = {6, 7, 4, 5, 10, 11, 0, 1, 16, 17, 3, 2, 12, 13, 14, 15, 8, 9, 18, 19};

static void onl_toggle_ready(void) {
    if (!s_ou.want_ready && !s_ou.picked) onl_say("PICK YOUR DRIVERS AND KART FIRST");
    else if (!s_ou.want_ready && !s_ou.at_title) onl_say("READY UP FROM THE TITLE SCREEN");
    else onlui_ready(!s_ou.want_ready);
}
/* true: the screen closed (the race is starting) */
static bool onl_try_start(uint64_t held) {
    if (!s_ou.host) return false;
    if (s_ou.race_live) { /* the host left a race the others are still in: the button ends it for them too */
        if (!s_on.ending) s_on.ending = true, onl_say("PRESS AGAIN TO END THE RACE FOR EVERYONE");
        else s_on.ending = false, s_notice[0] = 0, onlui_end_race();
        return false;
    }
    s_on.ending = false;
    if (s_ou.count < 2) onl_say("WAITING FOR A SECOND CONSOLE");
    else if (!s_ou.at_title) onl_say("START FROM THE TITLE SCREEN");
    else if (s_ou.nkarts < 2 && !s_ou.cpus) onl_say("ONE KART ONLY: TURN ON COMPUTER KARTS IN THE RULES");
    else if (s_ou.can_start) { if (onlui_start()) return onl_menu_close(held), true; }
    else if (!s_ou.want_ready && !s_ou.picked) onl_say("PICK YOUR DRIVERS AND KART FIRST");
    else if (!s_ou.want_ready) onlui_ready(true), s_on.pend = 30, s_on.asked = false; /* (START readies the host too) */
    else if (s_on.asked) { /* the second press: go without the ones not ready */
        if (onlui_force_start()) return rt_log("menu: online: force start"), onl_menu_close(held), true;
    } else s_on.pend = 30;
    return false;
}
/* each frame: a START waiting for the READYs goes as soon as they are in, or says who is holding it up */
static bool onl_start_pending(uint64_t held) {
    if (!s_on.pend) return false;
    if (s_ou.state != OUI_LOBBY || !s_ou.host) return s_on.pend = 0, false;
    if (s_ou.can_start) {
        s_on.pend = 0;
        return onlui_start() ? (onl_menu_close(held), true) : false;
    }
    if (--s_on.pend == 0) s_on.asked = true, onl_say("NOT EVERYONE IS READY: PRESS START AGAIN TO GO WITHOUT THEM");
    return false;
}

/* a kart two consoles share: the driver and the kart are its owner's to pick, the passenger the other one's. true: said so */
static bool onl_not_mine(int slot) {
    if (s_ou.riding && slot != 1) return onl_say("THE DRIVER PICKS THAT: THE PASSENGER IS YOURS"), true;
    if (!s_ou.riding && (s_ou.my_shared >> s_on.which & 1) && slot == 1) return onl_say("YOUR PARTNER PICKS THE PASSENGER"), true;
    return false;
}
static void onl_pick_choice(int i) { /* the DRIVERS grid: choice i for the slot the cursor was on */
    OuiPick pk = s_ou.my[s_on.which];
    if (onl_not_mine(s_on.cur)) return;
    const unsigned open = s_ou.my_open[s_on.which];
    if ((s_ou.riding && !(open & OUI_OPEN_DRIVER) && i == pk.ch1) || (s_on.cur == 0 && (s_ou.my_shared >> s_on.which & 1) && !(open & OUI_OPEN_PASSENGER) && i == pk.ch2)) { onl_say("YOUR PARTNER HAS THAT DRIVER"); return; }
    if (s_on.cur == 2) {
        if (open & (s_ou.my_shared >> s_on.which & 1 ? OUI_OPEN_DRIVER : OUI_OPEN_DRIVER | OUI_OPEN_PASSENGER)) { onl_say("PICK THE DRIVERS FIRST"); return; } /* (they decide the karts) */
        LsvPlayer q = {0};
        int list[LSV_KARTS], nl;
        q.stage = 2, q.ch[0] = pk.ch1, q.ch[1] = pk.ch2;
        nl = lsv_choices(&q, (s_ou.ex & ONL_EX_ANYKART) != 0, list);
        bool ok = false;
        for (int j = 0; j < nl; j++) ok = ok || list[j] == i;
        if (!ok) { onl_say("THESE DRIVERS CANNOT TAKE THAT KART"); return; }
        pk.kart = (uint8_t)i;
    } else if (s_on.cur == 0) pk.ch1 = (uint8_t)i;
    else pk.ch2 = (uint8_t)i;
    if (s_on.cur < 2) onlui_sound(ONL_SE_VOICE + ONL_VOICE[i % LSV_CHARS]), s_voiced = true;
    onlui_choose(s_on.which, &pk, 1u << s_on.cur);
    onlui_get(&s_ou); /* (new drivers may have changed the kart) */
    s_notice[0] = 0;
    if (s_ou.riding) { s_on.grid = false, s_on.ask = OA_TEAM, s_on.ask_sel = 0; return; }
    if (s_on.cur == 0 && (s_ou.my_shared >> s_on.which & 1)) s_on.cur = 1; /* (past the partner's seat) */
    if (s_on.cur < 2) s_on.cur++, s_on.gcur = s_on.cur == 2 ? s_ou.my[s_on.which].kart : s_ou.my[s_on.which].ch2; /* on to the next slot */
    else s_on.grid = false, s_on.ask = OA_TEAM, s_on.ask_sel = 0; /* all picked: said so, and A is the way on */
}

static void onl_change_rule(int id, int dir) {
    int lp = s_ou.laps, tk = s_ou.tricks, jp = s_ou.jump, cc = s_ou.cc;
    onlui_ready(false);
    if (id == RI_LAPS) lp = (lp + 8 + dir) & 7;
    else if (id == RI_TRICKS) tk = s_ou.mode == ONL_TRICK ? (tk == 2 ? 1 : 2) : (tk + 3 + dir) % 3; /* Trick Style: tricks are on, wipeouts or not */
    else if (id == RI_JUMP) jp = (jp + 4 + dir) & 3;
    else if (id == RI_CC) cc = (cc + 4 + dir) & 3;
    if (id == RI_CPUS) onlui_set_cpus(!s_ou.cpus), rt_log("menu: online: cpus %d", !s_ou.cpus);
    else if (id == RI_CC) onlui_set_cc(cc);
    else if (id == RI_BTYPE) onlui_set_btype((s_ou.btype + ONL_BTYPES + dir) % ONL_BTYPES);
    else if (id == RI_RTYPE) {
        if (s_ou.cup) onlui_set_course(s_ou.course);
        else onlui_set_cup(s_on.cup);
        rt_log("menu: online: race type %s", s_ou.cup ? "single" : "cup");
    } else if (id == RI_COINS) onlui_set_ex(s_ou.ex ^ ONL_EX_COINS);
    else if (id == RI_DRAFT) onlui_set_ex((s_ou.ex & ~(3u << ONL_EX_DRAFT_AT)) | (((s_ou.ex >> ONL_EX_DRAFT_AT) + 4 + (uint32_t)dir) & 3) << ONL_EX_DRAFT_AT);
    else onlui_set_rules(lp, tk, jp);
}

/* the CHEATS card's menu: every one is the whole lobby's, every kart's, the computer's too */
enum { OC_SPECIAL, OC_SWEEPS, OC_SPEED, OC_LENGTH, OC_START, OC_KARTS, OC_OFF, OC_COUNT };
static const char *const OC_NAME[OC_COUNT] = {"SPECIAL ITEMS", "MINI-TURBO STAGES", "MINI-TURBO SPEED", "MINI-TURBO LENGTH", "PERFECT STARTS", "ANY KART", "TURN ALL OFF"};
static const char *onl_cheat_value(int row) {
    const uint32_t ex = s_ou.ex;
    switch (row) {
    case OC_SPECIAL: return ex & ONL_EX_SPECIAL ? "ANY FOR EVERYONE" : "NORMAL";
    case OC_SWEEPS: return MT_SWEEP_NAMES[2 - (int)((ex >> ONL_EX_SWEEPS_AT & 3) % 3)];
    case OC_SPEED: return MT_SPEEDS[(ex >> ONL_EX_SPEED_AT & 15) % MT_N_SPEEDS].name;
    case OC_LENGTH: return MT_LENGTHS[(ex >> ONL_EX_LENGTH_AT & 15) % MT_N_LENGTHS].name;
    case OC_START: return ex & ONL_EX_START ? "ON" : "OFF";
    case OC_KARTS: return ex & ONL_EX_ANYKART ? "ON" : "OFF";
    default: return "";
    }
}
static int onl_cheats_on(void) {
    int n = 0;
    for (int i = 0; i < OC_OFF; i++) n += strcmp(onl_cheat_value(i), "OFF") && strncmp(onl_cheat_value(i), "NORMAL", 6) && strcmp(onl_cheat_value(i), MT_SWEEP_NAMES[2]);
    return n;
}
static void onl_change_cheat(int row, int dir) {
    uint32_t ex = s_ou.ex;
    const int at = row == OC_SWEEPS ? ONL_EX_SWEEPS_AT : row == OC_SPEED ? ONL_EX_SPEED_AT : ONL_EX_LENGTH_AT;
    const uint32_t mask = row == OC_SWEEPS ? 3 : 15, count = row == OC_SWEEPS ? 3 : row == OC_SPEED ? MT_N_SPEEDS : MT_N_LENGTHS;
    if (row == OC_SPECIAL) ex ^= ONL_EX_SPECIAL;
    else if (row == OC_START) ex ^= ONL_EX_START;
    else if (row == OC_KARTS) ex ^= ONL_EX_ANYKART;
    else if (row == OC_OFF) ex &= ~ONL_EX_CHEATS;
    else ex = (ex & ~(mask << at)) | ((ex >> at & mask) + count + (uint32_t)dir) % count << at;
    onlui_ready(false);
    onlui_set_ex(ex);
    rt_log("menu: online: cheats %x", (unsigned)ex);
}

static int onl_found_count(void) { return s_ou.nfound < 6 ? s_ou.nfound : 6; }

/* ---- who plays on this console, and where they sit ----
 * A second controller presses A in the lobby and is asked: a kart of its own, or with the player before it. The PLAYERS row shows everyone here; A on one asks again. */
static int s_on_pad = -1; /* the controller that picked last on the DRIVERS page */
static int onl_kart_of(int pad) { /* the kart (0..my_nk-1) controller `pad` sits in */
    int k = 0;
    for (int p = 1; p <= pad; p++) k += !(s_ou.my_with >> p & 1);
    return k;
}
enum { OK_OWN = 256, OK_WITH, OK_OUT }; /* a row's meaning; below: a free seat's code (onlui_ride) */
#define ONL_ASK_MAX 40
static int onl_seat_rows(int pad, int *code, char (*name)[40]) {
    int n = 0;
    if (pad == 0) { /* alone here: a kart of its own or a seat on another console's */
        uint8_t c[ONL_ASK_MAX - 1];
        char nm[ONL_ASK_MAX - 1][OUI_NAME], up[OUI_NAME];
        code[n] = OK_OWN, snprintf(name[n++], sizeof name[0], "OWN KART");
        const int nf = onlui_free_seats(c, nm, ONL_ASK_MAX - 1);
        for (int i = 0; i < nf; i++) upper(up, sizeof up, nm[i]), code[n] = c[i], snprintf(name[n++], sizeof name[0], "WITH %s", up);
        return n;
    }
    code[n] = OK_OWN, snprintf(name[n++], sizeof name[0], "OWN KART");
    if (!(s_ou.my_with >> (pad - 1) & 1) && !(s_ou.my_shared >> onl_kart_of(pad - 1) & 1)) code[n] = OK_WITH, snprintf(name[n++], sizeof name[0], "WITH PLAYER %d", pad);
    if (pad == s_ou.my_pads - 1) code[n] = OK_OUT, snprintf(name[n++], sizeof name[0], "STOP PLAYING"); /* (the last one: the others keep their numbers) */
    return n;
}
static void onl_ask_seat(int pad) {
    int code[ONL_ASK_MAX];
    char name[ONL_ASK_MAX][40];
    if (pad && s_ou.riding) { onl_say("PLAYER 1 RIDES ELSEWHERE: TAKE A KART OF YOUR OWN FIRST"); return; }
    if (pad > s_ou.my_pads) { char v[40]; snprintf(v, sizeof v, "PLAYER %d JOINS FIRST", s_ou.my_pads + 1), onl_say(v); return; }
    if (!pad && s_ou.my_pads > 1) { onl_say("PLAYER 1 DRIVES: PICK PLAYER 2 TO CHANGE SEATS"); return; }
    if (!pad && !s_ou.riding && onl_seat_rows(0, code, name) < 2) { onl_say(s_ou.my_shared ? "YOUR KART IS FULL AND NO OTHER HAS A FREE SEAT" : "NO OTHER KART HAS A FREE SEAT"); return; }
    s_on.ask = OA_SEAT, s_on.ask_pad = pad, s_on.ask_sel = pad && pad < s_ou.my_pads && (s_ou.my_with >> pad & 1) ? 1 : 0;
    rt_log("menu: online: player %d is asked where to sit", pad + 1);
}
static void onl_ask_press(bool up, bool dn, bool lf, bool rt, bool a, bool b) {
    if (s_ou.state != OUI_LOBBY) { s_on.ask = OA_NONE; return; }
    if (s_on.ask == OA_TEAM) {
        if (lf || rt || up || dn) s_on.ask_sel ^= 1;
        else if (b || (a && s_on.ask_sel)) s_on.ask = OA_NONE, s_on.grid = true; /* still on the page, on what was picked last */
        else if (a) {
            s_on.ask = OA_NONE;
            for (int j = 1; j < s_ou.my_nk; j++) { /* another kart of this console still to pick for */
                const int i = (s_on.which + j) % s_ou.my_nk;
                if (!(s_ou.my_open[i] & ~(s_ou.my_shared >> i & 1 ? OUI_OPEN_PASSENGER : 0u))) continue;
                s_on.which = i, s_on.cur = 0, s_on.grid = true, s_on.gcur = s_ou.my[i].ch1;
                s_on_pad = s_mpl & 3; /* (player 1 may go on and pick for it, as after L R: not taken back to its own kart) */
                return;
            }
            int ids[OR_COUNT];
            const int n = onl_rail(ids);
            s_on.in = s_on.grid = false;
            for (int i = 0; i < n; i++) if (ids[i] == OR_READY) s_on.rail = i; /* the next thing to press */
            rt_log("menu: online: team confirmed");
        }
        return;
    }
    int code[ONL_ASK_MAX];
    char name[ONL_ASK_MAX][40];
    const int pad = s_on.ask_pad, n = onl_seat_rows(pad, code, name);
    if (pad > s_ou.my_pads || n < 1) { s_on.ask = OA_NONE; return; }
    if (s_on.ask_sel >= n) s_on.ask_sel = n - 1;
    if (b) s_on.ask = OA_NONE;
    else if (up) s_on.ask_sel = (s_on.ask_sel + n - 1) % n;
    else if (dn) s_on.ask_sel = (s_on.ask_sel + 1) % n;
    else if (a) {
        const int c = code[s_on.ask_sel], pads = pad < s_ou.my_pads ? s_ou.my_pads : pad + 1;
        unsigned with = s_ou.my_with;
        s_on.ask = OA_NONE;
        if (!pad) { if ((c != OK_OWN || s_ou.riding) && !onlui_ride(c == OK_OWN ? 0 : (uint8_t)c)) onl_say(c == OK_OWN ? "NO KART IS FREE" : "SOMEBODY ELSE TOOK THAT SEAT"); }
        else if (c == OK_OUT) onlui_seats(s_ou.my_pads - 1, with & ~(1u << pad));
        else onlui_seats(pads, c == OK_WITH ? (with | 1u << pad) & ~(2u << pad) : with & ~(1u << pad));
        onlui_get(&s_ou);
        if (s_on.which >= s_ou.my_nk) s_on.which = 0;
    }
}

/* one frame's presses on the screen; true: it closed */
static bool onl_press(uint64_t down, uint64_t held) {
    const bool up = down & (HidNpadButton_Up | HidNpadButton_StickLUp), dn = down & (HidNpadButton_Down | HidNpadButton_StickLDown);
    const bool lf = down & (HidNpadButton_Left | HidNpadButton_StickLLeft), rt = down & (HidNpadButton_Right | HidNpadButton_StickLRight);
    const bool a = down & HidNpadButton_A, b = down & HidNpadButton_B;
    if (up || dn || lf || rt) s_notice[0] = 0;

    if (s_on.scr == OS_CHOOSE) {
        if (lf) s_on.choose = 0;
        if (rt) s_on.choose = 1;
        if (b || (down & HidNpadButton_Minus)) return onl_menu_close(held), true;
        if (a && s_on.choose == 0) {
            if (!g_lan_on) onl_say("TURN ON LAN PLAY IN THE OPTIONS MENU, THEN RESTART");
            else return onlui_title_classic(), onl_menu_close(held), true;
        } else if (a && g_mod) onl_say("NOT WITH A MOD PACK: PICK NONE UNDER MODS");
        else if (a) s_on.scr = OS_PARTY, s_on.rail = 0, rt_log("menu: online: party chosen");
        return false;
    }

    int ids[OR_COUNT], n = onl_rail(ids);
    if (s_on.last != onl_group(s_ou.state)) { /* the session moved on: the cursor back to the rail's top */
        s_on.last = onl_group(s_ou.state);
        s_on.rail = 0, s_on.step = 0, s_on.in = s_on.grid = s_on.picker = s_on.cheats = s_on.leaving = false, s_on.ask = OA_NONE;
    }
    if (s_on.rail >= n) s_on.rail = n - 1;
    const int sec = ids[s_on.rail];

    if (onl_start_pending(held)) return true;
    if (s_on.ask) { onl_ask_press(up, dn, lf, rt, a, b); return false; }
    if (s_ou.state == OUI_LOBBY && !s_on.picker && !s_on.cheats) {
        if ((down & HidNpadButton_X) && !onl_full_page(sec)) onl_toggle_ready(); /* (X is the page's own there) */
        if ((down & HidNpadButton_Plus) && onl_try_start(held)) return true;
    }
    if (down & HidNpadButton_Minus) return onl_menu_close(held), true; /* (the lobby stays open) */

    if (s_on.cheats) {
        if (b) s_on.cheats = false;
        else if (up) s_on.ccur = (s_on.ccur + OC_COUNT - 1) % OC_COUNT;
        else if (dn) s_on.ccur = (s_on.ccur + 1) % OC_COUNT;
        else if (a || lf || rt) {
            if (!s_ou.host) onl_say("THE HOST PICKS THE RACE");
            else if (s_on.ccur != OC_OFF || a) onl_change_cheat(s_on.ccur, lf ? -1 : 1);
        }
        return false;
    }

    if (s_on.picker) {
        const int nt = onl_tracks(), nc = onlui_cup_count(), total = s_on.tab ? nc : nt;
        const bool l = lf || (down & HidNpadButton_L), r = rt || (down & HidNpadButton_R);
        if (b) s_on.picker = false, s_on.step = 0, s_on.cur = s_ou.mode;
        else if (!total) return false;
        else if (s_on.tab || s_ou.mode == ONL_BATTLE) { /* one list: the cups, the arenas */
            if (l || up) s_on.pcur = (s_on.pcur + total - 1) % total;
            else if (r || dn) s_on.pcur = (s_on.pcur + 1) % total;
        } else if (l) s_on.pcur = (s_on.pcur + total - 4) % total; /* tracks: left / right the cup, up / down its four */
        else if (r) s_on.pcur = (s_on.pcur + 4) % total;
        else if (up) s_on.pcur = (s_on.pcur & ~3) | ((s_on.pcur + 3) & 3);
        else if (dn) s_on.pcur = (s_on.pcur & ~3) | ((s_on.pcur + 1) & 3);
        if (a && total && !b) {
            const int code = s_ou.mode != ONL_RACE ? s_on.pcur : CT_STOCK(s_on.pcur);
            /* what is picked already, picked again on the way to the rules: nothing changes (no one is unready, a cup goes on) */
            if (s_on.tab ? s_ou.cup && s_on.pcur == onlui_cup_now() : !s_ou.cup && s_ou.course == code)
                rt_log("menu: online: %s %d kept", s_on.tab ? "cup" : "track", s_on.pcur);
            else {
                onlui_ready(false);
                if (s_on.tab) s_on.cup = s_on.pcur, onlui_set_cup(s_on.pcur), rt_log("menu: online: cup %d picked", s_on.pcur);
                else onlui_set_course(code), rt_log("menu: online: track %d picked", s_on.pcur);
            }
            s_on.picker = false, s_on.step = 2, s_on.cur = 0;
        }
        return false;
    }

    if (!s_on.in) { /* the rail */
        if (up) s_on.rail = (s_on.rail + n - 1) % n, s_on.leaving = s_on.ending = false;
        if (dn) s_on.rail = (s_on.rail + 1) % n, s_on.leaving = s_on.ending = false;
        const int to = ids[s_on.rail];
        /* (the rail only moves up and down: a page is entered by A, so right can't pull the player into it) */
        if (b) {
            if (s_ou.state == OUI_LOBBY || s_ou.state == OUI_JOINING) {
                if (s_on.leaving || s_ou.state == OUI_JOINING) onlui_leave(), s_on.leaving = false;
                else s_on.leaving = true, onl_say("PRESS B AGAIN TO LEAVE THE LOBBY");
            } else {
                if (s_ou.state == OUI_FINDING) onlui_stop();
                else if (s_ou.state == OUI_FAILED) onlui_leave();
                else return onl_menu_close(held), true;
            }
        }
        if (!a) return false;
        switch (to) {
        case OR_HOST: if (s_ou.state == OUI_FINDING) onlui_stop(); else if (s_ou.state == OUI_FAILED) onlui_leave(); onlui_host(); break;
        case OR_JOIN:
            if (s_ou.state == OUI_FAILED) onlui_leave();
            if (s_ou.state != OUI_FINDING) onlui_find();
            s_on.in = true, s_on.cur = 0; /* on to the list: A joins as soon as one shows */
            break;
        case OR_BACK:
            if (s_ou.state == OUI_FINDING) onlui_stop();
            else if (s_ou.state == OUI_FAILED) onlui_leave();
            return onl_menu_close(held), true;
        case OR_LOBBY: case OR_DRIVERS: case OR_RACE: onl_enter(to); break;
        case OR_READY: onl_toggle_ready(); break;
        case OR_START: return onl_try_start(held);
        case OR_LEAVE: onlui_leave(); break;
        }
        return false;
    }

    /* in a section */
    if (sec == OR_JOIN) {
        const int nf = onl_found_count() + (g_set.lan_peer[0] ? 1 : 0);
        if (s_on.cur >= nf && nf) s_on.cur = nf - 1; /* (a lobby went off the list) */
        if (b || lf) s_on.in = false;
        else if (!nf) return false;
        else if (up) s_on.cur = (s_on.cur + nf - 1) % nf;
        else if (dn) s_on.cur = (s_on.cur + 1) % nf;
        else if (a) {
            if (s_on.cur < onl_found_count()) onlui_join(s_on.cur);
            else if (!onlui_join_addr(g_set.lan_peer)) onl_say("LAN PEER IS NOT AN ADDRESS");
            s_on.in = false;
        }
    } else if (sec == OR_LOBBY) { /* the controllers on this console */
        const int nc = s_ou.my_pads + (s_ou.my_pads < 4 && !s_ou.riding); /* the ones who play, and the next free place */
        if (s_on.cur >= nc) s_on.cur = nc - 1;
        if (b || (lf && s_on.cur == 0)) s_on.in = false;
        else if (lf) s_on.cur--;
        else if (rt && s_on.cur + 1 < nc) s_on.cur++;
        else if (a) onl_ask_seat(s_on.cur);
    } else if (sec == OR_DRIVERS) {
        if (s_on.which >= s_ou.my_nk) s_on.which = 0;
        if ((down & (HidNpadButton_L | HidNpadButton_R)) && s_ou.my_nk > 1) {
            s_on.which = (s_on.which + 1) % s_ou.my_nk;
            s_on.cur = 0, s_on.grid = true, s_on.gcur = s_ou.my[s_on.which].ch1;
        } else if ((down & HidNpadButton_X) && (s_ou.riding || (s_ou.my_shared >> s_on.which & 1))) {
            onl_say("THE KART IS SHARED: SWAP SEATS IN THE RACE");
        } else if (down & HidNpadButton_X) { /* the two change seats */
            onlui_swap(s_on.which);
            onlui_get(&s_ou);
            const OuiPick pk = s_ou.my[s_on.which];
            if (s_on.grid && s_on.cur < 2) s_on.gcur = s_on.cur ? pk.ch2 : pk.ch1;
            s_notice[0] = 0;
            rt_log("menu: online: seats swapped (%d %d)", pk.ch1, pk.ch2);
        } else if (!s_on.grid) {
            if (b || (lf && s_on.cur == 0)) s_on.in = false;
            else if (lf) s_on.cur--;
            else if (rt && s_on.cur < 2) s_on.cur++;
            else if ((a || dn) && !onl_not_mine(s_on.cur)) {
                const OuiPick *pk = &s_ou.my[s_on.which];
                s_on.grid = true, s_on.gcur = s_on.cur == 2 ? pk->kart : s_on.cur == 1 ? pk->ch2 : pk->ch1;
            }
        } else {
            const int cols = s_on.cur == 2 ? ON_KART_COLS : ON_CHAR_COLS, total = s_on.cur == 2 ? LSV_KARTS : LSV_CHARS;
            if (b || (up && s_on.gcur < cols)) s_on.grid = false;
            else if (up) s_on.gcur -= cols;
            else if (dn && s_on.gcur + cols < total) s_on.gcur += cols;
            else if (lf && s_on.gcur > 0) s_on.gcur--;
            else if (rt && s_on.gcur + 1 < total) s_on.gcur++;
            else if (a) onl_pick_choice(s_on.gcur);
        }
    } else if (sec == OR_RACE) {
        if (!s_ou.host) s_on.step = 2;
        if (s_on.step == 0) { /* the mode */
            if (b) s_on.in = false;
            else if (lf && s_on.cur > 0) s_on.cur--;
            else if (rt && s_on.cur < ONL_MODES - 1) s_on.cur++;
            else if ((up || dn || (down & HidNpadButton_X)) && s_on.cur != ONL_BATTLE) s_on.tab ^= 1; /* one track or a cup */
            else if (a) {
                if (s_on.cur != s_ou.mode) onlui_ready(false), onlui_set_mode(s_on.cur), rt_log("menu: online: mode %d", s_on.cur);
                onlui_get(&s_ou); /* (the track page is that mode's) */
                onl_open_picker();
            }
        } else { /* the rules */
            int rows[RI_MAX];
            const int nr = onl_rules(rows);
            if (s_on.cur >= nr) s_on.cur = nr - 1;
            const int id = rows[s_on.cur];
            if (b) {
                if (s_ou.host) s_on.tab = s_ou.cup ? 1 : 0, onl_open_picker();
                else s_on.in = false;
            } else if (up) s_on.cur = (s_on.cur + nr - 1) % nr;
            else if (dn) s_on.cur = (s_on.cur + 1) % nr;
            else if (a && id == RI_CHEATS) s_on.cheats = true, s_on.ccur = 0; /* (anyone may look) */
            else if (a) s_on.in = false, s_on.step = 0;
            else if ((lf || rt) && id != RI_OK && id != RI_CHEATS) {
                if (!s_ou.host) onl_say("THE HOST PICKS THE RACE");
                else onl_change_rule(id, lf ? -1 : 1);
            }
        }
    }
    return false;
}

static bool onl_input(uint64_t down, uint64_t held);
/* A second (third, fourth) controller of this console picks its own kart's drivers and kart on the DRIVERS page: pad p is kart p.
 * Only the picking keys are its: the screen's own (L R, + -) stay with the player whose menu this is. */
static void onl_input_extra(int pad, uint64_t down) {
    const bool own = pad == (s_mpl & 3); /* the menu's own player: its keys go on through onl_input, only its kart is the pad's */
    if (!down || s_ou.state != OUI_LOBBY || s_on.scr == OS_CHOOSE || s_on.picker || s_on.cheats) return;
    if (s_on.ask) { /* anyone here may answer */
        if (!own) onl_input(down & ~(uint64_t)(HidNpadButton_L | HidNpadButton_R | HidNpadButton_Plus | HidNpadButton_Minus | HidNpadButton_X), 0);
        return;
    }
    int ids[OR_COUNT];
    const int n = onl_rail(ids), at = s_on.rail < n ? s_on.rail : n - 1;
    if (!onl_full_page(ids[at])) { /* the lobby: another controller joins, or asks for another seat */
        if (!own && (down & HidNpadButton_A)) onl_ask_seat(pad), onlui_sound(s_on.ask ? ONL_SE_OPEN : ONL_SE_NO);
        return;
    }
    if (ids[at] != OR_DRIVERS || pad >= s_ou.my_pads) return;
    const int mine = onl_kart_of(pad);
    if (own) { /* (L R pick the kart by hand: that is its choice from then on) */
        if (down & (HidNpadButton_L | HidNpadButton_R)) s_on_pad = pad;
        else if (s_on_pad != pad && s_ou.my_nk > 1 && s_on.which != mine) s_on_pad = pad, s_on.which = mine, s_on.cur = 0, s_on.grid = true, s_on.gcur = s_ou.my[mine].ch1;
        return;
    }
    down &= ~(uint64_t)(HidNpadButton_L | HidNpadButton_R | HidNpadButton_Plus | HidNpadButton_Minus | HidNpadButton_B);
    if (!down) return;
    s_on_pad = pad;
    if (s_on.which != mine) s_on.which = mine, s_on.cur = 0, s_on.grid = true, s_on.gcur = s_ou.my[mine].ch1;
    onl_input(down, down);
    rt_log("menu: online: pad %d picked for kart %d", pad, mine);
}
static bool onl_input(uint64_t down, uint64_t held) {
    if (!down) return onl_press(down, held);
    unsigned char before[sizeof s_on];
    memcpy(before, &s_on, sizeof s_on);
    const uint32_t said = s_said;
    const bool was_ready = s_ou.want_ready;
    const int scr = s_on.scr;
    const bool cheats = s_on.cheats, before_in = s_on.in;
    s_voiced = false;
    const int was_state = (int)s_ou.state, was_rail = s_on.rail, was_leaving = s_on.leaving;
    const bool closed = onl_press(down, held);
    if (down & (HidNpadButton_A | HidNpadButton_B | HidNpadButton_X | HidNpadButton_Plus | HidNpadButton_Minus)) /* (a freeze on leaving, 2026-12-14: say what each press did) */
        rt_log("menu: online: press %llx: state %d, screen %d, rail %d, leaving %d, in %d -> screen %d, closed %d, at title %d", (unsigned long long)down, was_state,
               scr, was_rail, was_leaving, (int)before_in, s_on.scr, (int)closed, (int)s_ou.at_title);
    const uint64_t dirs = HidNpadButton_Up | HidNpadButton_StickLUp | HidNpadButton_Down | HidNpadButton_StickLDown | HidNpadButton_Left |
                          HidNpadButton_StickLLeft | HidNpadButton_Right | HidNpadButton_StickLRight | HidNpadButton_L | HidNpadButton_R;
    if (s_said != said) onlui_sound(ONL_SE_NO);
    else if (s_voiced) {
    } else if (down & HidNpadButton_A) onlui_sound(closed ? ONL_SE_DECIDE : s_on.scr != scr ? ONL_SE_OPEN : ONL_SE_OK);
    else if (down & HidNpadButton_B) onlui_sound(closed || s_on.scr != scr ? ONL_SE_BACK : ONL_SE_BACK_SMALL);
    else if ((down & HidNpadButton_X) && s_ou.state == OUI_LOBBY && !s_on.in) onlui_sound(was_ready ? ONL_SE_BACK_SMALL : ONL_SE_DECIDE);
    else if (down & HidNpadButton_X) onlui_sound(ONL_SE_OK);
    else if ((down & HidNpadButton_Plus) && closed) onlui_sound(ONL_SE_DECIDE);
    else if (down & HidNpadButton_Minus) onlui_sound(ONL_SE_BACK_SMALL);
    else if ((down & dirs) && (cheats || memcmp(before, &s_on, sizeof s_on))) onlui_sound(ONL_SE_CURSOR);
    return closed;
}

/* ---- drawing ---- */
static float onl_k, onl_ox; /* the 1280 x 720 layout's scale and left edge */
static uint32_t s_onl_t;    /* this screen's own frame count: s_anim is set over by the other pages' clocks every frame */
#define OX(v) (onl_ox + (v) * onl_k)
#define OY(v) ((v) * onl_k)
#define OS(v) ((v) * onl_k)

static float s_pop_x, s_pop_y;
static uint32_t s_pop_t;
static void onl_box(float x, float y, float w, float h, float r, uint32_t c) { round_box(OX(x), OY(y), OS(w), OS(h), OS(r), c); }
static void onl_card(float x, float y, float w, float h, bool sel, bool on) {
    float p = 0;
    if (sel) {
        if (x != s_pop_x || y != s_pop_y) s_pop_x = x, s_pop_y = y, s_pop_t = s_anim;
        if (s_anim - s_pop_t < 10) p = 7.0f * sinf(3.14159265f * (float)(s_anim - s_pop_t + 1) / 11.0f);
    }
    if (on) { /* being chosen for (the grid's cursor is at work): a flashing outline and card, as the picked button (onl_nav) */
        const bool lit = sinf((float)s_anim * 0.12f) > 0;
        onl_box(x - 9, y - 9, w + 18, h + 18, 21, 0x0C1E66FFu);
        onl_box(x - 6, y - 6, w + 12, h + 12, 19, lit ? 0xFFFFFFFFu : 0xFFD838FFu);
        onl_box(x, y, w, h, 14, lit ? 0x3A70F0FFu : 0x2450C4FFu); /* (dark enough for the white names on it) */
        return;
    }
    tp_glass(OX(x - p), OY(y - p), OS(w + 2 * p), OS(h + 2 * p), onl_k, sel);
}
/* colour c, k of the way to colour to (alpha kept) */
static uint32_t onl_mix(uint32_t c, uint32_t to, float k) {
    uint32_t r = c & 0xFFu;
    for (int sh = 8; sh < 32; sh += 8) {
        const float a = (float)(c >> sh & 0xFFu), b = (float)(to >> sh & 0xFFu);
        r |= (uint32_t)(a + (b - a) * k + 0.5f) << sh;
    }
    return r;
}
#define ONL_BLUE 0x2C58D8FFu
/* a button of the left rail (its own look on the yellow strip: blue, or base for one that stands out): the picked one pops in and pulses in a
 * lighter shade of its colour, one entered goes dark. (Nothing may be painted over it after: that hid the pulse of READY, START and LEAVE.) */
static void onl_nav(float x, float y, float w, float h, bool sel, bool on, uint32_t base) {
    float p = 0;
    if (sel) {
        if (x != s_pop_x || y != s_pop_y) s_pop_x = x, s_pop_y = y, s_pop_t = s_anim;
        if (s_anim - s_pop_t < 10) p = 7.0f * sinf(3.14159265f * (float)(s_anim - s_pop_t + 1) / 11.0f);
    }
    const bool blue = base == ONL_BLUE, lit = sinf((float)s_anim * 0.12f) > 0;
    const uint32_t dark = blue ? 0x1A3AA0FFu : onl_mix(base, 0x000000FFu, 0.35f), rim = blue ? 0x0C1E66FFu : onl_mix(base, 0x000000FFu, 0.65f);
    const uint32_t fill = on ? dark : !sel ? base : blue ? (lit ? 0x5C94FFFFu : 0x3A70F0FFu) : onl_mix(base, 0xFFFFFFFFu, 0);
    const uint32_t shade = blue || on || !sel ? fill : lit ? onl_mix(base, 0xFFFFFFFFu, 0.16f) : dark; /* (not much lighter: the picked name is yellow) */
    round_box(OX(x - p - 3), OY(y - p - 3), OS(w + 2 * p + 6), OS(h + 2 * p + 6), OS(17), sel || on ? rim : dark);
    round_box(OX(x - p), OY(y - p), OS(w + 2 * p), OS(h + 2 * p), OS(14), shade);
}
static void onl_label(float cx, float y, float size, float maxw, bool hi, const char *s) {
    tp_text_c(OX(cx), OY(y), OS(size), OS(maxw), hi ? C_TITLE_T : TP_NAME_T, hi ? C_TITLE_B : TP_NAME_B, s);
}
static void onl_left(float x, float y, float size, float maxw, bool hi, const char *s) { /* from x on */
    float sz = OS(size);
    const float wd = mtext_w(s, sz);
    if (wd > OS(maxw)) sz *= OS(maxw) / wd;
    mtext(OX(x), OY(y), sz, hi ? C_TITLE_T : TP_NAME_T, hi ? C_TITLE_B : TP_NAME_B, s);
}

/* an arena's picture (the game's) */
static uint8_t *s_on_ms;
static uint32_t s_on_ms_n;
static CpPic s_on_arena[ONL_ARENAS];
static void onl_arena_pic(int code, float x, float y, float w, float h) {
    const int i = (code & 0x7fff) % ONL_ARENAS;
    if (!s_on_ms) s_on_ms = disc_file("SceneData/English/mapselect.arc", &s_on_ms_n);
    if (!s_on_arena[i].tried && s_on_ms) {
        char nm[32];
        uint32_t n;
        snprintf(nm, sizeof nm, "battlemapsnap%d.bti", i + 1);
        const uint8_t *bti = rarc_get(s_on_ms, s_on_ms_n, nm, &n);
        if (bti) s_on_arena[i] = cp_upload(bti, n);
        s_on_arena[i].tried = true;
    }
    if (s_on_arena[i].t) cp_pic_draw(&s_on_arena[i], OX(x), OY(y), OS(w), OS(h), 0xFFFFFFFFu);
    else onl_box(x, y, w, h, 8, 0x1A3A90FFu);
}

/* the race screen's pictures (MRAM.arc's race2d.arc): the drivers' special items */
enum { OA_FIRE, OA_GREENFIRE, OA_HEART, OA_EGG, OA_BIRDOEGG, OA_CHOMP, OA_GOLD, OA_GSHELL, OA_RSHELL, OA_BANANA, OA_BSHELL, OA_BOMB,
       OA_COUNT };
static const char *const OA_FILE[OA_COUNT] = {"item_fire_ball.bti", "item_fire_ball_luigi.bti", "item_heart.bti", "item_egg.bti",
    "item_egg_catherine.bti", "item_wanwan.bti", "item_goldenkinoko.bti", "item_kame_green_3.bti", "item_kame_red_3.bti",
    "item_big_banana.bti", "item_koopa.bti", "item_bomb_hei.bti"};
static CpPic s_on_art[OA_COUNT];
static bool onl_art(int i, float cx, float cy, float sz) {
    static uint8_t *mram;
    static uint32_t mram_n, race_n;
    static const uint8_t *race;
    static bool tried;
    if (i < 0 || i >= OA_COUNT) return false;
    if (!tried) {
        tried = true;
        mram = disc_file("MRAM.arc", &mram_n);
        race = mram ? rarc_get(mram, mram_n, "race2d.arc", &race_n) : NULL;
        rt_log("menu: online: race2d art %s", race ? "read" : "missing");
    }
    CpPic *p = &s_on_art[i];
    if (!p->tried && race) {
        uint32_t n;
        const uint8_t *bti = rarc_get(race, race_n, OA_FILE[i], &n);
        if (bti) *p = cp_upload(bti, n);
        p->tried = true;
        if (!p->t) rt_log("menu: online: art %s missing", OA_FILE[i]);
    }
    if (!p->t) return false;
    const float a = (float)p->w / (float)p->h, w = a >= 1 ? sz : sz * a, h = a >= 1 ? sz / a : sz;
    cp_pic_draw(p, OX(cx - w / 2), OY(cy - h / 2), OS(w), OS(h), 0xFFFFFFFFu);
    return true;
}
/* each driver's special item, in LSV_CHAR_NAMES' order (-1: any) */
static const struct { int art; const char *name; } ONL_SPECIAL[LSV_CHARS] = {
    {OA_FIRE, "RED FIRE"}, {OA_GREENFIRE, "GREEN FIRE"}, {OA_HEART, "HEART"}, {OA_HEART, "HEART"}, {OA_EGG, "YOSHI EGG"},
    {OA_BIRDOEGG, "BIRDO EGG"}, {OA_CHOMP, "CHAIN CHOMP"}, {OA_CHOMP, "CHAIN CHOMP"}, {OA_GOLD, "GOLDEN MUSHROOM"},
    {OA_GOLD, "GOLDEN MUSHROOM"}, {OA_GSHELL, "GREEN SHELLS"}, {OA_RSHELL, "RED SHELLS"}, {OA_BANANA, "GIANT BANANA"},
    {OA_BANANA, "GIANT BANANA"}, {OA_BSHELL, "BOWSER SHELL"}, {OA_BSHELL, "BOWSER SHELL"}, {OA_BOMB, "BOB-OMB"},
    {OA_BOMB, "BOB-OMB"}, {-1, "ANY SPECIAL"}, {-1, "ANY SPECIAL"}};

/* The kart selection's gauges: the game's own table (speed, acceleration, weight, 1..5, the karts in LSV_KART_NAMES' order), read
 * from the running game. NULL: another build of the game, no gauges shown. */
#define ONL_STATS_AT 0x8032E4B8u
static const uint8_t *onl_kart_stats(int kart) {
    static int state; /* 0 not looked, 1 there, -1 not */
    static const uint8_t *t;
    if (!state) {
        size_t avail;
        t = lsv_picture(ONL_STATS_AT, &avail);
        state = 1;
        for (int i = 0; i < 3 * LSV_KARTS; i++)
            if (t[i] < 1 || t[i] > 5) state = -1;
        rt_log("menu: online: kart gauges %s (red fire %d %d %d, koopa king %d %d %d)", state > 0 ? "read" : "missing", t[24], t[25], t[26], t[51], t[52], t[53]);
    }
    return state > 0 ? t + 3 * kart : NULL;
}

/* The chooser's icons: the mode page's own, CUSTOM CUP's trophy and SINGLE RACE's steering wheel, moving as they do there while
 * their card is lit (battle.c xr_icon): the wheel steers left and right (43 degrees, 96 frames), the trophy turns round its
 * upright axis (150 frames). The overlay draws upright quads only, so the wheel's angles are made as pictures once. */
#define ON_WHEEL_SHOTS 25
#define ON_WHEEL_SIZE 192
#define ON_WHEEL_TURN 0.75f
static struct { bool tried; GfxTex wheel[ON_WHEEL_SHOTS]; CpPic trophy; float t, wheel_a, cup_a; } s_oni;
static void onl_icons_load(void) {
    tp_pics(); /* (a menu.arc without the trophy: the trick results' gold one) */
    if (s_oni.tried) return;
    s_oni.tried = true;
    uint32_t n = 0, bn = 0;
    uint8_t *arc = disc_file("SceneData/English/menu.arc", &n);
    const uint8_t *bti = arc ? rarc_get(arc, n, "trophy1.bti", &bn) : NULL;
    if (bti) s_oni.trophy = cp_upload(bti, bn);
    int w = 0, h = 0;
    bti = arc ? rarc_get(arc, n, "sc_handle.bti", &bn) : NULL;
    uint8_t *src = bti ? decode_bti(bti, bn, &w, &h) : NULL, *out = src ? malloc(ON_WHEEL_SIZE * ON_WHEEL_SIZE * 4) : NULL;
    for (int f = 0; out && f < ON_WHEEL_SHOTS; f++) {
        const float a = ON_WHEEL_TURN * ((float)f / (float)(ON_WHEEL_SHOTS / 2) - 1.0f), cs = cosf(a), sn = sinf(a);
        for (int y = 0; y < ON_WHEEL_SIZE; y++)
            for (int x = 0; x < ON_WHEEL_SIZE; x++) {
                const float dx = ((float)x + 0.5f) / ON_WHEEL_SIZE - 0.5f, dy = ((float)y + 0.5f) / ON_WHEEL_SIZE - 0.5f;
                const float sx = (cs * dx + sn * dy + 0.5f) * (float)w - 0.5f, sy = (cs * dy - sn * dx + 0.5f) * (float)h - 0.5f;
                const int x0 = (int)floorf(sx), y0 = (int)floorf(sy);
                float acc[4] = {0};
                for (int j = 0; j < 4; j++) { /* bilinear, colour by alpha */
                    const int px = x0 + (j & 1), py = y0 + (j >> 1);
                    if (px < 0 || py < 0 || px >= w || py >= h) continue;
                    const float k = (j & 1 ? sx - (float)x0 : 1 - (sx - (float)x0)) * (j >> 1 ? sy - (float)y0 : 1 - (sy - (float)y0));
                    const uint8_t *s = src + 4 * (py * w + px);
                    for (int c = 0; c < 3; c++) acc[c] += k * (float)s[3] * (float)s[c];
                    acc[3] += k * (float)s[3];
                }
                uint8_t *o = out + 4 * (y * ON_WHEEL_SIZE + x);
                for (int c = 0; c < 3; c++) o[c] = acc[3] > 0 ? (uint8_t)(acc[c] / acc[3] + 0.5f) : 0;
                o[3] = (uint8_t)(acc[3] + 0.5f);
            }
        s_oni.wheel[f] = gfx_tex_upload(0, GFX_RGBA8, ON_WHEEL_SIZE, ON_WHEEL_SIZE, out);
    }
    rt_log("menu: online: icons: trophy %s, wheel %s", s_oni.trophy.t ? "read" : "missing", out ? "read" : "missing");
    free(out), free(src), free(arc);
}
/* card i's icon (0 the trophy, 1 the wheel) centred on cx, cy, sz a side */
static void onl_icon(int i, float cx, float cy, float sz, bool lit, uint32_t tint) {
    const float pi = 3.14159265f;
    if (!i) {
        float *a = &s_oni.cup_a;
        if (lit) *a = fmodf(*a + 2 * pi / 150.0f, 2 * pi);
        else *a -= (*a - pi * roundf(*a / pi)) * 0.2f; /* back to facing front (or its back: the same picture) */
        float k = fabsf(cosf(*a));
        if (k < 0.04f) k = 0.04f;
        tp_pic(s_oni.trophy.t ? s_oni.trophy.t : s_tp_tex[TP_TROPHY], OX(cx - sz * k / 2), OY(cy - sz / 2), OS(sz * k), OS(sz), onl_k, tint);
    } else {
        if (lit) s_oni.t += 1, s_oni.wheel_a = sinf(2 * pi * s_oni.t / 96.0f);
        else s_oni.t = 0, s_oni.wheel_a *= 0.8f;
        const int f = (int)lroundf((s_oni.wheel_a + 1) * (float)(ON_WHEEL_SHOTS / 2));
        tp_pic(s_oni.wheel[f < 0 ? 0 : f >= ON_WHEEL_SHOTS ? ON_WHEEL_SHOTS - 1 : f], OX(cx - sz / 2), OY(cy - sz / 2), OS(sz), OS(sz), onl_k, tint);
    }
}

/* the screen with its title in solid-edged letters (tp_screen's own have only the font's faint edge, soft at this size) */
static void onl_screen(int w, int h, const char *title) {
    tp_screen(w, h, onl_k, "");
    const float ts = 66 * onl_k, y = 37 * onl_k, max = (float)w - 80 * onl_k, r = 4.5f * onl_k, mid = (float)w / 2;
    for (int i = 0; i < 16; i++) {
        const float a = (float)i * 3.14159265f / 8;
        tp_text_c(mid + r * cosf(a), y + r * sinf(a), ts, max, 0x0A0E28FFu, 0x0A0E28FFu, title);
    }
    tp_text_c(mid, y, ts, max, TP_TITLE_T, TP_TITLE_B, title);
}
static void onl_draw_choose(void) {
    onl_icons_load();
    static const char *const NAME[2] = {SW_PC("WI-FI MODE", "LAN MODE"), "ONLINE PARTY"};
    static const char *const LINE[2][4] = {{"THE GAME'S OWN NETWORK MODE", "UP TO 8 CONSOLES", "THE GAME'S CHARACTER SELECT", "AND ITS COURSES"},
                                           {"THE FULL GAME TOGETHER", "CUPS, BATTLE, TRICK STYLE", "8 KARTS, UP TO 16 PLAYERS", "ONE LOBBY FOR EVERYTHING"}};
    for (int i = 0; i < 2; i++) {
        const float x = i ? 660 : 140;
        const bool sel = s_on.choose == i, off = i == 0 ? !g_lan_on : g_mod != 0;
        onl_card(x, 170, 480, 420, sel, false);
        onl_icon(i, x + 240, 278, 176, sel && !off, off ? 0x606060FFu : 0xFFFFFFFFu);
        onl_label(x + 240, 376, 48, 450, sel, NAME[i]);
        for (int l = 0; l < 4; l++) onl_label(x + 240, 440 + 34 * (float)l, 26, 440, false, LINE[i][l]);
        if (off) onl_label(x + 240, 180, 24, 420, true, i ? "NOT WITH A MOD PACK ON" : "LAN PLAY IS OFF IN OPTIONS");
    }
}

/* the karts' colours by grid place, P1 .. P8 */
static const uint32_t ONL_PCOL[OUI_MAX] = {0xE0A818FFu, 0x3070F0FFu, 0xE83830FFu, 0x30B048FFu, 0xF08020FFu, 0xA050D0FFu, 0x28B8C8FFu, 0xE860A0FFu};

/* the lobby as a starting grid: two columns of four places */
/* a place with nothing picked for it yet */
static void onl_unpicked(float cx, float cy, float d) {
    onl_box(cx - d / 2, cy - d / 2, d, d, d * 0.22f, 0x5C78C0FFu);
    onl_box(cx - d / 2 + 2, cy - d / 2 + 2, d - 4, d - 4, d * 0.2f, 0x101C4CFFu);
    onl_label(cx, cy - d * 0.3f, d * 0.6f, d, false, "?");
}
static void onl_draw_lobby(bool focus) {
    const OnlUi *u = &s_ou;
    for (int i = 0; i < OUI_MAX; i++) {
        const float x = 276 + 500 * (float)(i & 1), y = 140 + 120 * (float)(i / 2), w = 470;
        const OuiPlayer *p = i < u->nkarts || u->pl[i].cpu ? &u->pl[i] : NULL;
        if (!p) {
            onl_box(x, y + 8, w, 96, 14, 0x3C5498FFu);
            onl_box(x + 3, y + 11, w - 6, 90, 12, 0x0A1650FFu);
            onl_label(x + w / 2, y + 42, 30, w - 40, false, "OPEN SEAT");
            continue;
        }
        const uint32_t col = p->cpu ? 0x707888FFu : ONL_PCOL[i];
        if (p->me) onl_box(x - 7, y + 1, w + 14, 110, 20, sinf((float)s_anim * 0.12f) > 0 ? 0xFFF080FFu : 0xFFC020FFu);
        onl_box(x - 3, y + 5, w + 6, 102, 17, col);
        onl_box(x, y + 8, w, 96, 14, p->cpu ? 0x1C2242FFu : 0x0A1A58FFu);
        onl_box(x + 8, y + 16, 62, 80, 10, col);
        char num[4], nm[20], line[32];
        snprintf(num, sizeof num, "%d", i + 1);
        onl_label(x + 39, y + 34, 48, 56, false, num);
        upper(nm, sizeof nm, p->name);
        onl_left(x + 84, y + 26, 32, 110, p->me, nm);
        if (p->name2[0]) { /* two consoles: both names, and the points on the second line's end */
            char n2[20];
            upper(n2, sizeof n2, p->name2);
            if (u->cup && u->cup_done) snprintf(line, sizeof line, "+%.14s %u PTS", n2, (unsigned)u->cup_points[i]);
            else snprintf(line, sizeof line, "+ %s", n2);
        } else if (u->cup && u->cup_done) snprintf(line, sizeof line, "%u PTS", u->cup_points[i]);
        else if (p->cpu) line[0] = 0;
        else if (p->riders == 2) snprintf(line, sizeof line, "2 ABOARD");
        else if (p->me) snprintf(line, sizeof line, "YOU");
        else snprintf(line, sizeof line, "%u MS", p->ping_ms);
        onl_left(x + 84, y + 68, 20, 108, false, line);
        if (p->open & OUI_OPEN_DRIVER) onl_unpicked(x + 232, y + 56, 58);
        else ls_icon(false, p->ch1 % LSV_CHARS, OX(x + 232), OY(y + 56), OS(76), onl_k, 0xFFFFFFFFu);
        if (p->open & OUI_OPEN_PASSENGER) onl_unpicked(x + 302, y + 56, 58);
        else ls_icon(false, p->ch2 % LSV_CHARS, OX(x + 302), OY(y + 56), OS(76), onl_k, 0xFFFFFFFFu);
        if (p->open & OUI_OPEN_KART) onl_unpicked(x + 376, y + 56, 58);
        else ls_icon(true, p->kart % LSV_KARTS, OX(x + 384), OY(y + 56), OS(84), onl_k, 0xFFFFFFFFu);
        if (!p->cpu && p->ready) { /* the stamp */
            onl_box(x + w - 62, y - 1, 70, 46, 23, 0xFFFFFFFFu);
            onl_box(x + w - 58, y + 3, 62, 38, 19, 0x1C9C48FFu);
            onl_label(x + w - 27, y + 11, 26, 54, false, "OK!");
        }
    }
    char v[40];
    for (int p = 0; p < 4 && p <= u->my_pads && !(p && u->riding); p++) { /* who plays here, and the next free place */
        const float x = 276 + 244.6f * (float)p;
        const bool sel = focus && s_on.cur == p, in = p < u->my_pads;
        char pn[20], num[4];
        upper(pn, sizeof pn, u->partner);
        onl_card(x, 614, 236, 42, sel, false);
        onl_box(x + 5, 619, 44, 32, 8, in ? ONL_PCOL[p] : 0x3C5498FFu);
        snprintf(num, sizeof num, "P%d", p + 1);
        onl_label(x + 27, 624, 24, 40, false, num);
        if (!in) snprintf(v, sizeof v, "PRESS A TO JOIN");
        else if (!p && u->riding) snprintf(v, sizeof v, "WITH %s", pn);
        else if (u->my_with >> p & 1) snprintf(v, sizeof v, "WITH P%d", p);
        else if (u->my_shared >> onl_kart_of(p) & 1 && u->partner[0]) snprintf(v, sizeof v, "WITH %s", pn);
        else snprintf(v, sizeof v, "OWN KART");
        onl_label(x + 141, 624, 24, 172, sel, v);
    }
}

/* one seat of the kart: the driver, the special item. open: nobody is picked for it: empty, or (on: the grid's cursor is choosing) the one under the cursor */
static void onl_draw_seat(float x, const char *label, int ch, bool sel, bool on, bool special, bool open) {
    onl_card(x, 186, 300, 262, sel, on);
    onl_label(x + 150, 194, 26, 280, sel || on, label);
    if (open) {
        if (on) ls_icon(false, ch, OX(x + 150), OY(296), OS(144), onl_k, 0xFFFFFFFFu);
        else onl_unpicked(x + 150, 296, 104);
        onl_label(x + 150, 366, 44, 284, on, on ? LSV_CHAR_NAMES[ch] : "NOT PICKED");
        onl_box(x + 16, 414, 268, 28, 14, 0x163282FFu);
        onl_label(x + 150, 418, 20, 250, false, on ? "PRESS A TO PICK" : "CHOOSE A CHARACTER");
        return;
    }
    ls_icon(false, ch, OX(x + 150), OY(296), OS(144), onl_k, 0xFFFFFFFFu);
    onl_label(x + 150, 366, 44, 284, sel || on, LSV_CHAR_NAMES[ch]);
    onl_box(x + 16, 414, 268, 28, 14, 0x163282FFu);
    const bool pic = !special && onl_art(ONL_SPECIAL[ch].art, x + 40, 428, 44);
    onl_label(x + (pic ? 166 : 150), 418, 20, pic ? 220 : 250, false, special ? "ANY SPECIAL" : ONL_SPECIAL[ch].name);
}
static void onl_draw_drivers(void) {
    const OnlUi *u = &s_ou;
    const int which = s_on.which < u->my_nk ? s_on.which : 0;
    const OuiPick *pk = &u->my[which];
    const int slot = s_on.cur > 2 ? 2 : s_on.cur;
    for (int i = 0; i < u->my_nk && i < 4; i++) { /* this console's karts */
        char v[16];
        snprintf(v, sizeof v, "P%d KART", i + 1);
        onl_box(40 + 180 * (float)i - 3, 127, 170, 46, 23, i == which ? 0xFFFFFFFFu : 0x7C9CE8FFu);
        onl_box(40 + 180 * (float)i, 130, 164, 40, 20, i == which ? ONL_PCOL[i] : 0x0A1A58FFu);
        onl_label(122 + 180 * (float)i, 138, 26, 150, false, v);
    }
    /* the cards show what the grid's cursor is on, before it is picked */
    const int ch1 = (s_on.grid && slot == 0 ? s_on.gcur : pk->ch1) % LSV_CHARS, ch2 = (s_on.grid && slot == 1 ? s_on.gcur : pk->ch2) % LSV_CHARS;
    const int kart = (s_on.grid && slot == 2 ? s_on.gcur : pk->kart) % LSV_KARTS;
    const bool special = (u->ex & ONL_EX_SPECIAL) != 0;
    const unsigned open = u->my_open[which];
    const bool no1 = open & OUI_OPEN_DRIVER, no2 = open & OUI_OPEN_PASSENGER, nok = open & OUI_OPEN_KART, look = s_on.grid && slot == 2;
    onl_draw_seat(40, "DRIVER", ch1, !s_on.grid && slot == 0, s_on.grid && slot == 0, special, no1);
    onl_draw_seat(360, "PASSENGER", ch2, !s_on.grid && slot == 1, s_on.grid && slot == 1, special, no2);
    onl_card(680, 186, 560, 262, !s_on.grid && slot == 2, s_on.grid && slot == 2);
    onl_label(960, 194, 26, 500, slot == 2, "KART");
    const bool none = nok && !look; /* nothing to show stats of: the middle of the card */
    if (none) onl_unpicked(960, 308, 120), onl_label(960, 400, 38, 500, slot == 2, "NOT PICKED");
    else ls_icon(true, kart, OX(808), OY(308), OS(172), onl_k, 0xFFFFFFFFu), onl_label(808, 400, 38, 250, slot == 2, LSV_KART_NAMES[kart]);
    const uint8_t *st = none ? NULL : onl_kart_stats(kart);
    static const char *const STAT[3] = {"SPEED", "PICKUP", "WEIGHT"};
    for (int i = 0; st && i < 3; i++) {
        const float y = 252 + 54 * (float)i;
        onl_left(928, y, 26, 128, false, STAT[i]);
        for (int k = 0; k < 5; k++) onl_box(1068 + 32 * (float)k, y + 2, 26, 22, 5, k < st[i] ? 0xFFC828FFu : 0x283C78FFu);
    }
    if (slot < 2) { /* the drivers, the driver's and the passenger's marked */
        for (int i = 0; i < LSV_CHARS; i++) {
            const float x = 70 + 114 * (float)(i % ON_CHAR_COLS), y = 468 + 94 * (float)(i / ON_CHAR_COLS);
            const bool cur = s_on.grid && s_on.gcur == i, one = !no1 && i == pk->ch1, two = !no2 && i == pk->ch2;
            if (cur) onl_box(x - 10, y - 10, 122, 104, 17, sinf((float)s_anim * 0.12f) > 0 ? 0xFFFFFFFFu : 0xFFF080FFu);
            if (one || two) onl_box(x - 6, y - 6, 114, 96, 14, one ? ONL_PCOL[0] : ONL_PCOL[1]);
            onl_box(x, y, 102, 84, 10, 0x0A1A58FFu);
            ls_icon(false, i, OX(x + 51), OY(y + 42), OS(76), onl_k, 0xFFFFFFFFu);
            if (one || two) {
                onl_box(x - 8, y - 10, 38, 24, 8, one ? ONL_PCOL[0] : ONL_PCOL[1]);
                onl_label(x + 11, y - 8, 20, 34, false, one ? "1P" : "2P");
            }
        }
    } else { /* the karts: what these two cannot take is dim */
        LsvPlayer q = {0};
        int list[LSV_KARTS], nl;
        q.stage = 2, q.ch[0] = pk->ch1, q.ch[1] = pk->ch2;
        nl = lsv_choices(&q, (u->ex & ONL_EX_ANYKART) != 0, list);
        for (int i = 0; i < LSV_KARTS; i++) {
            const float x = 73 + 162 * (float)(i % ON_KART_COLS), y = 466 + 62 * (float)(i / ON_KART_COLS);
            bool may = false;
            for (int j = 0; j < nl; j++) may = may || list[j] == i;
            if (s_on.grid && s_on.gcur == i) onl_box(x - 6, y - 6, 168, 68, 15, sinf((float)s_anim * 0.12f) > 0 ? 0xFFFFFFFFu : 0xFFF080FFu);
            onl_box(x, y, 162 - 6, 56, 10, !nok && i == pk->kart ? ONL_PCOL[which] : may ? 0x22388CFFu : 0x0A1A58FFu);
            ls_icon(true, i, OX(x + 78), OY(y + 28), OS(58), onl_k, may ? 0xFFFFFFFFu : 0x6C7488FFu);
        }
    }
}

/* RACE SETUP's three steps across the top */
static void onl_draw_steps(int at) {
    static const char *const NAME[3] = {"1 MODE", "2 TRACK", "3 RULES"};
    for (int i = 0; i < 3; i++) {
        const float x = 420 + 160 * (float)i;
        onl_box(x - 3, 115, 146, 36, 18, i == at ? 0xFFFFFFFFu : 0x7C9CE8FFu);
        onl_box(x, 118, 140, 30, 15, i == at ? 0x2C58D8FFu : 0x0A1A58FFu);
        onl_label(x + 70, 122, 22, 128, i == at, NAME[i]);
    }
}
static void onl_cup_art(int i, float x, float y, float sz, float k);
/* A balloon of our own drawing: the disc's balloon is 40 pixels a side, far too small for a card. */
static uint32_t onl_balloon_at(float x, float y) { /* 0..255 across and down */
    const float dx = x - 128, dy = y - 98, e = dx * dx / (72.0f * 72.0f) + dy * dy / (86.0f * 86.0f);
    if (e <= 1) {
        const float k = fminf(sqrtf((x - 98) * (x - 98) + (y - 60) * (y - 60)) / 140.0f, 1);
        const float u = (x - 98) * 0.82f + (y - 62) * 0.57f, v = (y - 62) * 0.82f - (x - 98) * 0.57f;
        const float w = fminf(fmaxf((1.3f - (u * u / (15.0f * 15.0f) + v * v / (27.0f * 27.0f))) / 0.7f, 0), 1) * 0.92f;
        const float c[3] = {255 - 96 * k, 84 - 82 * k, 66 - 50 * k};
        return (uint32_t)(c[0] + (255 - c[0]) * w) << 24 | (uint32_t)(c[1] + (255 - c[1]) * w) << 16 | (uint32_t)(c[2] + (255 - c[2]) * w) << 8 | 0xFF;
    }
    const float wide = (y - 180) * 0.72f;
    if (y >= 182 && y <= 202 && fabsf(dx) <= wide) return 0xC41420FFu; /* the knot */
    if (dx * dx / (82.0f * 82.0f) + dy * dy / (96.0f * 96.0f) <= 1 || (y >= 180 && y <= 211 && fabsf(dx) <= wide + 10)) return 0x100C28FFu;
    if (y >= 202 && y <= 250) { /* the string */
        const float d = fabsf(x - (128 + 16 * sinf((y - 202) * 0.12f)));
        if (d < 4) return 0xC4C8D8FFu;
        if (d < 10) return 0x100C28FFu;
    }
    return 0;
}
static GfxTex onl_balloon_tex(void) {
    static GfxTex t;
    static bool tried;
    if (tried) return t;
    tried = true;
    uint8_t *px = malloc(256 * 256 * 4);
    if (!px) return t;
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            unsigned acc[3] = {0}, n = 0;
            for (int s = 0; s < 9; s++) { /* 3 x 3 samples a pixel: smooth edges */
                const uint32_t c = onl_balloon_at((float)x + ((float)(s % 3) + 0.5f) / 3, (float)y + ((float)(s / 3) + 0.5f) / 3);
                if (c) acc[0] += c >> 24, acc[1] += c >> 16 & 255, acc[2] += c >> 8 & 255, n++;
            }
            uint8_t *o = px + 4 * (y * 256 + x);
            for (int i = 0; i < 3; i++) o[i] = n ? (uint8_t)(acc[i] / n) : 0;
            o[3] = (uint8_t)(n * 255 / 9);
        }
    t = gfx_tex_upload(0, GFX_RGBA8, 256, 256, px);
    free(px);
    return t;
}
static void onl_draw_modes(void) {
    static const char *const MODE[3] = {"RACE", "TRICK STYLE", "BATTLE"}, *const SUB[3] = {"ONE TRACK OR A CUP", "SCORE WITH TRICKS", "BALLOONS SHINE BOMBS"};
    for (int i = 0; i < 3; i++) {
        const float x = 100 + 370 * (float)i;
        const bool sel = s_on.cur == i;
        const float sz = sel ? 216 : 190, at = 298;
        onl_card(x, 166, 340, 386, sel, false);
        if (i < 2) onl_cup_art(i ? 2 : 0, OX(x + 170 - sz / 2), OY(at - sz / 2), OS(sz), onl_k); /* the cup page's mushroom and star */
        else tp_pic(onl_balloon_tex(), OX(x + 170 - sz / 2), OY(at - sz / 2), OS(sz), OS(sz), onl_k, 0xFFFFFFFFu);
        onl_label(x + 170, 424, 52, 312, sel, MODE[i]);
        onl_label(x + 170, 498, 26, 312, false, SUB[i]);
    }
    /* one track or a cup: the next page shows only those */
    if (s_on.cur == ONL_BATTLE) {
        onl_box(490, 578, 300, 44, 22, 0x0A1A58FFu);
        onl_label(640, 588, 26, 280, false, "PICK AN ARENA");
        return;
    }
    for (int j = 0; j < 2; j++) {
        const float x = 398 + 244 * (float)j;
        const bool on = s_on.tab == j;
        onl_box(x - 3, 575, 246, 50, 25, on ? 0xFFFFFFFFu : 0x7C9CE8FFu);
        onl_box(x, 578, 240, 44, 22, on ? 0x2C58D8FFu : 0x0A1A58FFu);
        onl_label(x + 120, 588, 28, 220, on, j ? "CUP" : "SINGLE RACE");
    }
}

/* a chevron, pointing left (d -1) or right (d 1) */
static void onl_chevron(float x, float y, int d, uint32_t c) {
    line(OX(x - 6 * (float)d), OY(y - 9), OX(x + 6 * (float)d), OY(y), OS(5), c, c);
    line(OX(x + 6 * (float)d), OY(y), OX(x - 6 * (float)d), OY(y + 9), OS(5), c, c);
}
static void onl_draw_rules(void) {
    const OnlUi *u = &s_ou;
    static const char *const MODE[3] = {"RACE", "TRICK STYLE", "BATTLE"}, *const CC[4] = {"50CC", "100CC", "150CC", "MIRROR"},
                             *const D[4] = {"OFF", "WEAK", "MEDIUM", "STRONG"};
    int ids[RI_MAX];
    const int n = onl_rules(ids), cur = s_on.cur < n ? s_on.cur : n - 1;
    onl_card(250, 166, 780, 484, false, false);
    char sum[160];
    if (u->cup) snprintf(sum, sizeof sum, "%s   %s   %s %d OF 4", MODE[u->mode % 3], u->cup_name, u->cup_done >= 4 ? "DONE" : "RACE", u->cup_done >= 4 ? 4 : u->cup_done + 1);
    else snprintf(sum, sizeof sum, "%s   %s", MODE[u->mode % 3], onl_course_name(u->course));
    onl_label(640, 174, 26, 740, true, sum);
    for (int i = 0; i < n; i++) {
        const int id = ids[i];
        const bool sel = cur == i;
        if (id == RI_OK) {
            onl_nav(505, 594, 270, 44, sel, false, 0x1C9C48FFu); /* green, as READY */
            onl_label(640, 601, 36, 250, sel, "OK!");
            continue;
        }
        const float y = 208 + 42 * (float)i;
        const char *l = "", *v = "";
        char buf[24];
        switch (id) {
        case RI_BTYPE: l = "BATTLE TYPE", v = ONL_BTYPE_NAME[u->btype % ONL_BTYPES]; break;
        case RI_RTYPE: l = "RACE TYPE", v = u->cup ? "CUP" : "SINGLE RACE"; break;
        case RI_CC: l = "ENGINE", v = CC[u->cc & 3]; break;
        case RI_LAPS: l = "LAPS", snprintf(buf, sizeof buf, "%d", u->laps), v = u->laps ? buf : "NORMAL"; break;
        case RI_CPUS: l = "CPU PLAYERS", v = u->cpus ? "FILL" : "OFF"; break;
        case RI_COINS: l = "COINS", v = u->ex & ONL_EX_COINS ? "ON" : "OFF"; break;
        case RI_DRAFT: l = "DRAFTING", v = D[u->ex >> ONL_EX_DRAFT_AT & 3]; break;
        case RI_TRICKS: l = "TRICKS", v = u->tricks == 2 ? "WIPEOUTS" : u->tricks || u->mode == ONL_TRICK ? "ON" : "OFF"; break;
        case RI_JUMP: l = "HOP JUMP", v = JUMP_NAMES[u->jump & 3]; break;
        case RI_CHEATS: {
            const int on = onl_cheats_on();
            l = "CHEATS";
            if (on) snprintf(buf, sizeof buf, "%d ON", on), v = buf;
            else v = "OFF";
            break;
        }
        }
        if (sel) {
            onl_box(262, y, 756, 40, 12, 0x3A62DCFFu);
            arrow(OX(228), OY(y + 7), OS(22), OS(26), 0xFFF070FFu);
        }
        onl_left(300, y + 5, 32, 340, sel, l);
        onl_label(850, y + 5, 32, 210, sel, v);
        if (id != RI_CHEATS && u->host) {
            onl_chevron(722, y + 20, -1, sel ? 0xFFF070FFu : 0x5A74BEFFu);
            onl_chevron(978, y + 20, 1, sel ? 0xFFF070FFu : 0x5A74BEFFu);
        }
        if (i + 2 < n) rect(OX(290), OY(y + 41), OS(700), OS(2), 0x2C3E84FFu);
    }
}

/* the game's cup art (courseselect.arc), in the cups' order */
static CpPic s_on_cupart[4];
static void onl_cup_art(int i, float x, float y, float sz, float k) {
    static const char *const ART[4] = {"cuppictkinoko.bti", "cuppictflower.bti", "cuppictstar.bti", "cuppictspecial.bti"};
    CpPic *p = &s_on_cupart[i & 3];
    if (!p->tried && s_cs) {
        uint32_t n;
        const uint8_t *bti = rarc_get(s_cs, s_cs_n, ART[i & 3], &n);
        if (bti) *p = cp_upload(bti, n);
        p->tried = true;
        rt_log("menu: online: cup art %s %s", ART[i & 3], p->t ? "read" : "missing");
    }
    if (!p->t) { round_box(x, y, sz, sz, sz / 2, 0x1A3A90FFu); return; }
    const float a = (float)p->w / (float)p->h, w = a >= 1 ? sz : sz * a, h = a >= 1 ? sz / a : sz;
    cp_pic_draw(p, x + (sz - w) / 2, y + (sz - h) / 2, w, h, 0xFFFFFFFFu);
    (void)k;
}
static void onl_cup_pic(unsigned cup, unsigned j, float x, float y, float w, float h, float k, uint32_t tint) {
    const CpPic *p = cp_pic(cp_index(CT_STOCK(cup * 4 + j)));
    if (p) cp_pic_draw(p, x, y, w, h, tint);
    else round_box(x, y, w, h, 8 * k, 0x1A3A90FFu & (0xFFFFFF00u | (tint & 0xFF)));
}
static void onl_draw_picker(void) {
    const bool trick = s_ou.mode == ONL_TRICK;
    s_cp_budget = 2;
    if (s_ou.mode == ONL_BATTLE) { /* the arenas: the list in the cup page's panel, the picked one's picture beside it */
        const float px = 184, py = 166, pw = 912, ph = 474;
        round_box(OX(px - 5), OY(py - 5), OS(pw + 10), OS(ph + 10), OS(12), 0x2A1C08FFu);
        round_box(OX(px - 3), OY(py - 3), OS(pw + 6), OS(ph + 6), OS(10), 0xE0BC64FFu);
        round_box(OX(px - 1), OY(py - 1), OS(pw + 2), OS(ph + 2), OS(9), 0x3A2A10FFu);
        quad(OX(px), OY(py), OS(pw), OS(ph), 0xC04430FFu, 0x801C10FFu, SH_ROUND, 0, 0, (const float[4]){OS(8), 0, 0, 0});
        for (int i = 0; i < ONL_ARENAS; i++) {
            const float y = py + 12 + 76 * (float)i;
            if (s_on.pcur == i) {
                round_box(OX(px + 24), OY(y), OS(424), OS(64), OS(12), 0xFFFFFF00u | (uint32_t)((0.75f + 0.25f * sinf((float)s_anim * 0.12f)) * 90));
                arrow(OX(px + 6), OY(y + 16), OS(24), OS(32), 0xFFF070FFu);
            }
            onl_label(px + 236, y + 14, 38, 400, s_on.pcur == i, ONL_ARENA_NAME[i]);
        }
        round_box(OX(px + 468), OY(py + 95), OS(420), OS(284), OS(10), 0x3A2A10FFu);
        round_box(OX(px + 470), OY(py + 97), OS(416), OS(280), OS(8), 0xF4E4AEFFu);
        onl_arena_pic(s_on.pcur, px + 474, py + 101, 408, 272);
        return;
    }
    const int cup = (s_on.tab ? s_on.pcur : s_on.pcur >> 2) & 3;
    char name[20];
    int code[4];
    onlui_cup_info(cup, name, code);
    const TpCupPage d = {OX(640), (unsigned)cup, name,
                         {onl_course_name(code[0]), onl_course_name(code[1]), onl_course_name(code[2]), onl_course_name(code[3])},
                         s_on.tab ? -1 : s_on.pcur & 3, TP_PANEL[cup][0], TP_PANEL[cup][1], 314,
                         trick ? tp_trick_icon : onl_cup_art, trick ? tp_trick_pic : onl_cup_pic};
    if (trick) tp_pics();
    tp_cup_page(&d, onl_k);
}

static void onl_draw_cheats(void) {
    onl_card(160, 140, 960, 500, false, false);
    onl_label(640, 154, 34, 900, true, "CHEATS");
    onl_label(640, 196, 20, 900, false, "FOR EVERY KART, CPU PLAYERS TOO");
    for (int i = 0; i < OC_COUNT; i++) {
        const float y = 228 + 58 * (float)i;
        const bool sel = s_on.ccur == i;
        onl_card(280, y, 720, 50, sel, false);
        if (i == OC_OFF) onl_label(640, y + 11, 28, 680, sel, OC_NAME[i]);
        else onl_label(460, y + 11, 28, 320, sel, OC_NAME[i]), onl_label(820, y + 11, 28, 320, sel, onl_cheat_value(i));
    }
}

/* Over a race: the line about the session and "leave the race?", in the menus' own look (the game's font, its popup) */
static void onl_overlay(int w, int h, const char *banner, bool quit_ask, bool host, bool ends, int sel) {
    const float k = fminf((float)w / 1280.0f, (float)h / 720.0f);
    s_anim = ++s_onl_t;
    if (quit_ask) {
        static const char *const OPT[3] = {"KEEP RACING", "ONLY I LEAVE", "END FOR EVERYONE"}; /* (the last: the host's) */
        static const char *const END[2] = {"KEEP RACING", "END THE RACE"}; /* one person cannot race on: leaving ends it (2026-12-21: "quit to lobby" ended a race of two) */
        if (ends) cp_popup(w, h, k, "END THE RACE?", "EVERYONE GOES BACK TO THE LOBBY", 2, END, false, sel, 0);
        else cp_popup(w, h, k, "LEAVE THE RACE?", "THE RACE DOES NOT PAUSE", host ? 3 : 2, OPT, false, sel, 0);
    }
    if (banner) {
        const float size = 34 * k, bw = mtext_w(banner, size) + 64 * k, bh = 56 * k, x = ((float)w - bw) / 2, y = 16 * k;
        round_box(x - 4 * k, y - 4 * k, bw + 8 * k, bh + 8 * k, 20 * k, 0xFFFFFFFFu);
        round_box(x - 1 * k, y - 1 * k, bw + 2 * k, bh + 2 * k, 17 * k, 0x0A1440FFu);
        grad(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, 0x2A50D8FFu, 0x10287CFFu);
        tp_text_c((float)w / 2, y + (bh - size) / 2, size, bw - 24 * k, C_TITLE_T, C_TITLE_B, banner);
    }
}

/* the lobby's backdrop over the game while it goes back there */
static void onl_cover(int w, int h) {
    s_anim = ++s_onl_t;
    onl_k = fminf((float)w / 1280.0f, (float)h / 720.0f);
    onl_ox = ((float)w - 1280.0f * onl_k) / 2;
    onl_screen(w, h, "ONLINE PARTY");
    onl_label(640, 340, 44, 900, true, "BACK TO THE LOBBY...");
}

/* "A: SELECT     B: BACK": each part's keys as round buttons before its words (A green, B red, as the controller's) */
static float onl_hint_run(const char *s, float x, float y, float size, bool draw, bool hi) { /* hi: the words in the picked button's yellow */
    const float d = size * 1.2f, gap = size * 0.25f, between = size * 1.3f, x0 = x;
    while (*s) {
        const char *end = strstr(s, "     ");
        char part[96];
        snprintf(part, sizeof part, "%.*s", (int)(end ? (size_t)(end - s) : strlen(s)), s);
        char *words = strchr(part, ':');
        if (words) {
            *words = 0, words += 2;
            for (char *key = strtok(part, " "); key; key = strtok(NULL, " ")) {
                if (draw) {
                    const uint32_t c = !strcmp(key, "A") ? 0x1C9C48FFu : !strcmp(key, "B") ? 0xD83828FFu : 0x6C7490FFu;
                    round_box(x - 2 * onl_k, y - 2 * onl_k, d + 4 * onl_k, d + 4 * onl_k, d / 2 + 2 * onl_k, 0xFFFFFFFFu);
                    round_box(x, y, d, d, d / 2, c);
                    tp_text_c(x + d / 2, y + (d - size * 0.9f) / 2, size * 0.9f, d * 0.8f, 0xFFFFFFFFu, 0xFFFFFFFFu, key);
                }
                x += d + gap;
            }
        } else words = part;
        if (draw) mtext(x + gap, y + (d - size) / 2, size, hi ? C_TITLE_T : TP_NAME_T, hi ? C_TITLE_B : TP_NAME_B, words);
        x += gap + mtext_w(words, size);
        if (!end) break;
        s = end + 5, x += between;
    }
    return x - x0;
}
static void onl_hint(int w, const char *s, float lo) { /* lo: the left edge it may not pass (a button there) */
    float size = OS(26);
    const float max = (float)w - OS(30) - lo, wide = onl_hint_run(s, 0, 0, size, false, false);
    if (wide > max) size *= max / wide;
    onl_hint_run(s, fmaxf(((float)w - onl_hint_run(s, 0, 0, size, false, false)) / 2, lo), OY(668), size, true, false);
}
/* the checkered flag across the screen as a race starts (the menu has closed; the game fades to its loading under it) */
#define ONL_WIPE_FRAMES 36
static uint32_t s_wipe;
static bool s_wipe_was;
static bool onl_wipe_on(void) {
    const bool starting = onlui_starting();
    if (starting && !s_wipe_was) s_wipe = 1;
    s_wipe_was = starting;
    return s_wipe != 0;
}
static void onl_wipe(int w, int h) {
    const float W = (float)w, H = (float)h, cs = H / 12, x = -W + 2 * W * (float)s_wipe / ONL_WIPE_FRAMES;
    for (int r = 0; r < 12; r++)
        for (int i = 0; (float)i * cs < W; i++) {
            const float a = fmaxf(x + (float)i * cs, 0), b = fminf(x + (float)(i + 1) * cs, W);
            if (b > a) rect(a, (float)r * cs, b - a, cs, (r + i) & 1 ? 0xF4F4F4FFu : 0x14141CFFu);
        }
    if (++s_wipe > ONL_WIPE_FRAMES) s_wipe = 0;
}

static void onl_draw(int w, int h) {
    s_anim = ++s_onl_t;
    onl_k = fminf((float)w / 1280.0f, (float)h / 720.0f);
    onl_ox = ((float)w - 1280.0f * onl_k) / 2;
    cp_load_base();
    lsv_load_pictures();
    g_lsv.open = g_lsv.open ? g_lsv.open : 1;
    s_ls_budget = 6, s_cp_budget = 2;
    const bool picking = s_on.scr != OS_CHOOSE && s_on.picker;
    int rail_ids[OR_COUNT];
    const int rail_n = onl_rail(rail_ids), rail_at = s_on.rail < rail_n ? s_on.rail : rail_n - 1;
    const int sec = rail_ids[rail_at];
    const bool full = s_on.scr != OS_CHOOSE && onl_full_page(sec);
    onl_screen(w, h, s_on.scr == OS_CHOOSE ? "MULTIPLAYER"
                           : picking ? (s_ou.mode == ONL_BATTLE ? "SELECT ARENA" : s_on.tab ? "SELECT CUP" : "SELECT TRACK")
                           : full && sec == OR_DRIVERS ? "CHOOSE YOUR TEAM"
                           : full ? (s_on.step == 0 && s_ou.host ? "SELECT MODE" : "RULES")
                           : s_ou.state == OUI_LOBBY ? "STARTING GRID" : "ONLINE PARTY");
    { /* a kart coming into the lobby is heard */
        static int karts;
        const int now = s_ou.state == OUI_LOBBY ? s_ou.nkarts : 0;
        if (karts && now > karts) onlui_sound(ONL_SE_JOINED);
        karts = now;
    }
    /* a page's cards slide in from the right as it comes up */
    static uint32_t view, view_t;
    const uint32_t now_view = (uint32_t)s_on.scr << 16 | (uint32_t)onl_group(s_ou.state) << 12 | (full ? (uint32_t)sec << 4 | (uint32_t)s_on.step << 2 : 0u) |
                              (uint32_t)s_on.picker << 1 | (uint32_t)s_on.cheats;
    if (now_view != view) view = now_view, view_t = s_anim;
    const float in = fminf((float)(s_anim - view_t) / 10.0f, 1), slide = 110 * (1 - in) * (1 - in) * onl_k, home = onl_ox;
    const char *hint = "";
    bool leave_shown = false;
    if (s_on.scr == OS_CHOOSE) {
        onl_ox = home + slide;
        onl_draw_choose();
        onl_ox = home;
        hint = "A: SELECT     B: BACK";
    } else {
        const OnlUi *u = &s_ou;
        if (!picking && !full && !s_on.cheats) { /* the rail's strip: yellow from the header to the footer */
            rect(0, OY(114), OS(252) + onl_ox, (float)h - OY(114), 0xF4C41CFFu); /* (under the header's chequers, a gap to the cards) */
            rect(OX(252) - OS(6), OY(114), OS(6), (float)h - OY(114), 0xC8960CFFu);
        }
        for (int i = 0; i < rail_n && !picking && !full && !s_on.cheats; i++) { /* (a page of its own takes the whole screen) */
            const float y = 140 + 80 * (float)i;
            const bool here = i == rail_at, sel = here && !s_on.in;
            const char *name = OR_NAME[rail_ids[i]];
            if (rail_ids[i] == OR_READY) name = u->want_ready ? "READY!" : u->picked ? "READY UP" : "PICK DRIVERS";
            if (rail_ids[i] == OR_START) name = u->race_live ? "END RACE" : !u->cup || !u->cup_done ? "START" : u->cup_done < 4 ? "NEXT RACE" : "NEW CUP";
            if (rail_ids[i] == OR_LEAVE) { /* apart from the others: red, lower left on the hints' row, YOUR PLAYERS' size */
                onl_nav(21, 664, 210, 40, sel, here && s_on.in, 0xC82C28FFu);
                /* it carries its own B (one), so the row's hints do not say it; no B while B means something else */
                if (!s_on.in && (u->state == OUI_LOBBY || u->state == OUI_JOINING)) {
                    const float size = OS(24), bw = onl_hint_run("B: LEAVE", 0, 0, size, false, false);
                    onl_hint_run("B: LEAVE", OX(126) - bw / 2, OY(684) - size * 0.6f, size, true, here);
                } else onl_label(126, 672, 24, 192, here, name);
                leave_shown = true;
                continue;
            }
            onl_nav(21, y, 210, 62, sel, here && s_on.in, rail_ids[i] == OR_READY && u->want_ready ? 0x1C9C48FFu : rail_ids[i] == OR_START && u->can_start ? 0xC0641CFFu : ONL_BLUE);
            onl_label(126, y + 16, 30, 192, here, name);
        }
        onl_ox = home + slide;
        /* nobody for a while (searching 8 s, hosting 20 s): say what usually is in the way */
        static uint64_t quiet_since;
        const bool quiet = (u->state == OUI_FINDING && !u->nfound) || (u->state == OUI_LOBBY && u->host && u->count < 2);
        if (!quiet) quiet_since = 0;
        else if (!quiet_since) quiet_since = plat_now_ns();
        const bool alone = quiet_since && plat_now_ns() - quiet_since > (u->state == OUI_FINDING ? 8000000000ull : 20000000000ull);
        if (u->state == OUI_LOBBY && !full && !s_on.picker && !s_on.cheats && (u->race_live || u->reason[0])) /* why this console is back early */
            onl_label(761, 115, 22, 900, true, u->race_live ? "THE OTHERS ARE STILL RACING" : u->reason);
        else if (u->state == OUI_LOBBY && !full && !s_on.picker && !s_on.cheats && alone)
            onl_label(761, 115, 22, 900, false, SW_PC("NOBODY YET? CHECK THE SAME NETWORK AND VERSION", "NOBODY YET? ALLOW MKDD-NX IN WINDOWS FIREWALL"));
        if (s_on.picker) onl_draw_picker(), onl_draw_steps(1);
        else if (s_on.cheats) onl_draw_cheats();
        else if (u->state == OUI_LOBBY) {
            if (full && sec == OR_DRIVERS) onl_draw_drivers();
            else if (full && s_on.step == 0 && u->host) onl_draw_modes(), onl_draw_steps(0);
            else if (full) {
                onl_draw_rules();
                if (u->host) onl_draw_steps(2);
                else onl_label(640, 118, 24, 700, false, "THE HOST PICKS THE RACE");
            } else onl_draw_lobby(s_on.in && sec == OR_LOBBY);
        } else if (u->state == OUI_FINDING) {
            const int nf = onl_found_count() + (g_set.lan_peer[0] ? 1 : 0);
            if (!u->nfound) onl_label(782, 300, 36, 900, false, "LOOKING FOR LOBBIES ON THIS NETWORK...");
            if (!u->nfound && alone) onl_label(782, 356, 26, 900, false, SW_PC("CHECK THE SAME NETWORK, OR SET LAN PEER", "CHECK THE SAME NETWORK AND WINDOWS FIREWALL"));
            for (int i = 0; i < nf; i++) {
                const float y = 150 + 78 * (float)i;
                const bool sel = s_on.in && s_on.cur == i;
                char nm[64], v[32];
                if (i < onl_found_count()) {
                    const OuiFound *f = &u->found[i];
                    upper(nm, sizeof nm, f->name);
                    if (f->other) snprintf(v, sizeof v, "OTHER VERSION");
                    else snprintf(v, sizeof v, "%u / %u PLAYERS", f->players, f->max);
                } else snprintf(nm, sizeof nm, "LAN PEER"), snprintf(v, sizeof v, "%.30s", g_set.lan_peer);
                onl_card(320, y, 922, 66, sel, false);
                onl_label(540, y + 16, 34, 420, sel, nm);
                onl_label(1090, y + 20, 26, 280, false, v);
            }
        } else if (u->state == OUI_JOINING) onl_label(782, 330, 40, 900, true, "ASKING THE HOST...");
        else if (u->state == OUI_STARTING || u->state == OUI_RACING) onl_label(782, 330, 40, 900, true, "STARTING THE RACE...");
        else if (u->state == OUI_FAILED) onl_label(782, 330, 34, 900, true, u->reason[0] ? u->reason : "FAILED");
        else {
            onl_label(782, 260, 40, 900, true, "PLAY TOGETHER ON THIS NETWORK");
            onl_label(782, 330, 28, 900, false, "ONE CONSOLE HOSTS, THE OTHERS JOIN");
            onl_label(782, 370, 28, 900, false, "UP TO 8 KARTS AND 16 PLAYERS, TWO CAN SHARE A KART");
        }
        onl_ox = home;
        hint = s_on.picker ? "A: CHOOSE     B: BACK"
               : s_on.cheats ? "A: CHANGE     B: BACK"
               : u->state == OUI_JOINING ? "A: SELECT" /* (B: on the LEAVE button) */
               : u->state != OUI_LOBBY ? "A: SELECT     B: BACK"
               : full && sec == OR_DRIVERS ? (u->my_nk > 1 ? "A: PICK     X: SWAP SEATS     L R: NEXT KART     B: BACK"
                                                 : u->riding || u->my_shared ? "A: PICK     B: BACK" : "A: PICK     X: SWAP SEATS     B: BACK")
               : full && u->host && s_on.step == 0 ? (s_on.cur == ONL_BATTLE ? "A: NEXT     B: BACK TO LOBBY" : "A: NEXT     X: SINGLE OR CUP     B: BACK TO LOBBY")
               : full ? (u->host ? "A: DONE     B: BACK" : "B: BACK")
               : s_on.in ? "A: CHANGE     B: BACK     X: READY"
                         : u->host ? "A: OPEN     X: READY     +: START" : "A: OPEN     X: READY";
    }
    if (s_ou.state == OUI_LOBBY && s_on.scr != OS_CHOOSE && !full && !s_on.picker && !s_on.cheats && !s_notice[0] && !s_on.in && s_ou.host) { /* the row's right end */
        char addr[64];
        snprintf(addr, sizeof addr, "HOSTING AT %s", s_ou.addr);
        onl_label(1090, 672, 20, 310, false, addr);
    }
    if (s_on.ask) {
        const float home_ox = onl_ox;
        const char *opt[ONL_ASK_MAX];
        if (s_on.ask == OA_TEAM) {
            const int i = s_on.which < s_ou.my_nk ? s_on.which : 0;
            const OuiPick *pk = &s_ou.my[i];
            char sub[80];
            if (s_ou.riding) snprintf(sub, sizeof sub, "%s", LSV_CHAR_NAMES[pk->ch2 % LSV_CHARS]);
            else if (s_ou.my_open[i] & OUI_OPEN_PASSENGER) snprintf(sub, sizeof sub, "%s IN THE %s", LSV_CHAR_NAMES[pk->ch1 % LSV_CHARS], LSV_KART_NAMES[pk->kart % LSV_KARTS]);
            else snprintf(sub, sizeof sub, "%s + %s IN THE %s", LSV_CHAR_NAMES[pk->ch1 % LSV_CHARS], LSV_CHAR_NAMES[pk->ch2 % LSV_CHARS], LSV_KART_NAMES[pk->kart % LSV_KARTS]);
            opt[0] = "CONFIRM", opt[1] = "CANCEL";
            cp_popup(w, h, onl_k, "CONFIRM YOUR TEAM?", sub, 2, opt, true, s_on.ask_sel, 0);
        } else {
            int code[ONL_ASK_MAX];
            char name[ONL_ASK_MAX][40], title[24];
            const int n = onl_seat_rows(s_on.ask_pad, code, name), sel = s_on.ask_sel < n ? s_on.ask_sel : n - 1, first = sel > 4 ? sel - 4 : 0;
            for (int i = 0; i < n; i++) opt[i] = name[i];
            snprintf(title, sizeof title, "PLAYER %d", s_on.ask_pad + 1);
            cp_popup(w, h, onl_k, title, "WHERE DO YOU SIT?", n - first < 5 ? n - first : 5, opt + first, false, sel - first, 0); /* (five at a time) */
        }
        onl_ox = home_ox;
        hint = s_on.ask == OA_TEAM ? "A: CONFIRM     B: CANCEL" : "A: SELECT     B: CANCEL";
    }
    if (s_notice[0]) tp_text_c((float)w / 2, OY(668), OS(28), (float)w - OS(leave_shown ? 560 : 60), C_TITLE_T, C_TITLE_B, s_notice);
    else onl_hint(w, hint, leave_shown ? OX(296) : OS(30));
}
#undef OX
#undef OY
#undef OS
