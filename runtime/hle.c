/* Function-level high-level emulation (C port of gc-runtime's hle.rs).
 *
 * Every generated function checks core_hooked() on entry; functions listed in sheets/hle.csv
 * are routed to rt_hle(). Handlers are bound once at boot by the function's name, can run the
 * original recompiled body with ctx_call_orig, and set r3 as the return value. Returning false
 * falls through to the original code.
 *
 * The Rust version's stream / ARQ / heap diagnostics (they only log, then run the original)
 * are left out: their hooks fall through to the original code here. */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "lansel_view.h"
#include "gx.h"
#include "rt.h"
#include "items.h"
#include "native.h"
#include "table.h"
#include "charpack.h"

uint64_t g_dvd_reads;
uint32_t g_language;

/* KartLocale (GM4E01, r13 = 0x803D1420): System::init's first call, localize, sets the language at
 * r13-0x68e0 from the region the disc was made for (US: 0, English); DVDInit comes right after, so
 * that is where g_language replaces it. The other locale flags stay the US game's (LAN play checks
 * one of them). Only when getLanguage still reads that address: a mod's code may move it. */
#define LANG_ADDR 0x803CAB40u
#define LANG_GET 0x80139410u /* KartLocale::getLanguage: lwz r3,-0x68e0(r13); blr */
/* The Japanese language's kartfont.bfn (the font of the game's own texts in layouts: the pause
 * boxes' names...). The USA game keeps a one-byte font in the archive in its DOL's data (GM4E01
 * 0x802d8b20, mounted by ResMgr::create); the Japanese texts need the Japanese DOL's Shift-JIS one,
 * which MKDD-Tools copies to mods/lang/Japanese/kartfont.bfn. It goes into MEM1 above the game's
 * 24 MiB, and the archive's entry for kartfont.bfn is pointed at it (offset from the archive's
 * file data, a 32-bit field). Only when the archive is the one expected. */
#define DOL_ARC 0x802d8b20u
static void language_font(void) {
    const char *dir = disc_overlay_language_dir();
    if (!dir) return;
    char path[512];
    snprintf(path, sizeof path, "%s/kartfont.bfn", dir);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    uint8_t *b = NULL;
    long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (n >= 0x20 && n < (4 << 20) && fseek(f, 0, SEEK_SET) == 0 && (b = malloc((size_t)n)) && fread(b, 1, (size_t)n, f) != (size_t)n)
        free(b), b = NULL;
    fclose(f);
    if (!b) { rt_log("lang: %s unreadable", path); return; }
    if (memcmp(b, "FONTbfn1", 8) || get_be(b + 8, 4) != (uint32_t)n) { rt_log("lang: %s is not a font", path); free(b); return; }
    uint32_t a = DOL_ARC, info = a + 0x20;
    uint32_t data = info + (uint32_t)m_read_be(a + 0x0C, 4), asize = (uint32_t)m_read_be(a + 4, 4);
    uint32_t nent = (uint32_t)m_read_be(info + 0x08, 4), ent = info + (uint32_t)m_read_be(info + 0x0C, 4);
    uint32_t strs = info + (uint32_t)m_read_be(info + 0x14, 4), strsz = (uint32_t)m_read_be(info + 0x10, 4);
    uint32_t hit = 0;
    if (m_read_be(a, 4) == 0x52415243u && asize > 0x40 && asize < (1u << 20) && nent < 4096 && strsz < 0x10000)
        for (uint32_t i = 0; i < nent && !hit; i++) {
            uint32_t e = ent + i * 0x14, no = (uint32_t)m_read_be(e + 6, 2);
            if (m_read_be(e + 4, 2) >> 8 & 2 || no + 13 > strsz) continue; /* directories */
            char nm[13];
            for (int k = 0; k < 13; k++) nm[k] = (char)m_read_be(strs + no + k, 1);
            if (!memcmp(nm, "kartfont.bfn", 13) && m_read_be(data + (uint32_t)m_read_be(e + 8, 4), 8) == 0x464F4E5462666E31ull) hit = e;
        }
    uint32_t dst = hit ? charpack_reserve((uint32_t)n) : 0;
    if (dst) {
        m_load(dst, b, (size_t)n);
        m_write_be(hit + 8, 4, dst - data);
        m_write_be(hit + 12, 4, (uint32_t)n);
    }
    rt_log(dst ? "lang: the language's kartfont.bfn (%ld bytes) replaces the game's" : "lang: kartfont.bfn (%ld bytes) not used: %s",
           n, hit ? "no memory left" : "this game's DOL has no known font archive");
    free(b);
}

/* The game's own texts kept in its DOL's archive (DOL_ARC: message/english/secret.bmg, the windows
 * that show what a cup unlocked; card.bmg, yesno.bmg, lan.bmg...). The game reads
 * message/<language>/, and the USA DOL only has english/: with another language those windows were
 * empty. MKDD-Tools copies the PAL/Japanese DOL's files to mods/lang/<Language>/Message/; here the
 * english folder is renamed to the language (its name added in the string table's spare bytes) and
 * each file the language has is pointed at its copy in MEM1 above the game's 24 MiB. Files it lacks
 * stay English. Only when the archive is the one expected. */
static uint16_t arc_hash(const char *s) {
    uint16_t h = 0;
    for (; *s; s++) h = (uint16_t)(h * 3 + (uint8_t)*s);
    return h;
}

/* the archive's name at string table offset o is nm */
static bool arc_name_is(uint32_t strs, uint32_t strsz, uint32_t o, const char *nm) {
    for (size_t k = 0;; k++) {
        if (o + k >= strsz) return false;
        char c = (char)m_read_be(strs + o + (uint32_t)k, 1);
        if (c != nm[k]) return false;
        if (!c) return true;
    }
}

static void language_messages(const char *lang) {
    const char *dir = disc_overlay_language_dir();
    if (!dir || !lang) return;
    uint32_t a = DOL_ARC, info = a + 0x20;
    if (m_read_be(a, 4) != 0x52415243u) return;
    uint32_t data = info + (uint32_t)m_read_be(a + 0x0C, 4);
    uint32_t nnode = (uint32_t)m_read_be(info, 4), node = info + (uint32_t)m_read_be(info + 4, 4);
    uint32_t nent = (uint32_t)m_read_be(info + 0x08, 4), ent = info + (uint32_t)m_read_be(info + 0x0C, 4);
    uint32_t strs = info + (uint32_t)m_read_be(info + 0x14, 4), strsz = (uint32_t)m_read_be(info + 0x10, 4);
    if (nnode > 64 || nent > 4096 || strsz > 0x10000) return;
    char low[16];
    size_t ln = strlen(lang);
    if (ln >= sizeof low) return;
    for (size_t k = 0; k <= ln; k++) low[k] = (char)tolower((unsigned char)lang[k]);
    uint32_t eng = 0, eng_entry = 0;
    for (uint32_t i = 0; i < nnode && !eng; i++)
        if (arc_name_is(strs, strsz, (uint32_t)m_read_be(node + i * 16 + 4, 4), "english")) eng = node + i * 16;
    for (uint32_t i = 0; i < nent && eng && !eng_entry; i++) {
        uint32_t e = ent + i * 0x14;
        if (m_read_be(e + 4, 2) >> 8 & 2 && m_read_be(e + 8, 4) != 0xFFFFFFFFu &&
            arc_name_is(strs, strsz, (uint32_t)m_read_be(e + 6, 2), "english") && m_read_be(e + 8, 4) == (eng - node) / 16)
            eng_entry = e;
    }
    /* the spare bytes: after the last name (the table ends in zeros) */
    uint32_t end = strsz;
    while (end > 0 && m_read_be(strs + end - 1, 1) == 0) end--;
    uint32_t at = end + 1;
    if (!eng || !eng_entry || at + ln + 1 > strsz || at > 0xFFFF) {
        rt_log("lang: the game's message archive is not the one expected: its texts stay English");
        return;
    }
    unsigned n_files = 0;
    uint32_t count = (uint32_t)m_read_be(eng + 10, 2), first = (uint32_t)m_read_be(eng + 12, 4);
    for (uint32_t i = first; i < first + count && i < nent; i++) {
        uint32_t e = ent + i * 0x14;
        if (m_read_be(e + 4, 2) >> 8 & 2) continue; /* . and .. */
        char nm[32];
        uint32_t no = (uint32_t)m_read_be(e + 6, 2);
        size_t k = 0;
        for (; k < sizeof nm - 1 && no + k < strsz && (nm[k] = (char)m_read_be(strs + no + k, 1)); k++) {}
        nm[k] = 0;
        char path[600];
        snprintf(path, sizeof path, "%s/Message/%s", dir, nm);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        uint8_t *b = NULL;
        long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
        if (n >= 0x20 && n < (1 << 20) && fseek(f, 0, SEEK_SET) == 0 && (b = malloc((size_t)n)) && fread(b, 1, (size_t)n, f) != (size_t)n)
            free(b), b = NULL;
        fclose(f);
        if (!b || memcmp(b, "MESGbmg1", 8) && memcmp(b, "MGCLbmc1", 8)) { rt_log("lang: %s is not a message file", path); free(b); continue; }
        uint32_t dst = charpack_reserve((uint32_t)n);
        if (dst) {
            m_load(dst, b, (size_t)n);
            m_write_be(e + 8, 4, dst - data);
            m_write_be(e + 12, 4, (uint32_t)n);
            n_files++;
        }
        free(b);
    }
    if (!n_files) { rt_log("lang: no message files in %s/Message: unlock and Memory Card windows will be empty", dir); return; }
    for (size_t k = 0; k <= ln; k++) m_write_be(strs + at + (uint32_t)k, 1, (uint8_t)low[k]);
    uint16_t h = arc_hash(low);
    m_write_be(eng + 4, 4, at), m_write_be(eng + 8, 2, h);
    m_write_be(eng_entry + 6, 2, at), m_write_be(eng_entry + 2, 2, h);
    rt_log("lang: %u message files (the unlock windows, Memory Card messages...) in %s", n_files, lang);
}

static void language_apply(void) {
    static bool said;
    /* the game's numbering (its name table at GM4E01 0x8033cde0): 0 English, 1 French, 2 German,
     * 3 Italian, 4 Japanese, 5 Spanish. g_language is the menu's (LANG_NAMES: 4 Spanish, 5 Japanese);
     * each needs its files in the table (the USA disc has none: white menus). */
    static const uint32_t GAME_LANG[6] = {0, 1, 2, 3, 5, 4};
    if (!g_language || g_language >= sizeof GAME_LANG / sizeof GAME_LANG[0]) return;
    uint32_t v = GAME_LANG[g_language];
    bool known = m_read_be(LANG_GET, 4) == 0x806D9720u && m_read_be(LANG_GET + 4, 4) == 0x4E800020u;
    if (known) m_write_be(LANG_ADDR, 4, v);
    static const char *const NAME[6] = {"English", "French", "German", "Italian", "Japanese", "Spanish"};
    if (known && !said) language_font(), language_messages(v < 6 ? NAME[v] : NULL);
    if (!said) rt_log(known ? "lang: the game's language set to %u" : "lang: this game's code has no known language setting: %u not set", v);
    said = true;
}

enum {
    H_NONE,
    H_DISABLE, H_ENABLE, H_RESTORE, H_MTMSR,
    H_MTX_COPY, H_MTX_CONCAT, H_MTX_MULTVEC, H_VEC_CROSS, H_VEC_MAG, H_MTX_INVERSE,
    H_CREATE_THREAD, H_RESUME, H_SUSPEND, H_SLEEP, H_WAKEUP, H_YIELD, H_RESCHEDULE, H_EXIT, H_CANCEL,
    H_SELECT_THREAD,
    H_SET_ALARM, H_SET_PERIODIC_ALARM, H_CANCEL_ALARM,
    H_DVD_INIT, H_DVD_READ_ABS, H_DVD_READ_DISK_ID, H_DVD_INQUIRY, H_DVD_CANCEL_ASYNC, H_DVD_ZERO, H_DVD_CHECK,
    H_DVD_BLOCK_STATUS,
    H_PAD_ONE, H_PAD_NOP, H_PAD_ZERO, H_PAD_READ, H_PAD_MOTOR, H_SI_PROBE,
    H_GX_FIFO_LINK,
    H_AUDIO_NOP, H_DSP_BOOT, H_DSP_SEND, H_DSP_RUNNING_CHECK,
    H_HID2,
    H_THP_DECODE, H_OS_REPORT, H_OS_PANIC, H_RESET_IGNORED, H_PPC_HALT,
    H_SYS_FETCH, H_SYS_STORE, H_CARD, H_GX_DRAW_DONE, H_SET_PRIORITY,
    H_MT_CHECK, H_MT_RELEASE, H_MT_DASH, H_JUMP, H_ETH, H_CAR_PAIRS,
};

static const struct { const char *name; int id; } BIND[] = {
    {"OSDisableInterrupts", H_DISABLE}, {"OSEnableInterrupts", H_ENABLE}, {"OSRestoreInterrupts", H_RESTORE},
    {"PPCMtmsr", H_MTMSR},
    {"PSMTXCopy", H_MTX_COPY}, {"PSMTXConcat", H_MTX_CONCAT}, {"PSMTXMultVec", H_MTX_MULTVEC},
    {"PSVECCrossProduct", H_VEC_CROSS}, {"PSVECMag", H_VEC_MAG}, {"PSMTXInverse", H_MTX_INVERSE},
    {"OSCreateThread", H_CREATE_THREAD}, {"OSResumeThread", H_RESUME}, {"OSSuspendThread", H_SUSPEND},
    {"OSSleepThread", H_SLEEP}, {"OSWakeupThread", H_WAKEUP}, {"OSYieldThread", H_YIELD},
    {"__OSReschedule", H_RESCHEDULE}, {"OSExitThread", H_EXIT}, {"OSCancelThread", H_CANCEL},
    {"SetEffectivePriority", H_SET_PRIORITY},
    {"SelectThread", H_SELECT_THREAD}, {"OSLoadContext", H_SELECT_THREAD},
    {"OSSetAlarm", H_SET_ALARM}, {"OSSetPeriodicAlarm", H_SET_PERIODIC_ALARM}, {"OSCancelAlarm", H_CANCEL_ALARM},
    {"DVDInit", H_DVD_INIT}, {"DVDReadAbsAsyncPrio", H_DVD_READ_ABS}, {"DVDReadDiskID", H_DVD_READ_DISK_ID},
    {"DVDInquiryAsync", H_DVD_INQUIRY}, {"DVDCancelAsync", H_DVD_CANCEL_ASYNC},
    {"DVDCancel", H_DVD_ZERO}, {"DVDGetDriveStatus", H_DVD_ZERO}, {"DVDReset", H_DVD_ZERO}, {"DVDResume", H_DVD_ZERO},
    {"DVDCheckDisk", H_DVD_CHECK}, {"DVDGetCommandBlockStatus", H_DVD_BLOCK_STATUS},
    {"PADInit", H_PAD_ONE}, {"PADReset", H_PAD_ONE}, {"PADRecalibrate", H_PAD_ONE},
    {"PADControlMotor", H_PAD_MOTOR}, {"PADSetSamplingCallback", H_PAD_ZERO}, {"PADRead", H_PAD_READ},
    {"SIProbe", H_SI_PROBE}, {"SIGetType", H_SI_PROBE},
    {"__GXFifoLink", H_GX_FIFO_LINK},
    {"__AI_SRC_INIT", H_AUDIO_NOP}, {"__OSInitAudioSystem", H_AUDIO_NOP}, {"__OSStopAudioSystem", H_AUDIO_NOP},
    {"DspBoot__FPFPv_v", H_DSP_BOOT}, {"DSPSendCommands2__FPUlUlPFUs_v", H_DSP_SEND},
    {"Dsp_Running_Check__Fv", H_DSP_RUNNING_CHECK},
    {"PPCMfhid2", H_HID2}, {"PPCMthid2", H_HID2}, {"__OSFPRInit", H_HID2}, {"__LCEnable", H_HID2},
    {"LCDisable", H_HID2}, {"LCQueueWait", H_HID2}, {"__OSLoadFPUContext", H_HID2}, {"__OSSaveFPUContext", H_HID2},
    {"OSFillFPUContext", H_HID2}, {"FUN_80110a50", H_HID2}, {"FUN_80110c08", H_HID2},
    {"THPVideoDecode", H_THP_DECODE}, {"OSReport", H_OS_REPORT}, {"OSPanic", H_OS_PANIC},
    {"OSResetSystem", H_RESET_IGNORED}, {"__OSDoHotReset", H_RESET_IGNORED}, {"PPCHalt", H_PPC_HALT},
    {"fetch__10SystemFileFv", H_SYS_FETCH}, {"store__10SystemFileFv", H_SYS_STORE},
    {"GXDrawDone", H_GX_DRAW_DONE},
    {"FUN_802ab538", H_MT_CHECK}, {"FUN_802ab8a4", H_MT_RELEASE}, {"FUN_802a9354", H_MT_DASH},
    {"FUN_802ad9d0", H_JUMP},
    {"FUN_801915dc", H_CAR_PAIRS},
    {"ETHInit", H_ETH}, {"ETHSendAsync", H_ETH}, {"ETHGetMACAddr", H_ETH}, {"ETHSetRecvCallback", H_ETH},
    {"ETHGetLinkStateAsync", H_ETH}, {"ETHSetProtoType", H_ETH}, {"ETHAddMulticastAddress", H_ETH},
    {"ETHClearMulticastAddresses", H_ETH}, {"EXIGetID", H_ETH},
};

typedef struct { uint32_t addr; int id; const char *name; } Hook;
static Hook *s_hooks;
static unsigned s_nhooks;
extern volatile uint32_t g_sleep_lr;
static volatile uint64_t s_hid2; /* the CPU's HID2 (bit 32 set once some thread has published it) */

/* A players' kart: its body's game status (+0x578) has 2 (a person drives it) and neither 0x10 (a
 * ghost) nor 0x80 (a replay). Bit 0 is tag mode (two players in one kart), not this. */
static bool is_player(Ctx *c, uint8_t *M, uint32_t body) {
    uint32_t s = (uint32_t)mld(c, M, body + 0x578, 4);
    return (s & 2) && !(s & 0x90);
}

/* MINI-TURBO (the - menu's cheats), for players' karts (is_player; the
 * CPU drivers keep the game's unless g_mt_cpu). The body (KartGame / KartStrat +0, the same code in Plus and
 * RTGP): +0x570 flags (0x200 mini-turbo boosting), +0x574 flags (3: drifting left / right),
 * +0x59e frames of boost left, +0x5a0 the kart's mini-turbo length (from its parameters),
 * +0x5c7 the drift stage, 0-2 (the game's drift count, 1-3, is this + 1).
 * FUN_802ab538 (KartGame::CheckDriftTurbo): each sweep of the stick (out of the turn, then
 *   back) moves the stage on, 2 = blue sparks; g_mt_sweeps 2 or 1 makes that 1 sweep or none.
 * FUN_802ab8a4 (the drift's update): releasing the drift at stage 2 sets 0x200 and copies the
 *   length into +0x59e; g_mt_length scales the frames then.
 * FUN_802a9354 (KartStrat::DoDash, first in the kart's FUN_802a77f4 / FUN_802a81fc, the accel
 *   update): while 0x200, aims the speed at 1.3 (r2 - 0x2d18) times the kart's top speed (+0x3f0).
 *   The accel update then moves the kart's speed limit (+0x3ec) to 1.3 times its target too
 *   (FUN_802a6fc4) and caps it at 200 (r2 - 0x2d0c); the kart's physics (FUN_802a5454) clamp
 *   the velocity to that limit. Every reader of the two constants runs in a kart's update after
 *   its DoDash, so a players' boosting kart gets g_mt_speed for 1.3 and the cap raised by as much
 *   from its DoDash until the next kart's (mt_restore). */
volatile uint32_t g_mt_sweeps = 3, g_mt_cpu;
volatile float g_mt_speed = 1.3f, g_mt_length = 1.0f;
static uint32_t s_mt_saved[2]; /* r2 - 0x2d18, r2 - 0x2d0c while raised */
static bool s_mt_raised;
static void mt_restore(Ctx *c, uint8_t *M) {
    if (!s_mt_raised) return;
    uint32_t r2 = (uint32_t)ctx_gpr(c, 2);
    mst(c, M, r2 - 0x2d18, 4, s_mt_saved[0]);
    mst(c, M, r2 - 0x2d0c, 4, s_mt_saved[1]);
    s_mt_raised = false;
}
static bool mini_turbo(Ctx *c, int id, uint32_t addr) {
    uint8_t *M = c->ram;
    if (id == H_MT_DASH) mt_restore(c, M);
    uint32_t body = (uint32_t)mld(c, M, ctx_gpr(c, 3), 4);
    if (!body || !IS_RAM(body) || (!g_mt_cpu && !is_player(c, M, body))) return false;
    if (id == H_MT_CHECK) {
        if (g_mt_sweeps >= 3) return false;
        ctx_call_orig(c, addr);
        uint32_t stage = (uint32_t)mld(c, M, body + 0x5c7, 1);
        if ((mld(c, M, body + 0x574, 4) & 3) && stage < 2 && (g_mt_sweeps <= 1 || stage >= 1)) mst(c, M, body + 0x5c7, 1, 2);
        return true;
    }
    if (id == H_MT_RELEASE) {
        float k = g_mt_length;
        if (k == 1.0f) return false;
        uint32_t before = (uint32_t)mld(c, M, body + 0x59e, 2);
        ctx_call_orig(c, addr);
        uint32_t left = (uint32_t)mld(c, M, body + 0x59e, 2);
        if ((mld(c, M, body + 0x570, 4) & 0x200) && left != before && left == (uint32_t)mld(c, M, body + 0x5a0, 2)) {
            float n = (float)left * k;
            mst(c, M, body + 0x59e, 2, n > 65535.0f ? 65535u : (uint32_t)n);
            rt_log("mini-turbo: boost %u -> %u frames", left, (unsigned)mld(c, M, body + 0x59e, 2));
        }
        return true;
    }
    float v = g_mt_speed, cap;
    if (v == 1.3f || !(mld(c, M, body + 0x570, 4) & 0x200)) return false;
    uint32_t r2 = (uint32_t)ctx_gpr(c, 2), bits;
    s_mt_saved[0] = (uint32_t)mld(c, M, r2 - 0x2d18, 4);
    s_mt_saved[1] = (uint32_t)mld(c, M, r2 - 0x2d0c, 4);
    s_mt_raised = true;
    memcpy(&bits, &v, 4);
    mst(c, M, r2 - 0x2d18, 4, bits);
    memcpy(&cap, &s_mt_saved[1], 4);
    cap *= v / 1.3f;
    memcpy(&bits, &cap, 4);
    mst(c, M, r2 - 0x2d0c, 4, bits);
    return false; /* DoDash and the rest of this kart's update run with them */
}

/* JUMP (the - menu's GAME page): FUN_802ad9d0 (KartGame::MakeJump, each kart each frame: the
 * drift button's hop) runs, then a players' kart whose driver's or rider's controller port
 * (KartCtrl (r13 - 0x4e98) +0x20 / +0x24 + 8 * kart: KartGamePads, their port at +0xac) has
 * just pressed JUMP (g_jump_held, the front end's) and has wheels on the ground (+0x5a4) gets
 * g_jump_power upward on its velocity (+0x260, y +0x264; gravity takes about 12-18 a frame). */
volatile uint32_t g_jump_held;
volatile float g_jump_power;
volatile uint32_t g_jump_rider_only;
static bool jump(Ctx *c, uint32_t addr) {
    static bool was[8];
    uint8_t *M = c->ram;
    float v = g_jump_power;
    if (v <= 0) return false;
    uint32_t body = (uint32_t)mld(c, M, ctx_gpr(c, 3), 4);
    ctx_call_orig(c, addr);
    if (!body || !IS_RAM(body) || !is_player(c, M, body)) return true;
    uint32_t kart = (uint32_t)mld(c, M, body + 0x5b3, 1) & 7, ctrl = (uint32_t)mld(c, M, ctx_gpr(c, 13) - 0x4e98, 4);
    bool held = false;
    uint32_t pad0 = ctrl && IS_RAM(ctrl) ? (uint32_t)mld(c, M, ctrl + 0x20 + 8 * kart, 4) : 0, pad1 = ctrl && IS_RAM(ctrl) ? (uint32_t)mld(c, M, ctrl + 0x24 + 8 * kart, 4) : 0;
    bool two = pad1 && IS_RAM(pad1) && pad1 != pad0 && mld(c, M, pad1 + 0xac, 4) < 4 && (!pad0 || !IS_RAM(pad0) || mld(c, M, pad1 + 0xac, 4) != mld(c, M, pad0 + 0xac, 4)); /* a driver and a rider */
    for (int r = 0; r < 2 && ctrl && IS_RAM(ctrl); r++) {
        if (r == 0 && two && g_jump_rider_only) continue; /* BACK SEAT JUMP: the driver doesn't hop */
        uint32_t pad = (uint32_t)mld(c, M, ctrl + 0x20 + 4 * r + 8 * kart, 4);
        uint32_t port = pad && IS_RAM(pad) ? (uint32_t)mld(c, M, pad + 0xac, 4) : 4, extra;
        uint16_t buttons;
        if (online_rider(pad, &extra, &buttons)) held |= extra & 1;
        else if (port < 4 && (g_jump_held >> port & 1)) held = true;
    }
    if (held && !was[kart] && mld(c, M, body + 0x5a4, 4)) {
        uint32_t bits = (uint32_t)mld(c, M, body + 0x264, 4);
        float y;
        memcpy(&y, &bits, 4);
        y = (y > 0 ? y : 0) + v;
        memcpy(&bits, &y, 4);
        mst(c, M, body + 0x264, 4, bits);
    }
    was[kart] = held;
    return true;
}

static int cmp_hook(const void *a, const void *b) {
    uint32_t x = ((const Hook *)a)->addr, y = ((const Hook *)b)->addr;
    return x < y ? -1 : x > y;
}

void hle_init(void) {
    s_hooks = calloc(HLE_COUNT, sizeof *s_hooks);
    for (unsigned i = 0; i < HLE_COUNT; i++) {
        Hook *h = &s_hooks[s_nhooks++];
        h->addr = HLE[i].addr;
        h->name = HLE[i].name;
        h->id = H_NONE;
        for (size_t k = 0; k < sizeof BIND / sizeof *BIND; k++)
            if (!strcmp(BIND[k].name, HLE[i].name)) { h->id = BIND[k].id; break; }
        if (h->id == H_NONE && !strncmp(HLE[i].name, "CARD", 4)) h->id = H_CARD;
    }
    /* Handlers added here that hle.csv does not list (ids from H_GX_DRAW_DONE on): hook by name. */
    size_t nbind = sizeof BIND / sizeof *BIND;
    s_hooks = realloc(s_hooks, (HLE_COUNT + nbind) * sizeof *s_hooks);
    for (size_t k = 0; k < nbind; k++) {
        bool listed = false;
        for (unsigned i = 0; i < HLE_COUNT && !listed; i++) listed = !strcmp(HLE[i].name, BIND[k].name);
        if (listed || BIND[k].id < H_GX_DRAW_DONE) continue; /* only the handlers added for the port */
        uint32_t a = m_addr_of(BIND[k].name);
        if (!a) continue;
        s_hooks[s_nhooks++] = (Hook){a, BIND[k].id, BIND[k].name};
        core_install_hooks(&a, 1);
    }
    qsort(s_hooks, s_nhooks, sizeof *s_hooks, cmp_hook);
}

static const Hook *find_hook(uint32_t addr) {
    unsigned lo = 0, hi = s_nhooks;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (s_hooks[mid].addr < addr) lo = mid + 1;
        else hi = mid;
    }
    return lo < s_nhooks && s_hooks[lo].addr == addr ? &s_hooks[lo] : NULL;
}

/* 64-bit argument in a register pair (PPC EABI: rN = high word, rN+1 = low word). */
static uint64_t arg64(Ctx *c, unsigned n) { return (uint64_t)ctx_gpr(c, n) << 32 | ctx_gpr(c, n + 1); }

static void dvd_read(Ctx *c, uint64_t off, uint32_t dst, uint32_t len) {
    int64_t o = ram_off(dst);
    if (o < 0) return;
    if (len > RAM_SIZE - (uint64_t)o) len = (uint32_t)(RAM_SIZE - (uint64_t)o);
    hw_gx_flush();
    gx_drain_dma(len);
    disc_read_guest(c, off, g_ram + o, len); /* may let other guest threads run while it waits */
    gx_mem_dirty((uint32_t)o, len);
    if (len >= (256u << 10)) gx_mem_dirty_all(); /* a scene load: see gx_mem_dirty_all */
}

static void read_cstr(uint32_t addr, char *out, size_t n) {
    size_t i = 0;
    for (; i + 1 < n && i < 1024; i++) {
        char ch = (char)m_read_be(addr + (uint32_t)i, 1);
        if (!ch) break;
        out[i] = ch;
    }
    out[i] = 0;
}

/* Minimal printf for OSReport/OSPanic: integer, char and string conversions. */
static void format_guest(Ctx *c, uint32_t fmt_addr, unsigned arg, char *out, size_t n) {
    char fmt[1024];
    read_cstr(fmt_addr, fmt, sizeof fmt);
    size_t k = 0;
#define NEXT() (arg <= 10 ? ctx_gpr(c, arg++) : (arg++, 0u))
    for (const char *p = fmt; *p && k + 1 < n; p++) {
        if (*p != '%') { out[k++] = *p; continue; }
        char spec[16];
        size_t s = 0;
        while (p[1] && s < sizeof spec - 1) {
            char ch = *++p;
            spec[s++] = ch;
            if ((((ch | 32) >= 'a' && (ch | 32) <= 'z') && ch != 'l' && ch != 'h') || ch == '%') break;
        }
        spec[s] = 0;
        char last = s ? spec[s - 1] : 0, tmp[1100];
        switch (last) {
        case 'd': case 'i': snprintf(tmp, sizeof tmp, "%d", (int32_t)NEXT()); break;
        case 'u': snprintf(tmp, sizeof tmp, "%u", NEXT()); break;
        case 'x': case 'p': snprintf(tmp, sizeof tmp, "%x", NEXT()); break;
        case 'X': snprintf(tmp, sizeof tmp, "%X", NEXT()); break;
        case 'c': snprintf(tmp, sizeof tmp, "%c", (char)NEXT()); break;
        case 's': read_cstr(NEXT(), tmp, sizeof tmp); break;
        case '%': snprintf(tmp, sizeof tmp, "%%"); break;
        default: snprintf(tmp, sizeof tmp, "%%%s", spec);
        }
        for (const char *t = tmp; *t && k + 1 < n; t++) out[k++] = *t;
    }
#undef NEXT
    while (k && (out[k - 1] == '\n' || out[k - 1] == ' ')) k--;
    out[k] = 0;
}

/* Game-flow watcher (GM4E01, small-data base r13 = 0x803D1420), checked once a frame from
 * PADRead: logs scene requests, soft resets, pause-menu choices and race phases when they
 * change, to explain where the game went when a race transition stalls. */
#define W_SCENE 0x803C9CE0u      /* SequenceApp::msScene, msNextScene at +4 */
#define W_RESET 0x803CBE80u      /* ResetAgent::msState; msForceMenu +8, msInvalid +9 */
#define W_PAUSE 0x803CB6E4u      /* PauseManager::mPauseChoice; mIsPause -8 */
#define W_RACEMGR 0x803CB7E8u    /* RaceMgr::sRaceManager; +0x18 RaceDirector: phase +0xc, next +0x10 */
#define W_SEQAPP 0x803CBE20u     /* SequenceApp::mspSequenceApp: requested scenes +0x38, loaded +0x3c, state +0x44 */
/* RaceDirector's phase (1: the course flyover before the countdown), 0 outside a race. */
volatile uint32_t g_race_phase;
/* The buttons PADRead gave the game last, per port (native.c SceneMenu::character). */
volatile uint16_t g_pad_buttons[4];
/* What the front end's BUTTON MAPPING applies to: 1 while players drive (RaceDirector in
 * PHASE_RUNNING 0x11, frames advancing, not a replay, attract demo, award or staff roll), 2 while
 * that race is paused, 0 anywhere else (menus, course flyover, the results after the finish). */
volatile uint32_t g_race_drive;
static void read_race_phase(void) {
    uint32_t mgr = (uint32_t)m_read_be(W_RACEMGR, 4);
    uint32_t dir = (mgr & 0xFE000000u) == 0x80000000u ? (uint32_t)m_read_be(mgr + 0x18, 4) : 0;
    g_race_phase = (dir & 0xFE000000u) == 0x80000000u ? (uint32_t)m_read_be(dir + 0xc, 4) : 0;
    uint32_t drive = 0;
    if (g_race_phase == 0x11) {
        uint32_t info = (uint32_t)m_read_be(mgr + 0x38, 4); /* RaceInfo: race mode +8, demo type +0x28 */
        bool replay = m_read_be(mgr + 0x2c, 2) & 1;
        bool demo = (info & 0xFE000000u) != 0x80000000u || m_read_be(info + 0x28, 4) != 0 ||
                    m_read_be(info + 8, 4) == 8 || m_read_be(info + 8, 4) == 9;
        /* mFrameRenewal: off while paused; a LAN race runs on behind its pause screen (lanpause.c),
         * so PauseManager::mIsPause too */
        if (!replay && !demo) drive = m_read_be(dir + 0x28, 1) && !m_read_be(W_PAUSE - 8, 1) /* mIsPause */ ? 1 : 2;
    }
    g_race_drive = drive;
}

static void watch_flow(uint16_t buttons) {
    static uint32_t last[11];
    static bool init;
    uint32_t v[11] = {0};
    v[0] = (uint32_t)m_read_be(W_SCENE, 4);
    v[1] = (uint32_t)m_read_be(W_SCENE + 4, 4);
    v[2] = (uint32_t)m_read_be(W_RESET, 4);
    v[3] = (uint32_t)m_read_be(W_RESET + 8, 1) << 8 | (uint32_t)m_read_be(W_RESET + 9, 1);
    v[4] = (uint32_t)m_read_be(W_PAUSE, 4);
    uint32_t mgr = (uint32_t)m_read_be(W_RACEMGR, 4);
    uint32_t dir = (mgr & 0xFE000000u) == 0x80000000u ? (uint32_t)m_read_be(mgr + 0x18, 4) : 0;
    if ((dir & 0xFE000000u) == 0x80000000u) {
        v[5] = (uint32_t)m_read_be(dir + 0xc, 4);
        v[6] = (uint32_t)m_read_be(dir + 0x10, 4);
    }
    uint32_t seq = (uint32_t)m_read_be(W_SEQAPP, 4);
    if ((seq & 0xFE000000u) == 0x80000000u) {
        v[8] = (uint32_t)m_read_be(seq + 0x44, 4);
        v[9] = (uint32_t)m_read_be(seq + 0x38, 4);
        v[10] = (uint32_t)m_read_be(seq + 0x3c, 4);
    }
    v[7] = (buttons & 0x1600) == 0x1600; /* START + X + B: the game's soft-reset combo */
    if (init && !memcmp(v, last, sizeof v)) return;
    init = true;
    memcpy(last, v, sizeof v);
    rt_log("flow: scene %d next %d, reset state %u (menu/invalid %#x), pause choice %d, race phase %d next %d, "
           "sequence state %u (scenes requested %#x, loaded %#x), buttons %#06x%s", (int)v[0], (int)v[1], v[2], v[3],
           (int)v[4], (int)v[5], (int)v[6], v[8], v[9], v[10], buttons,
           v[7] ? " (reset combo held)" : "");
}

/* SKIP INTRO (g_skip_intro): the boot hurried to the title. LogoApp (r13 - 0x56b8, the current app AppMgr
 * r13 - 0x5670) steps through its states (+0x14, frame count +0x18: 0 a 10 frame wait, 5 the Nintendo logo
 * 90 frames, 7 the next screen 90, 9 the progressive scan question up to 630, 11 / 12 the progressive
 * switch 100 / 120): its counts are run out, leaving its fades and its checks (progressive scan, memory
 * card), and its loading (controlLoading: the title's and menu's scenes, then ResMgr::loadKeepData).
 * MovieApp (app 12, AppMgr's current id r13 - 0x5680) comes next and is kept: it waits for the keep data
 * (archive 2, its state +0x14 0, frame count s16 +0x1a: at least 180 frames), which the menus' character
 * models come from (going to the title without it left the character select without drivers). Its count is
 * run out (the wait for the archive stays), Lakitu's scene (state 1) is passed by, and the opening movie
 * (state 2) is ended with START as a player would (boot_press: PADRead's port 1 START every other frame).
 * Runs once a frame from PADRead until the title shows. */
volatile uint32_t g_skip_intro;
static bool boot_press;
static void boot_skip(void) {
    static bool done;
    static unsigned frame;
    boot_press = false;
    if (done || !g_skip_intro) return;
    const uint32_t r13 = 0x803D1420u;
    if (m_read_be(W_SCENE, 4) == 0) { done = true; rt_log("boot: at the title"); return; } /* the title showing (SequenceApp exists from the start) */
    uint32_t logo = (uint32_t)m_read_be(r13 - 0x56b8, 4), cur = (uint32_t)m_read_be(r13 - 0x5670, 4), id = (uint32_t)m_read_be(r13 - 0x5680, 4);
    if ((cur & 0xFE000000u) != 0x80000000u) return;
    uint32_t st = (uint32_t)m_read_be(cur + 0x14, 4);
    static uint32_t told[3] = {~0u, ~0u, ~0u};
    uint32_t now[3] = {cur, id, st};
    if (memcmp(now, told, sizeof now)) memcpy(told, now, sizeof now), rt_log("boot: app %d (%#x), state %d", (int)id, cur, (int)st);
    if (cur == logo) {
        static const int32_t end[14] = {10, -1, -1, -1, -1, 0x5a, -1, 0x5a, -1, 0x276, -1, 100, 120, -1};
        int32_t n = (int32_t)m_read_be(logo + 0x18, 4);
        if (st < 14 && end[st] >= 0 && n < end[st]) m_write_be(logo + 0x18, 4, (uint32_t)end[st]);
    } else if (id == 12) { /* MovieApp */
        int16_t n = (int16_t)m_read_be(cur + 0x1a, 2);
        if (st == 0 && n < 0xb4) m_write_be(cur + 0x1a, 2, 0xb4);
        else if (st == 1) m_write_be(cur + 0x1a, 2, 0), m_write_be(cur + 0x14, 4, 2);
        else if (st == 2) boot_press = (++frame & 2) != 0;
    }
}

/* Scene load watchdog: recovers instead of hanging. SequenceApp::ready marks a scene as loading
 * (+0x38) and queues loadTask on the low-priority task (System::mspLoTask); loadTask clears the
 * mark and sets the scene's bit in +0x3c when done. If the request is lost, the mark stays, ready()
 * never requests the load again and the game waits on a black screen forever (seen going to the
 * next Grand Prix course; also possible for scenes the menus preload). Any scene marked loading
 * for 5 s whose load is neither queued nor running gets its mark cleared, so the game's next
 * ready() requests it again; a message waiting in the task's queue with nobody receiving it (a
 * lost wake-up) gets the task woken. Runs whatever the logging setting. */
bool sched_waiting_on(uint32_t t, uint32_t queue); /* sched.c */
#define W_LOTASK 0x803CBD8Cu   /* System::mspLoTask (JKRTask: thread +0x2c, queue +0x30, requests +0x8c / +0x90) */
#define W_LOADTASK 0x801D985Cu /* SequenceApp::loadTask */
#define SCENE_STUCK_FRAMES 300
static void watch_scene_load(Ctx *c) {
    static unsigned stuck[10];
    static uint32_t last_seq;
    uint32_t seq = (uint32_t)m_read_be(W_SEQAPP, 4);
    if ((seq & 0xFE000000u) != 0x80000000u || seq != last_seq) {
        memset(stuck, 0, sizeof stuck);
        last_seq = seq;
        return;
    }
    uint32_t loading = (uint32_t)m_read_be(seq + 0x38, 4), loaded = (uint32_t)m_read_be(seq + 0x3c, 4);
    static int test = -1; /* MKDD_TEST_LOST_LOAD=1 (PC): on the title screen, mark the course select
                           * scene (3) as loading without a request: a lost request, as in the hang */
    if (test < 0) test = plat_getenv("MKDD_TEST_LOST_LOAD") != NULL;
    if (test && (int32_t)m_read_be(W_SCENE, 4) == 0 && !(loading & 8) && !(loaded & 8)) {
        test = 0;
        m_write_be(seq + 0x38, 4, loading | 8);
        rt_log("scene watchdog test: scene 3 marked loading without a request");
        return;
    }
    for (int s = 0; s < 10; s++) {
        uint32_t bit = 1u << s;
        if (!(loading & bit) || (loaded & bit)) { stuck[s] = 0; continue; }
        if (++stuck[s] < SCENE_STUCK_FRAMES) continue;
        stuck[s] = 0;
        uint32_t task = (uint32_t)m_read_be(W_LOTASK, 4);
        if ((task & 0xFE000000u) != 0x80000000u) continue;
        uint32_t q = task + 0x30, used = (uint32_t)m_read_be(q + 0x1c, 4), cap = (uint32_t)m_read_be(q + 0x14, 4);
        uint32_t reqs = (uint32_t)m_read_be(task + 0x8c, 4), nreq = (uint32_t)m_read_be(task + 0x90, 4), busy = 0, slot = 0;
        bool pending = false;
        for (uint32_t i = 0; i < nreq && i < 256; i++) {
            uint32_t cb = (uint32_t)m_read_be(reqs + 12 * i, 4);
            if (!cb) continue;
            busy++;
            if (cb == W_LOADTASK && (uint32_t)m_read_be(reqs + 12 * i + 4, 4) == (uint32_t)s) { pending = true; slot = reqs + 12 * i; }
        }
        /* The task thread idle in its queue (receiving) means nothing is running: a load still
         * marked pending was lost. A busy thread (a long load, another task) is left alone. */
        uint32_t th = (uint32_t)m_read_be(task + 0x2c, 4);
        bool idle = sched_waiting_on(th, q + 8);
        const char *act = !idle ? "task busy, waiting" : used ? "waking the task" : "requesting the load again";
        rt_log("scene watchdog: scene %d still loading after 5 s: task %#x thread %#x %s, queue %u/%u messages, %u requests in use%s -> %s",
               s, task, th, idle ? "idle" : "busy", used, cap, busy, pending ? " (its load among them)" : "", act);
        if (!idle) continue;
        if (used) {
            sched_wakeup(c, q + 8); /* OSMessageQueue.queueReceive: a lost wake-up */
        } else {
            if (pending) m_write_be(slot, 4, 0); /* a request slot nothing will run */
            loading &= ~bit;
            m_write_be(seq + 0x38, 4, loading);
        }
    }
}

static void call_cb(Ctx *c, uint32_t cb, uint32_t a, uint32_t b) {
    uint32_t args[2] = {a, b};
    ctx_call_guest(c, cb, args, 2);
}

bool rt_hle(Ctx *c, uint32_t addr) {
    const Hook *h = find_hook(addr);
    if (!h) { hw_gx_flush(); return false; }
    /* Pure hooks (MSR.EE, matrix maths) run thousands of times a frame and never wait on the GPU;
     * everything else may block, switch threads or read GX state, so the decoder must first have
     * every burst written so far. */
    switch (h->id) {
    case H_DISABLE: case H_ENABLE: case H_RESTORE: case H_MTMSR:
    case H_MTX_COPY: case H_MTX_CONCAT: case H_MTX_MULTVEC: case H_VEC_CROSS: case H_VEC_MAG: case H_MTX_INVERSE:
    case H_MT_CHECK: case H_MT_RELEASE: case H_MT_DASH: case H_JUMP: case H_CAR_PAIRS:
        break;
    default:
        hw_gx_flush();
    }
    switch (h->id) {
    /* ---- MSR.EE: Ghidra's mtmsr p-code keeps the old EE bit, so the recompiled versions of these
     * never change the interrupt-enable state. ---- */
    case H_DISABLE: ctx_set_gpr(c, 3, (uint32_t)n_OSDisableInterrupts(c, c->ram, 0, 0, 0, 0, 0, 0, 0, 0)); break;
    case H_ENABLE: ctx_set_gpr(c, 3, (uint32_t)n_OSEnableInterrupts(c, c->ram, 0, 0, 0, 0, 0, 0, 0, 0)); break;
    case H_RESTORE: ctx_set_gpr(c, 3, (uint32_t)n_OSRestoreInterrupts(c, c->ram, ctx_gpr(c, 3), 0, 0, 0, 0, 0, 0, 0)); break;
    case H_MTMSR: WR(c, REG_MSR, 4, ctx_gpr(c, 3)); break;
    case H_MTX_COPY: psmtx_call(c, MTX_COPY); break;
    case H_MTX_CONCAT: psmtx_call(c, MTX_CONCAT); break;
    case H_MTX_MULTVEC: psmtx_call(c, MTX_MULTVEC); break;
    case H_VEC_CROSS: psmtx_call(c, VEC_CROSS); break;
    case H_VEC_MAG: psmtx_call(c, VEC_MAG); break;
    case H_MTX_INVERSE: psmtx_call(c, MTX_INVERSE); break;
    case H_GX_DRAW_DONE: {
        /* GXDrawDone = GXSetDrawDone + wait for the GPU to get there. Here the "GPU" includes
         * the CPU-side vertex decoder, so waiting serialises it with the game; like the real
         * GP, let it trail behind: enqueue the marker, don't wait (MKDD_SYNC_DRAWDONE=1 waits). */
        static int sync = -1;
        if (sync < 0) { const char *e = plat_getenv("MKDD_SYNC_DRAWDONE"); sync = e && *e == '1'; }
        if (sync) return false;
        static uint32_t set_addr;
        if (!set_addr) set_addr = m_addr_of("GXSetDrawDone");
        if (!set_addr) return false;
        ctx_call_guest(c, set_addr, NULL, 0);
        break;
    }

    /* ---- threads ---- */
    case H_CREATE_THREAD: {
        uint32_t t = ctx_gpr(c, 3);
        ctx_call_orig(c, addr); /* fills the OSThread/OSContext; returns TRUE in r3 */
        sched_create(c, t);
        break;
    }
    case H_RESUME:
        rt_log("OSResumeThread %#x from %#x", ctx_gpr(c, 3), c->thread);
        ctx_set_gpr(c, 3, (uint32_t)sched_resume(c, ctx_gpr(c, 3)));
        break;
    case H_SUSPEND:
        rt_log("OSSuspendThread %#x from %#x", ctx_gpr(c, 3), c->thread);
        ctx_set_gpr(c, 3, (uint32_t)sched_suspend(c, ctx_gpr(c, 3)));
        break;
    case H_SLEEP: g_sleep_lr = (uint32_t)RD(c, REG_LR, 4); sched_sleep(c, ctx_gpr(c, 3)); break;
    case H_WAKEUP: sched_wakeup(c, ctx_gpr(c, 3)); break;
    case H_YIELD: sched_yield_now(c); break;
    case H_RESCHEDULE: sched_reschedule(c); break;
    case H_SET_PRIORITY: ctx_set_gpr(c, 3, sched_set_priority(ctx_gpr(c, 3), (int)ctx_gpr(c, 4))); break;
    case H_EXIT:
        m_write_be(c->thread + 0x2D8, 4, ctx_gpr(c, 3));
        sched_exit(c);
        plat_park_forever();
    case H_CANCEL:
        if (ctx_gpr(c, 3) == c->thread) { sched_exit(c); plat_park_forever(); }
        sched_cancel(c, ctx_gpr(c, 3));
        break;
    case H_SELECT_THREAD: rt_log("%s reached (unexpected with HLE scheduler)", h->name); break;

    /* ---- alarms ---- */
    case H_SET_ALARM: {
        uint32_t alarm = ctx_gpr(c, 3), handler = ctx_gpr(c, 7);
        uint64_t fire = sched_timebase() + arg64(c, 5);
        m_write_be(alarm, 4, handler);
        m_write_be(alarm + 0x08, 8, fire);
        m_write_be(alarm + 0x18, 8, 0);
        sched_set_alarm(alarm, handler, fire, 0);
        break;
    }
    case H_SET_PERIODIC_ALARM: {
        uint32_t alarm = ctx_gpr(c, 3), handler = ctx_gpr(c, 9);
        uint64_t start = arg64(c, 5), period = arg64(c, 7);
        if (!period) period = 1;
        uint64_t now = sched_timebase();
        uint64_t fire = start > now ? start : start + ((now - start) / period + 1) * period;
        m_write_be(alarm, 4, handler);
        m_write_be(alarm + 0x08, 8, fire);
        m_write_be(alarm + 0x18, 8, period);
        m_write_be(alarm + 0x20, 8, start);
        sched_set_alarm(alarm, handler, fire, period);
        break;
    }
    case H_CANCEL_ALARM:
        sched_cancel_alarm(ctx_gpr(c, 3));
        m_write_be(ctx_gpr(c, 3), 4, 0);
        break;

    /* ---- DVD: reads go straight to the disc image ---- */
    case H_DVD_INIT: {
        uint32_t a = m_addr_of("__DVDFSInit");
        if (a) ctx_call(c, a);
        language_apply();
        break;
    }
    case H_DVD_READ_ABS: {
        uint32_t block = ctx_gpr(c, 3), dst = ctx_gpr(c, 4), len = ctx_gpr(c, 5), off = ctx_gpr(c, 6), cb = ctx_gpr(c, 7);
        g_dvd_reads++;
        /* busy, as the SDK leaves a queued block: the read may give the other threads the CPU */
        m_write_be(block + 0x0C, 4, 1);
        dvd_read(c, off, dst, len);
        const uint32_t fields[8][2] = {{0x08, 1}, {0x0C, 0}, {0x10, off}, {0x14, len}, {0x18, dst}, {0x1C, len}, {0x20, len}, {0x28, cb}};
        for (int i = 0; i < 8; i++) m_write_be(block + fields[i][0], 4, fields[i][1]);
        if (cb) call_cb(c, cb, len, block);
        ctx_set_gpr(c, 3, 1);
        break;
    }
    case H_DVD_READ_DISK_ID: {
        uint32_t block = ctx_gpr(c, 3), dst = ctx_gpr(c, 4), cb = ctx_gpr(c, 5);
        dvd_read(c, 0, dst, 0x20);
        m_write_be(block + 0x0C, 4, 0);
        if (cb) call_cb(c, cb, 0x20, block);
        ctx_set_gpr(c, 3, 1);
        break;
    }
    case H_DVD_INQUIRY: {
        uint32_t block = ctx_gpr(c, 3), info = ctx_gpr(c, 4), cb = ctx_gpr(c, 5);
        for (uint32_t i = 0; i < 8; i++) m_write_be(info + 4 * i, 4, 0);
        m_write_be(block + 0x0C, 4, 0);
        if (cb) call_cb(c, cb, 0x20, block);
        ctx_set_gpr(c, 3, 1);
        break;
    }
    case H_DVD_CANCEL_ASYNC: {
        uint32_t block = ctx_gpr(c, 3), cb = ctx_gpr(c, 4);
        m_write_be(block + 0x0C, 4, 0);
        if (cb) call_cb(c, cb, 0, block);
        ctx_set_gpr(c, 3, 1);
        break;
    }
    case H_DVD_ZERO: ctx_set_gpr(c, 3, 0); break;
    case H_DVD_CHECK: ctx_set_gpr(c, 3, 1); break;
    case H_DVD_BLOCK_STATUS: ctx_set_gpr(c, 3, (uint32_t)m_read_be(ctx_gpr(c, 3) + 0x0C, 4)); break;

    /* ---- controllers ---- */
    case H_PAD_ONE: ctx_set_gpr(c, 3, 1); break;
    case H_PAD_NOP: break;
    case H_PAD_MOTOR: pad_motor_set((int)ctx_gpr(c, 3), ctx_gpr(c, 4) == 1); break; /* PAD_MOTOR_RUMBLE */
    case H_PAD_ZERO: ctx_set_gpr(c, 3, 0); break;
    case H_PAD_READ: {
        while (g_pad_hold) plat_sleep_ns(4000000); /* paused by the front end */
        uint32_t dst = ctx_gpr(c, 3);
        PadStatus p[4];
        pad_get_all(p);
        padrec_frame(&p[0], (uint32_t)m_read_be(W_SCENE, 4), g_race_phase != 0, (uint32_t)ctx_gpr(c, 13)); /* tests: MKDD_PADREC / MKDD_PADPLAY */
        online_pad_frame(p, g_race_phase, (uint32_t)ctx_gpr(c, 13)); /* online play: an online race's ports (online_game.c) */
        lansel_view_frame(); /* the LAN MODE selection's page (lansel_view.c) */
        items_pad(c, c->ram, p); /* a player in a Bullet Bill (items.c) */
        trick_guide_pad(c, c->ram, p);
        trick_pick_pad(c, c->ram, p); /* the trick track picker over the stage page, a cup on to its next round (trick.c) */
        ct_pick_pad(c, c->ram, p); /* CUSTOM's pages: single course or cup, the courses, the cups (ctpick.c) */
        boot_skip();
        if (boot_press) p[0].button |= 0x1000; /* START: the boot's opening movie ended (boot_skip) */
        trick_battle_pad(c, c->ram, &p[0].button); /* a trick battle: its type page and the pause's CHANGE BATTLE passed by, no balloons, the TRICK STYLE banner, the results' buttons (battle.c) */
        for (uint32_t i = 0; i < 4; i++) {
            uint32_t o = dst + 12 * i;
            g_pad_buttons[i] = p[i].button;
            m_write_be(o, 2, p[i].button);
            m_write_be(o + 2, 1, (uint8_t)p[i].stick_x);
            m_write_be(o + 3, 1, (uint8_t)p[i].stick_y);
            m_write_be(o + 4, 1, (uint8_t)p[i].substick_x);
            m_write_be(o + 5, 1, (uint8_t)p[i].substick_y);
            m_write_be(o + 6, 1, p[i].trigger_l);
            m_write_be(o + 7, 1, p[i].trigger_r);
            m_write_be(o + 8, 1, p[i].analog_a);
            m_write_be(o + 9, 1, p[i].analog_b);
            m_write_be(o + 10, 1, p[i].connected ? 0 : 0xFF); /* PAD_ERR_NONE / NO_CONTROLLER */
            m_write_be(o + 11, 1, 0);
        }
        cheats_tick();
        laps_tick();
        watch_scene_load(c);
        read_race_phase();
        /* the trick competition is the Mushroom Cup's four slots (the trick tracks): SequenceInfo's
         * cup (gSequenceInfo +0x90) kept 0, any other cup's courses have code of their own */
        if (g_trick_comp && m_read_be(0x803B0F34u + 0x90, 4) != 0) m_write_be(0x803B0F34u + 0x90, 4, 0);
        if (g_log_mask & LOG_GAME) watch_flow(p[0].button), machine_watch_code();
        ctx_set_gpr(c, 3, 0);
        break;
    }
    case H_SI_PROBE: {
        /* SI_GC_CONTROLLER for connected ports, SI_ERROR_NO_RESPONSE otherwise. */
        PadStatus p[4];
        pad_get_all(p);
        ctx_set_gpr(c, 3, p[ctx_gpr(c, 3) & 3].connected || (g_onl_conn >> (ctx_gpr(c, 3) & 3) & 1) ? 0x09000000u : 0x08u); /* online play: its ports too */
        break;
    }

    /* ---- GX ---- */
    case H_GX_FIFO_LINK:
        g_gx_link = (ctx_gpr(c, 3) & 0xFF) != 0;
        ctx_call_orig(c, addr);
        break;

    /* ---- audio: skip boot handshakes; the DSP microcode is HLE'd in dsp.c ---- */
    case H_AUDIO_NOP: break;
    case H_DSP_BOOT: {
        g_dsp_callback = ctx_gpr(c, 3);
        rt_log("DSP: JAudio callback %#010x", g_dsp_callback);
        /* The boot handshake would end in Dsp_Running_Start(); without it DsyncFrame2 only
         * queues frames and never sends them. */
        uint32_t a = m_addr_of("Dsp_Running_Start__Fv");
        if (a) ctx_call(c, a);
        break;
    }
    case H_DSP_SEND: {
        uint32_t cmds = ctx_gpr(c, 3), count = ctx_gpr(c, 4), cb = ctx_gpr(c, 5);
        bool frame = dsp_command(cmds, count);
        if (cb) { uint32_t arg = 0; ctx_call_guest(c, cb, &arg, 1); }
        if (frame) sched_raise(IRQ_DSP_DSP);
        ctx_set_gpr(c, 3, 1);
        break;
    }
    /* JAudio busy-waits for the DSP task to report it's running. */
    case H_DSP_RUNNING_CHECK: ctx_set_gpr(c, 3, 1); break;

    /* ---- HID2 belongs to the CPU, not a thread, but every host thread has its own register
     * file: the functions that touch it see the shared copy on entry and publish it on exit. ---- */
    case H_HID2: {
        const unsigned REG_HID2 = 0x1E60;
        uint64_t g = __atomic_load_n(&s_hid2, __ATOMIC_SEQ_CST);
        if (g >> 32) WR(c, REG_HID2, 4, g & 0xFFFFFFFFu);
        ctx_call_orig(c, addr);
        __atomic_store_n(&s_hid2, 1ull << 32 | RD(c, REG_HID2, 4), __ATOMIC_SEQ_CST);
        break;
    }

    case H_THP_DECODE: {
        /* THPVideoDecode(file, tileY, tileU, tileV, work): decode natively; fall back to the
         * recompiled SDK decoder if the stream is unusual. */
        uint32_t file = ctx_gpr(c, 3), dst[3] = {ctx_gpr(c, 4), ctx_gpr(c, 5), ctx_gpr(c, 6)};
        if (file && thp_decode(file, dst)) { ctx_set_gpr(c, 3, 0); return true; }
        rt_log("THP: native decode declined frame at %#x; using SDK decoder", file);
        ctx_call_orig(c, addr);
        break;
    }
    case H_OS_REPORT: {
        char msg[1024];
        format_guest(c, ctx_gpr(c, 3), 4, msg, sizeof msg);
        rt_log("OSReport: %s", msg);
        break;
    }
    case H_OS_PANIC: {
        char file[256], msg[1024];
        read_cstr(ctx_gpr(c, 3), file, sizeof file);
        format_guest(c, ctx_gpr(c, 5), 6, msg, sizeof msg);
        rt_log("OSPanic %s:%u: %s", file, ctx_gpr(c, 4), msg);
        diag_flush();
        plat_park_forever();
    }
    case H_RESET_IGNORED: rt_log("%s called (ignored)", h->name); break;
    case H_PPC_HALT: rt_log("PPCHalt"); diag_flush(); plat_park_forever();

    /* ---- "Unlock all" stays out of the memory card ---- */
    case H_SYS_FETCH:
        cheats_before_save();
        ctx_call_orig(c, addr);
        cheats_after_save();
        break;
    case H_SYS_STORE:
        ctx_call_orig(c, addr);
        cheats_after_load();
        break;
    case H_CARD: {
        int32_t r;
        if (!memcard_call(c, h->name, &r)) return false;
        rt_log("%s -> %d", h->name, r);
        ctx_set_gpr(c, 3, (uint32_t)r);
        break;
    }
    case H_MT_CHECK: case H_MT_RELEASE: case H_MT_DASH: return mini_turbo(c, h->id, addr);
    case H_JUMP: return jump(c, addr);
    case H_CAR_PAIRS: return car_pairs(c, addr);
    case H_ETH: {
        uint32_t r;
        if (!eth_call(c, h->name, &r)) return false;
        ctx_set_gpr(c, 3, r);
        break;
    }
    default: return false;
    }
    return true;
}
