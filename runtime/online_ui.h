/* Online play: what the − menu's ONLINE pages (switch/menu.c) read and ask for. The session itself is online_game.c's: this is only
 * the menu's view of it (a snapshot taken under the session's lock) and the few things the menu can do. Safe to call from the menu's
 * thread; nothing here touches the game's memory. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OUI_MAX 8
#define OUI_NAME 16

/* the lobby's modes */
enum { ONL_RACE, ONL_TRICK, ONL_BATTLE, ONL_MODES };
#define ONL_ARENAS 6
#define ONL_BTYPES 3
extern const uint8_t ONL_ARENA_ID[ONL_ARENAS];
extern const char *const ONL_ARENA_NAME[ONL_ARENAS], *const ONL_BTYPE_NAME[ONL_BTYPES];

/* the host's extra settings, one word for the whole lobby: coins and drafting (races) and the cheats (every kart, the computer's too) */
#define ONL_EX_COINS 1u
#define ONL_EX_DRAFT_AT 1       /* 0 off, 1 weak, 2 medium, 3 strong */
#define ONL_EX_SPECIAL (1u << 3) /* every driver gets any special item */
#define ONL_EX_START (1u << 4)   /* every kart gets the start boost */
#define ONL_EX_ANYKART (1u << 5) /* any kart for any drivers */
#define ONL_EX_SWEEPS_AT 6       /* mini-turbo: 0 the game's 3 stages, 1: two, 2: one */
#define ONL_EX_SPEED_AT 8        /* its boost speed, MT_SPEEDS index (0 the game's) */
#define ONL_EX_LENGTH_AT 12      /* its boost length, MT_LENGTHS index (0 the game's) */
#define ONL_EX_CHEATS (ONL_EX_SPECIAL | ONL_EX_START | ONL_EX_ANYKART | 3u << ONL_EX_SWEEPS_AT | 15u << ONL_EX_SPEED_AT | 15u << ONL_EX_LENGTH_AT)

typedef enum {
    OUI_IDLE,      /* not in a lobby */
    OUI_FINDING,   /* looking for lobbies on the network (OnlUi.found) */
    OUI_JOINING,   /* asked a host, no answer yet */
    OUI_LOBBY,     /* in a lobby (hosting or joined) */
    OUI_STARTING,  /* the host started: this console is taking the game to the race */
    OUI_RACING,
    OUI_FAILED     /* OnlUi.reason */
} OuiState;

typedef struct { bool used, ready, me; char name[OUI_NAME]; uint8_t ch1, ch2, kart, riders; uint16_t ping_ms; bool cpu; char name2[OUI_NAME]; /* the second rider's console, when two share the kart (else empty) */ uint8_t open; /* not picked yet: OUI_OPEN_* */ } OuiPlayer; /* one kart of the lobby (cpu: the computer's, past nkarts) */
#define OUI_OPEN_DRIVER 1u /* (ch1, ch2, kart hold a stand-in while the bit is set: never shown as a pick) */
#define OUI_OPEN_PASSENGER 2u
#define OUI_OPEN_KART 4u
typedef struct { uint8_t ch1, ch2, kart; } OuiPick; /* a kart of this console: its drivers and kart (the Wi-Fi selection's numbers, lansel_view.h) */
#define ONL_NOT_HERE (-100) /* a course code: the host's custom track is not on this console */
typedef struct { char name[OUI_NAME], addr[24]; uint8_t players, max; bool other; } OuiFound;

typedef struct {
    OuiState state;
    bool host;
    int slot, count;
    OuiPlayer pl[OUI_MAX]; /* the race's karts, in grid order (up to 8, over all consoles; count: the consoles) */
    int nkarts;
    int people;            /* controllers over all consoles: up to 16 */
    bool riding;           /* this console sits second in another one's kart (its own pick is the passenger, my[0].ch2) */
    uint8_t my_shared;     /* a bit per kart of mine: another console's player is its passenger */
    char partner[OUI_NAME]; /* ... that console (riding: the kart's owner) */
    int my_pads;           /* this console's controllers, 1..4 */
    uint8_t my_with;       /* bit per controller 1..3: it rides with the one before it (else it has a kart of its own) */
    int my_nk;             /* this console's karts */
    OuiPick my[4];
    uint8_t my_open[4];    /* what is not picked yet on each: OUI_OPEN_* */
    int nfound;
    OuiFound found[OUI_MAX];
    int course;            /* the lobby's course code (customtrack.h); Trick Style: its trick track, 0 .. TRICK_TRACKS - 1; a battle: its arena */
    int mode, btype;       /* ONL_RACE, ONL_TRICK (balloon battles on the trick tracks, scored by tricks), ONL_BATTLE and its type */
    int cc;                /* engine class 0..3 */
    int laps, tricks, jump; /* the lobby's rules: laps 0-7 (0: the course's), tricks 0 off / 1 on / 2 with wipeouts, hop jump 0-3 (the host's; shown to the others) */
    bool at_title;         /* this console sits on the game's title screen: the one place a race can be started from */
    bool can_start;        /* host: everyone is ready, two players, on the title screen */
    char name[OUI_NAME];
    char reason[48];       /* OUI_FAILED: why; else a line about what is happening (may be empty) */
    char addr[24];         /* this console's address and port as others type it (the host's) */
    /* a cup: four races, points by place (the host keeps them; the others are told) */
    bool cup;              /* the lobby is set to a cup */
    char cup_name[24];
    int cup_done;          /* its races finished (0..4; 4: over, the next start is a new one) */
    int cup_next[4];       /* its four course codes */
    uint32_t cup_points[OUI_MAX], cup_gain[OUI_MAX]; /* each kart's total and what the last race gave it (Trick Style: trick points) */
    bool want_ready;       /* this console's own READY (a cup readies again by itself) */
    bool picked;           /* every kart of this console has had its drivers and kart picked by the player (no READY before) */
    bool cpus;             /* a race's empty karts are the computer's: pl[nkarts..7] are filled with them */
    bool race_live;        /* this console left a race the others are still in */
    uint32_t ex;           /* ONL_EX_*: the host's, shown to the others */
} OnlUi;

void onlui_get(OnlUi *u);
void onlui_host(void);                       /* open a lobby */
void onlui_find(void);                       /* start (or go on) looking for lobbies */
bool onlui_take_returned(void);              /* once after a race of the session ended and the game is back at the lobby: the menu comes up on its page */
void onlui_stop(void);                       /* stop looking */
void onlui_join(int found_index);            /* join a found lobby */
bool onlui_join_addr(const char *text);      /* join the lobby at "a.b.c.d[:port]" (LAN PEER); false: not an address */
void onlui_leave(void);
/* the title menu's network entry: whether the menu is up (and the entry selected), and whether it was just chosen */
bool onlui_title_item(bool *selected);
void onlui_title_classic(void);               /* the chooser picked the game's own network mode */
bool onlui_title_take_open(void);                      /* leave the lobby / session; back to idle */
void onlui_choose(int kart, const OuiPick *pick, unsigned got); /* the drivers and kart of my kart 0..my_nk-1; got: the OUI_OPEN_* the player picked just now (a kart the new drivers cannot take is to pick again) */
void onlui_swap(int kart);                   /* its two drivers change seats */
void onlui_seats(int pads, unsigned with);   /* my controllers, and who rides with the one before (as my_with) */
int onlui_free_seats(uint8_t *code, char (*name)[OUI_NAME], int max); /* the free second seats in other consoles' karts, for a console with one player */
bool onlui_ride(uint8_t code);               /* take one of them, or (0) have a kart of my own again; false: not possible */
void onlui_ready(bool ready);
void onlui_set_course(int code);             /* host: a single race on this course */
int onlui_cup_count(void);                   /* the cups to pick from: the game's four, then this console's custom cups with four courses */
void onlui_cup_info(int cup, char name[20], int code[4]); /* a cup's name and four course codes */
void onlui_set_cup(int cup);                 /* host: a cup (0 .. onlui_cup_count() - 1) */
int onlui_cup_now(void);                     /* host: the cup picked, -1 a single race */
void onlui_set_rules(int laps, int tricks, int jump); /* host: the lobby's rules */
void onlui_set_cc(int cc);                   /* host: engine class 0..3: 50cc, 100cc, 150cc, Mirror */
void onlui_set_mode(int mode);               /* host: races, Trick Style or battle */
void onlui_set_btype(int type);              /* host: the battle type */
void onlui_set_ex(uint32_t ex);              /* host: coins, drafting and the cheats (ONL_EX_*) */
void onlui_set_cpus(bool on);                /* host: the computer drives the karts nobody has */
bool onlui_quit_prompt(int *sel, bool *host, bool *ends); /* ends: with me gone too few people are left, so leaving ends the race for all: two rows, keep and end.
                                                           * In a race: "leave the race?" is up, sel 0 keep racing, 1 leave, 2 (host only) end it for everyone */
bool onlui_end_race(void);                   /* host, back in the lobby while the others still race (race_live): ends it for them too */
bool onlui_start(void);                      /* host: start the race (everyone ready, on the title screen) */
bool onlui_force_start(void);                /* host: start it with whoever is there, ready or not (two consoles at least, on the title screen) */
bool onlui_returning(void);                  /* a race was left or is over and the lobby is not up yet: the screen is covered until it is */
bool onlui_starting(void);                   /* a race is being started: the menu closes so the game can be driven */
/* the menu's sounds: the game's own system sounds (GCKart.bstn's SE_SYSTEM), played by the game thread on the title screen */
#define ONL_SE_CURSOR 0x20000u
#define ONL_SE_OPEN 0x20001u     /* the title's way into the selection */
#define ONL_SE_DECIDE 0x20002u
#define ONL_SE_OK 0x20003u       /* a smaller choice */
#define ONL_SE_BACK 0x20004u
#define ONL_SE_BACK_SMALL 0x20005u
#define ONL_SE_NO 0x20047u       /* not now: a line says why */
#define ONL_SE_JOINED 0x2000cu   /* a kart came into the lobby */
#define ONL_SE_VOICE 0x2000eu    /* + the driver's voice line (menu_online.inc ONL_VOICE) */
void onlui_sound(uint32_t id);
extern volatile bool g_onl_menu; /* the online screens are up over the title: the game runs on behind them, its title standing still */
void onlui_tick(void);                       /* once a menu frame: lobby searches repeat */
unsigned onlui_ping_ms(int *consoles);      /* the party's link: this console's round trip to the host (the host: the slowest's), ms; 0 when none; consoles in the lobby */
const char *onlui_banner(void);             /* a line to show while the menu is closed and a session is starting, else NULL */
