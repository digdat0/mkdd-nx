/* Custom race tracks (mods/tracks), SINGLE COURSE and custom cups (the mode page's CUSTOM row: ctpick.c, drawn by menu.c).
 *
 * A track is a folder holding the MKDD Track Editor's files (any depth under mods/tracks, as a download
 * unpacks): trackinfo.ini (trackname, replaces = the course whose slot it is built for, replaces_music,
 * author), track.arc (its course archive, files named for that slot), track_mp.arc (the 3-4 player copy),
 * lap_music_normal.ast / lap_music_fast.ast, course_images/<Language>/track_name.bti, minimap.json.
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
#include "plat.h"
#include "rt.h"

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
    uint8_t slot, music;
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
static void add_track(const char *dir, const char *ini) {
    char name[64] = "", rep[64] = "", mus[64] = "", au[48] = "", p[260];
    ini_val(ini, "trackname", name, sizeof name);
    ini_val(ini, "replaces", rep, sizeof rep);
    ini_val(ini, "replaces_music", mus, sizeof mus);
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
    int ms = mus[0] ? slot_of(mus) : -1;
    t->music = (uint8_t)(ms >= 0 ? ms : slot);
    t->mp = find_ci(dir, "track_mp.arc", p, sizeof p);
    t->lap = find_ci(dir, "lap_music_normal.ast", p, sizeof p);
    t->fast = find_ci(dir, "lap_music_fast.ast", p, sizeof p);
    if (find_ci(dir, "minimap.json", p, sizeof p)) {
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
    char ini[260], arc[260];
    if (find_ci(dir, "trackinfo.ini", ini, sizeof ini) && find_ci(dir, "track.arc", arc, sizeof arc)) {
        add_track(dir, ini);
        return;
    }
    if (depth >= 5) return;
    DIR *d = opendir(dir);
    if (!d) return;
    char **subs = NULL;
    int ns = 0, cs = 0;
    for (struct dirent *e; (e = readdir(d));) {
        if (e->d_name[0] == '.') continue;
        char p[260];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) || !S_ISDIR(st.st_mode)) continue;
        if (ns == cs) {
            char **n = realloc(subs, (size_t)(cs = cs ? cs * 2 : 16) * sizeof *n);
            if (!n) break;
            subs = n;
        }
        if (!(subs[ns] = strdup(p))) break;
        ns++;
    }
    closedir(d);
    for (int i = 0; i < ns; i++) scan(subs[i], depth + 1), free(subs[i]);
    free(subs);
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
    if (!stat(dst, &ds) && ds.st_mtime >= ss.st_mtime && ds.st_size > 0x40) return true; /* made before */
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
    else rt_log("tracks: %s: %s%s_* names as %s_* (%s)", src, yaz ? "unpacked, " : "", old, stem, dst);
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

/* track i (a custom one) on its slot's files; CT_NONE: the game's own back */
static void apply(Ctx *c, uint8_t *M, int i) {
    if (i == s_cur) return;
    restore(c, M);
    s_cur = CT_NONE;
    if (i < 0 || i >= s_n || !disc_overlay_dyn()) return;
    const CTrack *t = &s_t[i];
    const CtSlot *sl = &CT_SLOTS[t->slot], *ms = &CT_SLOTS[t->music];
    char a[96], f[260], g[260], h[260];
    find_ci(t->dir, "track.arc", h, sizeof h);
    arc_for(t, h, false, f, sizeof f);
    if (t->mp && find_ci(t->dir, "track_mp.arc", h, sizeof h)) arc_for(t, h, true, g, sizeof g);
    else snprintf(g, sizeof g, "%s", f);
    for (int two = 0; two < (t->slot == 0 ? 2 : 1); two++) { /* Luigi Circuit's 50cc copy, Luigi2 */
        snprintf(a, sizeof a, "Course/%s%s.arc", sl->arc, two ? "2" : ""), ent_set(c, M, a, 0, f);
        snprintf(a, sizeof a, "Course/%s%sL.arc", sl->arc, two ? "2" : ""), ent_set(c, M, a, 1, g);
    }
    for (int l = 0; l < 6; l++) { /* the course intro's name: the language's, else English's */
        char d[240];
        snprintf(d, sizeof d, "%s/course_images/%s", t->dir, LANGS[l]);
        bool got = find_ci(d, "track_name.bti", g, sizeof g);
        if (!got) snprintf(d, sizeof d, "%s/course_images/English", t->dir), got = find_ci(d, "track_name.bti", g, sizeof g);
        if (!got) continue;
        snprintf(a, sizeof a, "CourseName/%s/%s_name.bti", LANGS[l], sl->arc);
        ent_set(c, M, a, 2 + l, g);
    }
    if (t->lap && find_ci(t->dir, "lap_music_normal.ast", g, sizeof g))
        snprintf(a, sizeof a, "AudioRes/Stream/COURSE_%s_0.x.32.c4.ast", ms->music), ent_set(c, M, a, 8, g);
    if (t->fast && find_ci(t->dir, "lap_music_fast.ast", g, sizeof g))
        snprintf(a, sizeof a, "AudioRes/Stream/FINALLAP_%s_0.x.32.c4.ast", ms->music), ent_set(c, M, a, 9, g);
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
        int st = (int16_t)ld16(c, M, RACE_INFO + 0x26);
        return g_ct_cups[g_ct_cup].e[st & 3];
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
static bool course_fits(Ctx *c, uint8_t *M, int code) {
    const CTrack *t = &s_t[code];
    char p[260];
    struct stat st;
    uint32_t need = 0;
    if (find_ci(t->dir, "track.arc", p, sizeof p) && !stat(p, &st) && (uint32_t)st.st_size > need) need = (uint32_t)st.st_size;
    if (t->mp && find_ci(t->dir, "track_mp.arc", p, sizeof p) && !stat(p, &st) && (uint32_t)st.st_size > need) need = (uint32_t)st.st_size;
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

