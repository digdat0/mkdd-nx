/* The LAN MODE character / kart selection's screen (lansel_view.c reads the selection's state, switch/menu.c
 * menu_lan_select draws our page over the game's). The selection itself (input, rules, the network) stays the
 * patch's (lansel_patch.h / lansel_rtgp.h). */
#ifndef LANSEL_VIEW_H
#define LANSEL_VIEW_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LSV_PLAYERS 8
#define LSV_CHARS 20
#define LSV_KARTS 21

typedef struct {
    int stage;        /* 0 driver 1, 1 driver 2, 2 kart, 3 ready */
    int ch[2], kart;  /* the selection's own numbers (LSV_CHAR_NAMES, LSV_KART_NAMES) */
    bool local;       /* this machine's */
} LsvPlayer;

typedef struct {
    int on;      /* the page is up */
    int fade;    /* 0..LSV_FADE: leaving, to black */
    uint32_t t;  /* frames up (the page's clock) */
    uint32_t open; /* counts the times the page came up (the icons are decoded again) */
    int n;
    LsvPlayer p[LSV_PLAYERS];
    bool free_karts; /* L + R held on entry: any kart, the same driver twice */
    bool rtgp;       /* RTGP's version: leaving is B held */
    uint32_t icon_char[LSV_CHARS], icon_kart[LSV_KARTS]; /* the game's pictures (ResTIMG, MEM1), 0: none */
} LanselView;

#define LSV_FADE 15
extern LanselView g_lsv;
extern int g_lansel; /* machine.c: the selection built into main.dol (1: v1.0, 2: RTGP's), 0: none */
extern const char *const LSV_CHAR_NAMES[LSV_CHARS], *const LSV_KART_NAMES[LSV_KARTS];
int lsv_choices(const LsvPlayer *p, bool free_karts, int *out); /* what the current stage offers, in the order left / right walks */
int lsv_cols(int n); /* the choices' grid on a one-player console: how many a row */
void lsv_load_pictures(void); /* fills g_lsv.icon_char / icon_kart from the game's resources */
const uint8_t *lsv_picture(uint32_t at, size_t *avail); /* an icon_* address -> its bytes */
void lansel_view_frame(void); /* once a frame, from PADRead (hle.c) */
#endif
