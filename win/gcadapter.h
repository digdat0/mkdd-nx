/* The GameCube controller adapter read directly over USB (Linux only: gcadapter_linux.c). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* buttons: A 0x1, B 0x2, X 0x4, Y 0x8, d-pad left 0x10, right 0x20, down 0x40, up 0x80,
 * Start 0x100, Z 0x200, R 0x400, L 0x800 (the clicks at the triggers' ends) */
typedef struct {
    bool on;                        /* a controller in this port */
    uint16_t buttons;
    uint8_t x, y, cx, cy, l, r;     /* sticks 0-255 (up = larger y), triggers 0-255 */
    uint8_t ox, oy, ocx, ocy;       /* the sticks where they rested when it was plugged in */
} GcaPort;

bool gca_start(void);                      /* false: no libusb (nothing read) */
bool gca_port(int port, GcaPort *out);     /* ports 0-3; false: nothing in it */
void gca_rumble(int port, bool on);
void gca_stop(void);
