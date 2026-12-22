/* The console runtime behind the generated code (C port of MKDD-Recomp's gc-runtime crate).
 *
 * Guest code only ever runs on the host thread that holds the scheduler token (sched.c), which
 * is what makes the unsynchronised RAM/MMIO access sound in practice. */
#pragma once
#include <stdio.h>
#include "gc_core.h"
#include "plat.h"

#define ARAM_SIZE 0x01000000u
#define OS_CURRENT_THREAD 0x800000E4u

/* ---- machine.c ---- */
extern uint8_t *g_ram, *g_aram;
/* Guest MEM1 access for runtime code (0 / ignored outside MEM1). Inline: HLE handlers such as
 * the MTX library call these per float. */
static inline uint64_t m_read_be(uint32_t addr, unsigned size) {
    int64_t o = ram_off(addr);
    return o >= 0 && (uint64_t)o + size <= RAM_SIZE ? get_be(g_ram + o, size) : 0;
}
static inline void m_write_be(uint32_t addr, unsigned size, uint64_t v) {
    int64_t o = ram_off(addr);
    if (o >= 0 && (uint64_t)o + size <= RAM_SIZE) put_be(g_ram + o, size, v);
}
void m_load(uint32_t addr, const void *bytes, size_t n);
const char *m_name(uint32_t addr); /* "?" if unknown */
uint32_t m_addr_of(const char *name);
void ctx_init(Ctx *c);
void ctx_spawn_like(Ctx *c, const Ctx *from, uint32_t thread);
/* Boot the console from the disc image; returns false (with a message) if it can't. */
bool machine_boot(const char *disc_path, Ctx *boot, char *err, size_t errlen);
void machine_run(Ctx *boot); /* runs the game from the DOL entry point on this thread */

/* ---- disc.c ---- */
bool disc_open(const char *path, char *err, size_t errlen);
bool disc_present(void);
void disc_read(uint64_t off, void *out, size_t n);
/* disc_read for a guest thread: a read the read-ahead window misses gives up the token while it waits. */
void disc_read_guest(Ctx *c, uint64_t off, void *out, size_t n);
/* RVZ images (runtime/rvz.c), used by disc.c */
bool rvz_open(FILE *f, uint64_t *disc_size, char *err, size_t errlen);
void rvz_read(uint64_t off, uint8_t *out, size_t n);
uint32_t disc_read_u32(uint64_t off);
bool disc_find(const char *path, uint64_t *off, uint32_t *size); /* file in the disc's FST */
void trickpak_install(void); /* after disc_open: the built-in Trick Style files into mods/trick, mods/coins (trickpak.c) */
/* Play a mod extracted to mod_dir (sys/main.dol, sys/fst.bin, files/) over the open image: from
 * then on the disc is the mod's, its missing files taken from the image. mod_dir NULL: the image
 * itself, with only the language folder (disc_overlay_set_language) added. */
bool disc_overlay(const char *mod_dir, char *err, size_t errlen);
/* before disc_overlay: a PAL disc's language files (dir/AwardData, CourseName, MRAM_Locale, SceneData,
 * as MKDD-NX Tools extracts them) added as those folders' <name>/ sub-folders. Both strings must last */
void disc_overlay_set_language(const char *dir, const char *name);
void disc_overlay_set_extra(const char *dir); /* a folder of files that replace the image's (standard game only) */
void disc_overlay_set_trick(const char *dir); /* mods/trick/tracks: Course/<arena>.arc added as Course/Trick/ (standard game only) */
bool disc_overlay_trick(void);
const char *disc_overlay_trick_dir(void); /* that folder while its files are in the table, else NULL */
bool disc_overlay_language(void); /* the overlay has the language's files */
const char *disc_overlay_language_dir(void); /* its folder (mods/lang/<name>), NULL without one */
/* the game's language from System::init on (hle.c): 0 English (the USA game's), 1 French, 2 German,
 * 3 Italian, 4 Spanish, 5 Japanese (menu.c LANG_NAMES; hle.c maps it to the game's numbers); set it
 * only when disc_overlay_language() */
extern uint32_t g_language;
/* before disc_overlay: a folder of .ast files played instead of the mod's streams of those names (NULL none) */
void disc_overlay_set_streams(const char *dir);
unsigned disc_overlay_stream_count(void); /* how many it took */
bool disc_overlay_active(void); /* a mod is played (not only a language) */
/* switchable files (custom tracks): DYN_FILES windows at the overlay's end, each read from an SD file chosen at run time */
#define DYN_FILES 10 /* 0 course, 1 its 3-4 player copy, 2-7 course name per language, 8 lap music, 9 final lap music */
#define DYN_SIZE(k) ((k) < 2 ? (32u << 20) : (k) < 8 ? (1u << 20) : (128u << 20))
void disc_overlay_set_dyn(bool on); /* before disc_overlay: add the windows */
bool disc_overlay_dyn(void);        /* they are there */
bool disc_dyn_set(int k, const char *path, uint32_t *voff, uint32_t *size);
const char *disc_overlay_name(void); /* the mod folder's name, NULL without one */
/* Replace n bytes at disc offset off in every later read (front-end layout fixes; at most 1024 bytes). */
void disc_patch(uint64_t off, const void *bytes, size_t n);

/* ---- sched.c ---- */
#define SCHED_NONE 0u
#define SCHED_IDLE 1u
#define SCHED_BOOT 2u
extern volatile uint32_t g_sched_host, g_gx_gpu_host; /* profiler: host thread handles */
uint32_t sched_running_now(void);
void sched_note_host(void);
#define IRQ_DSP_AI 5
#define IRQ_DSP_ARAM 6
#define IRQ_DSP_DSP 7
#define IRQ_AI 8
#define IRQ_PE_TOKEN 18
#define IRQ_PE_FINISH 19
#define IRQ_SI 20
#define IRQ_DI 21
#define IRQ_VI 24
#define IRQ_NET 31 /* not the hardware's: the emulated adapter's sends done (eth.c) */
#define TB_HZ 40500000ull
uint64_t sched_timebase(void);
void sched_raise(int irq);
void sched_set_ai_period(uint64_t ticks);
void sched_set_idle_stack(uint32_t sp);
void sched_vi_beam(uint32_t *v, uint32_t *h);
void sched_vi_host(void); /* a host screen refresh as the game's retrace (Windows) */
extern volatile uint32_t g_vi_count;
void sched_init(void);
void sched_start_idle(void);
void sched_create(Ctx *c, uint32_t t);
int sched_resume(Ctx *c, uint32_t t);
int sched_suspend(Ctx *c, uint32_t t);
void sched_sleep(Ctx *c, uint32_t queue);
void sched_wakeup(Ctx *c, uint32_t queue);
void sched_yield_now(Ctx *c);
void sched_reschedule(Ctx *c);
void sched_exit(Ctx *c);
uint32_t sched_set_priority(uint32_t t, int prio);
void sched_cancel(Ctx *c, uint32_t t);
void sched_set_alarm(uint32_t ptr, uint32_t handler, uint64_t fire, uint64_t period);
void sched_cancel_alarm(uint32_t ptr);
void sched_describe(char *out, size_t n);
/* Blocking section around a host wait (sched.c): false = not given up (keep holding the token). */
bool sched_block_begin(Ctx *c);
void sched_block_end(Ctx *c, bool blocked);
extern uint64_t g_sched_blocks;

/* ---- hle.c ---- */
void hle_init(void);
extern uint64_t g_dvd_reads;

/* ---- hw.c ---- */
#define GX_FIFO 0xCC008000u
extern bool g_gx_link;
extern uint64_t g_ai_buffers, g_gx_bytes;
extern uint64_t g_ai_stale, g_ai_lost, g_ai_lat_max_us; /* AI buffers sent unchanged since their last use; AI periods merged */
void hw_before_interrupt(Ctx *c, int irq);
void hw_init(void);
void hw_gx_flush(void); /* hand buffered GX FIFO bursts to the decoder */
void hw_gather_write(unsigned size, uint64_t v);      /* a CPU write to the gather pipe */
void hw_gather_copy(const uint8_t *src, size_t n);    /* several, bytes in FIFO order */
void hw_gather_capture(uint8_t *buf, size_t max);     /* NULL: back to the FIFO */
size_t hw_gather_captured(void);

/* ---- dsp.c ---- */
extern uint32_t g_dsp_callback;
extern uint64_t g_dsp_subframes, g_dsp_voices_last;
bool dsp_command(uint32_t cmds, uint32_t count);
void dsp_interrupt(Ctx *c);
bool dsp_mail_pop(uint32_t *mail);
bool dsp_mail_peek(uint32_t *mail);

/* ---- audio.c: AI DMA output (interleaved stereo s16) ---- */
void audio_push_be(const uint8_t *bytes, size_t n, uint32_t rate);
/* Pop up to n frames (stereo) into out; silence while priming or after an underrun. */
void audio_pop(int16_t *out, size_t n);
uint32_t audio_rate(void);
size_t audio_queued(void);
double audio_rate_trim(void);
extern uint64_t g_audio_underruns;

/* ---- pad.c: controller state from the host input layer ---- */
#define PAD_LEFT 0x0001
#define PAD_RIGHT 0x0002
#define PAD_DOWN 0x0004
#define PAD_UP 0x0008
#define PAD_TRIGGER_Z 0x0010
#define PAD_TRIGGER_R 0x0020
#define PAD_TRIGGER_L 0x0040
#define PAD_A 0x0100
#define PAD_B 0x0200
#define PAD_X 0x0400
#define PAD_Y 0x0800
#define PAD_START 0x1000
typedef struct {
    uint16_t button;
    int8_t stick_x, stick_y, substick_x, substick_y;
    uint8_t trigger_l, trigger_r, analog_a, analog_b;
    bool connected;
} PadStatus;
void pad_none(PadStatus p[4]);                                     /* trick.c: every pad's buttons and sticks cleared */
uint16_t pad_press(const PadStatus p[4], uint16_t was[4], uint16_t *held_out); /* trick.c: newly pressed on any pad (sticks as directions) */
uint8_t *disc_file(const char *path, uint32_t *size);                 /* trickpak.c: a disc file, Yaz0-decompressed (malloc'd) */
const uint8_t *rarc_get(const uint8_t *d, uint32_t n, const char *name, uint32_t *size); /* trickpak.c: a file in a RARC by name */
void pad_set(int port, const PadStatus *s);
void pad_get_all(PadStatus out[4]);
/* padrec.c: MKDD_PADREC / MKDD_PADPLAY test recording and replay of player 1, per PADRead */
void padrec_frame(PadStatus *p0, uint32_t scene, bool race, uint32_t r13);
/* online_game.c: online play (online.h). Once a PADRead: the race's ports are rewritten from the network. The front ends publish their real
 * controllers' jump / trick bits in g_jump_phys / g_trick_phys and merge g_onl_* over the ports' (g_jump_held / g_trick_pad) while a race is online. */
void online_pad_frame(PadStatus p[4], uint32_t phase, uint32_t r13);
bool online_rider(uint32_t pad, uint32_t *extra, uint16_t *buttons); /* ... a rider pad of an online race: its jump / trick bits (extra) and buttons */
extern volatile uint32_t g_onl_jump_mask, g_onl_jump, g_onl_trick_mask, g_onl_trick, g_jump_phys, g_trick_phys;
extern volatile bool g_onl_race;
extern volatile uint32_t g_onl_conn; /* ports an online session plays as connected controllers (the SI probe says so) */
void padrec_close(void);
extern volatile bool g_route_bot; /* online test: the route driver is wanted without a replay (padrec_bot) */
bool padrec_bot(PadStatus *p, uint32_t r13, int kart, uint32_t frame, bool finish); /* port p: kart follows the course route and presses the item button now and then */
void padrec_course(uint32_t bol); /* a course loaded (Course::loadCrsData): its CL points for the route driver */
void battle_restart(void); /* battle.c: the pause's RETRY, the computers' state from the start */
void battle_menu_new(void); /* SceneMenu constructed: the mode page's row-4 state from an earlier menu is stale */
extern volatile bool g_padplay; /* replaying: the front end leaves player 1's jump / trick bits alone */
/* PADControlMotor: the rumble motor of each port (bit per port, set = running). */
void pad_motor_set(int port, bool on);
unsigned pad_motor_mask(void);
/* Set by the front end while the game is paused (menu open, out of focus): PADRead waits, so the
 * game's main loop stops at a point where it holds no locks of its own. */
extern volatile bool g_pad_hold;

/* ---- psmtx.c / cheats.c / memcard.c / thp.c ---- */
bool psmtx_call(Ctx *c, int which);
enum { MTX_COPY, MTX_CONCAT, MTX_MULTVEC, VEC_CROSS, VEC_MAG, MTX_INVERSE };
/* MKDD Plus 3.3: engine classes listed 50cc, 150cc, 200cc, Mirror (the mod has 200cc second). Run
 * once the mod's main.dol is in memory. */
void plus_class_order(void);
void sha1_hex(const uint8_t *data, size_t n, char out[41]);

/* ---- mod_install.c: a mod's xdelta patch or patched disc image -> a mods/<key> folder ---- */
typedef bool (*ModProgress)(void *ud, uint64_t done, uint64_t total); /* false: cancel */
/* Which of MODS (n = MODS[n - 1]) the patch or image at path makes, against the open disc image
 * (no overlay yet); 0 with a message when none or it can't be read. */
unsigned mod_identify(const char *path, char *err, size_t errlen);
const char *mod_dol_listed(const char *disc_sha); /* a patched disc's main.dol SHA-1 as MODS lists it */
/* Install it to out_dir (written as out_dir.tmp, renamed when complete); returns its MODS number,
 * 0 with a message on failure (nothing left behind). */
unsigned mod_install(const char *path, const char *out_dir, ModProgress cb, void *ud, char *err, size_t errlen);
/* ---- charpack.c: character packs in mods/characters (character.ini folders, MKDD Patcher files/
 * trees), variants of the 20 drivers. Characters ("bases") are numbered in the select screen's grid
 * order (Mario 0 ... King Boo 19). ---- */
#define CP_BASES 20
extern volatile int g_chartest_start; /* debug (tools/char_test.sh): the variant to start from, -1 off */
extern volatile uint32_t g_chartest_btn;
extern volatile bool g_chartest_in;
#define CP_VARIANTS 256 /* variants at most (folders in mods/characters too) */
#define CP_DIM (-2) /* charpack_show: the game's own picture, dimmed (a page with no variant there) */
/* mods/karts: extra karts, each looking like its own and driving as a stock kart (its base, EKartID) */
void kartpack_scan(const char *dir); /* at start-up */
unsigned kartpack_count(void);
int kartpack_kart(int v);
const char *kartpack_name(int v);
int kartpack_step(int kart, int v, int dir); /* the next (dir > 0) or previous one of kart from v (-1 the kart itself), -1 none */
uint32_t kartpack_file(int v, int data, uint32_t *size); /* its file for a ResMgr::KartDataId, read into the pool; 0 none */
/* a player's latest extra kart on the kart screen, for its name on screen; the time it was chosen (ns), 0 none */
extern char g_kart_label[4][56];
extern volatile uint64_t g_kart_label_at[4];
void charpack_scan(const char *dir); /* at start-up: the mods/characters folder */
unsigned charpack_count(void);
int charpack_base(const char *folder, size_t n); /* a driver folder name ("Mario") -> 0..19, -1 */
int charpack_variant_base(int variant);
const char *charpack_name(int variant);
const char *charpack_author(int variant);
const char *charpack_base_name(int base);
/* where a variant's file is: kind 'd' a driver file (game = its name), 'f' face, 'm' map icon, 'n'
 * name tag (game = the MKDD Patcher layout's name for that character's picture) */
bool charpack_path(int variant, char kind, const char *game, char *out, size_t n);
bool charpack_has(int base);              /* any variants */
int charpack_show(int base);              /* the variant base is shown as now, -1 the game's own, CP_DIM */
int charpack_pick(int kart, int drv, int base, bool human);
int charpack_pages(void);                 /* the select screen's: 1 + the most variants of a character */
int charpack_page(void);                  /* 0 the game's 20 */
void charpack_page_step(int dir);
void charpack_select_frame(const int cursor[4], const int cells[4][2], const int owner[4][2]);
bool charpack_select_active(void);
void charpack_select_keep(void); /* the end of a select screen frame */
bool charpack_hint(int player, char *out, size_t n);
void charpack_race_begin(void);
void charpack_loaded(int base, int variant);
uint32_t charpack_file(int variant, const char *file, uint32_t *size); /* MEM1 address, 0: none */
uint8_t *charpack_orig(int base, const char *file, uint32_t *size); /* the game's own, malloc'd */
/* the folder of a variant's sounds (character.ini layout voice/, MKDD Patcher layout audio_waves/);
 * false when it has none (out may be NULL to ask only that) */
bool charpack_voice_dir(int variant, char *out, size_t n);
/* A select screen opens anew (native.c, after its previews are gone): the files read for the last
 * one and the race after it no longer used, the pool's files start over. */
void charpack_pool_reset(void);
/* ---- charvoice.c: the variants' voices, played in place of their bases' (dsp.c) ---- */
typedef struct {
    const int16_t *pcm; /* mono */
    uint32_t n;
    float ratio; /* its sample rate over the original's */
} CharVoiceSound;
extern volatile unsigned g_charvoice_on; /* any sound replaced now */
void charvoice_update(void);             /* after charpack_model may have changed (charpack.c) */
void charvoice_preload(void);            /* after charpack_scan: every variant's voice read on a thread */
bool charvoice_match(uint32_t wave, CharVoiceSound *out); /* a channel starting on the wave at ARAM address wave */
/* Select screen page buttons, set by the front end, taken by SceneMenu::character: bit p player p's
 * next page (ZR / X), bit 4 + p previous (ZL / Y). */
extern volatile uint32_t g_char_cycle;
/* Log code words the game rewrote since boot (call once a frame; checks about once a second). */
void machine_watch_code(void);
bool car_pairs(Ctx *c, uint32_t addr);
extern bool g_car_verify; /* config/car_verify: run the game's car check too, and compare */
extern bool g_car_check;  /* config/car_check: the native car check (off: unproven, it has yet to engage on hardware) */
void cheats_unlock_all(void);
void cheats_set(bool on); /* on: unlock_all; off: the earned bits back */
bool cheats_active(void);
void cheats_trick_maps(bool on); /* the two locked battle stages, session only (trick battles) */
void cheats_tick(void);
/* LAPS (the - menu's GAME page, misc.c laps_tick, each pad read): the next Grand Prix or Versus
 * race's lap count, 1-7; 0 the course's own. */
extern volatile uint32_t g_laps;
void laps_tick(void);
void cheats_before_save(void);
void cheats_after_save(void);
void cheats_after_load(void);
void memcard_set_path(const char *path);
/* CARD API: returns true and sets *result if handled. */
bool memcard_call(Ctx *c, const char *name, int32_t *result);
/* ---- eth.c: the Broadband Adapter (LAN play), on while g_lan_on ---- */
extern volatile uint32_t g_lan_on;
extern volatile uint32_t g_eth_probe; /* LAN mode off, but the link question is to be answered (the title menu, online_game.c) */
/* Where the frames go: UDP port g_lan_port (0: ETH_PORT), to the other consoles found by broadcast,
 * and to g_lan_peer ("a.b.c.d" or "a.b.c.d:port", "" none) too, for networks that drop broadcasts.
 * Set before the game boots. */
extern uint32_t g_lan_port;
extern char g_lan_peer[64];
extern char g_dol_sha1[41];
/* Set at the first ETHInit (the game entered LAN MODE), for the rest of the run. Every console
 * simulates every kart from the pads alone (lockstep), so the port's gameplay changes (cheats,
 * laps, any kart) must be the game's own on all of them, or the races drift apart and the game
 * stops with "Data could not be properly transferred". */
extern volatile uint32_t g_lan_play;
/* Online play (online_game.c): while a session is on (lobby, loading, race) the gameplay settings are the host's lobby rules and the game's own
 * otherwise, as in LAN play: g_onl_rules 1, with the rules' laps (0: the course's), tricks (0 off, 1 on, 2 with wipeouts) and hop jump (0-3). */
extern volatile uint32_t g_onl_rules, g_onl_laps, g_onl_tricks, g_onl_jump_pow;
extern volatile uint32_t g_onl_ex; /* the session's coins, drafting and cheats (online_ui.h ONL_EX_*) */
extern volatile int g_onl_arena;    /* an online Trick Style battle is being started or played: its trick track (0 .. TRICK_TRACKS - 1), else -1 */
extern volatile bool g_onl_loading; /* an online session is taking the game through its menus to the race */
void trick_cpu_seed(uint32_t seed); /* trick.c */
extern volatile uint32_t g_onl_cpus, g_onl_seed; /* the session's computer karts: the host's lobby filled the field; the race's seed (their routes, tricks, choices) */
extern volatile int g_onl_battle, g_onl_btype; /* an online battle being started or played: its arena (online_ui.h ONL_ARENA_ID), else -1; its type */
void eth_exit(void); /* at exit, after plat_pause_threads */
/* The Wi-Fi link, for the - menu and the FPS counter (any thread). up: the tunnel is open (Wi-Fi
 * mode was entered); consoles: the others known, silent: those that don't answer pings (an older
 * build); rtt_ms, rtt_max_ms, loss_pct: the worst of the rest (loss_pct -1: not measured yet). */
typedef struct { bool up; uint32_t seconds, consoles, silent, rtt_ms, rtt_max_ms; int loss_pct; } EthStatus;
void eth_status(EthStatus *st);
void eth_patch_text(void); /* after main.dol's load: the LAN dialogs say Wi-Fi mode and Switch */
/* ETH API: returns true and sets *result if handled (false: the original runs). */
bool eth_call(Ctx *c, const char *name, uint32_t *result);
void eth_interrupt(Ctx *c);
bool thp_decode(uint32_t file, const uint32_t dst[3]);
extern volatile uint64_t g_thp_frames; /* movie frames decoded (the widescreen HUD keeps movies 4:3) */

/* ---- diag.c ---- */
void diag_intrinsic(const char *name);
void diag_set_log_file(const char *path);
void diag_start_watchdog(const char *trace_path);
void diag_flush(void);
void diag_flush_crash(void);
/* What is logged (− menu LOGGING): LOG_GAME = mkdd.log / stderr.log lines, the 5 s trace and the
 * Switch profiler; LOG_AUDIO = audio lines (DSP, AI timing, audio thread); LOG_BATTLE = the battle
 * CPUs' decisions (battle.c, with LOG_GAME). 0 writes nothing. */
enum { LOG_GAME = 1, LOG_AUDIO = 2, LOG_BATTLE = 4 };
extern volatile uint32_t g_log_mask;
/* Race HUD elements not drawn, 1 to 4 players (native.c drawK2D): HUD_* bits. HUD_TIME only
 * until that player finishes. */
enum { HUD_PLACE = 1, HUD_ITEMS = 2, HUD_LAPS = 4, HUD_MAP = 8, HUD_SPEED = 16, HUD_ORDER = 32, HUD_TIME = 64, HUD_ALL = 127,
       HUD_MIRROR = 128,   /* DASHBOARD's rear-view mirror (the menu's only: g_hud_mirror) */
       HUD_COINS = 256 };  /* the coin counter (coins.c), 1 to 4 players */
extern volatile uint32_t g_hud_hide;
/* Race HUD style, 1-4 players while racing (native.c MODERN): 0 the game's, 1 smaller, in the
 * corners and the top centre. g_hud_pills (with g_hud_modern): DASHBOARD, one bar of panels across the
 * top with one player (native.c pill_panels), MODERN with more. g_speed_kmh: the speedometer in km/h
 * (the US game's is mph). */
extern volatile uint32_t g_hud_modern, g_hud_pills, g_speed_kmh;
/* SKIP INTRO (settings.ini skip_intro, on by default): the boot's logo screens hurried and its opening movie left out,
 * straight to the title (hle.c boot_skip) */
extern volatile uint32_t g_skip_intro;
/* Two players side by side (native.c vsplit_sync): the screens left and right instead of top and
 * bottom, from the next race. */
extern volatile uint32_t g_vsplit;
/* Split screen (2-4 players), MULTIPLAYER > FULL DETAIL: the single-player course archive instead of
 * its lower-detail L copy (customtrack.c i_loadCourseData; Dino Dino Jungle's cave crystals), from the next
 * course select, and the course objects the BOL marks single-player only (presence +0x2D bit 0 without
 * bit 1: Dino Trees, Pteranodons, item boxes...), from the next race (battle.c solo_objects). Never in
 * LAN play: both machines must load the same course. */
extern volatile uint32_t g_split_objects;
/* Diagnostics: the race HUD's pictures logged every 300 race frames from this one (0: never). */
extern volatile uint32_t g_hud_log;
/* First-person race camera, 1 to 4 players (native.c FUN_802b6bd4):
 * bit v = view v's (player v + 1's). DRIVER FPV: the eye g_fp_up above and g_fp_fwd ahead of the
 * driver's head, g_fp_tilt radians down (player 1's settings, every view). */
extern volatile uint32_t g_first_person;
extern float g_fp_up, g_fp_fwd, g_fp_tilt, g_fp_look;
/* KART view (CAMERA VIEW, player 1's): bit v = view v's first person keeps its kart (not the
 * characters) drawn. g_kart_eye_on: the eye is the kart's own (kart_eye.h, every mod's karts are the same), else
 * above and ahead of the driver's head. g_kart_add[kart] (up, forward, radians) adds to the kart's own;
 * g_kart_up, g_kart_fwd and g_kart_tilt (radians) to the head's. g_kart_last: player 1's kart, or -1. */
extern volatile uint32_t g_fp_kart, g_kart_eye_on;
extern float g_kart_up, g_kart_fwd, g_kart_tilt, g_kart_add[21][3];
extern volatile int g_kart_last;
extern volatile int g_kart_test_on, g_kart_test[3];
extern volatile int g_kart_test_right, g_kart_test_shot; /* an extra kart picked, the kart screen saved */
/* Look back (held by the front end): bit v turns view v's race camera around (view = player, any
 * number of screens). g_cam_frames[v] counts view v's race camera updates, so the front end knows
 * when that player's Y is a look-back button. */
extern volatile uint32_t g_look_back, g_cam_frames[4];
/* FREE CAMERA (native.c FUN_802b6bd4): view v's right stick sideways, -1..1 (0 inside the dead
 * zone, or FREE CAMERA off): the race camera turns round its kart while held. Let go, it goes
 * back by g_cam_back[v]: CAM_SNAP at once, CAM_EASE gliding, CAM_STAY not (until bit v of
 * g_cam_reset, view v's CAMERA RESET button held, puts it back). */
enum { CAM_SNAP, CAM_EASE, CAM_STAY };
extern volatile float g_cam_pan[4];
extern volatile uint32_t g_cam_back[4], g_cam_reset;
/* CAMERA HEIGHT (native.c FUN_802b6bd4): view v's chase camera's height above its kart times [v]; 1 the game's */
extern volatile float g_cam_height[4];
/* CAMERA DISTANCE (the same): the chase camera's distance behind its kart (across the kart's up axis) times this */
extern volatile float g_cam_dist[4];
/* Kart screen: every unlocked kart for any pair of drivers, whatever their weight class (nonzero = on). */
extern volatile uint32_t g_any_kart;
extern volatile uint32_t g_battle_cpus; /* SINGLE PLAYER BATTLE MODE: battles get computer karts up to 4 */
extern volatile uint32_t g_battle_karts; /* MODS > BATTLE KARTS: the karts in a 1-player battle, 4 to 8 */
extern volatile uint32_t g_bomb_hits; /* MODS > BOB-OMB HITS TO WIN: in a 1-player Bob-omb Blast, 4 (the game's) to 20 */
int battle_bomb_hits(int kart); /* a 1-player Bob-omb Blast: kart's hits so far (battle.c) */
/* VERSUS CPUS (versus.c): a 2-4 player Versus race filled with computer karts up to this many, 4 to 8 (0 off) */
extern volatile uint32_t g_vs_karts;
/* setRace's karts for a Versus of karts (players' karts) and players, 0 to keep them; net: a Wi-Fi race */
int versus_karts(int karts, int players, bool net);
extern volatile int g_bt_kind, g_bt_starts; /* debug (tools/battle_test.sh): the battle type (-1 off), the starts an arena keeps (0 all) */
extern volatile uint32_t g_perfect_start; /* PERFECT STARTS (cheats): every player's kart gets the start boost */
/* DRAFTING (native.c): 0 off, 1 weak, 2 medium, 3 strong; g_draft_cpu for computer karts: 0 none, 1 weaker,
 * 2 the same; g_draft_range the distance to catch one: 0 close, 1 regular, 2 far */
extern volatile uint32_t g_draft, g_draft_cpu, g_draft_range;
/* the streaks (menu.c): g_draft_show[v] for the v-th player kart's screen (0 none, up to 1 the meter
 * filling, 1.5 the boost), g_draft_views player karts, g_draft_seq counts the frames that set them */
extern volatile float g_draft_show[4];
extern volatile uint32_t g_draft_views, g_draft_seq;
/* SPECIAL ITEMS, by character ID (1-20): 0 the character's own special, an item kind (fireballs 7,
 * heart 0x11, egg 0xe, chain chomp 0x15, golden mushroom 8, triple shells 0xb, giant banana 4,
 * Bowser shell 1, bob-omb 0xc) or SPECIAL_ANY (all of them, as Petey and King Boo), from the next race. */
/* MINI-TURBO, players' karts (hle.c): drift stages to blue sparks (3 the game's: the drift and
 * 2 sweeps; 2: 1 sweep; 1: at once), boost speed (times top speed, the game's 1.3) and length
 * (times the kart's own). */
extern volatile uint32_t g_mt_sweeps, g_mt_cpu; /* g_mt_cpu: the computer's karts get them too */
extern volatile float g_mt_speed, g_mt_length;
/* JUMP (hle.c): controller ports holding the JUMP button (bit = port, the front end's), and the
 * hop's upward speed (0: off). One hop per press, players' karts on the ground. */
extern volatile uint32_t g_jump_held;
extern volatile uint16_t g_pad_buttons[4]; /* hle.c: the buttons PADRead gave the game last, per port */
extern volatile float g_jump_power;
extern volatile uint32_t g_jump_rider_only; /* 1: in a kart with a driver and a rider, only the rider's JUMP hops */
/* TRICKS (native.c): while a players' kart is in the air off a ramp or a drop (not the drift hop),
 * a HELD D-pad direction (or a stick flick) turns the drawn kart: up / down flip it, left / right
 * spin it, diagonals both; a tap then the same direction again a special; JUMP the rider's tricks,
 * JUMP then a direction a rider pose. Touchdown is graded by the drawn kart's angle: perfect (a
 * boost), sketchy, bail (WIPEOUTS / the competition: a spin-out); L / R just before it catches a
 * sketchy one. The competition adds combos, multipliers and a signature meter (ZL + ZR). Only what is
 * drawn turns (the physics, camera and shadow stay level). g_trick_pad: 4 bits per controller port
 * (TRICK_*), the front end's; bit TRICK_SIG_BIT + port: that port's signature buttons held (ZL + ZR;
 * a GameCube pad's L + R, a sideways Joy-Con's SL + SR). Off once the game has entered LAN MODE (g_lan_play). */
enum { TRICK_UP = 1, TRICK_DOWN = 2, TRICK_LEFT = 4, TRICK_RIGHT = 8, TRICK_SIG_BIT = 16 };
extern volatile uint32_t g_tricks, g_trick_pad;
extern volatile uint32_t g_trick_comp, g_trick_frames, g_trick_score[8], g_trick_live; /* the trick competition: on, frames played (kart 0's), points per kart, the countdown seen this race (its HUD from then) */
/* trick.c: the trick guide over a trick battle's pause screen: 0 closed, else its page (1-2); the pause screen's "Y: TRICK GUIDE" while closed */
extern volatile uint32_t g_trick_guide, g_trick_guide_hint;
extern volatile uint32_t g_trick_res, g_trick_res_t; /* the trick results (native.c trick_results): 0 not yet, 1 shown, 2 passed by; frames shown */
void trick_guide_pad(Ctx *c, uint8_t *M, PadStatus p[4]); /* trick.c: the trick guide's buttons (opens on Y over the pause screen; the game sees none while it is open) */
void trick_battle_pad(Ctx *c, uint8_t *M, uint16_t *btn); /* trick.c: a trick battle's type page and pause CHANGE BATTLE passed by, no balloons, the TRICK STYLE banner, the results' buttons, from PADRead */
extern volatile uint32_t g_trick_total[8], g_trick_track, g_trick_ended, g_trick_music, g_trick_newrace; /* points banked at time up, the arena (1-6, 0 none), the clock ran out, the loading course's music id, a race just loaded */
/* trick.c: the sixteen tracks in four cups (track k is cup k / 4's, Course/Trick/T<k+1>.arc), and the track picker
 * over the stage page (menu.c menu_trick_pick draws it): g_tp_page 0 hidden, 1 SINGLE TRACK / TRICK CUP (g_tp_mode
 * 0 / 1), 2 the cups (g_tp_cup), 3 a cup's tracks (g_tp_track), 4 a cup's next round (goes on by itself). A cup under way:
 * g_trick_cup 1-4 (0 none), g_trick_round 0-3 (the round on, or just played while its results show). g_tp_confirm:
 * a cup's pause menu asks QUIT? (g_tp_csel 0 YES, 1 NO) */
#define TRICK_CUPS 4
#define TRICK_TRACKS 16
extern const char *const TRICK_CUP_NAME[TRICK_CUPS];
extern const char *const TRICK_TRACK_NAME[TRICK_TRACKS];
extern volatile uint32_t g_tp_page, g_tp_mode, g_tp_cup, g_tp_track, g_tp_t, g_trick_cup, g_trick_round, g_trick_pick, g_tp_confirm, g_tp_csel, g_tp_place;
void trick_pick(Ctx *c, uint8_t *M, int k);
void trick_pick_pad(Ctx *c, uint8_t *M, PadStatus p[4]); /* trick.c: the picker's buttons and the cup's way between rounds, from PADRead */
void ct_pick_pad(Ctx *c, uint8_t *M, PadStatus p[4]); /* ctpick.c: CUSTOM's pages (over the mode page and the course page) */

#define TRICK_COMP_FRAMES 7200 /* 2 minutes */
#define SPECIAL_ANY 0xFF
extern volatile uint8_t g_special[21];
/* Start-up: game lines are logged whatever LOGGING says, each written to the SD card at once, so
 * a start that crashes or hangs shows its last step. The front end clears it at the first game frame. */
extern volatile bool g_log_boot;
