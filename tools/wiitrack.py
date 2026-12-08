#!/usr/bin/env python3
"""Mario Kart Wii custom track (.szs) -> MKDD-NX custom track folder (mods/tracks/<name>/).

Community tracks (e.g. the mkwiiki.org custom track lists) are made with open-source editors; this tool converts
the user's own downloaded copy, nothing is shipped. What converts:
  - lap music: .brstm (DSP ADPCM or PCM) -> lap_music_normal/fast.ast (PCM16, loop kept)
  - collision: course.kcl -> <slot>_course.bco
  - track data: course.kmp -> <slot>_course.bol (checkpoints, CPU route, start, respawns, item boxes)
  - model: course_model.brres / vrcorn_model.brres -> .bmd (via wiichar's BRRES reader and BMD writer)
Wii-only objects, effects and post effects are dropped.

usage: py -3 tools/wiitrack.py music <in.brstm> <out.ast>
       py -3 tools/wiitrack.py track <in.szs> <out dir> <MKDD iso> <MKDD Track Editor src dir> <track name> [author]
(the Track Editor's lib/ writes the BOL and the archive; MKDD_TrickTracks/tools/bcolib.py beside it the BCO)
"""
import math
import re
import struct
import sys


# ---- music: BRSTM -> AST ----

def _dsp_decode(data, coefs, hist, nsamples, out):
    """DSP ADPCM: 8-byte frames (header + 14 samples). hist [h1, h2] carries across calls."""
    h1, h2 = hist
    i = 0
    n = 0
    while n < nsamples:
        ps = data[i]
        c1, c2 = coefs[(ps >> 4) * 2], coefs[(ps >> 4) * 2 + 1]
        sc = 1 << (ps & 15)
        for k in range(14):
            if n >= nsamples:
                break
            b = data[i + 1 + (k >> 1)]
            nib = (b >> 4) if not (k & 1) else (b & 15)
            if nib >= 8:
                nib -= 16
            s = ((nib * sc) << 11) + 1024 + c1 * h1 + c2 * h2 >> 11
            s = -32768 if s < -32768 else 32767 if s > 32767 else s
            out.append(s)
            h2, h1 = h1, s
            n += 1
        i += 8
    hist[0], hist[1] = h1, h2


def brstm_read(b):
    """-> (rate, loop_start or None, [channel sample lists]); first two channels (track 0) only."""
    assert b[:4] == b"RSTM", "not a BRSTM"
    head = struct.unpack_from(">I", b, 0x10)[0]
    data = struct.unpack_from(">I", b, 0x20)[0]
    assert b[head:head + 4] == b"HEAD"
    base = head + 8
    r1, r3 = struct.unpack_from(">I", b, base + 4)[0], struct.unpack_from(">I", b, base + 0x14)[0]
    p = base + r1
    codec, loop, nch = b[p], b[p + 1], b[p + 2]
    rate = struct.unpack_from(">H", b, p + 4)[0]
    loop_start, total = struct.unpack_from(">II", b, p + 8)
    nblocks, bsize, bsamp, fsize, fsamp, fpad = struct.unpack_from(">IIIIII", b, p + 0x14)
    coefs = []
    q = base + r3
    for c in range(nch):
        ci = base + struct.unpack_from(">I", b, q + 4 + c * 8 + 4)[0]
        ai = base + struct.unpack_from(">I", b, ci + 4)[0]
        coefs.append(struct.unpack_from(">16h", b, ai))
    assert b[data:data + 4] == b"DATA"
    d0 = data + 8 + struct.unpack_from(">I", b, data + 8)[0]
    use = min(nch, 2)
    chans = [[] for _ in range(use)]
    hist = [[0, 0] for _ in range(use)]
    o = d0
    for blk in range(nblocks):
        last = blk == nblocks - 1
        sz, ns = (fpad, fsamp) if last else (bsize, bsamp)
        for c in range(nch):
            if c < use:
                chunk = b[o:o + sz]
                if codec == 2:
                    _dsp_decode(chunk, coefs[c], hist[c], ns, chans[c])
                elif codec == 1:
                    chans[c].extend(struct.unpack_from(">%dh" % ns, chunk))
                else:
                    chans[c].extend((x - 256 if x > 127 else x) << 8 for x in chunk[:ns])
            o += sz
    if use == 1:
        chans.append(chans[0])
    for c in chans:
        del c[total:]
    return rate, (loop_start if loop else None), chans


AST_BLOCK = 0x2760  # bytes per channel per block, as the game's own streams


def ast_write(rate, loop_start, chans):
    n = len(chans[0])
    per = AST_BLOCK // 2
    body = bytearray()
    for s in range(0, n, per):
        cnt = min(per, n - s)
        size = (cnt * 2 + 31) & ~31
        body += b"BLCK" + struct.pack(">I", size) + bytes(0x18)
        for c in chans:
            seg = struct.pack(">%dh" % cnt, *c[s:s + cnt])
            body += seg + bytes(size - len(seg))
    hdr = b"STRM" + struct.pack(">IHHHHIIII", len(body), 1, 16, 2, 0xffff if loop_start is not None else 0,
                                rate, n, loop_start or 0, n)
    hdr += struct.pack(">I", AST_BLOCK) + bytes(4) + b"\x7f" + bytes(0x40 - len(hdr) - 9)
    assert len(hdr) == 0x40
    return bytes(hdr) + bytes(body)


def music(src, dst):
    rate, loop, chans = brstm_read(open(src, "rb").read())
    open(dst, "wb").write(ast_write(rate, loop, chans))
    print("music: %s -> %s (%d Hz, %d samples, loop %s)" % (src, dst, rate, len(chans[0]), loop))


# ---- course.kcl (collision) ----

def _sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def _add(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def _mul(a, s): return (a[0] * s, a[1] * s, a[2] * s)
def _dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def _cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def kcl_read(b):
    """-> [(v1, v2, v3, flag)]: KCL prisms back to triangles (flag low 5 bits: the surface type)"""
    po, no, to, oo = struct.unpack_from(">IIII", b, 0)
    pos = lambda i: struct.unpack_from(">fff", b, po + i * 12)
    nrm = lambda i: struct.unpack_from(">fff", b, no + i * 12)
    out = []
    for o in range(to + 0x10, oo, 0x10):
        ln, pi, fi, ai, bi, ci, fl = struct.unpack_from(">fHHHHHH", b, o)
        try:
            a, fn, na, nb, nc = pos(pi), nrm(fi), nrm(ai), nrm(bi), nrm(ci)
        except struct.error:
            continue
        ca, cb = _cross(na, fn), _cross(nb, fn)
        da, db = _dot(ca, nc), _dot(cb, nc)
        if abs(da) < 1e-9 or abs(db) < 1e-9:
            continue
        out.append((a, _add(a, _mul(cb, ln / db)), _add(a, _mul(ca, ln / da)), fl))
    return out


# ---- course.kmp (track data) ----

KMP_SIZES = {"KTPT": 0x1c, "ENPT": 0x14, "ENPH": 0x10, "ITPT": 0x14, "ITPH": 0x10, "CKPT": 0x14, "CKPH": 0x10,
             "GOBJ": 0x3c, "POTI": 0, "AREA": 0x30, "CAME": 0x48, "JGPT": 0x1c, "CNPT": 0x1c, "MSPT": 0x1c, "STGI": 0x0c}


def kmp_read(b):
    """-> {section: [raw entry bytes]}; POTI as [(settings, [(pos, (s1, s2))])]"""
    assert b[:4] == b"RKMD", "not a KMP"
    n, hl = struct.unpack_from(">HH", b, 8)
    out = {}
    for i in range(n):
        o = struct.unpack_from(">I", b, 0x10 + i * 4)[0] + hl
        tag, cnt = b[o:o + 4].decode(), struct.unpack_from(">H", b, o + 4)[0]
        p = o + 8
        if tag == "POTI":
            routes = []
            for _ in range(cnt):
                np_, s1, s2 = struct.unpack_from(">HBB", b, p)
                p += 4
                pts = []
                for _ in range(np_):
                    pts.append((struct.unpack_from(">fff", b, p), struct.unpack_from(">HH", b, p + 12)))
                    p += 16
                routes.append(((s1, s2), pts))
            out[tag] = routes
        else:
            sz = KMP_SIZES[tag]
            out[tag] = [b[p + k * sz:p + (k + 1) * sz] for k in range(cnt)]
    return out


def kmp_paths(ent, ph):
    """points (ENPT/ITPT/CKPT entries) + their group entries -> [(points, prev groups, next groups)]"""
    out = []
    for g in ph:
        st, ln = g[0], g[1]
        prev = [x for x in g[2:8] if x != 0xff]
        nxt = [x for x in g[8:14] if x != 0xff]
        out.append((ent[st:st + ln], prev, nxt))
    return out


# ---- collision: KCL triangles -> BCO ----

# KCL surface (flag & 0x1f) -> BCO type: road 0x01xx (00 plain, 01 dirt), off-road 0x0000 / weak 0x0c00 / heavy 0x1300,
# ice 0x0400, boost 0x0800, 'ramp' a jump ramp (0x07NN throws the kart to respawn point NN: KCL's boost ramp and
# jump pad), 'cannon' KCL's cannon trigger (its floor becomes 0x09NN, a shot to respawn point NN), wall 0x0200 (KCL's
# invisible walls left out: Mario Kart Wii's walls stop a kart from the front only, MKDD's from both sides, and the
# invisible ones are often passed from behind: karts flying off a jump stopped dead in the air), 'dead' a fall (0x0aNN: Lakitu brings the kart to respawn point NN), None not solid
KCL_TYPE = {0x00: 0x0100, 0x01: 0x0101, 0x02: 0x0c00, 0x03: 0x0000, 0x04: 0x1300, 0x05: 0x0101, 0x06: 0x0800,
            0x07: "ramp", 0x08: "ramp", 0x09: 0x0100, 0x0a: "dead", 0x0b: 0x0100, 0x0c: 0x0200, 0x0d: None,
            0x0e: None, 0x0f: 0x0200, 0x10: "dead", 0x11: "cannon", 0x12: None, 0x13: 0x0100, 0x14: 0x0200,
            0x15: 0x0100, 0x16: 0x0100, 0x17: 0x0100, 0x18: None, 0x19: 0x0200, 0x1a: None, 0x1b: None,
            0x1c: None, 0x1d: 0x0100, 0x1e: 0x0200, 0x1f: None}
# the BCO's surface table (attribute, index, material, two particle words): Luigi Circuit's, plus the kinds it lacks
BCO_MATS = [(0, 0, 1, 4293161020, 4293160990), (1, 0, 0, 60, 30), (1, 1, 3, 0, 0), (2, 0, 8, 0, 0), (4, 0, 6, 0, 0),
            (7, 12, 255, 0, 0), (8, 0, 255, 0, 0), (12, 0, 1, 4293161020, 4293160990), (19, 0, 1, 0, 0)]


def bco_flag(p):
    """the triangle's corner order byte: which corner has the least / most X and Z (learnt from the stock files)"""
    xs, zs = [v[0] for v in p], [v[2] for v in p]
    return xs.index(min(xs)) | zs.index(min(zs)) << 2 | xs.index(max(xs)) << 4 | zs.index(max(zs)) << 6


class Floor:
    """the driveable triangles in 2000-unit cells: height under (x, z) nearest a hint"""
    CELL = 2000.0

    def __init__(self, tris):
        self.cells = {}
        for a, b, c, typ in tris:
            if typ != "ramp" and (not isinstance(typ, int) or typ >> 8 == 2):
                continue
            n = _cross(_sub(b, a), _sub(c, a))
            if n[1] <= 0.3 * math.sqrt(_dot(n, n)):
                continue
            x0, x1 = min(a[0], b[0], c[0]), max(a[0], b[0], c[0])
            z0, z1 = min(a[2], b[2], c[2]), max(a[2], b[2], c[2])
            for i in range(int(x0 // self.CELL), int(x1 // self.CELL) + 1):
                for j in range(int(z0 // self.CELL), int(z1 // self.CELL) + 1):
                    self.cells.setdefault((i, j), []).append((a, b, c))

    def heights(self, x, z):
        out = []
        for a, b, c in self.cells.get((int(x // self.CELL), int(z // self.CELL)), ()):
            d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2])
            if abs(d) < 1e-9:
                continue
            l1 = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d
            l2 = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d
            if l1 >= -1e-4 and l2 >= -1e-4 and l1 + l2 <= 1 + 1e-4:
                out.append(l1 * a[1] + l2 * b[1] + (1 - l1 - l2) * c[1])
        return out

    def y(self, x, z, hint):
        hs = self.heights(x, z)
        return min(hs, key=lambda h: abs(h - hint)) if hs else None


def drop_skirts(tris, floor):
    """walls no kart can drive into: wholly over the heads of karts on the ground beside them (an arch's face above
    its opening) or rising less than STEP above it (a raised road's face where a ramp meets it). Mario Kart Wii's
    karts pass under the one and ride over the other; MKDD's stopped at both (the CPUs turned back there), so they are
    left out. A wall with no ground found beside it stays."""
    STEP, HEAD = 60.0, 300.0
    out = []
    for t in tris:
        if t[3] == 0x0200:
            ys = [v[1] for v in t[:3]]
            lo, hi = min(ys), max(ys)
            n = _cross(_sub(t[1], t[0]), _sub(t[2], t[0]))
            ln = math.hypot(n[0], n[2])
            ux, uz = (n[0] / ln * 120, n[2] / ln * 120) if ln > 1e-6 else (0.0, 0.0)
            c = [sum(v[i] for v in t[:3]) / 3 for i in range(3)]
            pts = [c] + [[v[i] * 0.8 + c[i] * 0.2 for i in range(3)] for v in t[:3]]
            hs = [h for p in pts for s in (1, -1) for h in floor.heights(p[0] + s * ux, p[2] + s * uz)]
            if hs and not any(hi > h + STEP and lo < h + HEAD for h in hs):
                continue
        out.append(t)
    return out


BCO_LIMIT = 1 << 20  # bco_build: the collision's share of ARC_LIMIT (stock courses' are 0.2-0.6 MB)
FALL_MARGIN = 3000.0  # clip_falls: room kept around the rest of the collision


def clip_falls(tris):
    """[(a, b, c, BCO type)] with fall triangles (0x0aNN) cut to the box of everything else plus FALL_MARGIN:
    Wii fall planes can reach 300000 units across, and every grid cell they cross lists them (New Snow's BCO came
    to 5 MB, twice the game's course memory). No kart gets past the rest of the track, so nothing is lost."""
    rest = [v for a, b, c, t in tris if t >> 8 != 0x0a for v in (a, b, c)]
    if not rest:
        return tris
    x0, x1 = min(v[0] for v in rest) - FALL_MARGIN, max(v[0] for v in rest) + FALL_MARGIN
    z0, z1 = min(v[2] for v in rest) - FALL_MARGIN, max(v[2] for v in rest) + FALL_MARGIN

    def cut(poly, k, lim, keep_below):
        out = []
        for i, p in enumerate(poly):
            q = poly[i - 1]
            pin, qin = (p[k] <= lim) == keep_below, (q[k] <= lim) == keep_below
            if pin != qin:  # (the edge crosses: the point on the line, y by the plane through the triangle)
                f = (lim - q[k]) / (p[k] - q[k])
                out.append(tuple(q[j] + (p[j] - q[j]) * f for j in range(3)))
            if pin:
                out.append(p)
        return out
    res = []
    for a, b, c, t in tris:
        xs, zs = (a[0], b[0], c[0]), (a[2], b[2], c[2])
        if t >> 8 != 0x0a or (min(xs) >= x0 and max(xs) <= x1 and min(zs) >= z0 and max(zs) <= z1):
            res.append((a, b, c, t))
            continue
        poly = [a, b, c]
        for k, lim, below in ((0, x1, True), (0, x0, False), (2, z1, True), (2, z0, False)):
            poly = cut(poly, k, lim, below) if poly else poly
        for i in range(1, len(poly) - 1):  # (a fan: the cut polygon is convex)
            res.append((poly[0], poly[i], poly[i + 1], t))
    return res


def bco_build(tris, bcolib):
    """[(a, b, c, BCO type)] -> BCO bytes (tools from MKDD_TrickTracks/tools/bcolib.py write the grid)"""
    b = bcolib.BCO()
    ix = {}
    for a, bb, c, typ in tris:
        ids = []
        for v in (a, bb, c):
            k = (round(v[0], 2), round(v[1], 2), round(v[2], 2))
            if k not in ix:
                ix[k] = len(b.verts)
                b.verts.append(k)
            ids.append(ix[k])
        if len(set(ids)) < 3:
            continue
        p = [b.verts[i] for i in ids]
        b.tris.append(dict(v=tuple(ids), typ=typ, flag=bco_flag(p), tail=0x50000000))
    mats = sorted(set(BCO_MATS) | {(t["typ"] >> 8, t["typ"] & 0xff, 255, 0, 0) for t in b.tris if t["typ"] >> 8 in (7, 9, 10)})
    b.mats = mats
    # 1000-unit grid cells as the stock courses; bigger on wide tracks (Wii fall planes can reach 300000 units
    # across): the grid's entries are counted in 16 bits, so its root cells stay at 16000 or fewer
    xs, zs = [v[0] for v in b.verts], [v[2] for v in b.verts]
    b.cx = 1000
    while ((max(xs) - min(xs)) / b.cx + 3) * ((max(zs) - min(zs)) / b.cx + 3) > 16000:
        b.cx += 1000
    b.cz = b.cx
    # a dense or wide track: fewer, longer lists until the grid's counts fit (16 bits) and the file fits BCO_LIMIT
    # (the course archive shares the game's course memory, ARC_LIMIT, with the models)
    small = None
    for leaf in (24, 48, 96, 160, 256):
        try:
            data = bcolib.write(b, max_leaf=leaf, whole=True, exact=True)
            if len(data) <= BCO_LIMIT:
                return data, len(b.tris)
            small = data if small is None or len(data) < len(small) else small
        except struct.error:
            pass
        b.gx = b.gz = 0  # (write sizes the grid again)
    if small is None:
        raise ValueError(f"collision too dense for the BCO grid ({len(b.tris)} triangles)")
    return small, len(b.tris)  # (too big: build says so once it knows the archive's size)


# ---- track data: KMP -> BOL ----

def _yaw_vectors(deg):
    """a Wii rotation's Y angle -> MKDD forward and left vectors (Wii objects face +Z at 0)"""
    r = math.radians(deg)
    return (math.sin(r), 0.0, math.cos(r)), (math.cos(r), 0.0, -math.sin(r))


def merge_chains(groups):
    """[(points, prev, next)] with each group that only leads to one, which only it leads to, joined to it (the stock
    courses keep a loop with no branches in one group; MKDD's karts were taken back by Lakitu where KMP's groups met)"""
    groups = [(list(p), list(a), list(b)) for p, a, b in groups]
    while True:
        for i, (p, a, b) in enumerate(groups):
            if len(b) == 1 and b[0] != i and b[0] != 0 and groups[b[0]][1] == [i]:
                j = b[0]
                pj, aj, bj = groups[j]
                groups[i] = (p + pj, a, bj)
                del groups[j]
                fix = lambda x: x - 1 if x > j else (i if x == j else x)
                groups = [(pp, [fix(x) for x in aa], [fix(x) for x in bb]) for pp, aa, bb in groups]
                break
        else:
            return groups


def main_loop(groups):
    """checkpoint groups [(points, prev, next)] -> the group order of the main loop (group 0, then each first next)"""
    seen, g = [], 0
    while g not in seen and g < len(groups):
        seen.append(g)
        g = groups[g][2][0] if groups[g][2] else 0
    return seen


class TrackFrame:
    """a course's loop as its checkpoints' middles: a place is (lap fraction, along, across, up) from it"""

    def __init__(self, mids, widths, ys):
        self.m, self.w, self.y = mids, widths, ys
        self.cum = [0.0]
        for i in range(1, len(mids) + 1):
            self.cum.append(self.cum[-1] + math.dist(mids[i - 1], mids[i % len(mids)]))
        self.total = self.cum[-1]

    def tangent(self, i):
        a, b = self.m[i], self.m[(i + 1) % len(self.m)]
        d = math.dist(a, b) or 1.0
        return ((b[0] - a[0]) / d, (b[1] - a[1]) / d)

    def local(self, x, y, z):
        i = min(range(len(self.m)), key=lambda k: (self.m[k][0] - x) ** 2 + (self.m[k][1] - z) ** 2)
        t = self.tangent(i)
        dx, dz = x - self.m[i][0], z - self.m[i][1]
        along, across = dx * t[0] + dz * t[1], -dx * t[1] + dz * t[0]
        return (self.cum[i] + along) / self.total, across / max(self.w[i], 1.0), y - self.y[i], math.atan2(t[1], t[0])

    def place(self, f, across, up):
        s = (f % 1.0) * self.total
        i = max(0, min(len(self.m) - 1, next((k for k in range(len(self.m)) if self.cum[k + 1] > s), len(self.m) - 1)))
        t = self.tangent(i)
        k = (s - self.cum[i]) / max(self.cum[i + 1] - self.cum[i], 1e-6)
        a, b = self.m[i], self.m[(i + 1) % len(self.m)]
        mx, mz = a[0] + (b[0] - a[0]) * k, a[1] + (b[1] - a[1]) * k
        y0 = self.y[i] + (self.y[(i + 1) % len(self.y)] - self.y[i]) * k
        w = self.w[i]
        return (mx - t[1] * across * w, y0 + up, mz + t[0] * across * w), math.atan2(t[1], t[0])


def bol_build(kmp, floor, stock_bol, libbol, notes):
    """KMP sections + floor + the slot's stock BOL (header, cameras, areas carried over onto the new loop) -> BOL"""
    from lib.vectors import Vector3
    import copy
    B = libbol
    bol = copy.deepcopy(stock_bol)
    V = lambda p: Vector3(*p)

    def rot(fwd, left):
        return B.Rotation(V(fwd), Vector3(0, 1, 0), V(left))

    # checkpoints: KMP's are 2D (left, right): their height from the floor near the CPU route
    enpt = [struct.unpack_from(">ffff", e) for e in kmp["ENPT"]]
    def hint_y(x, z):
        return min(enpt, key=lambda p: (p[0] - x) ** 2 + (p[2] - z) ** 2)[1] if enpt else 0.0
    ck = [struct.unpack_from(">ffffBBBB", e) for e in kmp["CKPT"]]
    groups = merge_chains(kmp_paths(ck, kmp["CKPH"]))
    bol.checkpoints.groups = []
    flat = []
    for gi, (pts, prev, nxt) in enumerate(groups):
        g = B.CheckpointGroup(gi)
        g.prevgroup = (prev + [-1] * 4)[:4]
        g.nextgroup = (nxt + [-1] * 4)[:4]
        for lx, lz, rx, rz, resp, typ, _p, _n in pts:
            mx, mz = (lx + rx) / 2, (lz + rz) / 2
            h = hint_y(mx, mz)
            yl, yr = floor.y(lx, lz, h), floor.y(rx, rz, h)
            ym = floor.y(mx, mz, h)
            yl = yl if yl is not None else ym if ym is not None else h
            yr = yr if yr is not None else ym if ym is not None else h
            # the same side order as MKDD's start -> end (checked on Luigi Circuit's and a KMP's)
            g.points.append(B.Checkpoint(Vector3(lx, yl, lz), Vector3(rx, yr, rz)))
            flat.append((gi, mx, mz, ym if ym is not None else h, math.hypot(lx - rx, lz - rz), resp))
        bol.checkpoints.groups.append(g)

    # the new loop's frame (the stock loop's frame places its cameras and areas on it)
    loop = [c for g in main_loop(groups) for c in flat if c[0] == g]
    new_f = TrackFrame([(c[1], c[2]) for c in loop], [c[4] / 2 for c in loop], [c[3] for c in loop])
    old_pts = [p for g in stock_bol.checkpoints.groups for p in g.points]
    old_f = TrackFrame([(p.mid.x, p.mid.z) for p in old_pts], [math.hypot(p.start.x - p.end.x, p.start.z - p.end.z) / 2 for p in old_pts],
                       [p.mid.y for p in old_pts])

    def move(pos):
        f, a, u, h0 = old_f.local(pos.x, pos.y, pos.z)
        (x, y, z), h1 = new_f.place(f, a, u)
        return Vector3(x, y, z), h1 - h0

    def turn(r, d):
        fw, up, lf = r.get_vectors()
        c, s = math.cos(d), math.sin(d)
        t = lambda v: Vector3(v.x * c - v.z * s, v.y, v.x * s + v.z * c)
        return B.Rotation(t(fw), t(up), t(lf))

    for cam in bol.cameras:
        if cam.camtype == 8:  # the goal camera: placed round the kart (offsets), as KMP's type 0
            continue
        cam.position, d = move(cam.position)
        cam.position2, _ = move(cam.position2)
        cam.position3, _ = move(cam.position3)
        cam.rotation = turn(cam.rotation, d)
    for r in bol.routes:
        for p in r.points:
            p.position, _ = move(p.position)
    for ar in bol.areas.areas:
        ar.position, d = move(ar.position)
        ar.rotation = turn(ar.rotation, d)

    # the opening fly-by: KMP's opening cameras (types 5, 6: position, view start -> end, zoom, route, time) on the
    # stock chain's cameras (the start camera, then each next), same fields in MKDD's (position2/3 the view)
    came = kmp.get("CAME", [])
    pointed = {e[1] for e in came}
    first = next((i for i, e in enumerate(came) if e[0] in (5, 6) and i not in pointed), None)
    chain, i = [], first
    while i is not None and i < len(came) and i not in chain:
        chain.append(i)
        i = came[i][1] if came[i][1] != 0xff else None
    start_cam = next((c for c in bol.cameras if c.startcamera), None)
    stock_chain, c = [], start_cam
    while c is not None and c not in stock_chain:
        stock_chain.append(c)
        c = bol.cameras[c._nextcam] if 0 <= c._nextcam < len(bol.cameras) else c.nextcam
    for cam, k in zip(stock_chain, chain):
        e = came[k]
        cam.position = V(struct.unpack_from(">3f", e, 0x0c))
        cam.fov.start, cam.fov.end = (int(x) for x in struct.unpack_from(">2f", e, 0x24))
        cam.position2 = V(struct.unpack_from(">3f", e, 0x2c))
        cam.position3 = V(struct.unpack_from(">3f", e, 0x38))
        cam.camduration = max(60, int(struct.unpack_from(">f", e, 0x44)[0]))
        r = e[3]
        if cam.route is not None and r < len(kmp.get("POTI", [])):
            pts = [p for p, _ in kmp["POTI"][r][1]]
            proto = cam.route.points[0]
            cam.route.points = []
            for p in pts:
                q = copy.deepcopy(proto)
                q.position = V(p)
                cam.route.points.append(q)
            ln = sum(math.dist(pts[j], pts[j + 1]) for j in range(len(pts) - 1))
            cam.routespeed = max(1, min(100, round(ln / cam.camduration / 3)))
    if chain:
        notes.append(f"opening fly-by: {min(len(chain), len(stock_chain))} of the track's cameras")

    # CPU route: KMP's groups, joined where they meet (MKDD: a group's end points share a link id)
    parent = {}
    def find(k):
        while parent.setdefault(k, k) != k:
            k = parent[k]
        return k
    def join(a, b):
        parent[find(a)] = find(b)
    eg = kmp_paths(enpt, kmp["ENPH"])
    for gi, (pts, prev, nxt) in enumerate(eg):
        for n in nxt:
            join(("e", gi), ("s", n))
        for p in prev:
            join(("s", gi), ("e", p))
    ids = {}
    link = lambda k: ids.setdefault(find(k), len(ids))
    bol.enemypointgroups.groups = []
    for gi, (pts, prev, nxt) in enumerate(eg):
        g = B.EnemyPointGroup()
        g.id = gi
        for k, (x, y, z, wid) in enumerate(pts):
            lk = link(("s", gi)) if k == 0 else link(("e", gi)) if k == len(pts) - 1 else -1
            near = min(flat, key=lambda c: (c[1] - x) ** 2 + (c[2] - z) ** 2)
            # the lane: KMP's width (about 20 where the stock courses' scale is 1200; 5 where it squeezes between
            # pillars), else a tenth of the road (the stock courses' scale to checkpoint width)
            sc = wid * 60.0 if wid > 0 else 0.1 * near[4]
            p = B.EnemyPoint(Vector3(x, y, z), 0, lk, max(250.0, min(3000.0, sc)), 0, 0, gi, 0, 0, 0, 0)
            g.points.append(p)
        if len(pts) == 1:  # a one-point group: its start and end link on the same point is not possible; repeat it
            q = copy.deepcopy(g.points[0])
            g.points[0].link, q.link = link(("s", gi)), link(("e", gi))
            g.points.append(q)
        bol.enemypointgroups.groups.append(g)

    # start: KTPT
    kt = struct.unpack_from(">ffffff", kmp["KTPT"][0])
    start = bol.kartpoints.positions[0]
    start.position = V(kt[:3])
    fw, lf = _yaw_vectors(kt[4])
    start.rotation = rot(fw, lf)
    a0, a1 = loop[0], loop[1]
    if fw[0] * (a1[1] - a0[1]) + fw[2] * (a1[2] - a0[2]) < 0:
        notes.append("start faces away from the next checkpoint: turned round")
        start.rotation = rot((-fw[0], 0, -fw[2]), (-lf[0], 0, -lf[2]))

    # objects: item boxes only (the stock ones' settings), at the Wii boxes' places
    box = next((o for o in stock_bol.objects.objects if o.objectid == 1), None)
    bol.objects.objects = []
    dropped = {}
    for e in kmp["GOBJ"]:
        oid = struct.unpack_from(">H", e)[0]
        if oid == 0x65 and box is not None:
            pos, r = struct.unpack_from(">fff", e, 4), struct.unpack_from(">fff", e, 0x10)
            o = copy.deepcopy(box)
            o.position = V(pos)
            fw, lf = _yaw_vectors(r[1])
            o.rotation = rot(fw, lf)
            o.route = None
            bol.objects.objects.append(o)
        else:
            dropped[oid] = dropped.get(oid, 0) + 1
    if dropped:
        notes.append("Wii objects left out: " + ", ".join("0x%x x%d" % kv for kv in sorted(dropped.items())))

    # respawns: JGPT (ids 1..n); falls go to the respawn of the nearest checkpoint (KMP's own link)
    bol.respawnpoints = B.ObjectContainer(object_type=B.JugemPoint)
    for e in kmp.get("JGPT", []):
        add_respawn(bol, B, struct.unpack_from(">fff", e), _yaw_vectors(struct.unpack_from(">fff", e, 12)[1])[0])
    bol.lap_count = kmp["STGI"][0][0] if kmp.get("STGI") and kmp["STGI"][0][0] else 3
    return bol, flat


def add_respawn(bol, B, pos, fw):
    """a respawn point at pos facing fw (x, 0, z) -> its id: ids count from 0 (falls 0x0aNN, ramps 0x07NN and cannons
    0x09NN name them), unk1 the CPU route point after it (as in the stock courses), no camera or checkpoint"""
    from lib.vectors import Vector3
    jp = B.JugemPoint(Vector3(*pos))
    jp.rotation = B.Rotation(Vector3(*fw), Vector3(0, 1, 0), Vector3(fw[2], 0.0, -fw[0]))
    allp = [q for g in bol.enemypointgroups.groups for q in g.points]
    k = min(range(len(allp)), key=lambda j: (allp[j].position.x - pos[0]) ** 2 + (allp[j].position.z - pos[2]) ** 2)
    q = allp[k].position
    if (q.x - pos[0]) * fw[0] + (q.z - pos[2]) * fw[2] < 0 and k + 1 < len(allp):
        k += 1
    jp.respawn_id, jp.unk1, jp.unk2, jp.unk3 = len(bol.respawnpoints), k, -1, -1
    bol.respawnpoints.append(jp)
    return jp.respawn_id


def _clusters(tris, gap):
    """triangles -> groups whose bounding boxes come within gap of each other"""
    boxes = [[min(v[i] for v in t[:3]) for i in range(3)] + [max(v[i] for v in t[:3]) for i in range(3)] for t in tris]
    par = list(range(len(tris)))
    def find(i):
        while par[i] != i:
            par[i] = par[par[i]]
            i = par[i]
        return i
    for i in range(len(tris)):
        for j in range(i):
            a, b = boxes[i], boxes[j]
            if all(a[k] - gap <= b[k + 3] and b[k] - gap <= a[k + 3] for k in range(3)):
                par[find(i)] = find(j)
    out = {}
    for i in range(len(tris)):
        out.setdefault(find(i), []).append(i)
    return list(out.values())


def jumps(raw, kmp, floor, bol, B, notes):
    """Mario Kart Wii's cannons and jump ramps -> MKDD's, which throw the kart to a respawn point (the low byte):
    a cannon lands at its CNPT (its trigger is a wall the kart drives through, so the floor under and before it shoots);
    a ramp at the first CPU route point past a gap in the floor (or about 2500 on if there is none)"""
    route = [(q.position.x, q.position.y, q.position.z) for g in bol.enemypointgroups.groups for q in g.points]
    out = list(raw)
    cn = [i for i, t in enumerate(out) if t[3] == "cannon"]
    shot = set()
    for grp in _clusters([out[i] for i in cn], 1500):
        ids = [cn[k] for k in grp]
        ys = [v[1] for i in ids for v in out[i][:3]]
        xs = [v[0] for i in ids for v in out[i][:3]]
        zs = [v[2] for i in ids for v in out[i][:3]]
        cx, cz = (min(xs) + max(xs)) / 2, (min(zs) + max(zs)) / 2
        cnpt = [struct.unpack_from(">ffffff", e) for e in kmp.get("CNPT", [])]
        if not cnpt:
            continue
        # the CNPT the trigger sends to: the KCL variant names it; one trigger with one CNPT needs no name
        var = 0
        dst = cnpt[min(var, len(cnpt) - 1)]
        rid = add_respawn(bol, B, dst[:3], _yaw_vectors(dst[4])[0])
        n = 0
        for i, t in enumerate(out):
            if isinstance(t[3], int) and t[3] >> 8 == 2 or t[3] in ("dead", "cannon"):
                continue
            c = [sum(v[k] for v in t[:3]) / 3 for k in range(3)]
            if abs(c[0] - cx) < (max(xs) - min(xs)) / 2 + 1500 and abs(c[2] - cz) < (max(zs) - min(zs)) / 2 + 1500                     and min(ys) - 800 < c[1] < max(ys):
                out[i] = t[:3] + (0x0900 | rid,)
                shot.add(i)
                n += 1
        notes.append(f"cannon at ({int(cx)}, {int(cz)}) -> respawn {rid} at {[int(v) for v in dst[:3]]}: {n} floor triangles")
    out = [t for t in out if t[3] != "cannon"]
    rp = [i for i, t in enumerate(out) if t[3] == "ramp"]
    for grp in _clusters([out[i] for i in rp], 300):
        ids = [rp[k] for k in grp]
        c = [sum(v[k] for i in ids for v in out[i][:3]) / (3 * len(ids)) for k in range(3)]
        top = max(v[1] for i in ids for v in out[i][:3])
        # uphill: against the slope's normals; march on from the ramp until ground near its height comes back after
        # a gap (and 600 more so the kart lands on it), or 2500 on where there is no gap (a ramp onto a raised road)
        nx = nz = 0.0
        for i in ids:
            n = _cross(_sub(out[i][1], out[i][0]), _sub(out[i][2], out[i][0]))
            if n[1] < 0:
                n = tuple(-v for v in n)
            nx, nz = nx - n[0], nz - n[2]
        ln = math.hypot(nx, nz)
        if ln < 1e-6:
            continue
        dx, dz = nx / ln, nz / ln
        def ground(x, z):
            hs = [h for h in floor.heights(x, z) if top - 1500 < h < top + 700]
            return min(hs, key=lambda h: abs(h - top)) if hs else None
        land, gap, gap_at = None, False, 0
        for st in range(1, 60):
            dist = st * 200.0
            h = ground(c[0] + dx * dist, c[2] + dz * dist)
            if h is None and dist > 300 and not gap:
                gap, gap_at = True, dist
            if gap and h is not None and all(ground(c[0] + dx * (dist + e), c[2] + dz * (dist + e)) is not None
                                             for e in (200, 400, 600)):
                land = dist + 600
                break
            if not gap and dist >= 2500:
                land = dist
                break
        if land is None:
            continue
        x, z = c[0] + dx * land, c[2] + dz * land
        dist = land
        rid = add_respawn(bol, B, (x, ground(x, z), z), (dx, 0.0, dz))
        for i in ids:
            out[i] = out[i][:3] + (0x0700 | rid,)
        # the ramp's own faces under its surface (the back face below the lip): MKDD's walls ignore height, so the
        # kart leaving the lip hit it and bounced in place (the CPUs never cleared the gap)
        rv = {tuple(round(x) for x in v) for i in ids for v in out[i][:3]}
        near = lambda v: any(abs(v[0] - r[0]) < 10 and abs(v[1] - r[1]) < 10 and abs(v[2] - r[2]) < 10 for r in rv)
        for i, t in enumerate(out):
            if t[3] == 0x0200 and max(v[1] for v in t[:3]) <= top + 50 and any(near(v) for v in t[:3]):
                out[i] = t[:3] + (None,)
        notes.append(f"ramp at ({int(c[0])}, {int(c[2])}) top {int(top)} -> respawn {rid} {int(dist)} on"
                     f"{' past a gap' if gap else ''}: {len(ids)} triangles")
    return [t if t[3] != "ramp" else t[:3] + (0x0100,) for t in out if t[3] is not None]


def fall_respawn(flat, njg, x, z):
    """a fall at (x, z) -> respawn id (0..n-1): the nearest checkpoint's respawn"""
    c = min(flat, key=lambda c: (c[1] - x) ** 2 + (c[2] - z) ** 2)
    return min(c[5], max(njg - 1, 0)) if njg else 0


# ---- models: BRRES -> BMD (wiichar's reader and writer, track materials) ----

def track_material(m, tex, notes, what):
    """an unlit course material: its first texture x the vertex colours (or white), alpha test, blend, cull
    and depth as the Wii material sets them"""
    import wiichar as W
    base = m.layers[0].tex if m.layers else None
    ac = m.bp.get(0xF3, 0x3F0000)
    alpha_comp = (W.bp_field(ac, 16, 3), W.bp_field(ac, 0, 8), W.bp_field(ac, 22, 2), W.bp_field(ac, 19, 3), W.bp_field(ac, 8, 8))
    bl = m.bp.get(0x41, 0x34A0)
    blend_type = 3 if bl & 0x800 else 1 if bl & 1 else 2 if bl & 2 else 0
    blend = (blend_type, W.bp_field(bl, 8, 3), W.bp_field(bl, 5, 3), W.bp_field(bl, 12, 4))
    zm = m.bp.get(0x40, 0x17)
    zmode = (zm & 1, W.bp_field(zm, 1, 3), zm >> 4 & 1)
    alpha_used = alpha_comp[0] != 7 or alpha_comp[3] != 7 or blend_type
    slot = next((i for i, e in enumerate(tex) if e[0] == base), None) if base else None
    # stage 0: texture x rasterised colour (colour 0: the vertex colours, lighting off), alpha the same
    stages = [((0xF, 8, 0xA, 0xF), (7, 4, 5, 7)) if slot is not None else ((0xF, 0xF, 0xF, 0xA), (7, 7, 7, 5))]
    return {
        "name": m.name, "mode": 4 if m.xlu else 1, "cull": m.cull if m.cull in (0, 1, 2, 3) else 2,
        "zcomploc": 0 if alpha_used else 1, "texgens": [(1, 4, 60)] if slot is not None else [],
        "tex": [slot] if slot is not None else [], "orders": [(0, 0, 4) if slot is not None else (0xFF, 0xFF, 4)],
        "stages": stages, "alpha_comp": alpha_comp, "blend": blend, "zmode": zmode, "env": False,
        "matclr": b"\xff\xff\xff\xff",
    }


def brres_model(brres, notes, what, max_tex=None):
    """a course BRRES (its first model) -> BMD bytes"""
    import wiichar as W
    fold = W.brres_folders(brres)
    models = fold.get("3DModels(NW4R)", [])
    if not models:
        raise W.ConvertError(f"{what}: no model")
    name, o = models[0]
    model = W.Model(brres, o, name)
    tex = {n: W.Tex(brres, t) for n, t in fold.get("Textures(NW4R)", [])}
    pals = dict(fold.get("Palettes(NW4R)", []))
    for n, t in tex.items():
        if t.ci and n in pals and t.fmt in (8, 9, 10):
            t.depalette(W.palette(brres, pals[n]))
    for m in model.mats:  # a texture the file lacks (another file's): drawn untextured
        m.layers = [l for l in m.layers if l.tex in tex]
    # Mario Kart Wii lights a course's vertex colours at run time (posteffect.blight's light sets: often a blue
    # ambient times warm lights, TEV x2). Unlit here: each channel scaled so the model's average colour is a light
    # warm grey, which keeps their shading (the baked shadows) and drops the tint
    allc = [c for arr in model.clr.values() for c in arr]
    if allc:
        mean = [max(1.0, sum(c[i] for c in allc) / len(allc)) for i in range(3)]
        gain = [t / m_ for t, m_ in zip((225.0, 215.0, 200.0), mean)]
        for k, arr in model.clr.items():
            model.clr[k] = [tuple(min(255, int(c[i] * gain[i])) for i in range(3)) + (c[3],) for c in arr]
    skel = W.Skeleton([model.bones[0].name if model.bones else "course"], [-1], [0])  # one joint (build's flat)
    old = W.material
    W.material = track_material
    try:
        built = W.build(model, skel, tex, [], what, flat=True)
    finally:
        W.material = old
    # vertex colours on every material whose parts have them (the course's baked light)
    for mi, mat in enumerate(built.mats):
        vc = any(sh[2] and any(a == W.CLR0 for a, _ in sh[2]) for (m2, s2) in built.mesh if m2 == mi for sh in [built.shapes[s2]])
        mat["chans"] = [(0, 1 if vc else 0, 0, 0, 2, 0), (0, 1 if vc else 0, 0, 0, 2, 0), (0, 0, 0, 0, 2, 0), (0, 0, 0, 0, 2, 0)]
        mat["vclr"] = (vc, vc)
    data = W.write_bmd(built)
    model_notes(built, data, notes, what)
    return data, built


def model_notes(built, data, notes, what):
    notes.append(f"{what}: {len(built.pos)} vertices, {len(built.shapes)} parts, {len(built.mats)} materials, "
                 f"{len(built.tex)} textures, {len(data) // 1024} KiB")


def fit_model(built, data, limit, notes, what):
    """a model's BMD shrunk to limit bytes by its textures (wiichar.shrink_textures) -> BMD bytes"""
    import wiichar as W
    tn = []
    new = W.shrink_textures(built, tn, limit, what, smallest=16, partial=True)
    notes.extend(n for _, n in tn)
    return new if len(new) < len(data) else data


# ---- the minimap: the driveable collision seen from above ----

# ResMgr's course heap is 0x280000 bytes (mscCourceHeapSize); the course archive shares it with the course name
# picture and staff ghost. A bigger track.arc crashed the game (New Snow, 5.8 MB: audio screech, black screen), so
# runtime/customtrack.c gives a track over 0x25B000 bytes a 6 MiB course heap (BIG_COURSE_FIT): this is that limit.
# (Builds before that change play only tracks up to 0x25B000 bytes.)
ARC_LIMIT = 0x5C0000

MAP_W, MAP_H = 128, 256  # as the stock maps (minimap.json orientation 0: texture x from world X, y from world Z)


def minimap(tris):
    """-> (BTI bytes RGB5A3 128 x 256, (x0, z0, x1, z1) the box the whole texture shows)"""
    from PIL import Image, ImageDraw, ImageFilter
    road = [t for t in tris if isinstance(t[3], int) and t[3] >> 8 in (1, 4, 8)]
    rough = [t for t in tris if isinstance(t[3], int) and t[3] >> 8 in (0, 12)]
    xs = [v[0] for t in road for v in t[:3]]
    zs = [v[2] for t in road for v in t[:3]]
    cx, cz = (min(xs) + max(xs)) / 2, (min(zs) + max(zs)) / 2
    half_w = max((max(xs) - min(xs)) / 2, (max(zs) - min(zs)) / 4) * 1.06  # the texture's 1:2, a margin round it
    box = (cx - half_w, cz - 2 * half_w, cx + half_w, cz + 2 * half_w)
    P = lambda v: ((v[0] - box[0]) / (box[2] - box[0]) * MAP_W, (v[2] - box[1]) / (box[3] - box[1]) * MAP_H)
    k = 4  # drawn at 4x, then made smaller
    mask = Image.new("L", (MAP_W * k, MAP_H * k), 0)
    d = ImageDraw.Draw(mask)
    for t in rough:
        d.polygon([(x * k, y * k) for x, y in map(P, t[:3])], fill=110)
    for t in road:
        d.polygon([(x * k, y * k) for x, y in map(P, t[:3])], fill=255)
    road_m = mask.point(lambda v: 255 if v == 255 else 0)
    edge = road_m.filter(ImageFilter.MaxFilter(9))
    im = Image.new("RGBA", mask.size, (0, 0, 0, 0))
    im.paste((40, 40, 48, 255), (0, 0), edge)
    im.paste((150, 150, 150, 255), (0, 0), mask.point(lambda v: 255 if v == 110 else 0))
    im.paste((245, 245, 245, 255), (0, 0), road_m)
    im = im.resize((MAP_W, MAP_H), Image.LANCZOS)
    px = im.load()
    out = bytearray(struct.pack(">BBHHBBBBHIBBBBBBbbBBhI", 5, 1, MAP_W, MAP_H, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1,
                                0, 0, 1, 0, 0, 0x20))
    for ty in range(0, MAP_H, 4):
        for tx in range(0, MAP_W, 4):
            for y in range(ty, ty + 4):
                for x in range(tx, tx + 4):
                    r, g, b, a = px[x, y]
                    v = (0x8000 | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3) if a >= 0xE0 else (
                        (a >> 5) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | b >> 4)
                    out += struct.pack(">H", v)
    return bytes(out), box, im


# ---- the whole track ----

def find_music(szs_path, name):
    """the pack's lap music for a track file name: Music/Tracks/*<Name>_n / _f.brstm (3DS Pack layout), else None"""
    import glob
    import os
    root = os.path.dirname(os.path.dirname(os.path.abspath(szs_path)))
    base = re.sub(r"_(course|battle)$", "", os.path.splitext(name)[0].lower())
    stem = re.sub(r"\d+$", "", base.split("_")[-1])  # new_cardboard -> cardboard, wuhu1 -> wuhu
    hits = {}
    for p in sorted(glob.glob(os.path.join(root, "Music", "**", "*.brstm"), recursive=True)):
        b = os.path.basename(p).lower()
        if stem and stem in b and (b.endswith("_n.brstm") or b.endswith("_f.brstm")):
            # a remade course ("new_...") has the pack's c_ music, the others n_/STRM_ (both koopa)
            rank = b.startswith("c_") != base.startswith("new_")
            if b[-7] not in hits or rank < hits[b[-7]][0]:
                hits[b[-7]] = (rank, p)
    return (hits["n"][1] if "n" in hits else None), (hits["f"][1] if "f" in hits else None)


TRICK = __import__("os").path.join(__import__("os").path.dirname(__import__("os").path.abspath(__file__)), "tricktracks")


def _numpy_stand_in():
    """libbol's Rotation keeps a 4x4 numpy matrix; the Tools .exe leaves numpy out (~30 MB), so a list-based
    one stands in when numpy isn't there (only what Rotation uses: ndarray(shape=(4,4), buffer=...), [i][j], dot)"""
    try:
        import numpy  # noqa: F401
        return
    except ImportError:
        pass
    import types

    class M(list):
        def dot(self, o):
            return M([[sum(self[i][k] * o[k][j] for k in range(4)) for j in range(4)] for i in range(4)])

    def ndarray(shape=(4, 4), dtype=float, order="F", buffer=None):
        v = list(buffer) if buffer is not None else [0.0] * 16
        return M([[v[i + 4 * j] for j in range(4)] for i in range(4)])  # order F: column-major
    sys.modules["numpy"] = types.SimpleNamespace(ndarray=ndarray, array=list)


def _libs(editor=None):
    """(libbol, rarc Archive, rarc File, bcolib): the MKDD Track Editor's lib/ (tools/tricktracks has a copy)
    and bcolib.py beside it"""
    import os
    editor = editor or TRICK
    for d in (os.path.join(os.path.dirname(editor), "tools"), editor):
        if d not in sys.path:
            sys.path.insert(0, d)
    _numpy_stand_in()
    from lib import libbol
    from lib.rarc import Archive, File
    import bcolib
    return libbol, Archive, File, bcolib


def track_name(szs_path):
    """a name from the file: 3DS Pack's 'ct12_sandtown_course.szs' style -> 'Sandtown'"""
    import os
    n = os.path.splitext(os.path.basename(szs_path))[0]
    n = re.sub(r"(?i)_course$|^ct\d+_|_[nf]$", "", n)
    return " ".join(w.capitalize() for w in re.split(r"[_\s]+", n) if w) or "Wii Track"


def build(szs_path, disc, trackname, slot="Luigi", author="", music=None, editor=None):
    """the converted track -> ({file name: bytes} for mods/tracks/<name>/, notes, minimap PIL image).
    disc: a charpack.Disc (or an iso path); music: (normal, fast) .brstm paths, None: looked for beside the pack"""
    import os
    import io
    import charpack
    import wiichar
    libbol, Archive, File, bcolib = _libs(editor)
    notes = []
    d = open(szs_path, "rb").read()
    files = wiichar.u8_files(charpack.yaz0(d) if d[:4] == b"Yaz0" else d)
    for need in ("course.kmp", "course.kcl", "course_model.brres"):
        if need not in files:
            raise wiichar.ConvertError(f"no {need}: not a Mario Kart Wii course file")
    kmp = kmp_read(files["course.kmp"])
    if not kmp.get("CKPT") or not kmp.get("ENPT"):
        raise wiichar.ConvertError("no checkpoints or CPU route: a battle arena? (race courses only)")
    if isinstance(disc, str):
        disc = charpack.Disc(disc)
    stock = disc.file(f"course/{slot.lower()}.arc")
    stock = charpack.yaz0(stock) if stock[:4] == b"Yaz0" else stock
    arc = Archive.from_file(io.BytesIO(stock))
    root = arc.root
    pre = slot.lower()
    sb = root.files[f"{pre}_course.bol"]
    sb.seek(0)
    stock_bol = libbol.BOL.from_file(io.BytesIO(sb.read()))
    # collision
    kt = kcl_read(files["course.kcl"])
    raw = []
    for a, b, c, fl in kt:
        t = KCL_TYPE.get(fl & 0x1f)
        if t is not None:
            raw.append((a, b, c, t))
    floor = Floor(raw)
    raw = drop_skirts(raw, floor)
    notes.append(f"walls no kart can reach left out: {sum(1 for t in kt if KCL_TYPE.get(t[3] & 0x1f) == 0x0200) - sum(1 for t in raw if t[3] == 0x0200)}")
    bol, flat = bol_build(kmp, floor, stock_bol, libbol, notes)
    njg = len(bol.respawnpoints)
    raw = jumps(raw, kmp, floor, bol, libbol, notes)
    tris = []
    for a, b, c, t in raw:
        if t == "dead":
            t = 0x0a00 | fall_respawn(flat, njg, (a[0] + b[0] + c[0]) / 3, (a[2] + b[2] + c[2]) / 3)
        tris.append((a, b, c, t))
    tris = clip_falls(tris)
    bco, ntri = bco_build(tris, bcolib)
    notes.append(f"collision: {ntri} triangles")
    bf = io.BytesIO()
    bol.write(bf)
    # models
    course, cbuilt = brres_model(files["course_model.brres"], notes, "course")
    sky = None
    if "vrcorn_model.brres" in files:
        try:
            sky, _ = brres_model(files["vrcorn_model.brres"], notes, "sky")
        except wiichar.ConvertError as e:  # (an untextured sky: the stock course's stays)
            notes.append(f"sky left as the stock course's: {e}")

    def put(name, data):
        f = File(name)
        f.write(data)
        f.seek(0)
        root.files[name] = f
    put(f"{pre}_course.bco", bco)
    put(f"{pre}_course.bol", bf.getvalue())
    put(f"{pre}_course.bmd", course)
    mbti, box, mim = minimap(tris)
    put(f"{pre}_map.bti", mbti)
    root.files.pop(f"{pre}_course.btk", None)  # the stock course's texture animations (its materials)
    if sky:
        put(f"{pre}_sky.bmd", sky)
        root.files.pop(f"{pre}_sky.btk", None)
    out = {}
    ab = io.BytesIO()
    arc.write_arc(ab)
    if len(ab.getvalue()) > ARC_LIMIT:  # the course model's textures made smaller until the archive fits
        put(f"{pre}_course.bmd", fit_model(cbuilt, course, len(course) - (len(ab.getvalue()) - ARC_LIMIT), notes, "course model"))
        ab = io.BytesIO()
        arc.write_arc(ab)
    if len(ab.getvalue()) > ARC_LIMIT:
        raise wiichar.ConvertError(f"track.arc is {len(ab.getvalue()) / (1 << 20):.2f} MB with its textures at their smallest: the game "
                                   f"keeps a course in {ARC_LIMIT / (1 << 20):.2f} MB (too much geometry or collision)")
    out["track.arc"] = out["track_mp.arc"] = ab.getvalue()
    nm, fm = music or find_music(szs_path, os.path.basename(szs_path))
    for src, dst in ((nm, "lap_music_normal.ast"), (fm or nm, "lap_music_fast.ast")):
        if src:
            rate, loop, chans = brstm_read(open(src, "rb").read())
            out[dst] = ast_write(rate, loop, chans)
            notes.append(f"music: {os.path.basename(src)} -> {dst}")
    if not nm:
        notes.append("no lap music found (Music/**/<name>_n.brstm beside the pack's Tracks folder): the slot's own plays")
    out["trackinfo.ini"] = trackinfo(trackname, author, slot)
    out["minimap.json"] = ('{\n    "Top Left Corner X": %.1f,\n    "Top Left Corner Z": %.1f,\n    "Bottom Right Corner X": %.1f,\n'
                           '    "Bottom Right Corner Z": %.1f,\n    "Orientation": 0\n}\n' % box).encode()
    return out, notes, mim


def trackinfo(trackname, author="", slot="Luigi"):
    """trackinfo.ini's bytes: the name shown, the author, the course (and music) it takes the place of"""
    slot_name = {"Luigi": "Luigi Circuit"}.get(slot, slot)
    clean = lambda t: " ".join(str(t).split())  # one line each
    return (f"[Config]\nauthor = {clean(author)}\ntrackname = {clean(trackname)}\nreplaces = {slot_name}\n"
            f"replaces_music = {slot_name}\nmain_language = English\n").encode()


def write(out_dir, files):
    import os
    os.makedirs(out_dir, exist_ok=True)
    for n, data in files.items():
        with open(os.path.join(out_dir, n), "wb") as f:
            f.write(data)


def convert(szs_path, out_dir, iso, editor, trackname, slot="Luigi", author="", music=None):
    files, notes, _ = build(szs_path, iso, trackname, slot, author, music, editor)
    write(out_dir, files)
    for n in notes:
        print(" ", n)
    return notes


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["music"] and len(a) == 3:
        music(a[1], a[2])
    elif a[:1] == ["track"] and len(a) >= 6:
        # track <in.szs> <out dir> <MKDD iso> <MKDD Track Editor src dir, - for tools/tricktracks> <track name> [author]
        convert(a[1], a[2], a[3], None if a[4] == "-" else a[4], a[5], author=a[6] if len(a) > 6 else "")
    else:
        print(__doc__)
        sys.exit(1)
