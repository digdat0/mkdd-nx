/* Custom items (mods/items/<key>: model.bmd, icon.bti, made by tools/itempack.py), added next to the game's.
 *
 * The game's item numbers are full (16 is "none", 17-21 the triples), so a custom item is one of the game's with a
 * mark of ours: the game plays the base item, and the mark changes its look and what it does. Nothing here runs
 * without the files, with MODS > EXTRA ITEMS off, or in a LAN or online race (the other consoles know nothing of it).
 *
 * The Black Shell, a green shell (kind 0): the roulette turns a third of its green shells into one; it explodes
 * (the game's Bob-omb) when it goes, and it goes at the first wall it hits.
 * The Rainbow Mushroom, a golden mushroom (kind 12): half the golden mushrooms; its first boost also starts the
 * game's star (KartStar::MakeStar), so it flashes rainbow and can't be hurt.
 *
 * The Mega Mushroom, a mushroom (kind 5): its boost, and for 8 seconds its user is big (the game's own Lightning scale,
 * KartThunder +8, above 1 instead of below), items pass through them and a kart they touch spins out.
 * The POW Block, a mushroom without the boost: a second after use every kart ahead of its user spins out.
 * The Blooper, a mushroom without the boost: every kart ahead is inked. A player's screen is covered for 7 seconds
 * (items_ink, drawn by switch/menu.c); a computer's kart loses control for a moment instead.
 * Bullet Bill, a mushroom: used, it stays in hand for 5 seconds and is drawn big in the kart's place. A player's kart
 * steers itself along the course (items_pad, the route driver of padrec.c), boosting; nothing hits it and it spins out what it touches.
 *
 * The third set, mostly the above again: the Giga Mushroom is a bigger Mega, the Mini Mushroom the other way (small, items
 * miss, nobody is run over). Banzai Bill is a longer, bigger Bullet Bill. The Metal Box and the Rock Mushroom are drawn in
 * the kart's place like the Bill but the player keeps the wheel (the Rock boosts, the box lasts longer). The Boo Mushroom
 * is a boost and the Boo's ghost. The Life Mushroom is a boost, and the next spin-out within 20 seconds ends in a star.
 * The Explosive Shell is a red shell that goes off like the Black Shell.
 *
 * The fourth set: the Boonana is a banana that steals the item of whoever slips on it, the Purple Shell a red shell that also shrinks
 * who it hits, the DK Barrel a banana that explodes, the Feather a high jump with the boost on landing. The Homing
 * Bill and Pac-Man are looks only, on the blue shell and the Chain Chomp.
 *
 * Guest layout used (US main.dol): ItemObj +0x4 position, +0x7c kind, +0x80 ExModel (its model data array at +0x88),
 * +0x118 state (7, 8 gone, 10 removed), +0x120 owner, +0x124 driver, +0x284 light, +0x2df walls hit. ItemObjMgr
 * (r13 - 0x54e0) +0x24c the stocked kind [8][2] (16 bytes a kart, 8 a driver), +0x2cc the held ItemObj * [8][2],
 * +0x4f0 + 12 * kind the kind's objects (link: object +0, next +0xc). ExModel +0x8c its J3DModel array, vtable +0xc
 * createDifferedModel. KartCtrl (r13 - 0x4e98) +0xa0 the karts' bodies; KartBody +0xd4 its KartStar. */
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include "native_impl.h"
#include "rt.h"
#include "charpack.h"
#include "items.h"
#include "coins.h"
#include "gx.h"
#include "gp_inline.h"

uint32_t sel_call(Ctx *c, uint32_t fn, uint32_t a, uint32_t b, uint32_t c3, uint32_t d, uint32_t e); /* drivers.c */

/* a pointer to follow. Not IS_RAM alone: that is true of 0, and a null would pass for an object */
static inline bool ptr_ok(uint32_t a) { return a && IS_RAM(a); }

#define F_occurItem 0x8020929Cu
#define F_setStateDisappear 0x80214624u
#define F_simpleDraw 0x80218FC8u
#define F_heapCreate 0x8001287Cu   /* JKRExpHeap::create(mem, size, parent, flag) */
#define F_heapCurrent 0x80014B28u  /* JKRHeap::becomeCurrentHeap */
#define F_heapFreeAll 0x80014CB8u
#define F_loadBmd 0x80060588u      /* J3DModelLoaderDataBase::load(data, flags) */
#define F_exPatch 0x80182560u      /* what ExModel::patchModelData does to a model, without listing it */
#define F_lodBias 0x8019111Cu
#define F_setLodBias 0x801823F0u
#define F_setFog 0x8017A6DCu       /* Course::setFogInfo(model data) */
#define F_setLightMask 0x80182610u
#define F_newSharedDL 0x80074A58u
#define F_simpleCalcMat 0x80074C4Cu
#define F_makeSharedDL 0x80074BD8u
#define F_drawerNew 0x80191300u    /* SimpleDrawer: the game draws simple items with one material for all of a kind */
#define F_drawerInit 0x80191318u
#define F_drawerNext 0x801913A8u
#define F_drawerLight 0x801AF2ACu
#define F_status2Kart 0x801245E8u
#define F_exMakeSharedDL 0x80182A2Cu /* ExModel::makeSharedDL, ::lock */
#define F_exLock 0x80182AB4u
#define F_makeStar 0x802C79D0u
#define F_thunderSpin 0x802C9D20u /* KartCrash::MakeThunderSpin */
#define CLOUD_FRAMES 360u         /* 6 seconds from use to the strike */
#define F_spin 0x802C9710u        /* KartCrash::MakeSpin(crash, item or 0) */
#define MEGA_FRAMES 480u          /* 8 seconds big */
#define MEGA_GROW 30u             /* frames to grow, and to shrink back */
#define MEGA_SCALE 1.75f
#define MEGA_REACH 380.0f         /* how near another kart must be to be run over */
#define F_halfSpin 0x802C9A34u    /* KartCrash::MakeHalfSpin(crash, item or 0) */
#define INK_FRAMES 420u           /* 7 seconds of ink: 3 whole, then 4 evaporating (switch/menu.c) */
#define INK_DRY 240u
#define F_mashDash 0x802AD2F0u    /* KartGame::MakeMashDash */
#define POW_FRAMES 60u            /* a second from use to the hit */
#define F_kartPos 0x80225838u        /* a kart's position -> a Vec */
#define F_createEmtThunder 0x801FD834u /* JPEffectMgr::createEmtThunder(name, pos): a bolt's emitter */
#define F_deleteEmtThunder 0x801FD954u
#define F_flashThunder 0x80231F70u   /* EffectScreenMgr::flashThunder(kart): the screen's flash */
#define D_boltNames 0x80339338u      /* ItemThunder's four emitter names, 16 bytes apart */
#define BOLT_FRAMES 150u             /* how long the bolt stays over the kart */
#define CLOUD_CHECK 90u           /* then the log says whether the kart shrank */
#define D_simpleDrawFlag 0x80338350u /* sSimpleDrawItemFlg[16] */
#define D_defaultMtx 0x8032872Cu     /* j3dDefaultMtx */

#define ITEM_NONE 16u
#define ITEM_GREEN 0u
#define ITEM_RED 2u
#define ITEM_BOMB 8u
#define ITEM_GOLDEN 12u
#define ITEM_MUSHROOM 5u
#define ITEM_BANANA 3u
#define ITEM_CHOMP 7u
#define ITEM_BLUE 13u
#define RANK_AT 0x88u /* KartChecker: the race rank, 1 first (read from a race: a permutation of 1-8) */
#define TAGS 256
#define REFILL_FRAMES 90u /* TEST ITEM: how long a hand stays empty */
#define ALTS 64

enum { BLACK_SHELL, RAINBOW_MUSHROOM, BOO, THUNDER_CLOUD, MEGA, POW, BLOOPER, BULLET,
       GIGA, MINI, METAL, ROCK, BOO_MUSHROOM, BANZAI, LIFE, EXPLOSIVE,
       BOONANA, PURPLE, BARREL, HOMING, FEATHER, PACMAN, QBLOCK, PULLSTAR, WAND, SNOWBALL, PENGUIN, ITEMS,
       ROCK_BALL = ITEMS, MODELS }; /* after ITEMS: models that are not items (what a Rock Mushroom's kart is drawn as) */
typedef struct {
    const char *key, *name;
    uint32_t base, share;  /* the game's item it is; how many in 100 of the roulette's rolls of that item become it */
    float size;            /* its model's size against the game's (the models' own radii: shell 28, Boo 7, cloud 146) */
} Item;
static const Item ITEM[MODELS] = {
    [BLACK_SHELL] = {"black_shell", "Black Shell", ITEM_GREEN, 33, 1.0f},
    [RAINBOW_MUSHROOM] = {"rainbow_mushroom", "Rainbow Mushroom", ITEM_GOLDEN, 50, 1.0f},
    [EXPLOSIVE] = {"explosive_shell", "Explosive Shell", ITEM_RED, 33, 0.6f},
    /* the mushroom's: 89 together, the other 11 stay mushrooms (keep the sum under 100) */
    [BOO] = {"boo", "Boo", ITEM_MUSHROOM, 12, 4.0f},
    [THUNDER_CLOUD] = {"thunder_cloud", "Thunder Cloud", ITEM_MUSHROOM, 7, 0.2f},
    [MEGA] = {"mega_mushroom", "Mega Mushroom", ITEM_MUSHROOM, 7, 0.7f},
    [POW] = {"pow_block", "POW Block", ITEM_MUSHROOM, 5, 0.7f},
    [BLOOPER] = {"blooper", "Blooper", ITEM_MUSHROOM, 5, 0.2f},
    [BULLET] = {"bullet_bill", "Bullet Bill", ITEM_MUSHROOM, 3, 0.2f},
    [GIGA] = {"giga_mushroom", "Giga Mushroom", ITEM_MUSHROOM, 3, 0.8f},
    [MINI] = {"dd_mini_mushroom", "Mini Mushroom", ITEM_MUSHROOM, 6, 1.1f},
    [METAL] = {"dd_metal_box", "Metal Box", ITEM_MUSHROOM, 5, 1.4f},
    [ROCK] = {"rock_mushroom", "Rock Mushroom", ITEM_MUSHROOM, 5, 1.1f},
    [BOO_MUSHROOM] = {"boo_mushroom", "Boo Mushroom", ITEM_MUSHROOM, 6, 1.15f},
    [BANZAI] = {"banzai_bill", "Banzai Bill", ITEM_MUSHROOM, 2, 0.3f},
    [LIFE] = {"dd_life_shroom", "Life Mushroom", ITEM_MUSHROOM, 6, 1.1f},
    [FEATHER] = {"feather", "Feather", ITEM_MUSHROOM, 5, 0.52f},
    [BOONANA] = {"boonana", "Boonana", ITEM_BANANA, 30, 1.0f},
    [PURPLE] = {"purple_shell", "Purple Shell", ITEM_RED, 25, 0.6f},
    [BARREL] = {"dd_dk_barrel", "DK Barrel", ITEM_BANANA, 15, 1.0f}, /* not on the giant banana: that one draws its own model whatever its ExModel holds */
    [HOMING] = {"dd_bullet_bill", "Homing Bill", ITEM_BLUE, 50, 1.0f},
    [PACMAN] = {"dd_pac_man", "Pac-Man", ITEM_CHOMP, 50, 1.0f},
    [QBLOCK] = {"question_block", "? Block", ITEM_MUSHROOM, 3, 0.5f},
    [PULLSTAR] = {"pull_star", "Pull Star", ITEM_MUSHROOM, 3, 0.8f},
    [WAND] = {"magic_wand", "Magic Wand", ITEM_MUSHROOM, 3, 1.5f},
    [SNOWBALL] = {"snowball", "Snowball", ITEM_GREEN, 25, 0.13f},
    [PENGUIN] = {"penguin_suit", "Penguin Suit", ITEM_MUSHROOM, 3, 0.4f},
    [ROCK_BALL] = {"rock_ball", "Boulder", ITEM_MUSHROOM, 0, 1.0f},
};
/* the items that put something else in the kart's place for a while */
typedef struct {
    uint16_t frames, boost; /* how long; a mushroom's boost every so many frames (0: none) */
    bool steer;             /* a player's kart drives itself */
    int model;
    float size, lift, reach; /* drawn how big, how far above the kart's origin; how near a kart is run over */
} Form;
static const Form FORM[ITEMS] = {
    [BULLET] = {300, 15, true, BULLET, 1.25f, 155.0f, 380.0f},
    [BANZAI] = {420, 15, true, BANZAI, 1.5f, 180.0f, 520.0f},
    [METAL] = {600, 0, false, METAL, 4.6f, 0.0f, 340.0f},
    [ROCK] = {360, 40, false, ROCK_BALL, 0.5f, 118.0f, 380.0f},
    [PULLSTAR] = {120, 15, true, PULLSTAR, 2.2f, 110.0f, 380.0f},
    [PENGUIN] = {180, 40, false, PENGUIN, 0.5f, 20.0f, 340.0f}, /* 3 seconds (was 10, then 5: too strong) */
};

/* above the game's memory: the drawer's 16 bytes, then per item its files (icon, model), then a heap for the models */
#define ITEM_ICON_AT 0x40u
#define ITEM_MODEL_AT 0x4000u
#define ITEM_SLOT 0x30000u
#define ITEM_HEAP_AT (MODELS * ITEM_SLOT)
#define ITEM_HEAP 0x400000u
#define ITEM_MEM (ITEM_HEAP_AT + ITEM_HEAP)

volatile int g_items_mode = ITEMS_MIXED;
volatile unsigned g_items_off;
static bool s_only;      /* this race: ours only */
static unsigned s_off;   /* this race: the items switched off */

static struct { uint8_t *model, *icon; uint32_t model_n, icon_n, data; bool in_race; } s_item[MODELS];
static bool s_race, s_drawing; /* custom items in this race */
static int s_force = -1;       /* a test: every roulette gives this one, CPUs' too */
static volatile int s_cheat = -1; /* MODS > TEST ITEM: every player's roulette gives this one */
static uint32_t s_mem, s_heap, s_rng;
static uint32_t s_tag[TAGS];
static uint8_t s_what[TAGS], s_used[TAGS];
static uint8_t s_pending[8][2]; /* the roulette stocked item n - 1 for this driver, not yet in their hands */
/* a golden mushroom is not simple-drawn: each object has a J3DModel of its own, so ours is a second one per object */
static struct { uint32_t obj, data, model, our_data, our_model; } s_alt[ALTS];
static int s_nalt;
static struct { uint32_t obj, view, mtx, p3; int what; } s_draw[TAGS];
static int s_ndraw;
static uint8_t s_ghost_seen[8];
static uint16_t s_ghost[8]; /* Boo: frames the user stays a ghost (items pass through, the kart blinks) */
static uint16_t s_cloud[8], s_cloud_chk[8]; /* Thunder Cloud: frames to the strike, frames to the check after it */
static uint32_t s_bolt[8][4]; /* Thunder Cloud: the bolt's emitters over each kart */
static uint16_t s_bolt_t[8];  /* and the frames they have left */
static int8_t s_steal[8][2];  /* Boo: the kind this driver's next roulette ends on (-1: none) */
static uint8_t s_empty[8][2]; /* TEST ITEM: frames this driver has had no item */
static uint16_t s_mega[8], s_run_over[8]; /* Mega: frames left big; frames before this kart can be run over again */
static uint16_t s_pow[8];                 /* POW: frames to its hit, by its user's kart */
/* a used POW Block or Thunder Cloud that is still to be seen: its object stays in the hand until it has done its work,
 * drawn thrown ahead of the kart or over it. [0] the POW's, [1] the cloud's */
static uint32_t s_show[8][3]; /* [2] the Magic Wand, thrown ahead while it works */
static uint16_t s_wand[8];    /* Magic Wand: frames its throw has left (the bananas come when it lands) */
static uint32_t s_show_seen[8][3]; /* and the object last logged as drawn there */
static uint16_t s_ink[8], s_daze[8]; /* Blooper: frames a kart stays inked; frames until a computer's kart loses control */
static float s_ink_show[4];
static volatile unsigned s_ink_views, s_ink_seq;
static uint16_t s_bullet[8]; /* Bullet Bill: frames left, and the item object drawn as the bullet */
static uint32_t s_bullet_obj[8];
static struct { uint32_t obj; uint8_t what; } s_hand[8][2]; /* the item of ours each hand was given: if its tag is lost the hand is tagged again */
static int8_t s_give_kind[8][2]; /* ? Block, Magic Wand: the item this driver is to be handed once their hand is empty (-1: none) */
static uint16_t s_give_wait[8][2], s_give_left[8][2];
static uint8_t s_ice_seen[8];
static uint8_t s_surf[8], s_surf_log[8]; /* Penguin Suit: the surface under each kart (coins_surface; 0xff none), and the one last logged */
static uint16_t s_freeze[8]; /* Snowball: frames a kart's controls are frozen */
static uint32_t s_ended[8]; /* the form object we let go of: the game releases it once more as it goes (not a plain mushroom) */
static uint8_t s_form[8]; /* which of FORM's items the kart is in */
static uint8_t s_big[8];  /* which of MEGA, GIGA, MINI s_mega's frames are */
static uint16_t s_life[8];    /* Life Mushroom: frames it still waits for a spin-out */
static uint8_t s_life_hit[8]; /* and the spin-out has begun */
static uint16_t s_jump[8], s_push[8]; /* Feather: frames since its jump began (0: none), frames the push up has left */
static float s_jump_y[8], s_jump_top[8];
static unsigned s_held, s_blown, s_boost; /* counted in the log lines (rt_log drops a line it has printed before) */

static uint8_t *read_file(const char *dir, const char *key, const char *name, uint32_t max, uint32_t *n) {
    char p[512];
    snprintf(p, sizeof p, "%s/%s/%s", dir, key, name);
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = size >= 0x20 && (uint32_t)size <= max ? malloc((size_t)size) : NULL;
    if (b && fread(b, 1, (size_t)size, f) != (size_t)size) free(b), b = NULL;
    fclose(f);
    if (!b) rt_log("items: %s is not usable (%ld bytes)", p, size);
    else *n = (uint32_t)size;
    return b;
}

bool items_scan(const char *dir) {
    const char *force = getenv("MKDD_ITEMS_FORCE"), *cheat = getenv("MKDD_ITEMS_CHEAT");
    bool any = false;
    for (int k = 0; k < MODELS; k++) {
        uint8_t *model = read_file(dir, ITEM[k].key, "model.bmd", ITEM_SLOT - ITEM_MODEL_AT, &s_item[k].model_n);
        uint8_t *icon = read_file(dir, ITEM[k].key, "icon.bti", ITEM_MODEL_AT - ITEM_ICON_AT, &s_item[k].icon_n);
        bool ok = model && icon && !memcmp(model, "J3D2bmd3", 8) && icon[2] == 0 && icon[3] == 64 && icon[4] == 0 && icon[5] == 64;
        if (!ok) free(model), free(icon), model = icon = NULL;
        s_item[k].model = model, s_item[k].icon = icon;
        if (ok) rt_log("items: %s", ITEM[k].key), any |= k < ITEMS;
        if (force && !strcmp(force, ITEM[k].key)) s_force = k;
        if (cheat && !strcmp(cheat, ITEM[k].key)) s_cheat = k; /* a test: TEST ITEM picked at start */
    }
    if (!any) rt_log("items: nothing to add");
    return any;
}

int items_found(void) {
    int n = 0;
    for (int k = 0; k < ITEMS; k++) n += s_item[k].model != NULL;
    return n;
}
int items_id(int i) {
    for (int k = 0; k < ITEMS; k++)
        if (s_item[k].model && !i--) return k;
    return -1;
}
const char *items_title(int i) {
    static char name[24];
    int k = items_id(i), j = 0;
    for (const char *s = k < 0 ? "" : ITEM[k].name; *s && j < (int)sizeof name - 1; s++) name[j++] = (char)toupper((unsigned char)*s);
    name[j] = 0;
    return name;
}
const unsigned char *items_icon(int i, unsigned *n) {
    int k = items_id(i);
    if (k < 0) return NULL;
    *n = s_item[k].icon_n;
    return s_item[k].icon;
}

void items_cheat_step(int dir) {
    int k = s_cheat;
    for (int n = 0; n <= ITEMS; n++) { /* -1 (off), then the found ones */
        k = (k + 1 + (dir < 0 ? -1 : 1) + ITEMS + 1) % (ITEMS + 1) - 1;
        if (k < 0 || s_item[k].model) break;
    }
    s_cheat = k;
}
const char *items_cheat_name(void) {
    static char name[24];
    int k = s_cheat, i = 0;
    for (const char *s = k < 0 ? "off" : ITEM[k].name; *s && i < (int)sizeof name - 1; s++) name[i++] = (char)toupper((unsigned char)*s);
    name[i] = 0;
    return name;
}

/* a race played with other consoles (g_lan_play: this session entered LAN MODE; NOT g_lan_on, the menu setting, which is on all session once chosen and made the items vanish in solo races on the Switch 2026-12-15) */
static bool linked_play(void) { return g_onl_race || g_lan_play; }

static int tag_at(uint32_t obj) {
    for (int i = 0; i < TAGS; i++)
        if (s_tag[i] == obj) return i;
    return -1;
}
/* which of ours an ItemObj is, or -1: the game's own */
static int what_is(uint32_t obj) {
    int i = obj && s_race ? tag_at(obj) : -1;
    return i < 0 ? -1 : s_what[i];
}

static uint32_t item_mgr(Ctx *c, uint8_t *M) { return ld32(c, M, ctx_gpr(c, 13) - 0x54e0); }

/* ---- the race's start: the models into the game's formats ---- */
static bool heap_ready(Ctx *c, uint8_t *M) {
    if (!s_mem) {
        uint32_t root = ld32(c, M, ctx_gpr(c, 13) - 0x67b0);
        if (!ptr_ok(root) || !(s_mem = charpack_reserve(ITEM_MEM))) return false;
        s_heap = sel_call(c, F_heapCreate, s_mem + ITEM_HEAP_AT, ITEM_HEAP, root, 0, 0);
    } else if (ptr_ok(s_heap)) sel_call(c, F_heapFreeAll, s_heap, 0, 0, 0, 0);
    return ptr_ok(s_heap);
}
/* an object's own J3DModel (make_alts) has no room for an environment map's matrix, and the game writes one every
 * frame into each material whose texture matrix is of type 5 or 11: through a garbage pointer (Pac-Man). Those
 * matrices become plain ones (MAT3's table 13, 0x64 bytes an entry, the type in byte 1) */
static void no_env_maps(Ctx *c, uint8_t *M, uint32_t bmd, uint32_t size) {
    for (uint32_t o = 0x20; o + 0x84 <= size;) {
        uint32_t magic = ld32(c, M, bmd + o), n = ld32(c, M, bmd + o + 4);
        if (magic == 0x4D415433u /* MAT3 */) {
            uint32_t t = ld32(c, M, bmd + o + 0x0c + 4 * 13), end = n;
            for (uint32_t j = 0; j < 30; j++) {
                uint32_t x = ld32(c, M, bmd + o + 0x0c + 4 * j);
                if (x > t && x < end) end = x;
            }
            for (uint32_t e = t; t && e + 0x64 <= end && o + e + 0x64 <= size; e += 0x64) {
                uint32_t at = bmd + o + e + 1, v = (uint32_t)mld(c, M, at, 1);
                if ((v & 0x3f) == 5 || (v & 0x3f) == 11) mst(c, M, at, 1, v & ~0x3fu);
            }
            return;
        }
        if (n < 8 || n > size - o) return; /* a chunk that runs past the file (or wraps o round): stop */
        o += n;
    }
}
static bool load_model(Ctx *c, uint8_t *M, int k) {
    uint32_t r13 = ctx_gpr(c, 13), slot = s_mem + (uint32_t)k * ITEM_SLOT, base = ITEM[k].base;
    /* afresh each race: the loader writes pointers into the file */
    memcpy(g_ram + ((slot + ITEM_ICON_AT) & RAM_MASK), s_item[k].icon, s_item[k].icon_n);
    memcpy(g_ram + ((slot + ITEM_MODEL_AT) & RAM_MASK), s_item[k].model, s_item[k].model_n);
    if (!mld(c, M, D_simpleDrawFlag + base, 1)) no_env_maps(c, M, slot + ITEM_MODEL_AT, s_item[k].model_n);
    uint32_t prev = sel_call(c, F_heapCurrent, s_heap, 0, 0, 0, 0);
    uint32_t data = sel_call(c, F_loadBmd, slot + ITEM_MODEL_AT, 0x19220010u, 0, 0, 0);
    if (ptr_ok(data)) { /* then as ItemObjMgr::load does for the base item */
        uint32_t ex = ld32(c, M, r13 - 23620), race = ld32(c, M, r13 - 0x5c38);
        if (ptr_ok(ex) && mld(c, M, ex + 24, 1)) sel_call(c, F_exPatch, data, 0, 0, 0, 0);
        sel_call(c, F_lodBias, ld32(c, M, r13 - 23560), 1, 0, 0, 0); /* the bias comes back in f1 */
        sel_call(c, F_setLodBias, data, 0, 0, 0, 0);
        sel_call(c, F_setFog, ld32(c, M, race + 68), data, 0, 0, 0);
        bool simple = mld(c, M, D_simpleDrawFlag + base, 1) != 0;
        if (simple) sel_call(c, F_setLightMask, data, 2, 0, 0, 0);
        sel_call(c, F_newSharedDL, data, 0x40000u, 0, 0, 0);
        if (simple) {
            sel_call(c, F_simpleCalcMat, data, 0, D_defaultMtx, 0, 0);
            sel_call(c, F_makeSharedDL, data, 0, 0, 0, 0);
        }
    }
    sel_call(c, F_heapCurrent, prev, 0, 0, 0, 0);
    s_item[k].data = data;
    return ptr_ok(data);
}

/* a second J3DModel of our data for every object of the base item, made by the object's own ExModel as the
 * game's createModel made its first (ItemGoldenKinoko::createModel: createDifferedModel(heap, views, 0x202)) */
static bool make_alts(Ctx *c, uint8_t *M, uint32_t mgr, uint32_t views, int k) {
    uint32_t link = ld32(c, M, mgr + 0x4f0 + 12 * ITEM[k].base), prev = sel_call(c, F_heapCurrent, s_heap, 0, 0, 0, 0);
    int first = s_nalt;
    for (; ptr_ok(link) && s_nalt < ALTS; link = ld32(c, M, link + 0xc)) {
        uint32_t obj = ld32(c, M, link), ex = obj + 0x80;
        if (!ptr_ok(obj)) break;
        uint32_t datas = ld32(c, M, ex + 8), models = ld32(c, M, ex + 0xc);
        if (!ptr_ok(datas) || !ptr_ok(models)) continue;
        uint32_t data = ld32(c, M, datas), model = ld32(c, M, models);
        if (!ptr_ok(data) || !ptr_ok(model)) continue;
        mst(c, M, datas, 4, s_item[k].data), mst(c, M, models, 4, 0);
        sel_call(c, ld32(c, M, ld32(c, M, ex) + 0xc), ex, s_heap, views, 0x202, 0);
        uint32_t ours = ld32(c, M, models);
        if (ptr_ok(ours)) {
            if (s_nalt == first) sel_call(c, F_exMakeSharedDL, ex, 0, 0, 0, 0);
            sel_call(c, F_exLock, ex, 0, 0, 0, 0);
            s_alt[s_nalt].obj = obj, s_alt[s_nalt].data = data, s_alt[s_nalt].model = model;
            s_alt[s_nalt].our_data = s_item[k].data, s_alt[s_nalt++].our_model = ours;
        }
        mst(c, M, datas, 4, data), mst(c, M, models, 4, model);
    }
    sel_call(c, F_heapCurrent, prev, 0, 0, 0, 0);
    return s_nalt > first;
}
/* item k's look on an object, or the game's back (an object has a copy per item of ours on its base) */
static void wear(Ctx *c, uint8_t *M, uint32_t obj, int k, bool ours) {
    for (int i = 0; i < s_nalt; i++) {
        if (s_alt[i].obj != obj || s_alt[i].our_data != s_item[k].data) continue;
        uint32_t datas = ld32(c, M, obj + 0x88), models = ld32(c, M, obj + 0x8c);
        if (!ptr_ok(datas) || !ptr_ok(models)) return;
        mst(c, M, datas, 4, ours ? s_alt[i].our_data : s_alt[i].data);
        mst(c, M, models, 4, ours ? s_alt[i].our_model : s_alt[i].model);
        return;
    }
}

/* ItemObjMgr::createModel(heap, views): once a race */
uint64_t i_createModel__10ItemObjMgrFP12JKRSolidHeapUl(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t mgr = (uint32_t)a0, views = (uint32_t)a2;
    ctx_call_orig(c, g_native_addr[NAT_createModel__10ItemObjMgrFP12JKRSolidHeapUl]);
    memset(s_tag, 0, sizeof s_tag), memset(s_pending, 0, sizeof s_pending), memset(s_empty, 0, sizeof s_empty), memset(s_steal, -1, sizeof s_steal), memset(s_cloud, 0, sizeof s_cloud), memset(s_ghost, 0, sizeof s_ghost), memset(s_cloud_chk, 0, sizeof s_cloud_chk), memset(s_bolt, 0, sizeof s_bolt), memset(s_bolt_t, 0, sizeof s_bolt_t);
    memset(s_mega, 0, sizeof s_mega), memset(s_run_over, 0, sizeof s_run_over), memset(s_pow, 0, sizeof s_pow);
    memset(s_life, 0, sizeof s_life), memset(s_life_hit, 0, sizeof s_life_hit);
    memset(s_ink, 0, sizeof s_ink), memset(s_bullet, 0, sizeof s_bullet), memset(s_bullet_obj, 0, sizeof s_bullet_obj), memset(s_daze, 0, sizeof s_daze);
    memset(s_jump, 0, sizeof s_jump), memset(s_push, 0, sizeof s_push);
    memset(s_hand, 0, sizeof s_hand), memset(s_show, 0, sizeof s_show), memset(s_wand, 0, sizeof s_wand), memset(s_give_kind, -1, sizeof s_give_kind), memset(s_give_wait, 0, sizeof s_give_wait), memset(s_give_left, 0, sizeof s_give_left), memset(s_freeze, 0, sizeof s_freeze), memset(s_ice_seen, 0, sizeof s_ice_seen);
    s_ndraw = s_nalt = 0, s_rng = 0x2545F491u, s_race = false;
    s_only = g_items_mode == ITEMS_CUSTOM, s_off = g_items_off;
    for (int k = 0; k < MODELS; k++) s_item[k].in_race = false;
    bool want = false;
    for (int k = 0; k < ITEMS; k++) want |= s_item[k].model != NULL;
    if (!want || g_items_mode == ITEMS_STOCK || linked_play() || !heap_ready(c, M)) return 0;
    for (int k = 0; k < MODELS; k++) {
        if (!s_item[k].model) continue;
        bool ok = load_model(c, M, k) && (mld(c, M, D_simpleDrawFlag + ITEM[k].base, 1) || make_alts(c, M, mgr, views, k));
        s_item[k].in_race = ok, s_race |= ok;
        if (ok) rt_log("items: the %s is in this race (model %#x)", ITEM[k].name, s_item[k].data);
        else rt_log("items: the %s's model did not load: not in this race", ITEM[k].name);
    }
    return 0;
}

/* ---- the roulette ---- */
/* one of the karts with a screen of its own (a player's) */
static bool player_kart(Ctx *c, uint8_t *M, uint32_t kart) {
    uint32_t race = ld32(c, M, ctx_gpr(c, 13) - 0x5c38), info = ptr_ok(race) ? ld32(c, M, race + 0x38) : 0;
    int views = ptr_ok(info) ? (int16_t)ld16(c, M, info + 34) : 0;
    for (int v = 0; v < views && v < 4; v++)
        if (sel_call(c, F_status2Kart, (uint32_t)v, 0, 0, 0, 0) == kart) return true;
    return false;
}
static bool may_roll(int k) { return s_item[k].in_race && !(s_off >> k & 1); }
/* ITEMS: CUSTOM ONLY, a roll that would have stayed the game's: one of ours instead, by the shares. One on the item the
 * game rolled where there is one (so a rare roll stays rare); else any, the strong three seldom. -1: none has an object free */
static int only_ours(Ctx *c, uint8_t *M, uint32_t mgr, uint32_t kind, uint32_t kart, uint32_t drv) {
    for (int any = 0; any < 2; any++) {
        uint32_t w[ITEMS], sum = 0;
        for (int k = 0; k < ITEMS; k++) {
            uint32_t b = ITEM[k].base;
            bool ok = may_roll(k) && (any || b == kind) &&
                      ld32(c, M, mgr + 0x4f8 + 12 * b) > (uint32_t)(ld32(c, M, mgr + 0x24c + 16 * kart + 8 * (drv ^ 1)) == b);
            sum += w[k] = !ok ? 0 : any && (b == ITEM_GOLDEN || b == ITEM_BLUE || b == ITEM_CHOMP) ? 2 : ITEM[k].share;
        }
        if (!sum) continue;
        s_rng ^= s_rng << 13, s_rng ^= s_rng >> 17, s_rng ^= s_rng << 5;
        uint32_t roll = s_rng % sum;
        for (int k = 0; k < ITEMS; k++) {
            if (roll < w[k]) return k;
            roll -= w[k];
        }
    }
    return -1;
}
uint64_t i_SlotItem__14ItemShuffleMgrFiUc(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    ctx_call_orig(c, g_native_addr[NAT_SlotItem__14ItemShuffleMgrFiUc]);
    uint32_t kind = ctx_gpr(c, 3), kart = (uint32_t)a1, drv = (uint32_t)a2 & 0xFF;
    if (!s_race || linked_play() || kart > 7 || drv > 1) return kind;
    uint32_t mgr = item_mgr(c, M);
    s_pending[kart][drv] = 0;
    /* only a roll the game is about to put in the empty stock */
    if (!ptr_ok(mgr) || ld32(c, M, mgr + 0x2cc + 8 * kart + 4 * drv) || ld32(c, M, mgr + 0x24c + 16 * kart + 8 * drv) != ITEM_NONE)
        return kind;
    if (s_steal[kart][drv] >= 0) { /* a Boo's loot: the roulette ends on it */
        kind = (uint32_t)s_steal[kart][drv], s_steal[kart][drv] = -1;
        rt_log("items: kart %u driver %u rolls the Boo's loot, kind %u", kart, drv, kind);
        if (!s_only) return kind;
    }
    int cheat = s_cheat, want = s_force;
    if (want < 0 && cheat >= 0 && player_kart(c, M, kart) && /* (an item box's roll too: only with one free, as in refill) */
        ld32(c, M, mgr + 0x4f8 + 12 * ITEM[cheat].base) > (uint32_t)(ld32(c, M, mgr + 0x24c + 16 * kart + 8 * (drv ^ 1)) == ITEM[cheat].base)) want = cheat;
    bool forced = want >= 0 && s_item[want].in_race;
    if (forced) kind = ITEM[want].base;
    s_rng ^= s_rng << 13, s_rng ^= s_rng >> 17, s_rng ^= s_rng << 5;
    uint32_t roll = s_rng % 100, upto = 0; /* one roll against the shares, in the list's order: a missing item's is the game's */
    for (int k = 0; k < ITEMS; k++) {
        if (kind != ITEM[k].base) continue;
        upto += ITEM[k].share;
        if (forced ? k == want : roll < upto) {
            if (forced ? s_item[k].in_race : may_roll(k)) s_pending[kart][drv] = (uint8_t)(k + 1);
            break;
        }
    }
    if (s_only && !forced && !s_pending[kart][drv]) {
        int k = only_ours(c, M, mgr, kind, kart, drv);
        if (k >= 0) kind = ITEM[k].base, s_pending[kart][drv] = (uint8_t)(k + 1);
        else rt_log("items: custom only: nothing free for a roll of kind %u (#%u)", kind, ++s_held);
    }
    return kind;
}

/* equipItemToKart(kind, kart, driver, effect, colour): the stocked item becomes an ItemObj in their hands */
uint64_t i_equipItemToKart__10ItemObjMgrFiiUcbUc(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t mgr = (uint32_t)a0, kind = (uint32_t)a1, kart = (uint32_t)a2, drv = (uint32_t)a3 & 0xFF;
    ctx_call_orig(c, g_native_addr[NAT_equipItemToKart__10ItemObjMgrFiiUcbUc]);
    uint32_t ret = ctx_gpr(c, 3);
    int cheat = s_cheat; /* once: the menu sets it at any moment */
    if (s_race && !(ret & 0xFF) && kart < 8 && kind < ITEM_NONE && cheat >= 0 && kind == ITEM[cheat].base && player_kart(c, M, kart))
        rt_log("items: kart %u driver %u got nothing to hold for kind %u, %u free (#%u)", kart, drv, kind, ld32(c, M, mgr + 0x4f8 + 12 * kind), ++s_held);
    if (!s_race || !(ret & 0xFF) || kart > 7 || drv > 1) return ret;
    /* a pooled object comes back without passing resetObject: what it was last time must not stay on it (a second Metal
     * Box read as the used first one and gave a mushroom's boost; a Rock Mushroom fired as a Metal Box) */
    uint32_t got = ld32(c, M, mgr + 0x2cc + 8 * kart + 4 * drv);
    for (int t; got && (t = tag_at(got)) >= 0; s_tag[t] = 0) {
        wear(c, M, got, s_what[t], false);
        rt_log("items: a %s's object is in use again (#%u)", ITEM[s_what[t]].name, ++s_held);
    }
    s_hand[kart][drv].obj = 0, s_hand[kart][drv].what = 0; /* whatever is in this hand now is not the old one */
    if (!s_pending[kart][drv]) return ret;
    int k = s_pending[kart][drv] - 1;
    s_pending[kart][drv] = 0;
    uint32_t obj = ld32(c, M, mgr + 0x2cc + 8 * kart + 4 * drv);
    if (kind != ITEM[k].base || !ptr_ok(obj) || ld32(c, M, obj + 0x7c) != ITEM[k].base) return ret;
    int i = tag_at(0);
    if (i < 0) return rt_log("items: BUG no free tag for a %s (#%u)", ITEM[k].name, ++s_boost), ret;
    s_tag[i] = obj, s_what[i] = (uint8_t)k, s_used[i] = 0;
    wear(c, M, obj, k, true);
    s_hand[kart][drv].obj = obj, s_hand[kart][drv].what = (uint8_t)(k + 1);
    rt_log("items: kart %u driver %u holds a %s (#%u)", kart, drv, ITEM[k].name, ++s_held);
    return ret;
}

/* a pooled object taken again is the stock item */
static int struck_by(uint32_t obj);
uint64_t i_resetObject__7ItemObjFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    int i = a0 ? tag_at((uint32_t)a0) : -1;
    if (i >= 0) wear(c, M, (uint32_t)a0, s_what[i], false), s_tag[i] = 0, rt_log("items: a %s's object is reset by the game (#%u)", ITEM[s_what[i]].name, ++s_held);
    for (int k = 0; k < 8 && a0; k++)
        if (s_ended[k] == (uint32_t)a0) s_ended[k] = 0;
    for (int k = 0; k < 8 && a0; k++)
        if (s_bullet_obj[k] == (uint32_t)a0) s_bullet_obj[k] = 0;
        else if (s_show[k][0] == (uint32_t)a0) s_show[k][0] = 0;
        else if (s_show[k][1] == (uint32_t)a0) s_show[k][1] = 0;
        else if (s_show[k][2] == (uint32_t)a0) s_show[k][2] = 0;
    if (a0) struck_by((uint32_t)a0);
    ctx_call_orig(c, g_native_addr[NAT_resetObject__7ItemObjFv]);
    return 0;
}

/* ---- the Boo: used, it takes the item stocked by the nearest kart ahead and rolls it for its user ---- */
static uint32_t rank_of(Ctx *c, uint8_t *M, uint32_t kart) {
    uint32_t race = ld32(c, M, ctx_gpr(c, 13) - 0x5c38), chk = ptr_ok(race) ? ld32(c, M, race + 0x48 + 4 * kart) : 0;
    return ptr_ok(chk) ? ld32(c, M, chk + RANK_AT) : 0;
}
/* ---- the Boo's ghost: for a while items pass through its user (the game's own item-hits-kart tests say no) and the kart
 * is drawn half see-through (RaceDrawer +0x44 is the array of KartDrawers, 0x178 each) ---- */
#define GHOST_FRAMES 480u
#define GHOST_ALPHA 128u /* 50% */
static uint32_t kart_drawer(Ctx *c, uint8_t *M, uint32_t k) {
    uint32_t rm = ld32(c, M, ctx_gpr(c, 13) - 0x5c38), rd = ptr_ok(rm) ? ld32(c, M, rm + 0x1c) : 0, arr = ptr_ok(rd) ? ld32(c, M, rd + 0x44) : 0;
    return ptr_ok(arr) ? arr + 0x178 * k : 0;
}
static void ghost_start(Ctx *c, uint8_t *M, uint32_t k) {
    s_ghost[k] = GHOST_FRAMES;
    s_ghost_seen[k] = 0;
    rt_log("items: kart %u Boo ghost on (#%u)", k, ++s_boost);
}
/* the kart and its drivers are drawn half see-through while a ghost: a marker round the game's draw (camera.c) */
static void mark(uint32_t what, uint32_t a) {
    uint8_t b[6], *p = b;
    fifo8(&p, 0x08), fifo8(&p, 0x01), fifo32(&p, what << 8 | a);
    hw_gather_copy(b, 6);
}
static void fade_mark(uint32_t a) { mark(GX_FADE_MARK, a); }
uint32_t ghost_draw_begin(Ctx *c, uint8_t *M, uint32_t drawer) {
    uint32_t k = ld32(c, M, drawer);
    if (!s_race || k >= 8) return 0;
    /* the bullet (box, rock) is drawn instead: the kart not at all. Drawn invisible it still wrote depth, and cut holes
     * in the model wherever it stuck out of it */
    if (s_bullet[k] && s_bullet_obj[k]) return 2;
    bool ice = s_freeze[k] != 0;
    if (!s_ghost[k] && !ice) return 0;
    if (ice) {
        mark(GX_ICE_MARK, 1);
        if (!s_ice_seen[k]++) rt_log("items: kart %u drawn frozen (#%u)", k, ++s_boost);
        { /* test only: a screenshot a little into the freeze (MKDD_ICE_SHOT=1) */
            static int n = -1;
            if (n < 0) n = getenv("MKDD_ICE_SHOT") ? 0 : -2;
            if (n >= 0 && ++n == 60) { extern void render_capture(const char *); render_capture("logs/ice_shot.ppm"); }
        }
    }
    if (!s_ghost[k]) return 1;
    fade_mark(GHOST_ALPHA);
    if (!s_ghost_seen[k]++) rt_log("items: kart %u Boo ghost drawn see-through (#%u)", k, ++s_boost);
    return 1;
}
void ghost_draw_end(void) { fade_mark(0), mark(GX_ICE_MARK, 0); }
static void ghost_step(Ctx *c, uint8_t *M) {
    for (uint32_t k = 0; k < 8; k++) {
        if (!s_ghost[k]) continue;
        if (--s_ghost[k]) continue;
        rt_log("items: kart %u Boo ghost over (#%u)", k, ++s_boost);
    }
}
/* an item tests whether it hits a kart: not a ghost's */
static struct { uint32_t obj, kart, at; } s_struck[16];
static uint32_t s_frame;
static void struck(Ctx *c, uint8_t *M, uint32_t obj, uint32_t kart) {
    int what = what_is(obj);
    if ((what != PURPLE && what != BOONANA && what != SNOWBALL) || kart > 7 || kart == ld32(c, M, obj + 0x120)) return;
    int at = 0;
    for (int i = 0; i < 16; i++) {
        if (s_struck[i].obj == obj) { at = i; break; }
        if (s_struck[i].at < s_struck[at].at) at = i;
    }
    s_struck[at].obj = obj, s_struck[at].kart = kart, s_struck[at].at = s_frame;
}
/* the kart this item hit just now; -1: it went some other way (a wall, another item, its time up) */
static int struck_by(uint32_t obj) {
    for (int i = 0; i < 16; i++)
        if (s_struck[i].obj == obj) {
            int k = s_frame - s_struck[i].at <= 10 ? (int)s_struck[i].kart : -1;
            s_struck[i].obj = 0;
            return k;
        }
    return -1;
}
static uint64_t ghost_hit(Ctx *c, uint8_t *M, uint32_t obj, uint32_t kart, uint32_t nat) {
    if (s_race && kart < 8 && (s_mega[kart] || s_bullet[kart])) return 0;
    if (s_race && kart < 8 && s_ghost[kart]) {
        static unsigned n;
        if (!(n++ % 60)) rt_log("items: kart %u ghost lets an item through (#%u)", kart, ++s_boost);
        return 0;
    }
    ctx_call_orig(c, g_native_addr[nat]);
    uint32_t hit = ctx_gpr(c, 3);
    if (s_race && (hit & 0xFF)) struck(c, M, obj, kart);
    return hit;
}
uint64_t i_IsHitKart__7ItemObjFiRCQ29JGeometry8TVec3_f_f(Ctx *c, uint8_t *M, ARGS) { UNUSED_ARGS; return ghost_hit(c, M, (uint32_t)a0, (uint32_t)a1, NAT_IsHitKart__7ItemObjFiRCQ29JGeometry8TVec3_f_f); }
uint64_t i_IsHitKart__8ItemBombFiRCQ29JGeometry8TVec3_f_f(Ctx *c, uint8_t *M, ARGS) { UNUSED_ARGS; return ghost_hit(c, M, (uint32_t)a0, (uint32_t)a1, NAT_IsHitKart__8ItemBombFiRCQ29JGeometry8TVec3_f_f); }

static void boo_use(Ctx *c, uint8_t *M, uint32_t obj) {
    uint32_t kart = ld32(c, M, obj + 0x120), drv = (uint32_t)mld(c, M, obj + 0x124, 1), mgr = item_mgr(c, M);
    int i = tag_at(obj);
    if (i < 0 || s_used[i] || kart > 7 || drv > 1 || !ptr_ok(mgr)) return;
    s_used[i] = 1;
    ghost_start(c, M, kart);
    uint32_t mine = rank_of(c, M, kart), best = 0, vk = 0, vd = 0, ranks[8];
    for (uint32_t k = 0; k < 8; k++) ranks[k] = rank_of(c, M, k);
    for (uint32_t k = 0; k < 8; k++) {
        if (k == kart || !ranks[k] || ranks[k] >= mine) continue; /* ahead of us */
        for (uint32_t d = 0; d < 2; d++) {
            uint32_t kind = ld32(c, M, mgr + 0x24c + 16 * k + 8 * d), held = ld32(c, M, mgr + 0x2cc + 8 * k + 4 * d);
            if (kind >= ITEM_NONE && ptr_ok(held) && tag_at(held) < 0) kind = ld32(c, M, held + 0x7c); /* in their hands: the game's own item */
            if (kind < ITEM_NONE && ranks[k] > best) best = ranks[k], vk = k, vd = d;
        }
    }
    rt_log("items: kart %u Boo ranks %u %u %u %u %u %u %u %u: us %u, victim %s", kart, ranks[0], ranks[1], ranks[2], ranks[3], ranks[4], ranks[5], ranks[6], ranks[7], mine, best ? "found" : "none");
    if (!best) return;
    uint32_t kind = ld32(c, M, mgr + 0x24c + 16 * vk + 8 * vd), held = ld32(c, M, mgr + 0x2cc + 8 * vk + 4 * vd);
    if (kind >= ITEM_NONE) kind = ld32(c, M, held + 0x7c), sel_call(c, F_setStateDisappear, held, 0, 0, 0, 0);
    else mst(c, M, mgr + 0x24c + 16 * vk + 8 * vd, 4, ITEM_NONE);
    s_steal[kart][drv] = (int8_t)kind;
    rt_log("items: kart %u Boo took kind %u from kart %u (#%u)", kart, kind, vk, ++s_boost);
}

/* ---- the Thunder Cloud: used, a boost (the mushroom's), then after 6 seconds it strikes its user: the game's Lightning
 * on one kart (KartThunder, as ItemThunder does it to the others): a spin, and small for a while. Not passed on by a bump. ---- */
/* A used object of ours stays in its hand after setStateDisappear until the game resets it, many seconds later (a PC test and the Switch's
 * log: the second item of a pair was stuck behind it, and every press was a plain mushroom). The hand lets go of it. */
static void let_go(Ctx *c, uint8_t *M, uint32_t kart, uint32_t obj) {
    uint32_t mgr = item_mgr(c, M);
    if (!obj || !ptr_ok(mgr) || kart > 7) return;
    for (uint32_t d = 0; d < 2; d++) {
        uint32_t at = mgr + 0x2cc + 8 * kart + 4 * d;
        if (ld32(c, M, at) != obj) continue;
        mst(c, M, at, 4, 0);
        s_hand[kart][d].obj = 0, s_hand[kart][d].what = 0;
        rt_log("items: kart %u driver %u: the used %s was let go of the hand (#%u)", kart, d, what_is(obj) >= 0 ? ITEM[what_is(obj)].name : "item", ++s_boost);
    }
}
static void show_end(Ctx *c, uint8_t *M, uint32_t k, int slot) {
    uint32_t obj = s_show[k][slot];
    s_show[k][slot] = 0;
    if (obj && what_is(obj) == (slot == 2 ? WAND : slot ? THUNDER_CLOUD : POW)) sel_call(c, F_setStateDisappear, obj, 0, 0, 0, 0), let_go(c, M, k, obj);
}
static bool shown(uint32_t obj) {
    for (int k = 0; k < 8 && obj; k++)
        if (s_show[k][0] == obj || s_show[k][1] == obj || s_show[k][2] == obj) return true;
    return false;
}
static void cloud_use(Ctx *c, uint8_t *M, uint32_t obj) {
    uint32_t kart = ld32(c, M, obj + 0x120);
    int i = tag_at(obj);
    if (i < 0 || s_used[i] || kart > 7) return;
    s_used[i] = 1;
    if (s_cloud[kart]) return; /* one over their head at a time: the first one strikes on time */
    s_cloud[kart] = CLOUD_FRAMES;
    rt_log("items: kart %u Thunder Cloud over their head (#%u)", kart, ++s_boost);
}
static uint32_t body_of(Ctx *c, uint8_t *M, uint32_t kart) {
    uint32_t ctrl = ld32(c, M, ctx_gpr(c, 13) - 0x4e98);
    /* only the race's karts (+0x22c their count): Versus has as few as two */
    return ptr_ok(ctrl) && kart < ld32(c, M, ctrl + 0x22c) ? ld32(c, M, ctrl + 0xa0 + 4 * kart) : 0;
}
/* the mushroom's boost (KartGame::MakeMashDash, called by the kart's use code before the item's own release): the Boo and the
 * Thunder Cloud are mushrooms underneath but give none: their kart's held item is one of ours, unused, so no boost */
extern bool g_mash_own;
/* the hands of a kart, as they should be: an object we gave out that lost its tag is tagged again (Switch 2026-12-17: the second of
 * two Bills, POWs or Bloopers in a row was a plain mushroom). It says so, to find what takes the tag */
static void heal_hands(Ctx *c, uint8_t *M, uint32_t kart) {
    uint32_t mgr = item_mgr(c, M);
    if (!s_race || kart > 7 || !ptr_ok(mgr)) return;
    for (uint32_t d = 0; d < 2; d++) {
        uint32_t held = ld32(c, M, mgr + 0x2cc + 8 * kart + 4 * d);
        if (!s_hand[kart][d].what || !ptr_ok(held) || tag_at(held) >= 0) continue;
        int k = s_hand[kart][d].what - 1, i = tag_at(0);
        if (i < 0 || ld32(c, M, held + 0x7c) != ITEM[k].base || ld32(c, M, held + 0x120) != kart) continue;
        s_tag[i] = held, s_what[i] = (uint8_t)k, s_used[i] = 0;
        wear(c, M, held, k, true);
        s_hand[kart][d].what = 0;
        rt_log("items: kart %u driver %u: the %s lost its tag, tagged again (%s object) (#%u)", kart, d, ITEM[k].name, held == s_hand[kart][d].obj ? "same" : "another", ++s_boost);
    }
}
uint64_t i_MakeMashDash__8KartGameFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t mgr = item_mgr(c, M);
    if (!g_mash_own && s_race && ptr_ok(mgr)) {
        for (uint32_t k = 0; k < 8; k++) {
            uint32_t body = body_of(c, M, k);
            if (!ptr_ok(body) || ld32(c, M, body + 0xf0) != (uint32_t)a0) continue;
            heal_hands(c, M, k);
            int ours = 0, plain = 0;
            for (uint32_t d = 0; d < 2; d++) {
                uint32_t held = ld32(c, M, mgr + 0x2cc + 8 * k + 4 * d);
                int i = ptr_ok(held) ? tag_at(held) : -1;
                int w = i >= 0 ? s_what[i] : -1; /* one that is under way in the hand (a Bill, a box) gives none either */
                if (w >= 0 && (s_used[i] ? (s_bullet[k] && s_bullet_obj[k] == held) || shown(held) : w == BOO || w == THUNDER_CLOUD || w == POW || w == BLOOPER || w == FEATHER || w == QBLOCK || w == WAND || FORM[w].frames)) ours = 1;
                else if (ptr_ok(held) && ld32(c, M, held + 0x7c) == ITEM_MUSHROOM) plain = 1;
            }
            if (ours && !plain) return rt_log("items: kart %u: no boost for the Boo / Thunder Cloud / POW / Blooper / Feather / Bill / Box / Rock (#%u)", k, ++s_boost), 0;
            break;
        }
    }
    ctx_call_orig(c, g_native_addr[NAT_MakeMashDash__8KartGameFv]);
    return 0;
}
/* ---- the Mega Mushroom and the POW Block ---- */
/* a kart the game would spare from the lightning (star, bullet, cannon...), or one of ours that nothing touches */
static bool spared(Ctx *c, uint8_t *M, uint32_t k, uint32_t body) {
    return s_mega[k] || s_bullet[k] || s_ghost[k] || (ld32(c, M, body + 0x570) & 0x00001081u) || (ld32(c, M, body + 0x574) & 0x00540000u);
}
static bool spin_kart(Ctx *c, uint8_t *M, uint32_t k) {
    uint32_t body = body_of(c, M, k), crash = ptr_ok(body) ? ld32(c, M, body + 0xdc) : 0;
    if (!ptr_ok(crash) || spared(c, M, k, body)) return false;
    sel_call(c, F_spin, crash, 0, 0, 0, 0);
    return (ld32(c, M, body + 0x574) & 0x00180000u) != 0;
}
static void set_size(Ctx *c, uint8_t *M, uint32_t th, bool on, float scale) {
    uint32_t bits;
    memcpy(&bits, &scale, 4);
    mst(c, M, th + 4, 1, on ? 1 : 0), mst(c, M, th + 5, 1, 0), mst(c, M, th + 6, 2, 0), mst(c, M, th + 8, 4, bits);
}
static void mega_use(Ctx *c, uint8_t *M, uint32_t obj, int what) {
    uint32_t kart = ld32(c, M, obj + 0x120);
    int i = tag_at(obj);
    if (i < 0 || s_used[i] || kart > 7) return;
    uint32_t body = body_of(c, M, kart), th = ptr_ok(body) ? ld32(c, M, body + 0xd8) : 0;
    if (!ptr_ok(th)) return;
    s_used[i] = 1;
    if (s_mega[kart]) { /* another while big or small: the time starts over, at full size */
        s_mega[kart] = MEGA_FRAMES - MEGA_GROW, s_big[kart] = (uint8_t)what;
        return;
    }
    s_big[kart] = (uint8_t)what;
    s_cloud[kart] = 0;
    mst(c, M, body + 0x574, 4, ld32(c, M, body + 0x574) & ~0x80000000u); /* a kart the lightning had made small grows from here */
    set_size(c, M, th, true, 1.0f);
    s_mega[kart] = MEGA_FRAMES;
    rt_log("items: kart %u %s on (#%u)", kart, ITEM[what].name, ++s_boost);
}
/* the karts within reach of kart k spin out */
static void run_over(Ctx *c, uint8_t *M, uint32_t k, float reach, const char *what) {
    uint32_t old = frame_push(c, M, 0x30), sp = old - 0x30;
    sel_call(c, F_kartPos, k, sp + 8, 0, 0, 0);
    for (uint32_t o = 0; o < 8; o++) {
        uint32_t ob = body_of(c, M, o);
        if (o == k || !ptr_ok(ob) || s_run_over[o] || !rank_of(c, M, o)) continue;
        sel_call(c, F_kartPos, o, sp + 0x18, 0, 0, 0);
        float d2 = 0;
        for (uint32_t a = 0; a < 3; a++) {
            uint32_t p = ld32(c, M, sp + 8 + 4 * a), q = ld32(c, M, sp + 0x18 + 4 * a);
            float x, y;
            memcpy(&x, &p, 4), memcpy(&y, &q, 4);
            d2 += (x - y) * (x - y);
        }
        if (d2 > reach * reach || !spin_kart(c, M, o)) continue;
        s_run_over[o] = 120;
        rt_log("items: kart %u %s ran over kart %u (#%u)", k, what, o, ++s_boost);
    }
    frame_pop(c, old);
}
extern bool g_mash_own;
/* what a kart's two hands hold (the second item of a pair that gave only a boost: where did it go?) */
static void hands_log(Ctx *c, uint8_t *M, uint32_t k, const char *when) {
    uint32_t mgr = item_mgr(c, M);
    if (!ptr_ok(mgr) || k > 7) return;
    uint32_t h0 = ld32(c, M, mgr + 0x2cc + 8 * k), h1 = ld32(c, M, mgr + 0x2cc + 8 * k + 4);
    int t0 = ptr_ok(h0) ? tag_at(h0) : -1, t1 = ptr_ok(h1) ? tag_at(h1) : -1;
    rt_log("items: kart %u hands %s: [%#x %s%s] [%#x %s%s] (#%u)", k, when, h0, t0 < 0 ? (h0 ? "plain" : "empty") : ITEM[s_what[t0]].name, t0 >= 0 && s_used[t0] ? " used" : "",
           h1, t1 < 0 ? (h1 ? "plain" : "empty") : ITEM[s_what[t1]].name, t1 >= 0 && s_used[t1] ? " used" : "", ++s_boost);
}
static void form_use(Ctx *c, uint8_t *M, uint32_t obj, int i) {
    uint32_t kart = ld32(c, M, obj + 0x120);
    if (kart > 7) return;
    s_used[i] = 1;
    /* another while one is under way: the first leaves the hand it was in, or it would stay there as a plain mushroom */
    uint32_t last = s_bullet[kart] ? s_bullet_obj[kart] : 0;
    if (last && last != obj && what_is(last) == s_form[kart]) {
        rt_log("items: kart %u %s replaced while under way (#%u)", kart, ITEM[s_form[kart]].name, ++s_boost);
        s_bullet_obj[kart] = 0, s_ended[kart] = last;
        sel_call(c, F_setStateDisappear, last, 0, 0, 0, 0), let_go(c, M, kart, last);
    }
    s_form[kart] = s_what[i];
    s_surf[kart] = 0xff, s_surf_log[kart] = 0xfe; /* a fresh look at the ground, and a log line for it */
    s_bullet[kart] = FORM[s_what[i]].frames, s_bullet_obj[kart] = obj;
    rt_log("items: kart %u %s on (#%u)", kart, ITEM[s_what[i]].name, ++s_boost);
    hands_log(c, M, kart, "as it begins");
}
static void bullets_step(Ctx *c, uint8_t *M) {
    for (uint32_t k = 0; k < 8; k++) {
        if (!s_bullet[k]) continue;
        uint32_t left = --s_bullet[k], body = body_of(c, M, k);
        if (!left || !ptr_ok(body)) {
            uint32_t obj = s_bullet_obj[k];
            s_bullet[k] = 0, s_bullet_obj[k] = 0, s_ended[k] = obj;
            if (obj && what_is(obj) == s_form[k]) sel_call(c, F_setStateDisappear, obj, 0, 0, 0, 0), let_go(c, M, k, obj);
            rt_log("items: kart %u %s over (#%u)", k, ITEM[s_form[k]].name, ++s_boost);
            hands_log(c, M, k, "as it ends");
            continue;
        }
        uint32_t game = ld32(c, M, body + 0xf0);
        const Form *form = &FORM[s_form[k]];
        unsigned every = form->boost;
        if (s_form[k] == PENGUIN) { /* the suit: water speeds it up, sand and grass cannot slow it (a boost keeps the kart at road speed) */
            if (left % 6 == 0) {
                float p[3];
                for (int i = 0; i < 3; i++) p[i] = ldf(c, M, body + 0x110 + 4 * (4 * i + 3));
                s_surf[k] = (uint8_t)coins_surface(c, M, p);
            }
            uint32_t a = s_surf[k];
            if (a == 17) every = 12;
            else if (a == 0 || a == 3 || a == 12 || a == 19) every = 20;
            /* (#n: rt_log drops a line it has printed before, and a kart crosses water and road again and again) */
            if (a != s_surf_log[k]) s_surf_log[k] = (uint8_t)a, rt_log("items: kart %u Penguin Suit on surface %u (%s) (#%u)", k, a, a == 17 ? "water: boost" : every == 20 ? "off-road: no slowdown" : "road", ++s_boost);
        }
        if (every && left % every == 0 && left > 45 && ptr_ok(game)) {
            bool was = g_mash_own;
            g_mash_own = true;
            sel_call(c, F_mashDash, game, 0, 0, 0, 0);
            g_mash_own = was;
        }
        run_over(c, M, k, form->reach, ITEM[s_form[k]].name);
    }
}
/* the controllers, as the game is about to read them: a player in a Bullet Bill is steered along the course */
void items_pad(Ctx *c, uint8_t *M, PadStatus p[4]) {
    static uint32_t frame;
    frame++;
    if (!s_race || linked_play()) return;
    uint32_t race = ld32(c, M, ctx_gpr(c, 13) - 0x5c38), info = ptr_ok(race) ? ld32(c, M, race + 0x38) : 0;
    int views = ptr_ok(info) ? (int16_t)ld16(c, M, info + 34) : 0;
    bool any = false;
    for (int k = 0; k < 8; k++) any |= s_bullet[k] != 0 || s_freeze[k] != 0;
    if (!any) return;
    for (int v = 0; v < views && v < 4; v++) {
        uint32_t kart = sel_call(c, F_status2Kart, (uint32_t)v, 0, 0, 0, 0);
        if (kart < 8 && s_freeze[kart]) { /* frozen: nothing the player presses reaches the kart (Start stays) */
            p[v].stick_x = p[v].stick_y = 0, p[v].button &= 0x1000, p[v].trigger_l = p[v].trigger_r = 0;
            continue;
        }
        if (kart > 7 || !s_bullet[kart] || !FORM[s_form[kart]].steer) continue;
        PadStatus q = p[v];
        if (!padrec_bot(&q, ctx_gpr(c, 13), (int)kart, frame, false)) q.button = 0x0100, q.stick_x = 0; /* no course line: straight on */
        p[v].stick_x = q.stick_x, p[v].stick_y = 0;
        p[v].button = (uint16_t)((p[v].button & 0x1000) | (q.button & 0x0300)); /* Start stays the player's */
        p[v].trigger_l = p[v].trigger_r = 0;
    }
}
static void megas_step(Ctx *c, uint8_t *M) {
    for (uint32_t k = 0; k < 8; k++)
        if (s_run_over[k]) s_run_over[k]--;
    for (uint32_t k = 0; k < 8; k++) {
        if (!s_mega[k]) continue;
        uint32_t body = body_of(c, M, k), th = ptr_ok(body) ? ld32(c, M, body + 0xd8) : 0;
        if (!ptr_ok(th) || !(mld(c, M, th + 4, 1) & 1)) { /* the game cleared it (a Thwomp...) */
            s_mega[k] = 0;
            rt_log("items: kart %u %s ended by the game (#%u)", k, ITEM[s_big[k]].name, ++s_boost);
            continue;
        }
        uint32_t left = --s_mega[k], grown = MEGA_FRAMES - left;
        if (!left) {
            set_size(c, M, th, false, 1.0f);
            rt_log("items: kart %u %s over (#%u)", k, ITEM[s_big[k]].name, ++s_boost);
            continue;
        }
        uint32_t edge = grown < left ? grown : left;
        float f = edge >= MEGA_GROW ? 1.0f : (float)edge / MEGA_GROW;
        float to = s_big[k] == GIGA ? 2.15f : s_big[k] == MINI ? 0.55f : MEGA_SCALE;
        set_size(c, M, th, true, 1.0f + (to - 1.0f) * f);
        if (s_big[k] != MINI) run_over(c, M, k, s_big[k] == GIGA ? 520.0f : MEGA_REACH, ITEM[s_big[k]].name);
    }
}
static void pow_use(Ctx *c, uint8_t *M, uint32_t obj) {
    uint32_t kart = ld32(c, M, obj + 0x120);
    int i = tag_at(obj);
    if (i < 0 || s_used[i] || kart > 7) return;
    s_used[i] = 1;
    if (!s_pow[kart]) s_pow[kart] = POW_FRAMES;
    rt_log("items: kart %u POW Block used (#%u)", kart, ++s_boost);
}
static void pows_step(Ctx *c, uint8_t *M) {
    for (uint32_t k = 0; k < 8; k++) {
        if (!s_pow[k] || --s_pow[k]) continue;
        show_end(c, M, k, 0);
        uint32_t mine = rank_of(c, M, k), scr = ld32(c, M, ctx_gpr(c, 13) - 0x53a0);
        unsigned ahead = 0, hit = 0;
        for (uint32_t o = 0; o < 8; o++) {
            uint32_t r = rank_of(c, M, o);
            if (o == k || !r || r >= mine) continue;
            ahead++;
            if (!spin_kart(c, M, o)) continue;
            hit++;
            if (ptr_ok(scr) && player_kart(c, M, o)) sel_call(c, F_flashThunder, scr, o, 0, 0, 0);
        }
        if (ptr_ok(scr) && player_kart(c, M, k)) sel_call(c, F_flashThunder, scr, k, 0, 0, 0);
        rt_log("items: kart %u POW Block: %u ahead, %u spun out (#%u)", k, ahead, hit, ++s_boost);
    }
}

/* ---- the Blooper ---- */
static void blooper_use(Ctx *c, uint8_t *M, uint32_t obj) {
    uint32_t kart = ld32(c, M, obj + 0x120);
    int i = tag_at(obj);
    if (i < 0 || s_used[i] || kart > 7) return;
    s_used[i] = 1;
    bool self = getenv("MKDD_ITEMS_INKSELF") != NULL; /* a test: the user is inked too, to see it */
    uint32_t mine = rank_of(c, M, kart);
    unsigned players = 0, cpus = 0;
    for (uint32_t o = 0; o < 8; o++) {
        uint32_t r = rank_of(c, M, o), body = body_of(c, M, o);
        if (!r || !ptr_ok(body) || (o == kart ? !self : r >= mine || spared(c, M, o, body))) continue;
        if (player_kart(c, M, o)) s_ink[o] = INK_FRAMES, players++;
        else if (!s_daze[o]) s_daze[o] = (uint16_t)(40 + 23 * cpus++); /* one after another */
    }
    rt_log("items: kart %u Blooper: %u players inked, %u computer karts dazed (#%u)", kart, players, cpus, ++s_boost);
}
static void ink_step(Ctx *c, uint8_t *M) {
    for (uint32_t k = 0; k < 8; k++) {
        if (s_ink[k]) s_ink[k]--;
        if (!s_daze[k] || --s_daze[k]) continue;
        uint32_t body = body_of(c, M, k), crash = ptr_ok(body) ? ld32(c, M, body + 0xdc) : 0;
        if (ptr_ok(crash) && !spared(c, M, k, body)) sel_call(c, F_halfSpin, crash, 0, 0, 0, 0);
        rt_log("items: kart %u Blooper: lost control (#%u)", k, ++s_boost);
    }
    uint32_t race = ld32(c, M, ctx_gpr(c, 13) - 0x5c38), info = ptr_ok(race) ? ld32(c, M, race + 0x38) : 0;
    int views = ptr_ok(info) ? (int16_t)ld16(c, M, info + 34) : 0;
    if (views < 0 || views > 4) views = 0;
    for (int v = 0; v < views; v++) {
        uint32_t k = sel_call(c, F_status2Kart, (uint32_t)v, 0, 0, 0, 0), t = k < 8 ? s_ink[k] : 0, in = INK_FRAMES - t;
        s_ink_show[v] = !t ? 0 : in < 12 ? (float)in / 12 : t < INK_DRY ? (float)t / INK_DRY : 1.0f;
    }
    s_ink_views = (unsigned)views;
    s_ink_seq++;
}
unsigned items_ink(float out[4], unsigned *seq) {
    memcpy(out, s_ink_show, sizeof s_ink_show);
    *seq = s_ink_seq;
    return s_race ? s_ink_views : 0;
}

/* the game's lightning on one kart, as ItemThunder does it over the others: the screen flash and the bolt's emitters at the kart */
static void bolt_start(Ctx *c, uint8_t *M, uint32_t k) {
    uint32_t fx = ld32(c, M, ctx_gpr(c, 13) - 0x5520), scr = ld32(c, M, ctx_gpr(c, 13) - 0x53a0);
    if (!ptr_ok(fx)) return;
    uint32_t old = frame_push(c, M, 0x20), sp = old - 0x20;
    sel_call(c, F_kartPos, k, sp + 8, 0, 0, 0);
    for (uint32_t j = 0; j < 4; j++) {
        uint32_t e = sel_call(c, F_createEmtThunder, fx, D_boltNames + 0x10 * j, sp + 8, 0, 0);
        s_bolt[k][j] = ptr_ok(e) ? e : 0;
    }
    frame_pop(c, old);
    if (ptr_ok(scr)) sel_call(c, F_flashThunder, scr, k, 0, 0, 0);
    s_bolt_t[k] = BOLT_FRAMES;
    rt_log("items: kart %u Thunder Cloud bolt %s (#%u)", k, s_bolt[k][0] ? "on" : "NOT on", ++s_boost);
}
/* each frame: the bolt follows its kart, and ends */
static void bolt_step(Ctx *c, uint8_t *M, uint32_t k) {
    if (!s_bolt_t[k]) return;
    uint32_t fx = ld32(c, M, ctx_gpr(c, 13) - 0x5520);
    uint32_t old = frame_push(c, M, 0x20), sp = old - 0x20;
    sel_call(c, F_kartPos, k, sp + 8, 0, 0, 0);
    bool end = !--s_bolt_t[k];
    for (uint32_t j = 0; j < 4; j++) {
        uint32_t e = s_bolt[k][j];
        if (!ptr_ok(e)) continue;
        if (end) sel_call(c, F_deleteEmtThunder, fx, e, 0, 0, 0), s_bolt[k][j] = 0;
        else for (uint32_t a = 0; a < 3; a++) mst(c, M, e + 0xa4 + 4 * a, 4, ld32(c, M, sp + 8 + 4 * a));
    }
    frame_pop(c, old);
}
/* ---- the Life Mushroom: a spin-out while it lasts is followed by the star ---- */
static void life_use(Ctx *c, uint8_t *M, uint32_t obj) {
    uint32_t kart = ld32(c, M, obj + 0x120);
    int i = tag_at(obj);
    if (i < 0 || s_used[i] || kart > 7) return;
    s_used[i] = 1;
    s_life[kart] = 1200, s_life_hit[kart] = 0;
    rt_log("items: kart %u Life Mushroom on (#%u)", kart, ++s_boost);
}
static void life_step(Ctx *c, uint8_t *M) {
    for (uint32_t k = 0; k < 8; k++) {
        if (!s_life[k]) continue;
        uint32_t body = body_of(c, M, k);
        if (!ptr_ok(body)) continue;
        bool spinning = (ld32(c, M, body + 0x574) & 0x00180000u) != 0;
        if (getenv("MKDD_ITEMS_LIFESPIN") && !s_life_hit[k] && s_life[k] <= 1170 && s_life[k] % 30 == 0) spin_kart(c, M, k), spinning = true; /* a test: the hit */
        if (spinning) {
            s_life_hit[k] = 1;
            continue;
        }
        if (s_life_hit[k]) {
            uint32_t star = ld32(c, M, body + 0xd4);
            if (ptr_ok(star)) sel_call(c, F_makeStar, star, 0, 0, 0, 0);
            s_life[k] = 0, s_life_hit[k] = 0;
            rt_log("items: kart %u Life Mushroom star %s (#%u)", k, ld32(c, M, body + 0x574) & 0x40000 ? "on" : "NOT on", ++s_boost);
        } else if (!--s_life[k]) rt_log("items: kart %u Life Mushroom wore off (#%u)", k, ++s_boost);
    }
}
/* ---- the Feather: a mushroom without the boost. Its user is thrown high (the push trick mode's spring pads give) and
 * gets the boost on landing ---- */
#define FEATHER_UP 75.0f
static void feather_use(Ctx *c, uint8_t *M, uint32_t obj) {
    uint32_t kart = ld32(c, M, obj + 0x120);
    int i = tag_at(obj);
    if (i < 0 || s_used[i] || kart > 7) return;
    uint32_t body = body_of(c, M, kart);
    if (!ptr_ok(body)) return;
    s_used[i] = 1;
    if (s_jump[kart]) return;
    uint32_t y = ld32(c, M, body + 0x12c);
    memcpy(&s_jump_y[kart], &y, 4);
    s_jump[kart] = 1, s_push[kart] = 45, s_jump_top[kart] = 0;
    rt_log("items: kart %u Feather on (#%u)", kart, ++s_boost);
}
void items_kart(Ctx *c, uint8_t *M, uint32_t body) {
    if (!s_race || !ptr_ok(body)) return;
    uint32_t k = (uint32_t)mld(c, M, body + 0x5b3, 1);
    if (k > 7 || !s_jump[k] || body_of(c, M, k) != body) return;
    uint32_t bits = ld32(c, M, body + 0x12c);
    float y, vy;
    memcpy(&y, &bits, 4);
    float up = y - s_jump_y[k];
    if (up > s_jump_top[k]) s_jump_top[k] = up;
    if (s_push[k]) {
        if (up > FEATHER_UP * 10) s_push[k] = 0;
        else {
            s_push[k]--;
            bits = ld32(c, M, body + 0x264);
            memcpy(&vy, &bits, 4);
            if (!(vy >= FEATHER_UP)) vy = FEATHER_UP, memcpy(&bits, &vy, 4), mst(c, M, body + 0x264, 4, bits);
        }
    }
    bool ground = ld32(c, M, body + 0x5a4) != 0;
    if (++s_jump[k] < 600 && (s_push[k] || !ground || s_jump[k] < 30)) return;
    uint32_t game = ld32(c, M, body + 0xf0);
    if (s_jump[k] < 600 && ptr_ok(game)) {
        bool was = g_mash_own;
        g_mash_own = true;
        sel_call(c, F_mashDash, game, 0, 0, 0, 0);
        g_mash_own = was;
    }
    rt_log("items: kart %u Feather over, rose %d in %u frames (#%u)", k, (int)s_jump_top[k], s_jump[k], ++s_boost);
    s_jump[k] = 0, s_push[k] = 0;
}
/* ---- the Boonana: a banana with a Boo in it. Whoever slips on it loses their item, and it rolls for the one who dropped it ---- */
static void boonana_hit(Ctx *c, uint8_t *M, int hit, uint32_t owner, uint32_t drv) {
    uint32_t mgr = item_mgr(c, M), body = hit < 0 ? 0 : body_of(c, M, (uint32_t)hit);
    if (hit < 0) return rt_log("items: Boonana gone without hitting anybody (#%u)", ++s_boost);
    if (!ptr_ok(mgr) || !ptr_ok(body) || owner > 7 || drv > 1 || spared(c, M, (uint32_t)hit, body)) return;
    for (uint32_t d = 0; d < 2; d++) {
        uint32_t slot = mgr + 0x24c + 16 * (uint32_t)hit + 8 * d, kind = ld32(c, M, slot);
        uint32_t held = ld32(c, M, mgr + 0x2cc + 8 * (uint32_t)hit + 4 * d);
        if (kind < ITEM_NONE) mst(c, M, slot, 4, ITEM_NONE);
        else if (ptr_ok(held) && (tag_at(held) < 0 || !s_used[tag_at(held)]) && ld32(c, M, held + 0x7c) < ITEM_NONE) kind = ld32(c, M, held + 0x7c), sel_call(c, F_setStateDisappear, held, 0, 0, 0, 0);
        else continue;
        s_steal[owner][drv] = (int8_t)kind;
        rt_log("items: Boonana took kind %u from kart %d for kart %u (#%u)", kind, hit, owner, ++s_boost);
        return;
    }
    rt_log("items: Boonana got kart %d, who had nothing to take (#%u)", hit, ++s_boost);
}
/* ---- the Purple Shell: a red shell, and the kart it hits is small for a while (the lightning's shrink) ---- */
static void purple_hit(Ctx *c, uint8_t *M, int hit) {
    if (hit < 0) return rt_log("items: Purple Shell gone without hitting anybody (#%u)", ++s_boost);
    uint32_t body = body_of(c, M, (uint32_t)hit), th = ld32(c, M, body + 0xd8), crash = ld32(c, M, body + 0xdc);
    if (!ptr_ok(th) || !ptr_ok(crash) || spared(c, M, (uint32_t)hit, body) || (mld(c, M, th + 4, 1) & 1)) return;
    mst(c, M, th + 4, 1, mld(c, M, th + 4, 1) | 1);
    sel_call(c, F_thunderSpin, crash, 0, 0, 0, 0);
    mst(c, M, th + 8, 4, 0x3f800000u), mst(c, M, th + 6, 2, 540), mst(c, M, th + 5, 1, 1);
    rt_log("items: Purple Shell shrank kart %d (#%u)", hit, ++s_boost);
}

/* ---- items handed to a driver: the ? Block's two, the Magic Wand's bananas. The hand must be empty (the used item has gone
 * and nothing is stocked), so each waits for that ---- */
#define GIVE_PATIENCE 900u
static void give_later(uint32_t k, uint32_t d, uint32_t kind, uint32_t wait) {
    s_give_kind[k][d] = (int8_t)kind, s_give_wait[k][d] = (uint16_t)wait, s_give_left[k][d] = GIVE_PATIENCE;
}
static void give_step(Ctx *c, uint8_t *M) {
    uint32_t mgr = item_mgr(c, M);
    if (!s_race || !ptr_ok(mgr)) return;
    for (uint32_t k = 0; k < 8; k++)
        for (uint32_t d = 0; d < 2; d++) {
            if (s_give_kind[k][d] < 0) continue;
            if (s_give_wait[k][d]) { s_give_wait[k][d]--; continue; }
            if (!--s_give_left[k][d]) { s_give_kind[k][d] = -1; rt_log("items: kart %u driver %u: nothing handed over, the hand never emptied (#%u)", k, d, ++s_boost); continue; }
            uint32_t kind = (uint32_t)s_give_kind[k][d];
            uint32_t held = ld32(c, M, mgr + 0x2cc + 8 * k + 4 * d), stock = ld32(c, M, mgr + 0x24c + 16 * k + 8 * d);
            if (held || stock != ITEM_NONE || !ptr_ok(body_of(c, M, k))) {
                /* the used ? Block can stay in the hand that used it (Switch 2026-12-17: its second item never came): let it go */
                int t = ptr_ok(held) ? tag_at(held) : -1;
                if (t >= 0 && s_what[t] == QBLOCK) { /* the used block, or the one that was to be replaced: either may stay in the hand */
                    if (GIVE_PATIENCE - s_give_left[k][d] > 20) { /* it will not go: the hand lets it go */
                        mst(c, M, mgr + 0x2cc + 8 * k + 4 * d, 4, 0);
                        wear(c, M, held, QBLOCK, false);
                        s_tag[t] = 0, s_hand[k][d].obj = 0, s_hand[k][d].what = 0;
                        rt_log("items: kart %u driver %u: a ? Block (%s) was let go of the hand (#%u)", k, d, s_used[t] ? "used" : "unused", ++s_boost);
                        continue;
                    }
                    if (s_give_left[k][d] % 20 == 0) sel_call(c, F_setStateDisappear, held, 0, 0, 0, 0);
                }
                if (s_give_left[k][d] % 120 == 0)
                    rt_log("items: kart %u driver %u waits to be handed kind %u: hand %#x (%s), stock %u (#%u)", k, d, kind, held, t < 0 ? "not ours" : ITEM[s_what[t]].name, stock, ++s_boost);
                continue;
            }
            if (!ld32(c, M, mgr + 0x4f8 + 12 * kind)) { /* none of that kind free just now */
                if (s_give_left[k][d] % 120 == 0) rt_log("items: kart %u driver %u waits for a free object of kind %u (#%u)", k, d, kind, ++s_boost);
                continue;
            }
            const uint32_t args[6] = {mgr, kind, k, d, 0, 0};
            uint32_t ok = ctx_call_guest(c, g_native_addr[NAT_equipItemToKart__10ItemObjMgrFiiUcbUc], args, 6) & 0xFF;
            held = ld32(c, M, mgr + 0x2cc + 8 * k + 4 * d);
            rt_log("items: kart %u driver %u handed kind %u: %s (#%u)", k, d, kind, ok && ptr_ok(held) && ld32(c, M, held + 0x7c) == kind ? "in the hand" : "NOT in the hand", ++s_boost);
            s_give_kind[k][d] = -1;
        }
}
/* ---- the ? Block: used, each of its user's two drivers gets an item of the game's ---- */
static void qblock_use(Ctx *c, uint8_t *M, uint32_t obj) {
    uint32_t kart = ld32(c, M, obj + 0x120);
    int i = tag_at(obj);
    if (i < 0 || s_used[i] || kart > 7) return;
    s_used[i] = 1;
    static const uint32_t KINDS[] = {ITEM_GREEN, ITEM_RED, ITEM_BANANA, ITEM_MUSHROOM};
    uint32_t got[2];
    uint32_t mgr = item_mgr(c, M);
    for (uint32_t d = 0; d < 2; d++) {
        s_rng ^= s_rng << 13, s_rng ^= s_rng >> 17, s_rng ^= s_rng << 5;
        got[d] = KINDS[s_rng % 4];
        if (ptr_ok(mgr)) { /* whatever the driver already holds or has stocked (not this block, not one under way) is replaced */
            uint32_t slot = mgr + 0x24c + 16 * kart + 8 * d, held = ld32(c, M, mgr + 0x2cc + 8 * kart + 4 * d);
            int t = ptr_ok(held) && held != obj ? tag_at(held) : -1;
            if (held != obj && !(t >= 0 && s_used[t])) {
                if (ptr_ok(held) && ld32(c, M, held + 0x7c) < ITEM_NONE) sel_call(c, F_setStateDisappear, held, 0, 0, 0, 0);
                else if (ld32(c, M, slot) < ITEM_NONE) mst(c, M, slot, 4, ITEM_NONE);
            }
        }
        give_later(kart, d, got[d], 40);
    }
    rt_log("items: kart %u Question Block opened: kinds %u and %u (#%u)", kart, got[0], got[1], ++s_boost);
}
/* ---- the Magic Wand: the item of every kart ahead of its user turns into a banana ---- */
#define WAND_FRAMES 40u
static void wand_use(Ctx *c, uint8_t *M, uint32_t obj) {
    uint32_t kart = ld32(c, M, obj + 0x120), mgr = item_mgr(c, M);
    int i = tag_at(obj);
    if (i < 0 || s_used[i] || kart > 7 || !ptr_ok(mgr)) return;
    s_used[i] = 1;
    uint32_t mine = rank_of(c, M, kart), turned = 0;
    for (uint32_t k = 0; k < 8; k++) {
        uint32_t r = rank_of(c, M, k);
        if (k == kart || !r || r >= mine || !ptr_ok(body_of(c, M, k))) continue;
        for (uint32_t d = 0; d < 2; d++) {
            uint32_t slot = mgr + 0x24c + 16 * k + 8 * d, kind = ld32(c, M, slot), held = ld32(c, M, mgr + 0x2cc + 8 * k + 4 * d);
            int t = ptr_ok(held) ? tag_at(held) : -1;
            if (t >= 0 && s_used[t]) continue; /* one under way (a Bill, a box): not theirs to lose */
            if (kind >= ITEM_NONE && ptr_ok(held)) kind = ld32(c, M, held + 0x7c);
            if (kind >= ITEM_NONE || kind == ITEM_BANANA) continue;
            if (ptr_ok(held) && ld32(c, M, held + 0x7c) < ITEM_NONE) sel_call(c, F_setStateDisappear, held, 0, 0, 0, 0);
            else mst(c, M, slot, 4, ITEM_NONE);
            give_later(k, d, ITEM_BANANA, 20 + 6 * turned);
            turned++;
        }
    }
    rt_log("items: kart %u Magic Wand turned %u items ahead into bananas (#%u)", kart, turned, ++s_boost);
}
/* each frame: a wand that has landed does its work and goes */
static void wands_step(Ctx *c, uint8_t *M) {
    for (uint32_t k = 0; k < 8; k++) {
        if (!s_wand[k] || --s_wand[k]) continue;
        uint32_t obj = s_show[k][2];
        if (obj && what_is(obj) == WAND) wand_use(c, M, obj);
        show_end(c, M, k, 2);
    }
}
/* ---- the Snowball: a shell, and the kart it hits is frozen: its controls do nothing for two seconds ---- */
#define FREEZE_FRAMES 120u
static void snowball_hit(Ctx *c, uint8_t *M, int hit) {
    if (hit < 0) return rt_log("items: Snowball gone without hitting anybody (#%u)", ++s_boost);
    uint32_t body = body_of(c, M, (uint32_t)hit);
    if (!ptr_ok(body) || spared(c, M, (uint32_t)hit, body)) return;
    s_freeze[hit] = FREEZE_FRAMES;
    rt_log("items: Snowball hit kart %d: frozen (#%u)", hit, ++s_boost);
}
static void freeze_step(Ctx *c, uint8_t *M) {
    for (uint32_t k = 0; k < 8; k++) {
        if (!s_freeze[k]) continue;
        uint32_t body = body_of(c, M, k), crash = ptr_ok(body) ? ld32(c, M, body + 0xdc) : 0;
        if (s_freeze[k] == FREEZE_FRAMES / 2 && ptr_ok(crash) && !player_kart(c, M, k) && !spared(c, M, k, body)) sel_call(c, F_halfSpin, crash, 0, 0, 0, 0); /* a computer's kart is held with a second spin */
        if (!--s_freeze[k]) s_ice_seen[k] = 0, rt_log("items: kart %u thawed (#%u)", k, ++s_boost);
    }
}
/* once a frame: the clouds' clocks */
static void clouds_step(Ctx *c, uint8_t *M) {
    s_frame++;
    ghost_step(c, M);
    megas_step(c, M);
    pows_step(c, M);
    wands_step(c, M);
    bullets_step(c, M);
    life_step(c, M);
    ink_step(c, M);
    give_step(c, M);
    freeze_step(c, M);
    for (uint32_t k = 0; k < 8; k++) {
        bolt_step(c, M, k);
        if (s_cloud_chk[k] && !--s_cloud_chk[k]) {
            uint32_t body = body_of(c, M, k), th = ptr_ok(body) ? ld32(c, M, body + 0xd8) : 0;
            uint32_t scale = ptr_ok(th) ? ld32(c, M, th + 8) : 0;
            rt_log("items: kart %u Thunder Cloud: kart is %s (state %u, #%u)", k, scale && scale < 0x3f800000u ? "small" : "NOT small", ptr_ok(th) ? (unsigned)mld(c, M, th + 5, 1) : 0, ++s_boost);
        }
        if (!s_cloud[k] || --s_cloud[k]) continue;
        show_end(c, M, k, 1);
        uint32_t body = body_of(c, M, k), th = ptr_ok(body) ? ld32(c, M, body + 0xd8) : 0, crash = ptr_ok(body) ? ld32(c, M, body + 0xdc) : 0;
        if (!ptr_ok(th) || !ptr_ok(crash)) continue;
        /* spared, as the game spares a kart (star, bullet, cannon...) from the lightning */
        if ((ld32(c, M, body + 0x570) & 0x00001081u) || (ld32(c, M, body + 0x574) & 0x00540000u) || (mld(c, M, th + 4, 1) & 1)) {
            rt_log("items: kart %u Thunder Cloud: spared", k);
            continue;
        }
        mst(c, M, th + 4, 1, mld(c, M, th + 4, 1) | 1);
        sel_call(c, F_thunderSpin, crash, 0, 0, 0, 0);
        mst(c, M, th + 8, 4, 0x3f800000u), mst(c, M, th + 6, 2, 540), mst(c, M, th + 5, 1, 1);
        s_cloud_chk[k] = CLOUD_CHECK;
        bolt_start(c, M, k);
        rt_log("items: kart %u Thunder Cloud strikes (#%u)", k, ++s_boost);
    }
}

/* ---- the mushroom is used: its first boost brings the star ---- */
uint64_t i_setStateRelease__7ItemObjFb(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t obj = (uint32_t)a0;
    if (s_race) heal_hands(c, M, ld32(c, M, obj + 0x120));
    int what = what_is(obj);
    if (s_race && ld32(c, M, obj + 0x7c) == ITEM_MUSHROOM && ld32(c, M, obj + 0x120) < 8 && player_kart(c, M, ld32(c, M, obj + 0x120))) /* what each use of a mushroom is (the back-to-back bug: a second item that gives only the boost) */
        rt_log("items: kart %u used object %#x: %s, %s (hand %u, #%u)", ld32(c, M, obj + 0x120), obj, what < 0 ? "not ours (a plain mushroom)" : ITEM[what].name, what < 0 ? "-" : s_used[tag_at(obj)] ? "already used" : "first use", (unsigned)mld(c, M, obj + 0x124, 1), ++s_boost);
    /* with a mushroom-kind TEST ITEM on, every mushroom the player uses is ours: one that is not has lost its tag (Switch 2026-12-17: the second of two in a row) */
    /* not the ? Block: it hands out real mushrooms, which the player may use */
    if (what < 0 && s_race && s_cheat >= 0 && s_cheat != QBLOCK && ITEM[s_cheat].base == ITEM_MUSHROOM &&ld32(c, M, obj + 0x7c) == ITEM_MUSHROOM && ld32(c, M, obj + 0x120) == 0 && player_kart(c, M, 0))
        rt_log("items: BUG the player's %s was used as a plain mushroom, its object has no tag (#%u)", ITEM[s_cheat].name, ++s_boost);
    if (what == POW || what == THUNDER_CLOUD) {
        int i = tag_at(obj), slot = what == THUNDER_CLOUD;
        uint32_t kart = ld32(c, M, obj + 0x120);
        if (shown(obj)) return 0;
        if (i >= 0 && !s_used[i] && kart < 8 && !(slot ? s_cloud[kart] : s_pow[kart])) {
            if (slot) cloud_use(c, M, obj);
            else pow_use(c, M, obj);
            s_show[kart][slot] = obj;
            return 0;
        }
    }
    if (what == WAND) { /* thrown ahead of the kart, and the bananas come when it lands (wands_step) */
        int i = tag_at(obj);
        uint32_t kart = ld32(c, M, obj + 0x120);
        if (shown(obj)) return 0;
        if (i >= 0 && !s_used[i] && kart < 8 && !s_wand[kart]) {
            s_wand[kart] = WAND_FRAMES, s_show[kart][2] = obj;
            rt_log("items: kart %u Magic Wand thrown (#%u)", kart, ++s_boost);
            return 0;
        }
    }
    if (what >= 0 && FORM[what].frames) { /* stays in hand for as long as it lasts: bullets_step lets it go */
        int i = tag_at(obj);
        uint32_t kart = ld32(c, M, obj + 0x120);
        if (kart < 8 && s_bullet[kart] && s_bullet_obj[kart] == obj) return 0;
        if (i >= 0 && !s_used[i]) return form_use(c, M, obj, i), 0;
        /* items_test fails on this line */
        if (kart < 8 && s_ended[kart] == obj) s_ended[kart] = 0; /* its own end: the game lets go of it */
        else if (i >= 0) rt_log("items: BUG a used %s was released as a plain mushroom (#%u)", ITEM[what].name, ++s_boost);
    }
    ctx_call_orig(c, g_native_addr[NAT_setStateRelease__7ItemObjFb]);
    if (what == BOO) return boo_use(c, M, obj), 0;
    if (what == THUNDER_CLOUD) return cloud_use(c, M, obj), 0;
    if (what == MEGA || what == GIGA || what == MINI) return mega_use(c, M, obj, what), 0;
    if (what == LIFE) return life_use(c, M, obj), 0;
    if (what == BOO_MUSHROOM) {
        int i = tag_at(obj);
        uint32_t kart = ld32(c, M, obj + 0x120);
        if (i >= 0 && !s_used[i] && kart < 8) s_used[i] = 1, ghost_start(c, M, kart);
        return 0;
    }
    if (what == POW) return pow_use(c, M, obj), 0;
    if (what == FEATHER) return feather_use(c, M, obj), 0;
    if (what == QBLOCK) return qblock_use(c, M, obj), 0;
    if (what == WAND) return wand_use(c, M, obj), 0;
    if (what == BOONANA) {
        int i = tag_at(obj);
        if (i >= 0 && !s_used[i]) s_used[i] = 1, rt_log("items: Boonana dropped by kart %u (#%u)", ld32(c, M, obj + 0x120), ++s_boost);
        return 0;
    }
    if (what == BLOOPER) return blooper_use(c, M, obj), 0;
    if (what != RAINBOW_MUSHROOM) return 0;
    int i = tag_at(obj);
    uint32_t kart = ld32(c, M, obj + 0x120), ctrl = ld32(c, M, ctx_gpr(c, 13) - 0x4e98);
    if (i < 0 || s_used[i] || kart > 7 || !ptr_ok(ctrl)) return 0;
    uint32_t body = ld32(c, M, ctrl + 0xa0 + 4 * kart), star = ptr_ok(body) ? ld32(c, M, body + 0xd4) : 0;
    if (!ptr_ok(star)) return 0;
    s_used[i] = 1;
    sel_call(c, F_makeStar, star, 0, 0, 0, 0);
    rt_log("items: kart %u Rainbow Mushroom star %s (#%u)", kart, ld32(c, M, body + 0x574) & 0x40000 ? "on" : "NOT on", ++s_boost);
    return 0;
}

/* ---- the shell goes: a Bob-omb goes off where it was ---- */
static void explode(Ctx *c, uint8_t *M, int what, const uint32_t pos[3], uint32_t owner, uint32_t drv) {
    uint32_t mgr = item_mgr(c, M);
    if (!ptr_ok(mgr)) return;
    uint32_t old = frame_push(c, M, 0x40), sp = old - 0x40;
    for (int k = 0; k < 3; k++) mst(c, M, sp + 8 + 4 * k, 4, pos[k]), mst(c, M, sp + 0x18 + 4 * k, 4, 0);
    uint32_t bomb = sel_call(c, F_occurItem, mgr, ITEM_BOMB, sp + 8, sp + 0x18, 0);
    if (ptr_ok(bomb)) {
        mst(c, M, bomb + 0x120, 4, owner);
        mst(c, M, bomb + 0x124, 1, drv);
        for (int k = 0; k < 3; k++) mst(c, M, bomb + 0x1c + 4 * k, 4, pos[k]); /* where the blast is drawn: not set yet on a Bob-omb this new */
        sel_call(c, F_setStateDisappear, bomb, 1, 0, 0, 0);
    }
    frame_pop(c, old);
    rt_log("items: %s exploded (#%u)%s", ITEM[what].name, ++s_blown, ptr_ok(bomb) ? "" : " (no Bob-omb free: no blast)");
}
uint64_t i_setStateDisappear__7ItemObjFb(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t obj = (uint32_t)a0;
    int what = what_is(obj);
    uint32_t state = what == BLACK_SHELL || what == EXPLOSIVE || what == BARREL || what == PURPLE || what == BOONANA || what == SNOWBALL ? ld32(c, M, obj + 0x118) : 8;
    bool blow = (a1 & 0xFF) && state != 7 && state != 8 && state != 10;
    uint32_t pos[3] = {0}, owner = 0, drv = 0;
    if (blow) {
        for (int k = 0; k < 3; k++) pos[k] = ld32(c, M, obj + 4 + 4 * k);
        owner = ld32(c, M, obj + 0x120), drv = (uint32_t)mld(c, M, obj + 0x124, 1);
    }
    int hit = blow && (what == PURPLE || what == BOONANA || what == SNOWBALL) ? struck_by(obj) : -1;
    ctx_call_orig(c, g_native_addr[NAT_setStateDisappear__7ItemObjFb]);
    if (blow && what == PURPLE) purple_hit(c, M, hit);
    else if (blow && what == BOONANA) boonana_hit(c, M, hit, owner, drv);
    else if (blow && what == SNOWBALL) snowball_hit(c, M, hit);
    else if (blow) explode(c, M, what, pos, owner, drv);
    return 0;
}
/* the first wall is its last */
uint64_t i_chkColWallDisappear__11ItemGTurtleFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    if (what_is((uint32_t)a0) == BLACK_SHELL) mst(c, M, (uint32_t)a0 + 0x2df, 1, 0xFF);
    ctx_call_orig(c, g_native_addr[NAT_chkColWallDisappear__11ItemGTurtleFv]);
    return ctx_gpr(c, 3);
}

/* ---- its look: the game draws every green shell with the first one's material, so ours are held back here and
 * drawn afterwards, each in a pass of its own with our model data in place ---- */
uint64_t i_simpleDraw__7ItemObjFUlPA4_fUl(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t obj = (uint32_t)a0;
    int what = what_is(obj); /* ours with a simple-drawn base (the shell, the mushroom): the Black Shell, the Boo, the Thunder Cloud */
    if (s_drawing || what < 0 || !mld(c, M, D_simpleDrawFlag + ITEM[what].base, 1)) {
        ctx_call_orig(c, g_native_addr[NAT_simpleDraw__7ItemObjFUlPA4_fUl]);
        return 0;
    }
    int i = 0;
    while (i < s_ndraw && s_draw[i].obj != obj) i++;
    if (i == s_ndraw && s_ndraw < TAGS) s_draw[s_ndraw].obj = obj, s_draw[s_ndraw].view = (uint32_t)a1, s_draw[s_ndraw].mtx = (uint32_t)a2, s_draw[s_ndraw].p3 = (uint32_t)a3, s_draw[s_ndraw++].what = what;
    return 0;
}
uint64_t i_drawSimpleModel__10ItemObjMgrFUlQ210ItemObjMgr23eDrawSimplModelItemTypeiP8LightObj(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    s_ndraw = 0;
    ctx_call_orig(c, g_native_addr[NAT_drawSimpleModel__10ItemObjMgrFUlQ210ItemObjMgr23eDrawSimplModelItemTypeiP8LightObj]);
    for (int i = 0; i < s_ndraw; i++) {
        uint32_t obj = s_draw[i].obj, ex = obj + 0x80, arr = ld32(c, M, obj + 0x88);
        if (!ptr_ok(arr)) continue;
        uint32_t stock = ld32(c, M, arr);
        mst(c, M, arr, 4, s_item[s_draw[i].what].data);
        /* its size: simpleDraw scales the object's own scale vector (+0x58) by its scale at +0x2a4: times the item's, for this draw */
        uint32_t scale0 = ld32(c, M, obj + 0x2a4);
        float size = ITEM[s_draw[i].what].size, sc;
        uint32_t mtx0[12], body = 0;
        bool moved = false;
        float lift = 0, ahead = 0;
        for (uint32_t k = 0; k < 8; k++) {
            if (s_bullet[k] && s_bullet_obj[k] == obj) {
                const Form *form = &FORM[s_form[k]];
                body = body_of(c, M, k), moved = true, size = form->size, lift = form->lift;
                if (s_item[form->model].in_race) mst(c, M, arr, 4, s_item[form->model].data);
            } else if (s_show[k][0] == obj && s_pow[k]) { /* thrown: up and over, ahead */
                float t = 1.0f - (float)s_pow[k] / POW_FRAMES;
                body = body_of(c, M, k), moved = true, size *= 1.6f;
                ahead = 1500.0f * t, lift = 140.0f + 1500.0f * t * (1.0f - t);
                if (s_show_seen[k][0] != obj + s_boost) s_show_seen[k][0] = obj + s_boost, rt_log("items: kart %u POW Block thrown ahead (#%u)", k, s_boost);
            } else if (s_show[k][2] == obj && s_wand[k]) { /* thrown: up and over, ahead */
                float t = 1.0f - (float)s_wand[k] / WAND_FRAMES;
                body = body_of(c, M, k), moved = true;
                ahead = 1200.0f * t, lift = 120.0f + 900.0f * t * (1.0f - t);
            } else if (s_show[k][1] == obj && s_cloud[k]) { /* over the driver's head, bobbing */
                body = body_of(c, M, k), moved = true, size *= 2.6f;
                lift = 330.0f + 18.0f * sinf((float)s_cloud[k] * 0.08f);
                if (s_show_seen[k][1] != obj + s_boost) s_show_seen[k][1] = obj + s_boost, rt_log("items: kart %u Thunder Cloud hovering (#%u)", k, s_boost);
            }
        }
        moved = moved && ptr_ok(body);
        if (moved) { /* ExModel +0x2c: the matrix it is drawn with */
            for (uint32_t j = 0; j < 12; j++) {
                uint32_t v = ld32(c, M, body + 0x110 + 4 * j);
                if ((j & 3) == 3) {
                    uint32_t fb = ld32(c, M, body + 0x110 + 4 * (j - 1));
                    float y, f;
                    memcpy(&y, &v, 4), memcpy(&f, &fb, 4);
                    y += ahead * f + (j == 7 ? lift : 0), memcpy(&v, &y, 4);
                }
                mtx0[j] = ld32(c, M, obj + 0xac + 4 * j);
                mst(c, M, obj + 0xac + 4 * j, 4, v);
            }
        }
        memcpy(&sc, &scale0, 4);
        if (moved) sc = 1.0f; /* not the object's own: the lightning shrinks what a kart holds (a Metal Box drew tiny) */
        sc *= size;
        uint32_t scale1;
        memcpy(&scale1, &sc, 4);
        mst(c, M, obj + 0x2a4, 4, scale1);
        bool chrome = false; /* the liquid-chrome Metal Box was dropped (Switch 2026-12-17: ugly): the mod's own grey one is drawn; set this for what == METAL to bring it back */
        if (chrome) {
            static uint32_t said;
            if (said != s_heap + s_frame / 600) said = s_heap + s_frame / 600, rt_log("items: Metal Box drawn in chrome (#%u)", ++s_boost);
            mark(GX_CHROME_MARK, 1);
        }
        if (s_draw[i].what == SNOWBALL) mark(GX_ICE_MARK, 2); /* white, not the grey its lighting gives */
        s_drawing = true;
        sel_call(c, F_drawerNew, s_mem, 0, 0, 0, 0);
        sel_call(c, F_drawerInit, s_mem, ex, 0, 0, 0);
        int phases = 0;
        do {
            sel_call(c, F_drawerLight, ld32(c, M, obj + 0x284), ex, 0, 0, 0);
            sel_call(c, F_simpleDraw, obj, s_draw[i].view, s_draw[i].mtx, s_draw[i].p3, 0);
        } while ((sel_call(c, F_drawerNext, s_mem, 0, 0, 0, 0) & 0xFF) && ++phases < 8);
        s_drawing = false;
        if (s_draw[i].what == SNOWBALL) mark(GX_ICE_MARK, 0);
        if (chrome) mark(GX_CHROME_MARK, 0);
        mst(c, M, obj + 0x2a4, 4, scale0);
        for (uint32_t j = 0; j < 12 && moved; j++) mst(c, M, obj + 0xac + 4 * j, 4, mtx0[j]);
        mst(c, M, arr, 4, stock);
    }
    return 0;
}

/* ---- its picture in the item box ---- */
static int holds(Ctx *c, uint8_t *M, uint32_t mgr, uint32_t kart, uint32_t drv) {
    uint32_t obj = ld32(c, M, mgr + 0x2cc + 8 * kart + 4 * drv);
    if (obj) return what_is(obj);
    int k = s_pending[kart][drv] - 1;
    return k >= 0 && ld32(c, M, mgr + 0x24c + 16 * kart + 8 * drv) == ITEM[k].base ? k : -1;
}
/* TEST ITEM: a player with an empty hand gets the game's own roulette, no box needed, so the item box shows it as
 * usual; SlotItem (above) makes it end on the picked item. Started as ItemObjMgr::startItemShuffleDouble does it:
 * +6 |= 1 and +7 = 0 in the driver's slot state at mgr+0x35c, which is non-zero while it rolls */
static void refill(Ctx *c, uint8_t *M, int cheat, uint32_t mgr, uint32_t kart, uint32_t drv) {
    uint32_t slot = ld32(c, M, mgr + 0x35c + 8 * kart + 4 * drv);
    if (!ptr_ok(slot) || mld(c, M, slot + 6, 1) || ld32(c, M, mgr + 0x2cc + 8 * kart + 4 * drv) ||
        ld32(c, M, mgr + 0x24c + 16 * kart + 8 * drv) != ITEM_NONE) {
        s_empty[kart][drv] = 0;
        return;
    }
    /* and only with an object to hold it: there are few blue shells and Chain Chomps, and with the last one still out
     * on the course a roll ended in an item that was gone at the button press (Homing Bill, Pac-Man). The list's
     * length is the free ones; the other driver's roll or stock takes one first */
    uint32_t base = ITEM[cheat].base, o = drv ^ 1, oslot = ld32(c, M, mgr + 0x35c + 8 * kart + 4 * o);
    uint32_t taken = ld32(c, M, mgr + 0x24c + 16 * kart + 8 * o) == base || (ptr_ok(oslot) && mld(c, M, oslot + 6, 1));
    if (ld32(c, M, mgr + 0x4f8 + 12 * base) <= taken) {
        s_empty[kart][drv] = 0;
        return;
    }
    if (++s_empty[kart][drv] < REFILL_FRAMES) return;
    s_empty[kart][drv] = 0;
    mst(c, M, slot + 6, 1, 1), mst(c, M, slot + 7, 1, 0);
}
/* the roulette of the game's own, started now (the hand empty) */
static void start_roll(Ctx *c, uint8_t *M, uint32_t mgr, uint32_t kart, uint32_t drv) {
    uint32_t slot = ld32(c, M, mgr + 0x35c + 8 * kart + 4 * drv);
    if (!ptr_ok(slot) || mld(c, M, slot + 6, 1) || ld32(c, M, mgr + 0x2cc + 8 * kart + 4 * drv) ||
        ld32(c, M, mgr + 0x24c + 16 * kart + 8 * drv) != ITEM_NONE)
        return;
    mst(c, M, slot + 6, 1, 1), mst(c, M, slot + 7, 1, 0);
}
/* Race2D::setLayoutData: each view's two item boxes a driver (+0x3b4 and +0x3bc + 0x10 * view + 4 * driver) get the
 * picture of the number at +0x1d70 / +0x1d74 + 0x8e8 * view + 8 * driver (0: the green shell's) */
uint64_t i_setLayoutData__6Race2DFv(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t r2d = (uint32_t)a0;
    ctx_call_orig(c, g_native_addr[NAT_setLayoutData__6Race2DFv]);
    if (!s_race || !ptr_ok(r2d)) return 0;
    uint32_t mgr = item_mgr(c, M), race = ld32(c, M, ctx_gpr(c, 13) - 0x5c38), info = ptr_ok(race) ? ld32(c, M, race + 0x38) : 0;
    if (!ptr_ok(mgr) || !ptr_ok(info)) return 0;
    int views = (int16_t)ld16(c, M, info + 34);
    clouds_step(c, M);
    for (int v = 0; v < views && v < 4; v++) {
        uint32_t kart = sel_call(c, F_status2Kart, (uint32_t)v, 0, 0, 0, 0);
        for (uint32_t d = 0; d < 2 && kart < 8; d++) {
            if (s_steal[kart][d] >= 0) start_roll(c, M, mgr, kart, d);
            int cheat = s_cheat;
            if (cheat >= 0 && s_item[cheat].in_race && !linked_play()) refill(c, M, cheat, mgr, kart, d);
            int k = holds(c, M, mgr, kart, d);
            if (k < 0) continue;
            for (uint32_t w = 0; w < 2; w++) {
                uint32_t idx = ld32(c, M, r2d + (uint32_t)v * 2280 + d * 8 + 7536 + 4 * w);
                uint32_t pic = ld32(c, M, r2d + (uint32_t)v * 16 + d * 4 + 948 + 8 * w);
                if (idx != ITEM[k].base || !ptr_ok(pic)) continue;
                uint32_t change = ld32(c, M, ld32(c, M, pic) + 0x110); /* changeTexture(ResTIMG *, 0) */
                sel_call(c, change, pic, s_mem + (uint32_t)k * ITEM_SLOT + ITEM_ICON_AT, 0, 0, 0);
            }
        }
    }
    return 0;
}
