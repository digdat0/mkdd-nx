/* The − menu: settings (saved to settings.ini), button mapping and the on-screen overlay
 * (menu panel, FPS counter). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The GameCube buttons, then the port's own button actions (MAP_FP: DRIVER HIGH first person on /
 * off, MAP_KFP: KART FPV on / off) */
enum { GC_A, GC_B, GC_X, GC_Y, GC_Z, GC_L, GC_R, GC_START, GC_COUNT, MAP_FP = GC_COUNT, MAP_JUMP, MAP_CAM_RESET, MAP_KFP, MAP_COUNT };
typedef struct {
    bool wide;         /* 16:9: wider game camera, race HUD at the screen edges, menus 4:3 in the middle
                          (else 4:3 pillarboxed) */
    int ultra;         /* PC: the widescreen's shape, 0 16:9, 1 21:9, 2 32:9 (the Switch is always 16:9) */
    int sharpen;       /* PC: SHARPEN on the picture as it goes to the screen: 0 off, 1 low, 2 medium, 3 high */
    bool skip_intro;   /* PC: boot straight to the title (runtime/hle.c boot_skip); settings.ini skip_intro=0 keeps the intro */
    int ssaa;          /* PC: ANTI-ALIASING with AUTO resolution, supersampling: 0 off, 1 2x (1.5x a side), 2 4x (2x a side) */
    bool show_ping;    /* online: a small ping readout in the corner (Debug > Net Latency) */
    int show_fps;      /* 0 off, 1 FPS, 2 FPS + frame times (GAME / GX / RENDER ms) */
    int rumble;        /* 0 off, 1 low, 2 high */
    bool unlock_all;   /* every character, kart, cup and mode, this session only (never saved) */
    bool any_kart;     /* kart screen: no weight classes, every unlocked kart for any drivers */
    int special_mode;  /* SPECIAL ITEMS: 0 normal, 1 any (every character as Petey / King Boo), 2 custom */
    int special[20];   /* custom, by character ID - 1: SPECIAL_NAMES index (9 = any) */
    int mt_sweeps;     /* MINI-TURBO SWEEPS: drift stages to blue sparks, 3 (the game's), 2 or 1 */
    int mt_speed;      /* MINI-TURBO SPEED: MT_SPEEDS index, 0 the game's */
    int mt_length;     /* MINI-TURBO LENGTH: MT_LENGTHS index, 0 the game's */
    bool mt_cpu;       /* MINI-TURBO FOR CPUS: the three above for the computer's karts too */
    bool perfect_start; /* PERFECT STARTS: every player's kart gets the start boost */
    int draft;         /* GAME > DRAFTING: 0 off (the default), 1 on */
    int draft_cpu;     /* DRAFTING > CPU DRAFTING: 0 off, 1 weaker, 2 the same as players' (the default) */
    int draft_power;   /* DRAFTING > DRAFT STRENGTH: 0 weak, 1 medium (the default), 2 strong (runtime g_draft 1-3) */
    int draft_range;   /* DRAFTING > DRAFT DISTANCE: 0 close, 1 regular (the default), 2 far (runtime g_draft_range) */
    int coins;         /* GAME > COINS (runtime/coins.c g_coins): Grand Prix and versus, from the next race */
    bool battle_cpus;  /* MODS > SINGLE PLAYER BATTLE MODE (default on): battles filled up to 4 karts with computer karts */
    int battle_karts;  /* MODS > BATTLE KARTS (default 4): the karts in a 1-player battle, 4 to 8 */
    int bomb_hits;     /* MODS > BOB-OMB HITS TO WIN (default 4, the game's): in a 1-player Bob-omb Blast, 4 to 20 */
    int vs_karts;      /* GAME > VERSUS CPUS (runtime/versus.c g_vs_karts): 0 off (the default), else 4-8 karts in a 2-4 player Versus */
    int tricks;        /* GAME > TRICKS: 0 off (the default), 1 on, 2 on + wipeouts (native.c g_tricks) */
    int jump_rider;    /* GAME > BACK SEAT JUMP: 1 the JUMP button works for the rider of a two-player kart only */
    int jump;          /* JUMP: 0 off, 1-3 low / mid / high hop on the JUMP button (map[MAP_JUMP]) */
    int laps;          /* LAPS: Grand Prix and Versus races, 0 the course's own, else 1-7 */
    int free_cam;      /* FREE CAMERA: 0 off, the right stick turns the race camera round the kart and
                        * when let go 1 snaps back, 2 eases back, 3 stays (CAMERA RESET: back) */
    int cam_height;    /* CAMERA HEIGHT: the chase camera's, 0-3 low / medium / regular (the game's) / high */
    int cam_dist;      /* CAMERA DISTANCE: the chase camera's, 0-4 very close / close / regular (the game's) / far / very far */
    int logging;       /* 0 disabled, 1 game, 2 game + audio, 3 audio, 4 game + battle AI */
    bool hd_textures;  /* use the HD texture file (HD_FILE) when there is one */
    int items;         /* ITEMS: 0 the game's, 1 the game's and mods/items', 2 mods/items' only; from the next race */
    int test_item;
    unsigned items_off; /* CHOOSE ITEMS: a bit per custom item switched off */
    bool characters;   /* EXTRA CHARACTERS: load mods/characters (character packs), from the next start */
    bool karts;        /* EXTRA KARTS: load mods/karts, from the next start */
    bool audio;        /* STEREO MUSIC: MKDD Plus plays the streams in mods/audio, from the next start */
    int language;      /* MODS > LANGUAGE, from the next start: LANG_NAMES index (0 English, the USA game's); the
                        * others need their files in mods/lang/<name> (from a PAL or Japanese disc, by MKDD-NX Tools) */
    char mod[16];      /* the mod to play, from the next start: "auto" (the first found), "off" or a MODS key */
    int fov[2];        /* race camera field of view for 4:3 / 16:9: 0 normal (the game's), 1 wide, 2 wider, 3 widest, 4 wideee */
    int aniso;         /* texture filtering: 0 normal, 1-4 anisotropic 2x / 4x / 8x / 16x */
    bool border;       /* 4:3: checkered border art in the side bars during races */
    unsigned hud_hide; /* race HUD elements turned off, single player: HUD_* bits (runtime/rt.h) */
    int hud_style;     /* race HUD, single player: 0 classic (the game's), 1 modern (runtime native.c MODERN, the default), 2 dashboard (one player; more: modern), its rear-view mirror in hud_hide (HUD_MIRROR) */
    bool speed_kmh;    /* speedometer in km/h; mph (the US game's) when false */
    bool vsplit;       /* two players side by side (MULTIPLAYER > SPLIT SCREEN); top and bottom (the game's) when false */
    bool split_objects; /* MULTIPLAYER > FULL DETAIL: the single-player course archive and objects in split screen too (battle.c) */
    int camera;        /* race camera (CAMERA VIEW): 0 the game's, 1 DRIVER FPV, 2 KART FPV (first person, the kart's front in view) */
    int drv_up, drv_forward, drv_tilt; /* DRIVER FPV: eye above and ahead of the driver's head, degrees down */
    int kart_up, kart_forward, kart_tilt; /* KART view if the kart can't be read: eye above and ahead of the driver's head, degrees down */
    int kart_add[21][3]; /* KART view, by EKartID: up, forward, degrees down, added to kart_eye.h */
    bool profiler;     /* sampling profiler (logs/mkdd_prof.bin), from the next start */
    bool gpu_test;     /* GPU TEST: the renderer's in-race comparison and profile in the log, from the next start */
    int menu_hold;     /* OPEN MENU: seconds - must be held to open this menu, 0 (the default): a press. Keeps it from children */
    bool game_clocks;  /* CLOCKS: GAME, the port raises the handheld profile and boosts the CPU while
                        * booting; off (SYSTEM, the default) leaves clocks alone, for overclock tools. Next start */
    bool lan;          /* LAN play over Wi-Fi: a Broadband Adapter (eth.c), from the next start (MULTIPLAYER > LAN PLAY) */
    char lan_peer[64]; /* "a.b.c.d[:port]": the other console's address, for networks that drop broadcasts ("" none; MULTIPLAYER > LAN PEER) */
    int docked_res;    /* docked (TV), 1080p output: DOCKED_NATIVE (the game's 640x480-ish frame), _1_5X, _2X, _3X, _4X or
                        * _AUTO (2x, stepping down while the GPU can't keep up). Values kept from when it was on/off. */
    int handheld_res;  /* handheld, 1280x720 screen: HANDHELD_NATIVE (640x480-ish), _1_25X, _1_5X (960x720, the
                        * screen's own lines), _2X, _3X or _AUTO (1.5x, stepping down while the GPU can't keep up) */
    uint64_t map[MAP_COUNT]; /* Switch buttons (HidNpadButton_*) that press each GameCube button: the
                             * BUTTON MAPPING page's actions (menu.c ACTIONS), one per Switch button */
    uint64_t jmap[MAP_COUNT]; /* the same for a single Joy-Con held sideways (JOY-CON SIDEWAYS), its buttons
                               * as main_switch.c sideways_buttons names them */
    /* players 2-4's own CAMERA and BUTTON MAPPING (the - menu opened from their controller), saved
     * as p2_* .. p4_*; own false: they drive with player 1's (player_set) */
    struct PlayerSet {
        bool own;
        int camera, cam_height, cam_dist, free_cam; /* as the fields above */
        uint64_t map[MAP_COUNT], jmap[MAP_COUNT];
    } pl[3];
} Settings;
typedef struct PlayerSet PlayerSet;
enum { DOCKED_NATIVE, DOCKED_2X, DOCKED_1_5X, DOCKED_AUTO, DOCKED_3X, DOCKED_4X, DOCKED_5X, DOCKED_6X, DOCKED_8X }; /* 5X-8X: PC only */
enum { HANDHELD_NATIVE, HANDHELD_1_25X, HANDHELD_1_5X, HANDHELD_AUTO, HANDHELD_2X, HANDHELD_3X };

extern Settings g_set;
/* The standard layout: what every screen outside driving uses, whatever BUTTON MAPPING says */
extern const uint64_t g_map_default[MAP_COUNT];
extern const uint64_t MAP_DRIVE_DEFAULT[MAP_COUNT]; /* BUTTON MAPPING's default (driving) */
/* HD textures converted by tools/hdtex_pack.py, in the app folder's mods/hd/ */
#define HD_FILE "hd-textures.bin"

/* Colour option, kept in its own file (save/color.ini) apart from settings.ini and the game save.
 * ACCURATE shows the image as rendered; VIVID and CUSTOM adjust it in the final blit. */
enum { COLOR_ACCURATE, COLOR_VIVID, COLOR_CUSTOM, COLOR_MODES };
typedef struct {
    int mode;
    int bright, contrast, sat; /* CUSTOM values, -10..10 */
} ColorSet;
extern ColorSet g_color;
void color_load(const char *path);
/* Gamma exponent, saturation and contrast for render_present. */
void color_adjust(float adj[3]);
/* __DATE__ " " __TIME__ of main_switch.c (rebuilt every build), shown in the menu as BUILD HHMM */
extern const char g_build_stamp[];

void settings_load(const char *path);
void settings_save(void);
/* Feed one frame of controller state. Returns true while the menu is open (the game then gets
 * a neutral pad). *quit is set when the player chose Exit. */
bool menu_input(const uint64_t down[4], const uint64_t held[4], bool *quit);
/* Player p's buttons the game must not see yet: pressed in the menu (A, B, -) by whoever had it
 * open and still held after it closed. Buttons held from before the menu opened (gas) reach the game at once. */
uint64_t menu_blocked(int p);
/* Player p's (0-3) camera and driving buttons: their own (players 2-4, once set in their menu), else player 1's */
void player_set(int p, PlayerSet *out);
/* Every frame: each player's CAMERA settings -> the runtime (g_cam_height, g_cam_dist, g_cam_back,
 * a CAMERA VIEW change -> that player's g_first_person / g_fp_kart bit) */
void camera_apply(void);
/* The menu (or a button capture) is on screen: the game is paused meanwhile. */
bool menu_is_open(void);
bool menu_runs_behind(void); /* the online screens: the game runs on behind them */
/* Player chose CONTROLLERS: returns true once, the caller shows the system controller screen. */
bool menu_take_controllers(void);
bool menu_take_peer(void); /* LAN PEER picked: show the keyboard */
/* The screen shape the game is drawn at in widescreen: 16:9, or on PC 21:9 / 32:9 (ultrawide). A
 * 21:9 or 32:9 window close to that shape (3440 x 1440, 2560 x 1080, 5120 x 1440) gets its own exact
 * shape, so it fills the screen with no thin bars. */
float menu_wide_aspect(int w, int h);
bool menu_take_fullscreen(void); /* FULL SCREEN picked (PC only): switch it */
/* Draw the overlay (menu if open, FPS and perf line if enabled) over the default framebuffer. */
void menu_draw(int w, int h, float fps, const char *perf);
/* Read the MarioFont letters from the (opened) disc; later calls do nothing. */
void menu_font_load(void);
/* Start-up choice in the loading screen's style: title, n options (sel highlighted), hint line. */
void menu_choice(int w, int h, const char *title, const char *const *opts, int n, int sel, const char *hint);
/* Start-up / message screen in the menu's style: logo, two lines, progress bar (< 0: none). */
void menu_loading(int w, int h, const char *line1, const char *line2, float progress);
/* The 4:3 border art in the side bars beside a w x h screen's 4:3 picture (after render_present). */
void menu_border(int w, int h);
/* Character select with character packs: the page above the grid, each player's variant bottom right. */
void menu_char_hint(int w, int h);
/* the trick guide over a trick battle's pause screen (runtime/trick.c g_trick_guide), or its "Y TRICK GUIDE" hint there */
void menu_trick_guide(int w, int h);
/* the trick track picker over a trick battle's stage page (runtime/trick.c g_tp_page) */
void menu_trick_pick(int w, int h);
void menu_ct_pick(int w, int h); /* CUSTOM's pages (runtime/ctpick.c) over the game's */
void menu_lan_select(int w, int h); /* the LAN MODE selection (runtime/lansel_view.c) over the game's */
/* What the start-up found: the mods usable in mods/ (bit n - 1 for MODS[n - 1]) and the one this
 * session plays (0: none). */
void menu_set_mods(unsigned found, unsigned running);
/* At start-up: whether mods/characters exists and whether its characters were loaded. */
void menu_set_chars(bool found, bool running);
/* At start-up: whether mods/karts holds karts and whether they were loaded. */
void menu_set_karts(bool found, bool running);
void menu_set_items(bool found); /* mods/items: an item to add was there */
/* At start-up: whether mods/audio holds streams and whether this session plays them. */
void menu_set_audio(bool found, bool running);
/* Mod n (mods_pick) is MKDD Plus, the only one mods/audio's streams belong to: the Retro Track
 * mods use the same file names for other music. */
bool mod_is_plus(unsigned n);
/* The mod the MOD setting picks among the found ones (bit mask as above): 0 none, n = MODS[n - 1]. */
unsigned mods_pick(unsigned found);
/* MODS > LANGUAGE: the names (the PAL and Japanese discs' folder names; hle.c turns the index into the
 * game's language number), the ones
 * installed in mods_dir/lang (bit n: LANG_NAMES[n]), the one to play (0 English when it isn't
 * installed), and which one this session plays */
#define LANG_COUNT 6
extern const char *const LANG_NAMES[LANG_COUNT];
unsigned langs_find(const char *mods_dir);
int langs_pick(unsigned found);
void menu_set_langs(unsigned found, int running);
/* Open the menu (game paused) on its main page, with notice as the hint until the cursor moves. */
void menu_open(const char *notice);
void special_apply(void); /* SPECIAL ITEMS settings -> the runtime's g_special */
void cheats_apply(void);  /* the CHEATS page's game settings (special items, mini-turbo) -> the runtime */
/* 5x7 bitmap ("0"/"1" x 35, rows top first) for c, or NULL. */
const char *font_glyph(char c);
