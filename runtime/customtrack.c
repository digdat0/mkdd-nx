/* Custom race tracks (mods/tracks), SINGLE COURSE and custom cups (the mode page's CUSTOM row: ctpick.c, drawn by menu.c).
 *
 * A track is a folder holding the MKDD Track Editor's files (any depth under mods/tracks, as a download
 * unpacks): trackinfo.ini (trackname, replaces = the course whose slot it is built for, replaces_music,
 * author), track.arc (its course archive, files named for that slot), track_mp.arc (the 3-4 player copy),
 * lap_music_normal.ast / lap_music_fast.ast, course_images/<Language>/track_big_logo.bti, minimap.json.
 * Its music plays on the slot's own course music whatever replaces_music says: that is what the course played asks for.
 * Nothing is copied: the disc overlay's switchable windows (disc_dyn_set) read the picked track's files,
 * and the game's file table (in RAM) has the slot's entries pointed at them for as long as it is played,
 * as trick.c does for the trick tracks.
 *
 * ResMgr::loadCourseData(courseID, order) (natives) loads every race's course. With a plan on it is
 * handed the course to play instead of the game's: SINGLE COURSE (g_ct_mode 1) any Time Trial or Versus
 * course (a 1 player Time Trial runs as a race against computer karts, battle.c's setRace hook), a custom
 * cup (g_ct_mode 2) every Grand Prix cup: its race n (gRaceInfo +0x26 the stage) the cup's n-th track. A
 * track is played on its slot's course ID (its BOL, objects and course logic are that course's); a stock
 * course in a cup simply by its own ID. Everything goes back to the game's own files for any other load.
 * Cups (up to CT_CUPS, four tracks each) are kept in mods/tracks/cups.ini by track folder, so adding or
 * removing tracks keeps them. */
#include "native_impl.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "customtrack.h"
#include "online_ui.h"
#include "plat.h"
#include "rt.h"
#include "../switch/ui_font.h"

#define RACE_INFO 0x803B145Cu /* gRaceInfo: +8 race mode, +0x1e players, +0x26 Grand Prix stage */

/* the sixteen race courses: course ID, arc name, music, the names trackinfo.ini's replaces uses */
const CtSlot CT_SLOTS[CT_SLOTS_N] = {
    {0x24, "Luigi", "CIRCUIT", "LUIGI CIRCUIT"},     {0x22, "Peach", "BEACH", "PEACH BEACH"},
    {0x21, "BabyLuigi", "BABY", "BABY PARK"},       {0x32, "Desert", "DESERT", "DRY DRY DESERT"},
    {0x28, "Nokonoko", "HIWAY", "MUSHROOM BRIDGE"}, {0x25, "Mario", "CIRCUIT", "MARIO CIRCUIT"},
    {0x23, "Daisy", "BEACH", "DAISY CRUISER"},      {0x2a, "Waluigi", "STADIUM", "WALUIGI STADIUM"},
    {0x33, "Snow", "SNOW", "SHERBET LAND"},         {0x29, "Patapata", "HIWAY", "MUSHROOM CITY"},
    {0x26, "Yoshi", "CIRCUIT", "YOSHI CIRCUIT"},    {0x2d, "Donkey", "JUNGLE", "DK MOUNTAIN"},
    {0x2b, "Wario", "STADIUM", "WARIO COLOSSEUM"},   {0x2c, "Diddy", "JUNGLE", "DINO DINO JUNGLE"},
    {0x2f, "Koopa", "CASTLE", "BOWSER'S CASTLE"},   {0x31, "Rainbow", "RAINBOW", "RAINBOW ROAD"},
};
static const char *const LANGS[6] = {"English", "French", "German", "Italian", "Spanish", "Japanese"};

typedef struct {
    char dir[200], key[96]; /* its folder; that relative to mods/tracks (cups.ini) */
    char name[40], author[32];
    uint8_t slot;
    bool mp, lap, fast, map;
    float box[4];
    int orient;
} CTrack;
static CTrack *s_t;
static int s_n, s_cap, s_arenas, s_bad;
static char s_root[200], s_cups_path[240];

volatile int g_ct_mode, g_ct_single = CT_NONE, g_ct_cup;
volatile int g_ct_row;
CtCup g_ct_cups[CT_CUPS];
int g_ct_ncups;

/* ---- the folder scan ---- */
static void norm(const char *in, char *out, size_t n) { /* lower case letters and digits only */
    size_t k = 0;
    for (; *in && k + 1 < n; in++)
        if (isalnum((unsigned char)*in)) out[k++] = (char)tolower((unsigned char)*in);
    out[k] = 0;
}
static int slot_of(const char *name) {
    char a[48], b[48];
    norm(name, a, sizeof a);
    if (!strcmp(a, "bowsercastle")) strcpy(a, "bowserscastle");
    if (!strcmp(a, "dinojungle")) strcpy(a, "dinodinojungle");
    if (!strcmp(a, "dkmountains") || !strcmp(a, "donkeykongmountain")) strcpy(a, "dkmountain");
    for (int i = 0; i < CT_SLOTS_N; i++) {
        norm(CT_SLOTS[i].name, b, sizeof b);
        if (!strcmp(a, b)) return i;
    }
    return -1;
}
static bool is_file(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}
/* the file name's own case in dir (the downloads vary: Track.arc, TRACK_MP.arc) into out; false if none */
static bool find_ci(const char *dir, const char *name, char *out, size_t n) {
    DIR *d = opendir(dir);
    if (!d) return false;
    bool got = false;
    for (struct dirent *e; (e = readdir(d));)
        if (!strcasecmp(e->d_name, name)) { snprintf(out, n, "%s/%s", dir, e->d_name); got = true; break; }
    closedir(d);
    return got;
}
static bool ini_val(const char *path, const char *key, char *out, size_t n) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char line[256];
    bool got = false;
    size_t kl = strlen(key);
    while (!got && fgets(line, sizeof line, f)) {
        char *s = line;
        if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s += 3;
        while (*s == ' ' || *s == '\t') s++;
        if (strncasecmp(s, key, kl)) continue;
        char *v = s + kl;
        while (*v == ' ' || *v == '\t') v++;
        if (*v != '=') continue;
        for (v++; *v == ' ' || *v == '\t'; v++) {}
        size_t l = strcspn(v, "\r\n");
        while (l && (v[l - 1] == ' ' || v[l - 1] == '\t')) l--;
        snprintf(out, n, "%.*s", (int)l, v);
        got = true;
    }
    fclose(f);
    return got;
}
static bool json_num(const char *text, const char *key, float *out) {
    const char *p = strstr(text, key);
    if (!p || !(p = strchr(p + strlen(key), ':'))) return false;
    *out = strtof(p + 1, NULL);
    return true;
}
/* upper case, as the menu font draws it: letters, digits and + ! ? . : / ( ) , ' - > % (& as +, the rest a space) */
static void upper(char *s) {
    char *o = s;
    for (const char *i = s; *i; i++) {
        char ch = (char)toupper((unsigned char)*i);
        if (ch == '&') ch = '+';
        if (!(isalnum((unsigned char)ch) && !(ch & 0x80)) && !strchr(" +!?.:/(),'->%", ch)) ch = ' ';
        if (ch == ' ' && (o == s || o[-1] == ' ')) continue;
        *o++ = ch;
    }
    while (o > s && o[-1] == ' ') o--;
    *o = 0;
}
/* a name in a folder listing (read once), any case */
static const char *listed(char **names, int n, const char *want) {
    for (int i = 0; i < n; i++)
        if (!strcasecmp(names[i], want)) return names[i];
    return NULL;
}
/* the folder of one track: names is what is in it (read once: a folder read a time per file took boot seconds) */
static void add_track(const char *dir, const char *ini, char **names, int nn) {
    char name[64] = "", rep[64] = "", au[48] = "", p[260];
    ini_val(ini, "trackname", name, sizeof name);
    ini_val(ini, "replaces", rep, sizeof rep);
    ini_val(ini, "author", au, sizeof au);
    int slot = slot_of(rep);
    if (slot < 0) { /* an arena (Cookie Land ...) or a name we don't know */
        char a[48];
        norm(rep, a, sizeof a);
        if (strstr(a, "land") || strstr(a, "plaza") || strstr(a, "city") || strstr(a, "gamecube") || strstr(a, "kart") || strstr(a, "mansion")) s_arenas++;
        else s_bad++, rt_log("tracks: %s: replaces \"%s\": not a race course", dir, rep);
        return;
    }
    if (s_n == s_cap) {
        CTrack *t = realloc(s_t, (size_t)(s_cap = s_cap ? s_cap * 2 : 128) * sizeof *t);
        if (!t) return;
        s_t = t;
    }
    CTrack *t = &s_t[s_n];
    memset(t, 0, sizeof *t);
    snprintf(t->dir, sizeof t->dir, "%s", dir);
    size_t rl = strlen(s_root);
    snprintf(t->key, sizeof t->key, "%s", !strncmp(dir, s_root, rl) && dir[rl] == '/' ? dir + rl + 1 : dir);
    if (!name[0]) { /* the folder's name */
        const char *sl = strrchr(dir, '/');
        snprintf(name, sizeof name, "%s", sl ? sl + 1 : dir);
    }
    snprintf(t->name, sizeof t->name, "%s", name);
    snprintf(t->author, sizeof t->author, "%s", au);
    upper(t->name), upper(t->author);
    t->slot = (uint8_t)slot;
    t->mp = listed(names, nn, "track_mp.arc") != NULL;
    t->lap = listed(names, nn, "lap_music_normal.ast") != NULL;
    t->fast = listed(names, nn, "lap_music_fast.ast") != NULL;
    const char *mm = listed(names, nn, "minimap.json");
    if (mm) {
        snprintf(p, sizeof p, "%s/%s", dir, mm);
        FILE *f = fopen(p, "rb");
        char text[1024];
        size_t got = f ? fread(text, 1, sizeof text - 1, f) : 0;
        if (f) fclose(f);
        text[got] = 0;
        t->map = json_num(text, "Top Left Corner X", &t->box[0]) && json_num(text, "Top Left Corner Z", &t->box[1]) &&
                 json_num(text, "Bottom Right Corner X", &t->box[2]) && json_num(text, "Bottom Right Corner Z", &t->box[3]);
        float o = 0;
        json_num(text, "Orientation", &o);
        t->orient = (int)o;
    }
    s_n++;
}
static void scan(const char *dir, int depth) {
    /* the folder is read once: a track's files, or the folders to go into */
    DIR *d = opendir(dir);
    if (!d) return;
    char **names = NULL;
    int nn = 0, cn = 0;
    for (struct dirent *e; (e = readdir(d));) {
        if (nn == cn) {
            char **n = realloc(names, (size_t)(cn = cn ? cn * 2 : 32) * sizeof *n);
            if (!n) break;
            names = n;
        }
        if (!(names[nn] = strdup(e->d_name))) break;
        nn++;
    }
    closedir(d);
    const char *ini = listed(names, nn, "trackinfo.ini");
    if (ini && listed(names, nn, "track.arc")) {
        char ip[260];
        snprintf(ip, sizeof ip, "%s/%s", dir, ini);
        add_track(dir, ip, names, nn);
    } else if (depth < 5) {
        for (int i = 0; i < nn; i++) {
            if (names[i][0] == '.') continue;
            char p[260];
            struct stat st;
            snprintf(p, sizeof p, "%s/%s", dir, names[i]);
            if (stat(p, &st) || !S_ISDIR(st.st_mode)) continue;
            scan(p, depth + 1);
        }
    }
    for (int i = 0; i < nn; i++) free(names[i]);
    free(names);
}
static int by_name(const void *a, const void *b) {
    const CTrack *x = a, *y = b;
    int r = strcmp(x->name, y->name);
    return r ? r : strcmp(x->key, y->key);
}

/* ---- the cups (mods/tracks/cups.ini: [cup] name=, 1= .. 4= a track's folder or "stock:<course>") ---- */
static int code_of(const char *v) {
    if (!strncasecmp(v, "stock:", 6)) {
        int s = slot_of(v + 6);
        return s >= 0 ? CT_STOCK(s) : CT_NONE;
    }
    for (int i = 0; i < s_n; i++)
        if (!strcmp(s_t[i].key, v)) return i;
    return CT_NONE;
}
static void cups_load(void) {
    g_ct_ncups = 0;
    FILE *f = fopen(s_cups_path, "rb");
    if (!f) return;
    char line[300];
    CtCup *c = NULL;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncasecmp(line, "[cup]", 5)) {
            c = g_ct_ncups < CT_CUPS ? &g_ct_cups[g_ct_ncups++] : NULL;
            if (c) memset(c, 0, sizeof *c), c->e[0] = c->e[1] = c->e[2] = c->e[3] = CT_NONE;
            continue;
        }
        char *eq = strchr(line, '=');
        if (!c || !eq) continue;
        *eq = 0;
        const char *v = eq + 1;
        if (!strcasecmp(line, "name")) snprintf(c->name, sizeof c->name, "%s", v), upper(c->name);
        else if (line[0] >= '1' && line[0] <= '4' && !line[1]) {
            c->e[line[0] - '1'] = code_of(v);
            if (c->e[line[0] - '1'] == CT_NONE && v[0]) rt_log("tracks: cup %s: %s is gone", c->name, v);
        }
    }
    fclose(f);
}
void ct_cups_save(void) {
    if (!s_cups_path[0]) return;
    plat_mkdirs_for(s_cups_path);
    FILE *f = fopen(s_cups_path, "wb");
    if (!f) { rt_log("tracks: could not write %s", s_cups_path); return; }
    fprintf(f, "; MKDD-NX custom cups (made on the mode page's CUSTOM CUP row). A track: its folder under mods/tracks, or stock:<course>\n");
    for (int i = 0; i < g_ct_ncups; i++) {
        const CtCup *c = &g_ct_cups[i];
        fprintf(f, "\n[cup]\nname=%s\n", c->name);
        for (int k = 0; k < 4; k++) {
            int e = c->e[k];
            if (e >= 0 && e < s_n) fprintf(f, "%d=%s\n", k + 1, s_t[e].key);
            else if (CT_IS_STOCK(e)) fprintf(f, "%d=stock:%s\n", k + 1, CT_SLOTS[CT_STOCK_SLOT(e)].name);
            else fprintf(f, "%d=\n", k + 1);
        }
    }
    fclose(f);
}

void ct_scan(const char *mods_dir) {
    snprintf(s_root, sizeof s_root, "%s/tracks", mods_dir);
    snprintf(s_cups_path, sizeof s_cups_path, "%s/cups.ini", s_root);
    s_n = s_arenas = s_bad = 0;
    scan(s_root, 0);
    if (s_n > 1) qsort(s_t, (size_t)s_n, sizeof *s_t, by_name);
    if (s_n) rt_log("tracks: %d custom race tracks in %s (%d arenas and %d others left out)", s_n, s_root, s_arenas, s_bad);
    cups_load();
}
int ct_count(void) { return s_n; }
const char *ct_name(int code) {
    if (code >= 0 && code < s_n) return s_t[code].name;
    if (CT_IS_STOCK(code)) return CT_SLOTS[CT_STOCK_SLOT(code)].name;
    return "";
}
const char *ct_dir(int code) { return code >= 0 && code < s_n ? s_t[code].dir : NULL; }
const char *ct_author(int code) { return code >= 0 && code < s_n ? s_t[code].author : ""; }
int ct_slot(int code) { return code >= 0 && code < s_n ? s_t[code].slot : CT_IS_STOCK(code) ? CT_STOCK_SLOT(code) : -1; }

/* ---- the swap ---- */
uint32_t guest_fst_find(Ctx *c, uint8_t *M, const char *path); /* trick.c */
#define ENT_MAX 16
static struct { uint32_t e, off, size; } s_saved[ENT_MAX]; /* the game's own values of entries we changed */
static int s_nsaved, s_cur = CT_NONE;
static void ent_set(Ctx *c, uint8_t *M, const char *path, int win, const char *file) {
    uint32_t e = guest_fst_find(c, M, path);
    if (!e) return;
    uint32_t off, size;
    if (!disc_dyn_set(win, file, &off, &size)) return;
    int i = 0;
    while (i < s_nsaved && s_saved[i].e != e) i++;
    if (i == s_nsaved) {
        if (s_nsaved == ENT_MAX) return;
        s_saved[s_nsaved].e = e, s_saved[s_nsaved].off = ld32(c, M, e + 4), s_saved[s_nsaved].size = ld32(c, M, e + 8);
        s_nsaved++;
    }
    mst(c, M, e + 4, 4, off), mst(c, M, e + 8, 4, size);
}
static void restore(Ctx *c, uint8_t *M) {
    for (int i = 0; i < s_nsaved; i++) mst(c, M, s_saved[i].e + 4, 4, s_saved[i].off), mst(c, M, s_saved[i].e + 8, 4, s_saved[i].size);
    s_nsaved = 0;
}
/* ---- the arc's own names: the game opens <stem>_course.bol etc., the Track Editor keeps the names of the course the
 * track was built on (luigi_course.bol on Bowser's Castle's slot). Like the MKDD Patcher, rename every "<old>_" file
 * (and an "<old>" folder) to the slot's stem, into a copy next to the track (.ct_<stem>.arc), made once. ---- */
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v; }
static uint16_t name_hash(const char *s) {
    uint16_t h = 0;
    while (*s) h = (uint16_t)(h * 3 + (uint8_t)*s++);
    return h;
}
/* the name with "old" at its start swapped for "stem" (only "old" alone or followed by '_' / 'l' for the L folder) */
static void renamed(const char *in, const char *old, const char *stem, char *out, size_t n) {
    size_t ol = strlen(old);
    if (!strncasecmp(in, old, ol) && (in[ol] == '_' || !in[ol] || ((in[ol] == 'l' || in[ol] == 'L') && !in[ol + 1])))
        snprintf(out, n, "%s%s", stem, in + ol);
    else
        snprintf(out, n, "%s", in);
}
/* src renamed to stem (and unpacked) in dst; false: leave src as it is (not an arc, names right and not packed, or no room) */
static bool arc_fix(const char *src, const char *stem, const char *dst) {
    struct stat ss, ds;
    if (stat(src, &ss)) return false;
    /* made before: from a source of this size and date (dst.src). A newer date alone won't do: a track swapped for
     * another version can bring older files */
    char tag[64], was[64] = "", note[280];
    snprintf(tag, sizeof tag, "%lld %lld", (long long)ss.st_size, (long long)ss.st_mtime);
    snprintf(note, sizeof note, "%s.src", dst);
    FILE *nf = fopen(note, "rb");
    if (nf) {
        was[fread(was, 1, sizeof was - 1, nf)] = 0;
        fclose(nf);
    }
    if (!strcmp(was, tag) && !stat(dst, &ds) && ds.st_size > 0x40) return true;
    remove(note);
    FILE *f = fopen(src, "rb");
    if (!f) return false;
    size_t n = (size_t)ss.st_size;
    uint8_t *d = n > 0x40 && n < (64u << 20) ? malloc(n) : NULL;
    bool ok = d && fread(d, 1, n, f) == n;
    fclose(f);
    bool yaz = ok && !memcmp(d, "Yaz0", 4);
    if (yaz) { /* a compressed one: unpack it (the copy is kept unpacked: the game's course load wants a plain RARC) */
        size_t un = be32(d + 4), si = 16, di = 0;
        uint8_t *u = un > 0x40 && un < (64u << 20) ? malloc(un) : NULL;
        while (u && di < un && si < n) {
            uint8_t code = d[si++];
            for (int b = 0; b < 8 && di < un && si < n; b++, code <<= 1) {
                if (code & 0x80) { u[di++] = d[si++]; continue; }
                if (si + 1 >= n) break;
                size_t dist = ((d[si] & 15u) << 8 | d[si + 1]) + 1, cnt = d[si] >> 4;
                si += 2;
                if (!cnt) { if (si >= n) break; cnt = d[si++] + 0x12u; } else cnt += 2;
                if (dist > di) { di = un + 1; break; }
                for (; cnt-- && di < un; di++) u[di] = u[di - dist];
            }
        }
        free(d);
        d = u && di == un ? u : (free(u), NULL);
        n = un;
        ok = d != NULL;
    }
    if (!ok || memcmp(d, "RARC", 4)) { free(d); return false; }
    const uint8_t *I = d + 0x20;
    uint32_t nn = be32(I), no = be32(I + 4) + 0x20, ne = be32(I + 8), eo = be32(I + 12) + 0x20;
    uint32_t ssz = be32(I + 16), so = be32(I + 20) + 0x20, dof = be32(d + 12) + 0x20;
    if (no + nn * 16 > n || eo + ne * 20 > n || so + ssz != dof || dof > n) { free(d); return false; }
    char old[32] = "";
    for (uint32_t i = 0; i < ne && !old[0]; i++) { /* the old stem: the <old>_course.bol file */
        const char *nm = (const char *)d + so + be16(d + eo + i * 20 + 6);
        const char *u = strstr(nm, "_course.bol");
        if (u && !u[11] && (size_t)(u - nm) < sizeof old) snprintf(old, sizeof old, "%.*s", (int)(u - nm), nm);
    }
    if (!old[0] || !strcasecmp(old, stem)) {
        if (!yaz) { free(d); return false; }
        snprintf(old, sizeof old, "%s", stem); /* names right, only unpacked */
    }
    /* the new string table: every node's and entry's name, renamed, offsets fixed */
    size_t cap = ssz + (nn + ne) * 16 + 64, len = 0;
    char *st = calloc(1, cap), nm[128];
    if (!st) { free(d); return false; }
    for (uint32_t i = 0; i < nn + ne; i++) {
        uint8_t *rec = i < nn ? d + no + i * 16 : d + eo + (i - nn) * 20;
        uint32_t off = i < nn ? be32(rec + 4) : be16(rec + 6);
        if (off >= ssz) continue;
        renamed((const char *)d + so + off, old, stem, nm, sizeof nm);
        size_t l = strlen(nm) + 1, at = 0;
        while (at < len && strcmp(st + at, nm)) at += strlen(st + at) + 1; /* shared names stay shared */
        if (at >= len) {
            if (len + l > cap) break;
            memcpy(st + len, nm, l), at = len, len += l;
        }
        if (i < nn) put32(rec + 4, (uint32_t)at), put16(rec + 8, name_hash(nm));
        else if (at < 0x10000) put16(rec + 6, (uint16_t)at), put16(rec + 2, name_hash(nm));
    }
    size_t nsz = (len + 31) & ~(size_t)31, tail = n - dof;
    put32(d + 0x20 + 16, (uint32_t)nsz);
    put32(d + 12, (uint32_t)(so + nsz - 0x20));
    put32(d + 4, (uint32_t)(so + nsz + tail));
    f = fopen(dst, "wb");
    ok = f && fwrite(d, 1, so, f) == so && fwrite(st, 1, nsz, f) == nsz && fwrite(d + dof, 1, tail, f) == tail;
    if (f) fclose(f);
    if (!ok) remove(dst);
    else {
        rt_log("tracks: %s: %s%s_* names as %s_* (%s)", src, yaz ? "unpacked, " : "", old, stem, dst);
        if ((nf = fopen(note, "wb"))) fputs(tag, nf), fclose(nf);
    }
    free(st), free(d);
    return ok;
}
/* the arc to play: the renamed copy if the names need it */
static void arc_for(const CTrack *t, const char *src, bool mp, char *out, size_t n) {
    char stem[16], dst[260];
    snprintf(stem, sizeof stem, "%s", CT_SLOTS[t->slot].arc);
    for (char *s = stem; *s; s++) *s = (char)tolower((unsigned char)*s);
    snprintf(dst, sizeof dst, "%s/.ct_%s%s.arc", t->dir, stem, mp ? "L" : "");
    snprintf(out, n, "%s", arc_fix(src, stem, dst) ? dst : src);
}

/* ---- the course intro's picture. The game's CourseName file is a 208 x 104 RGB5A3 picture, and the intro only
 * draws plain formats: a palette one (C4/C8, common in downloads) comes out as noise. So any other picture is
 * rewritten as the game's own kind, fitted into 208 x 104 with its shape kept, next to the track. ---- */
#define PIC_W 208
#define PIC_H 104
uint8_t *decode_bti(const uint8_t *h, size_t avail, int *w, int *ht); /* switch/charpack_art.c: to RGBA, malloc'd */
static uint8_t s_canvas[PIC_W * PIC_H * 4]; /* RGBA (the loading thread only) */
/* s_canvas as the game's kind in dst. A file that has it already is not written again: the disc window may still
 * hold it open, and the SD card won't open such a file for writing */
static bool pic_save(const char *dst) {
    static uint8_t out[0x20 + PIC_W * PIC_H * 2], old[sizeof out];
    memset(out, 0, sizeof out);
    out[0] = 5, out[1] = 2, put16(out + 2, PIC_W), put16(out + 4, PIC_H);
    out[0x14] = out[0x15] = 1, out[0x18] = 1, put32(out + 0x1C, 0x20);
    for (int y = 0; y < PIC_H; y++)
        for (int x = 0; x < PIC_W; x++) {
            const uint8_t *p = s_canvas + (size_t)(y * PIC_W + x) * 4;
            unsigned r = p[0], g = p[1], b = p[2], al = p[3];
            uint16_t v = al >= 0xE0 ? (uint16_t)(0x8000 | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3)
                                    : (uint16_t)((al >> 5) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | b >> 4);
            put16(out + 0x20 + ((y / 4 * (PIC_W / 4) + x / 4) * 16 + y % 4 * 4 + x % 4) * 2, v); /* 4 x 4 tiles */
        }
    FILE *f = fopen(dst, "rb");
    if (f) {
        bool same = fread(old, 1, sizeof old, f) == sizeof old && !memcmp(old, out, sizeof out);
        fclose(f);
        if (same) return true;
    }
    f = fopen(dst, "wb");
    bool ok = f && fwrite(out, 1, sizeof out, f) == sizeof out;
    if (f) fclose(f);
    if (!ok) remove(dst);
    return ok;
}
/* src as the game's kind in dst; false: src is that already, or can't be read (leave it as it is) */
static bool pic_fix(const char *src, const char *dst) {
    FILE *f = fopen(src, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = len >= 0x20 && len < (1 << 20) ? malloc((size_t)len) : NULL;
    bool ok = d && fread(d, 1, (size_t)len, f) == (size_t)len;
    fclose(f);
    int w = 0, h = 0;
    uint8_t *in = ok && !(d[0] == 5 && be16(d + 2) == PIC_W && be16(d + 4) == PIC_H) ? decode_bti(d, (size_t)len, &w, &h) : NULL;
    free(d);
    if (!in) return false;
    int ow = PIC_W, oh = h * PIC_W / w; /* the size inside 208 x 104, centred */
    if (oh > PIC_H) oh = PIC_H, ow = w * PIC_H / h;
    if (ow < 1) ow = 1;
    if (oh < 1) oh = 1;
    int x0 = (PIC_W - ow) / 2, y0 = (PIC_H - oh) / 2;
    memset(s_canvas, 0, sizeof s_canvas);
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++) { /* the average of the source pixels this one covers, colours by their alpha */
            int sx0 = x * w / ow, sx1 = (x + 1) * w / ow, sy0 = y * h / oh, sy1 = (y + 1) * h / oh;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sy1 <= sy0) sy1 = sy0 + 1;
            uint32_t r = 0, g = 0, b = 0, al = 0, n = 0;
            for (int sy = sy0; sy < sy1; sy++)
                for (int sx = sx0; sx < sx1; sx++, n++) {
                    const uint8_t *p = in + (size_t)(sy * w + sx) * 4;
                    r += p[0] * p[3], g += p[1] * p[3], b += p[2] * p[3], al += p[3];
                }
            if (al) r /= al, g /= al, b /= al;
            uint8_t *o = s_canvas + (size_t)((y0 + y) * PIC_W + x0 + x) * 4;
            o[0] = (uint8_t)r, o[1] = (uint8_t)g, o[2] = (uint8_t)b, o[3] = (uint8_t)(al / n);
        }
    free(in);
    return pic_save(dst);
}

/* ---- a track with no picture of its own gets its name in the game's letters (else the intro shows the slot's
 * course by name). Sizes in the letters' 32 px cells ---- */
#define GAP 1.0f     /* between letters */
#define SPACE 12.0f  /* a word space */
#define LINE_H 28.0f /* from line to line */
static float text_w(const char *s, const char *end) {
    float w = 0, uv[4], x0, x1;
    for (; s < end; s++) w += *s == ' ' || !uifont_glyph(*s, uv, &x0, &x1) ? SPACE : x1 - x0 + GAP;
    return w;
}
/* name's words on lines no wider than max (a longer word has its own): how many, their ends in end[] */
static int wrap(const char *name, float max, const char **end, int most) {
    int n = 0;
    for (const char *s = name; *s;) {
        const char *e = s + strcspn(s, " ");
        while (*e) {
            const char *next = e + 1 + strcspn(e + 1, " ");
            if (text_w(s, next) > max) break;
            e = next;
        }
        if (n == most) return most + 1;
        end[n++] = e;
        s = *e ? e + 1 : e;
    }
    return n;
}
static bool name_pic(const char *name, const char *dst) {
    int aw, ah;
    const uint8_t *atlas = uifont_atlas(&aw, &ah);
    if (!atlas || !name[0]) return false;
    /* one to three lines, whichever gives the largest letters */
    const char *end[3], *best_end[3];
    float best = 0;
    int lines = 0;
    for (int want = 1; want <= 3; want++) {
        float max = 16;
        int n;
        while ((n = wrap(name, max, end, 3)) > want && max < 2000) max += 4;
        if (n > want || !n) continue;
        float widest = 0;
        const char *s = name;
        for (int i = 0; i < n; i++) {
            float w = text_w(s, end[i]);
            if (w > widest) widest = w;
            s = end[i] + 1;
        }
        float k = (PIC_W - 4) / widest;
        if (k * n * LINE_H > PIC_H - 4) k = (PIC_H - 4) / (n * LINE_H);
        if (k > 1.25f) k = 1.25f;
        if (k > best * 1.02f) best = k, lines = n, memcpy(best_end, end, sizeof end);
    }
    if (!lines) return false;
    memset(s_canvas, 0, sizeof s_canvas);
    const char *s = name;
    for (int i = 0; i < lines; i++) {
        float pen = (PIC_W - text_w(s, best_end[i]) * best) / 2;
        float top = (PIC_H - lines * LINE_H * best) / 2 + i * LINE_H * best - (32 - LINE_H) / 2 * best;
        for (; s < best_end[i]; s++) {
            float uv[4], x0, x1;
            if (*s == ' ' || !uifont_glyph(*s, uv, &x0, &x1)) { pen += SPACE * best; continue; }
            int u = (int)(uv[0] * aw + 0.5f), v = (int)(uv[1] * ah + 0.5f);
            for (int y = (int)top; y < (int)(top + 32 * best) + 1; y++)
                for (int x = (int)pen; x < (int)(pen + (x1 - x0) * best) + 1; x++) {
                    if (x < 0 || y < 0 || x >= PIC_W || y >= PIC_H) continue;
                    unsigned in = 0, al = 0;
                    for (int q = 0; q < 4; q++) { /* 2 x 2 samples of the letter */
                        float gx = x0 + (x + 0.25f + 0.5f * (q & 1) - pen) / best, gy = (y + 0.25f + 0.5f * (q >> 1) - top) / best;
                        if (gx < x0 || gx >= x1 || gy < 0 || gy >= 32) continue;
                        const uint8_t *t = atlas + 2 * ((size_t)(v + (int)gy) * aw + u + (int)gx);
                        in += t[0] * t[1], al += t[1];
                    }
                    uint8_t *o = s_canvas + (size_t)(y * PIC_W + x) * 4;
                    if (!al || al / 4 <= o[3]) continue;
                    float f = (y - top) / (32 * best); /* yellow to orange, the outline left dark */
                    f = f < 0 ? 0 : f > 1 ? 1 : f;
                    in /= al;
                    o[0] = (uint8_t)in, o[1] = (uint8_t)(in * (240 - 110 * f) / 255), o[2] = (uint8_t)(in * (90 - 70 * f) / 255);
                    o[3] = (uint8_t)(al / 4);
                }
            pen += (x1 - x0 + GAP) * best;
        }
        if (*s == ' ') s++;
    }
    return pic_save(dst);
}

/* track i (a custom one) on its slot's files; CT_NONE: the game's own back */
static void apply(Ctx *c, uint8_t *M, int i) {
    if (i == s_cur) return;
    restore(c, M);
    s_cur = CT_NONE;
    if (i < 0 || i >= s_n || !disc_overlay_dyn()) return;
    const CTrack *t = &s_t[i];
    const CtSlot *sl = &CT_SLOTS[t->slot];
    char a[96], f[260], g[260], h[260];
    find_ci(t->dir, "track.arc", h, sizeof h);
    arc_for(t, h, false, f, sizeof f);
    if (t->mp && find_ci(t->dir, "track_mp.arc", h, sizeof h)) arc_for(t, h, true, g, sizeof g);
    else snprintf(g, sizeof g, "%s", f);
    for (int two = 0; two < (t->slot == 0 ? 2 : 1); two++) { /* Luigi Circuit's 50cc copy, Luigi2 */
        snprintf(a, sizeof a, "Course/%s%s.arc", sl->arc, two ? "2" : ""), ent_set(c, M, a, 0, f);
        snprintf(a, sizeof a, "Course/%s%sL.arc", sl->arc, two ? "2" : ""), ent_set(c, M, a, 1, g);
    }
    /* the course intro's picture: track_big_logo.bti, or for a track without one track_name.bti (the menus'
     * 256 x 32 strip), the language's, else English's; without any, the name lettered */
    static const char *const PIC[2] = {"track_big_logo.bti", "track_name.bti"};
    for (int l = 0; l < 6; l++) {
        char d[240];
        bool got = false;
        for (int p = 0; p < 2 && !got; p++) {
            snprintf(d, sizeof d, "%s/course_images/%s", t->dir, LANGS[l]);
            got = find_ci(d, PIC[p], g, sizeof g);
            if (!got) snprintf(d, sizeof d, "%s/course_images/English", t->dir), got = find_ci(d, PIC[p], g, sizeof g);
        }
        snprintf(a, sizeof a, "CourseName/%s/%s_name.bti", LANGS[l], sl->arc);
        snprintf(h, sizeof h, "%s/.ct_name%d.bti", t->dir, l);
        if (got) ent_set(c, M, a, 2 + l, pic_fix(g, h) ? h : g);
        else if (name_pic(t->name, h)) ent_set(c, M, a, 2 + l, h);
    }
    if (t->lap && find_ci(t->dir, "lap_music_normal.ast", g, sizeof g))
        snprintf(a, sizeof a, "AudioRes/Stream/COURSE_%s_0.x.32.c4.ast", sl->music), ent_set(c, M, a, 8, g);
    if (t->fast && find_ci(t->dir, "lap_music_fast.ast", g, sizeof g))
        snprintf(a, sizeof a, "AudioRes/Stream/FINALLAP_%s_0.x.32.c4.ast", sl->music), ent_set(c, M, a, 9, g);
    s_cur = i;
    rt_log("tracks: %s (%s) on %s's slot, %d files", t->name, t->key, sl->name, s_nsaved);
}
bool ct_map(float box[4], int *orient) {
    if (s_cur < 0 || s_cur >= s_n || !s_t[s_cur].map) return false;
    memcpy(box, s_t[s_cur].box, sizeof s_t[s_cur].box);
    *orient = s_t[s_cur].orient;
    return true;
}
/* also while CUSTOM's SINGLE COURSE is decided and its course not picked yet (the race may be set up first) */
bool ct_single_on(void) { return !g_lan_play && ((g_ct_mode == 1 && g_ct_single != CT_NONE) || (g_ct_row && g_cp.kind == 1)); }

/* the course a load of course ID id plays (a code), CT_NONE: the game's own */
static int plan(Ctx *c, uint8_t *M, uint32_t id) {
    const char *t = getenv("MKDD_CT_TEST"); /* tests: a track's folder (or its index) for every race load, the attract demo's too */
    if (t && *t) {
        int k = code_of(t);
        return k != CT_NONE ? k : atoi(t) < s_n ? atoi(t) : CT_NONE;
    }
    if (g_lan_play || !g_ct_mode) return CT_NONE;
    bool race = false;
    for (int i = 0; i < CT_SLOTS_N; i++) race |= CT_SLOTS[i].id == id;
    if (!race) return CT_NONE; /* the award, the ending, battle arenas */
    uint32_t mode = ld32(c, M, RACE_INFO + 8), players = ld16(c, M, RACE_INFO + 0x1e);
    if (!players) return CT_NONE; /* the attract demo */
    if (g_ct_mode == 1) return mode >= 1 && mode <= 3 ? g_ct_single : CT_NONE; /* a one-race Grand Prix (the SINGLE RACE row), Time Trial or Versus */
    if (g_ct_mode == 2 && mode == 2 && g_ct_cup >= 0 && g_ct_cup < g_ct_ncups) {
        int st = (int16_t)ld16(c, M, RACE_INFO + 0x26), nx = (int)ld32(c, M, 0x803B0F34u + 0x94);
        rt_log("tracks: cup race: stage %d, next-race counter %d", st, nx);
        /* the game's own next-race counter (SequenceInfo +0x94) is the cup's course: the stage (RaceInfo +0x26) is reset to 0 by the
         * course page the "next race" goes through, so it always replayed the first course */
        return g_ct_cups[g_ct_cup].e[(nx >= 0 && nx < 4 ? nx : st) & 3];
    }
    return CT_NONE;
}
/* ---- the course heap: ResMgr keeps a course in a 0x280000-byte JKRSolidHeap (mscCourceHeapSize: the course archive,
 * its name picture and staff ghost). A bigger archive doesn't load: the game calls through a null pointer (a 5.8 MB
 * converted Wii track: audio screech, black screen). A track whose archive doesn't fit gets a JKRExpHeap of
 * BIG_COURSE_HEAP above the game's 24 MiB (charpack_reserve), made the first time one is played and ResMgr's course
 * heap from then on (loadCourseData frees the heap it finds before each load; the stock heap is simply left idle).
 * A track too big for that one is not played: its slot's own course is. ---- */
#define COURSE_HEAP_R13 0x56F4u       /* ResMgr::mspCourseHeap: r13 - this (GM4E: loadCourseData's freeAll at 0x801CEC9C) */
#define STOCK_COURSE_FIT 0x25B000u    /* the largest archive known to race in the stock heap (tools/wiitrack.py ARC_LIMIT) */
#define BIG_COURSE_HEAP (6u << 20)
#define BIG_COURSE_FIT (BIG_COURSE_HEAP - 0x40000u) /* (room for the name picture, the ghost and the heap's own blocks) */
uint32_t charpack_reserve(uint32_t n); /* charpack.c */
uint32_t sel_call(Ctx *c, uint32_t fn, uint32_t a, uint32_t b, uint32_t c3, uint32_t d, uint32_t e); /* drivers.c */
static uint32_t s_big_heap;
/* what an archive takes in the heap: a compressed one (Yaz0) is played unpacked (arc_fix) */
static uint32_t arc_size(const char *p) {
    struct stat st;
    if (stat(p, &st)) return 0;
    uint8_t h[8];
    FILE *f = fopen(p, "rb");
    bool yaz = f && fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "Yaz0", 4);
    if (f) fclose(f);
    return yaz ? be32(h + 4) : (uint32_t)st.st_size;
}
static bool course_fits(Ctx *c, uint8_t *M, int code) {
    const CTrack *t = &s_t[code];
    char p[260];
    uint32_t need = 0, n;
    if (find_ci(t->dir, "track.arc", p, sizeof p) && (n = arc_size(p)) > need) need = n;
    if (t->mp && find_ci(t->dir, "track_mp.arc", p, sizeof p) && (n = arc_size(p)) > need) need = n;
    if (need <= (s_big_heap ? BIG_COURSE_FIT : STOCK_COURSE_FIT)) return true;
    if (need > BIG_COURSE_FIT) {
        rt_log("tracks: %s's course archive is %u KiB, more than the %u KiB a course can have: its slot's course plays", t->name, need >> 10, BIG_COURSE_FIT >> 10);
        return false;
    }
    uint32_t r13 = (uint32_t)RD(c, REG_R13, 4), slot = r13 - COURSE_HEAP_R13;
    uint32_t root = ld32(c, M, r13 - 0x67b0), mem = charpack_reserve(BIG_COURSE_HEAP);
    uint32_t h = mem && IS_RAM(root) ? sel_call(c, 0x8001287Cu, mem, BIG_COURSE_HEAP, root, 0, 0) : 0; /* JKRExpHeap::create */
    if (!h || !IS_RAM(h)) {
        rt_log("tracks: no memory for a bigger course heap (%s needs %u KiB): its slot's course plays", t->name, need >> 10);
        return false;
    }
    uint32_t old = ld32(c, M, slot);
    s_big_heap = h;
    mst(c, M, slot, 4, h);
    rt_log("tracks: %s's course archive is %u KiB: course heap now %#x (%u KiB at %#x, was %#x)", t->name, need >> 10, h, BIG_COURSE_HEAP >> 10, mem, old);
    return true;
}

uint64_t i_loadCourseData__6ResMgrF9ECourseIDQ26ResMgr11CourseOrder(Ctx *c, uint8_t *M, ARGS) {
    UNUSED_ARGS;
    uint32_t id = (uint32_t)a0;
    if (g_onl_battle >= 0 && id >= 0x34 && id <= 0x3b && id != ONL_ARENA_ID[g_onl_battle % ONL_ARENAS]) { /* an online battle: the lobby's arena */
        rt_log("tracks: online battle: arena 0x%x asked, loading 0x%x", (unsigned)id, ONL_ARENA_ID[g_onl_battle % ONL_ARENAS]);
        id = ONL_ARENA_ID[g_onl_battle % ONL_ARENAS];
        ctx_set_gpr(c, 3, id);
    }
    int code = plan(c, M, id);
    if (code >= 0 && code < s_n && !course_fits(c, M, code)) code = CT_NONE; /* (the course asked for) */
    if (code >= 0 && code < s_n) {
        ctx_set_gpr(c, 3, CT_SLOTS[s_t[code].slot].id);
        apply(c, M, code);
    } else {
        if (CT_IS_STOCK(code)) ctx_set_gpr(c, 3, CT_SLOTS[CT_STOCK_SLOT(code)].id);
        apply(c, M, CT_NONE);
    }
    if (code != CT_NONE) rt_log("tracks: course 0x%x asked (mode %u, stage %d): playing %s on 0x%x", (unsigned)id, (unsigned)ld32(c, M, RACE_INFO + 8),
                                (int16_t)ld16(c, M, RACE_INFO + 0x26), ct_name(code), (unsigned)ctx_gpr(c, 3));
    /* FULL DETAIL (rt.h g_split_objects): the course select asks for order 1 with 2 or more screens
     * (gRaceInfo +0x22 >= 2), and ResMgr::loadCourseTask then loads Course/<name>L.arc, the
     * lower-detail copy (Dino Dino Jungle's has no cave crystals), instead of <name>.arc (order 2). */
    if (g_split_objects && (uint32_t)a1 == 1) {
        rt_log("split objects: course %#x, the full-detail archive instead of the split screen's L copy", (unsigned)ctx_gpr(c, 3));
        ctx_set_gpr(c, 4, 2);
    }
    ctx_call_orig(c, g_native_addr[NAT_loadCourseData__6ResMgrF9ECourseIDQ26ResMgr11CourseOrder]);
    return 0;
}

