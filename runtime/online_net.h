/* Online play: the console's one session over UDP (online_udp.c) and the game side (online_game.c).
 * The protocol core (online.h) is single threaded; every call into the node is made with onl_lock held. */
#pragma once
#include "online.h"

/* Opens the socket (the game's LAN mode uses 51900, this 51910 and up: the two never meet) and a thread that receives
 * and runs the core's timers. Once; false: no network. The first free port from ON_PORT up is taken, so two consoles
 * on one PC (tests) both work. */
bool onl_open(const char *name, uint32_t content_fp);
void onl_close(void);
bool onl_is_open(void);
void onl_lock(void);
void onl_unlock(void);
OnNode *onl_node(void);                           /* use with the lock held */
OnAddr onl_parse_addr(const char *text, bool *ok); /* "a.b.c.d" or "a.b.c.d:port" */
void onl_addr_str(OnAddr a, char out[24]);
uint16_t onl_port(void);
uint32_t onl_local_ip(void); /* host order, 0 if none */
