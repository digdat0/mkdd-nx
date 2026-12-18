/* Custom items (mods/items), added next to the game's own: items.c */
#pragma once
#include <stdbool.h>

/* MODS > ITEMS and CHOOSE ITEMS (the - menu): read at each race's start, so a change plays from the next race.
 * The mode: the game's items only, the game's and ours, ours only. g_items_off: a bit per item of ours switched off */
enum { ITEMS_STOCK, ITEMS_MIXED, ITEMS_CUSTOM };
extern volatile int g_items_mode;
extern volatile unsigned g_items_off;
/* for CHOOSE ITEMS: the items whose files were found, i from 0; id is the item's bit in g_items_off */
int items_found(void);
int items_id(int i);
const char *items_title(int i);
const unsigned char *items_icon(int i, unsigned *n);
/* At start-up: mods/items. True when an item this build can play is there (its model.bmd and
 * icon.bti); without it nothing is loaded and the game is the stock one. */
/* camera.c wraps the game's kart draws: begin (drawer = KartDrawer*) returns 1 when that kart is a Boo ghost and its draws are faded (end follows it), 2 when the kart is not to be drawn at all (it is a Bullet Bill, a box, a rock) */
#include <stdint.h>
typedef struct Ctx Ctx;
uint32_t ghost_draw_begin(Ctx *c, uint8_t *M, uint32_t drawer);
void ghost_draw_end(void);
bool items_scan(const char *dir);
/* MODS > TEST ITEM, a cheat for trying them: the players always have the picked one (refilled soon after it is
 * gone, no item box needed; their boxes give it too), CPUs roll as usual. Not saved: off again at the next start. step: the next or previous one found; name: it, or OFF */
void items_cheat_step(int dir);
const char *items_cheat_name(void);
/* the Blooper: how inked each screen is, 0..1; returns the screens. seq moves on with every race frame */
unsigned items_ink(float out[4], unsigned *seq);
#include "rt.h"
/* the Feather: once a frame for every kart (trick.c's per-kart hook), its jump */
void items_kart(Ctx *c, uint8_t *M, uint32_t body);
/* Bullet Bill: once a PADRead, steers the players who are in one */
void items_pad(Ctx *c, uint8_t *M, PadStatus p[4]);
