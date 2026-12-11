/* Custom race tracks (mods/tracks), SINGLE COURSE and custom cups: customtrack.c */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint8_t id; const char *arc, *music, *name; } CtSlot; /* course ID, Course/<arc>.arc, stream name, on screen */
#define CT_SLOTS_N 16
extern const CtSlot CT_SLOTS[CT_SLOTS_N];

/* a course code: 0.. a custom track (ct_count of them, by name), CT_STOCK(s) the game's course in slot s, CT_NONE none */
#define CT_NONE (-1)
#define CT_STOCK(s) (-2 - (s))
#define CT_IS_STOCK(c) ((c) <= -2 && (c) > -2 - CT_SLOTS_N)
#define CT_STOCK_SLOT(c) (-2 - (c))

#define CT_CUPS 24
typedef struct { char name[24]; int e[4]; } CtCup;
extern CtCup g_ct_cups[CT_CUPS];
extern int g_ct_ncups;
/* the plan: 0 off, 1 SINGLE COURSE (g_ct_single), 2 custom cup (g_ct_cup) */
extern volatile int g_ct_mode, g_ct_single, g_ct_cup;
/* the mode page's SINGLE RACE and CUSTOM CUP rows (battle.c; g_cp.kind 1 or 2). g_ct_row: decided on one (cleared, with
 * the plan, when the mode page comes again); the course page then shows CUSTOM's own pages */
extern volatile int g_ct_row;

/* CUSTOM's pages (ctpick.c reads the pads, switch/menu.c menu_ct_pick draws them over the game's page) */
enum { CP_NONE, CP_GRID, CP_CUPS, CP_ACT, CP_DEL, CP_EDIT, CP_KEYS, CP_END };
#define CP_END_N 4                     /* CP_END, a single race's end: RACE AGAIN, CHOOSE COURSE, WATCH REPLAY, QUIT TO TITLE */
#define CP_GRID_COLS 5                 /* the course tiles per row */
#define CP_NAME_MAX 18                 /* a cup's name, letters at most */
#define CP_KEYS_ROWS 5                 /* the name keyboard: 4 rows of 10 keys, then SPACE / DELETE / OK */
#define CP_KEYS_COLS 10
extern const char CP_KEYCHARS[41];
typedef struct {
    int page;     /* CP_* */
    int kind;     /* the row's plan: 1 single race, 2 cup (battle.c xrow_a) */
    int sel;      /* the page's cursor: CP_GRID a track (tl index), CP_CUPS 0 NEW CUP then the cups, CP_ACT 0 PLAY 1 EDIT 2 DELETE,
                     CP_DEL 0 YES 1 NO, CP_EDIT 0 the name, 1-4 the courses, 5 SAVE, 6 CANCEL, CP_KEYS a key */
    int top;      /* CP_GRID: the first row on screen */
    int cup;      /* CP_CUPS's cursor (kept under CP_ACT / CP_DEL / CP_EDIT), 0 NEW CUP, else cup cup-1 */
    int slot;     /* CP_GRID: picks for -1 a race, 0-3 the edited cup's course */
    int esel;     /* CP_EDIT's cursor, kept under CP_GRID / CP_KEYS */
    int is_new;   /* CP_EDIT: a new cup (else g_ct_cups[cup-1]) */
    int notice_t; /* frames left of the notice line */
    char notice[48];
    CtCup edit;   /* the cup being made / edited */
    uint32_t t;   /* frames the pages have been up (animation) */
    int cover;    /* after a pick: the page still drawn (fading to black) while the game's own pages are pressed through */
    int cover_t;  /* frames since that pick */
} CtPick;
extern CtPick g_cp;
int cp_tracks(void);       /* the tiles: the game's 16, then the custom tracks */
int cp_code(int i);        /* tile i's course code */
int cp_index(int code);    /* a code's tile */
bool cp_cup_full(const CtCup *c);

void ct_scan(const char *mods_dir); /* start-up: mods_dir/tracks and its cups.ini */
int ct_count(void);
const char *ct_name(int code);
const char *ct_author(int code);
const char *ct_dir(int code); /* a custom track's folder, NULL for the game's */
int ct_slot(int code); /* the course slot (CT_SLOTS index) it is played on, -1 none */
void ct_cups_save(void);
bool ct_map(float box[4], int *orient); /* the playing custom track's minimap frame (minimap.json) */
bool ct_single_on(void);                /* SINGLE COURSE is set: a 1 player Time Trial runs as a race against CPUs */
