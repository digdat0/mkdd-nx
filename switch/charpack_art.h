#pragma once
/* Character pack pictures (charpack_art.c). */
void charpack_art_init(void);                 /* after charpack_scan, before the game runs */
unsigned charpack_art_texture(unsigned id);   /* render thread: texture for a GX_SUBST_CHARPACK id, 0 the game's */
#include <stddef.h>
#include <stdint.h>
uint8_t *decode_bti(const uint8_t *h, size_t avail, int *w, int *ht); /* a BTI decoded to RGBA (malloc'd) */
