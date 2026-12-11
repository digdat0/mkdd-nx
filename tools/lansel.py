"""LAN MODE character / kart selection, made static for the recompiled build: AdolescentSeagull's
"LAN Character/Kart Selection v1.0" patch (NTSC-U) for the game, and Retro Track Grand Prix's newer
version of it (RTGP 2.1 and its Baby / Classic modes: the same files/DATA in all three).

usage: py -3 tools/lansel.py <clean main.dol> <patch's NTSC-U/DATA> <patch's NTSC-U/main.ips> <out dir>
       py -3 tools/lansel.py --rtgp <RTGP's files/DATA> <out dir> <key>=<RTGP main.dol> ...
         (keys: rtgp, rtgpbaby, rtgpclassic; writes <out dir>/<key>/main.dol for each)

Both are a file (DATA) the game loads from the disc after boot plus hooks in main.dol (the 1.0 patch:
an IPS; RTGP: built into its main.dol). DATA's code copies itself over code the game no longer needs
by then (LogoApp, System::init: 0x801cf878, English names after it) and over .data (0x8034e2f0), and
the hooks branch there. The recompiled build cannot run code loaded at run time, and the boot code it
overwrites is still needed at boot, so this script:
  - moves DATA's code and data to a new text section at 0x803e3340 (past MKDD Plus / RTGP's section at
    0x803e2300, so their addresses never collide), fixing every branch out of it, every lis/addi (or
    lis/ori) pair that points into it and every data word that points into it, and checks each one;
  - writes the hooks with their targets moved there (1.0: all but the DATA loader at 0x801722f0,
    which stays the game's own; the AppMgr words DATA wrote are not needed: LogoApp stays intact);
  - RTGP: its loader (0x801722f0, inside a constructor) reads DATA and calls it, and DATA's entry
    copies the blocks and then runs the rest of that constructor. The entry moves into the section
    without its copy and without closing the never-opened file, and the loader calls it there;
  - moves the arena start (OSInit's two __ArenaLo constants) past the new section, as MKDD Plus does.
Out: <out dir>/main.dol (the DOL the C is generated from: Ghidra export -> sheets -> gen_c.py) and a
header with the same changes, which machine.c applies to the disc's main.dol at boot:
runtime/lansel_patch.h (the game) or runtime/lansel_rtgp.h (RTGP).
"""
import hashlib
import os
import struct
import sys

NEW = 0x803e3340                       # the new section (MKDD Plus / RTGP end at 0x803e3324)
OLD_A, OLD_C = 0x801cf878, 0x8034e2f0  # where DATA puts its two blocks
NOP = 0x60000000
STOCK_SHA1 = "e389e50357d4a5076ab3d38672204658f411123d"
HERE = os.path.dirname(os.path.abspath(__file__))

# Each DATA version: its two blocks in the file (offset, length), the language table's place in block
# A, the parts of each block that are code (the rest: tables, strings, floats), the DOL text section
# the result goes in.
V10 = dict(data_sha1="94825ae57b7793440b5ebec48d67c234dceac7bb", a=(0x1B0, 0xC80), tab=0xC60, c=(0x1060, 0x244 * 4),
           code_a=[(0x801cf878, 0x801d032c), (0x801d03f8, 0x801d04ac)],
           code_c=[(0x8034e2f0, 0x8034e8b8), (0x8034e934, 0x8034eaf8)], text=2, entry=None)
# RTGP's entry (the function at DATA's start, run from its loader): kept but for the copy into
# 0x801cf878 / 0x8034e2f0 with its cache flushes (0x14-0xf8) and DVDClose on the loader's file (0x174-0x188)
RTGP = dict(data_sha1="012ce8d0c4a4027ea26bc20165a987aab50e0a0c", a=(0x1BC, 0xE74), tab=0xE54, c=(0x1260, 0x288 * 4),
            code_a=[(0x801cf878, 0x801d0424), (0x801d04ec, 0x801d059c), (0x801d062c, 0x801d06cc)],
            code_c=[(0x8034e2f0, 0x8034e9b0), (0x8034ea50, 0x8034ec14)], text=3,
            entry=(0x1B4, [(0x14, 0xF8), (0x174, 0x188)]))
# RTGP 2.1, Baby Mode 1.4, Classic 1.4: their main.dol as the disc has it
RTGP_DOLS = {"rtgp": "a58859dbe363", "rtgpbaby": "c85ec981bac3", "rtgpclassic": "b176e1174cdd"}


def rd(b, i): return struct.unpack(">I", b[i:i + 4])[0]
def wr(b, i, w): b[i:i + 4] = struct.pack(">I", w & 0xFFFFFFFF)
def sx16(v): return v - 0x10000 if v & 0x8000 else v


def branch(frm, to, link):
    d = to - frm
    assert -0x2000000 <= d < 0x2000000
    return 0x48000000 | (d & 0x3FFFFFC) | (1 if link else 0)


def branch_target(a, w):
    """b / bl at a (relative) -> its target, else None."""
    if w >> 26 != 18 or w & 2:
        return None
    li = w & 0x3FFFFFC
    return (a + (li - 0x4000000 if li & 0x2000000 else li)) & 0xFFFFFFFF


def dol_sections(dol):
    return [tuple(struct.unpack(">I", dol[t + 4 * i:t + 4 * i + 4])[0] for t in (0, 0x48, 0x90)) for i in range(18)]


def file_off(secs, a):
    for o, sa, s in secs:
        if s and sa <= a < sa + s:
            return o + a - sa
    raise KeyError(hex(a))


def apply_ips(data, ips):
    out = bytearray(data)
    assert ips[:5] == b"PATCH"
    i = 5
    while ips[i:i + 3] != b"EOF":
        o = int.from_bytes(ips[i:i + 3], "big"); n = int.from_bytes(ips[i + 3:i + 5], "big"); i += 5
        if n == 0:
            rl = int.from_bytes(ips[i:i + 2], "big"); chunk = bytes([ips[i + 2]]) * rl; i += 3
        else:
            chunk = ips[i:i + n]; i += n
        if len(out) < o + len(chunk):
            out += bytes(o + len(chunk) - len(out))
        out[o:o + len(chunk)] = chunk
    return bytes(out)


def relocate(D, v):
    """DATA -> (section bytes, map old address -> new, END, stats, entry's new address or None)."""
    base, alen = v["a"]
    tab = base + v["tab"]
    off, cnt = struct.unpack(">HH", D[tab:tab + 4])  # language 0's block (English names): right after A
    A = bytearray(D[base:base + alen] + D[tab + off:tab + off + 4 * cnt])
    C = bytearray(D[v["c"][0]:v["c"][0] + v["c"][1]])
    new_a = NEW
    new_c = (new_a + len(A) + 0x1F) & ~0x1F
    end = (new_c + len(C) + 0x1F) & ~0x1F
    rng = [(OLD_A, OLD_A + len(A), new_a), (OLD_C, OLD_C + len(C), new_c)]

    def mapa(x):
        for s, e, n in rng:
            if s <= x < e:
                return n + x - s
        return None

    blocks = [(A, OLD_A, new_a, v["code_a"]), (C, OLD_C, new_c, v["code_c"])]
    stats = {"branch": 0, "pair": 0, "pointer": 0}
    for b, ob, nb, code in blocks:
        def is_code(i): return any(s <= ob + i < e for s, e in code)
        for i in range(0, len(b), 4):
            if not is_code(i):
                if mapa(rd(b, i)) is not None:  # a pointer table (RTGP: its .arc / .bti names)
                    wr(b, i, mapa(rd(b, i)))
                    stats["pointer"] += 1
                continue
            w = rd(b, i); op = w >> 26
            if op == 18 and not (w & 2):  # b / bl: relative, fixed when it leaves the block
                t = branch_target(ob + i, w)
                nt = mapa(t) if mapa(t) is not None else t
                wr(b, i, branch(nb + i, nt, w & 1))
                if nt != t + (nb - ob):
                    stats["branch"] += 1
            elif op == 16 and not (w & 2):  # bc: must stay inside its block
                t = ob + i + sx16(w & 0xFFFC)
                assert mapa(t) is not None and mapa(t) - (nb + i) == sx16(w & 0xFFFC), hex(ob + i)
            elif op == 15 and (w >> 16) & 31 == 0:  # lis rX,hi: its uses up to a branch / rX's next write
                rx, hi, uses = (w >> 21) & 31, w & 0xFFFF, []
                for j in range(i + 4, len(b), 4):
                    if not is_code(j):
                        break
                    u = rd(b, j); uop = u >> 26; rt, ra = (u >> 21) & 31, (u >> 16) & 31
                    if uop in (16, 18, 19):
                        break
                    if uop in (14, 32, 33, 34, 36, 37, 38, 40, 42, 44, 48, 50, 52, 54) and ra == rx:  # addi / d(rX)
                        uses.append((j, "ha", ((hi << 16) + sx16(u & 0xFFFF)) & 0xFFFFFFFF))
                        if uop in (14, 32, 33, 34, 40, 42) and rt == rx:
                            break
                        continue
                    if uop == 24 and rt == rx:  # ori rA,rX,lo
                        uses.append((j, "lo", (hi << 16) | (u & 0xFFFF)))
                        if ra == rx:
                            break
                        continue
                    writes = ra if uop in (24, 25, 26, 27, 28, 29, 21, 31) else rt
                    if uop not in (36, 37, 38, 44, 52, 54, 11, 10) and writes == rx:
                        break
                hits = [u for u in uses if mapa(u[2]) is not None]
                if not hits:
                    continue
                assert len(hits) == len(uses), f"lis at {ob + i:#x}: some uses point into the payload, some not"
                his = {((mapa(x) + 0x8000) >> 16) if k == "ha" else (mapa(x) >> 16) for j, k, x in uses}
                assert len(his) == 1, f"lis at {ob + i:#x}: uses need different high halves"
                wr(b, i, (w & 0xFFFF0000) | (his.pop() & 0xFFFF))
                for j, k, x in uses:
                    wr(b, j, (rd(b, j) & 0xFFFF0000) | (mapa(x) & 0xFFFF))
                stats["pair"] += 1
    entry = None
    if v["entry"]:  # RTGP: the entry, without the copy, after block C
        elen, drop = v["entry"]
        E = bytearray(D[:elen])
        for s, e in drop:
            for i in range(s, e, 4):
                wr(E, i, NOP)
        for i in range(0, elen, 4):  # nothing relative is left in it, nor anything pointing at DATA
            w = rd(E, i)
            assert w >> 26 not in (16, 18) or w & 2, f"entry +{i:#x}: relative branch {w:08x}"
            assert w >> 16 != 0x3C80 or mapa(w << 16) is None, f"entry +{i:#x}: lis into the payload"
        entry = end
        end = (end + elen + 0x1F) & ~0x1F
    section = bytearray(end - new_a)
    section[0:len(A)] = A
    section[new_c - new_a:new_c - new_a + len(C)] = C
    if entry:
        section[entry - new_a:entry - new_a + len(E)] = E
    return bytes(section), mapa, end, stats, entry


def add_section(dol, text, section):
    """The section as text section <text> at NEW, at the end of the file."""
    fo = (len(dol) + 0x1F) & ~0x1F
    assert dol_sections(dol)[text][2] == 0, f"text section {text} is in use"
    dol += bytes(fo - len(dol)) + section
    struct.pack_into(">I", dol, 0x00 + 4 * text, fo)
    struct.pack_into(">I", dol, 0x48 + 4 * text, NEW)
    struct.pack_into(">I", dol, 0x90 + 4 * text, len(section))
    return dol


def arena_words(end):
    """OSInit: both __ArenaLo constants (each after lis r3,0x803e) past the section."""
    assert end - 0x803E0000 < 0x8000
    return [(0x800E5CA0, 0x38630000 | (end - 0x803E0000)), (0x800E5CD8, 0x38630000 | (end - 0x803E0000))]


def write_header(path, prefix, comment, defines, words, section):
    with open(path, "w", newline="\n") as f:
        f.write(comment)
        for k, val in defines:
            f.write(f"#define {prefix}_{k} {val}\n")
        f.write(f"static const struct {{ uint32_t addr, word; }} {prefix}_WORDS[] = {{\n")
        for a, w in words:
            f.write(f"    {{{a:#010x}u, {w:#010x}u}},\n")
        f.write(f"}};\nstatic const uint8_t {prefix}_SECTION[] = {{\n")
        for i in range(0, len(section), 16):
            f.write("    " + ", ".join(f"{x:#04x}" for x in section[i:i + 16]) + ",\n")
        f.write("};\n")


def main_v10(args):
    dol = bytearray(open(args[0], "rb").read())
    D = open(args[1], "rb").read()
    ips = open(args[2], "rb").read()
    out = args[3]
    if hashlib.sha1(dol).hexdigest() != STOCK_SHA1:
        raise SystemExit("not the clean USA main.dol (GM4E01)")
    if hashlib.sha1(D).hexdigest() != V10["data_sha1"]:
        raise SystemExit("DATA: not the NTSC-U file of LAN Character/Kart Selection v1.0")
    section, mapa, end, stats, _ = relocate(D, V10)
    words = [  # the IPS's words (NTSC-U), its hooks pointed at the new section
        (0x801D9B24, 0x38600038),                                   # NetGateApp::create: 0x38-byte object
        (0x801D9BEC, branch(0x801D9BEC, mapa(0x801D0418), 0)),      # NetGateApp::__ct tail -> its new field
        (0x801D9F20, 0x3860033A),                                   # NetGateApp::calc: 0x33a-byte LANEntry
        (0x801E53DC, branch(0x801E53DC, mapa(0x801D03F8), 1)),      # LANEntry::waitEntry
        (0x801E5750, 0x38000003), (0x801E5754, 0x90190000),         # waitEntry: to the select state
        (0x801E5D4C, 0x40800058),                                   # LANEntry::calc
    ]
    calc = [0x2C000003, 0x41810014, 0x38000000, 0x901F0300, 0x38000004, 0x901F0000, 0x2C000004, 0x4182000C,
            None, 0x4800002C, 0x807F0300, 0x38630001, 0x907F0300, 0x2C03003C, 0x41800018, 0x38000005,
            0x901F0000, 0x807F02D0, 0x38800000, 0x90830008]
    for k, w in enumerate(calc):                                    # LANEntry::calc: the select state
        a = 0x801E5DA4 + 4 * k
        words.append((a, branch(a, mapa(0x801CF8A4), 1) if w is None else w))
    for k, w in enumerate([0x38600003, 0x907F0000, 0x907F0030, 0x60000000,
                           0x806DA238, 0x3C800002, 0x38840002, 0x4BF2FD49]):
        words.append((0x801E6110 + 4 * k, w))                       # LANEntry::calcAnm
    words.append((0x801E63B8, branch(0x801E63B8, mapa(0x8034E2F0), 1)))  # LANEntry::draw
    words += arena_words(end)
    # the IPS must agree with every word above that is not a moved branch (same patch version)
    ipsd = apply_ips(dol, ips)
    dol_len = max(o + s for o, a, s in dol_sections(dol) if s)  # what machine.c hashes
    secs = dol_sections(dol)
    for a, w in words:
        o = file_off(secs, a)
        if a in (0x800E5CA0, 0x800E5CD8) or w >> 26 == 18:
            continue
        assert rd(ipsd, o) == w, f"{a:#x}: the IPS has {rd(ipsd, o):08x}, expected {w:08x}"
    for a, w in words:
        wr(dol, file_off(secs, a), w)
    dol = add_section(dol, V10["text"], section)
    sha = hashlib.sha1(dol).hexdigest()
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, "main.dol"), "wb").write(dol)
    write_header(os.path.join(HERE, "..", "runtime", "lansel_patch.h"), "LANSEL",
                 "/* Generated by tools/lansel.py: LAN MODE character / kart selection, from AdolescentSeagull's\n"
                 " * \"LAN Character/Kart Selection v1.0\" (NTSC-U), its DATA code moved to a section of its own.\n"
                 " * machine.c applies it to the clean main.dol at boot; the generated C is from the result. */\n",
                 [("STOCK_SHA1", f'"{STOCK_SHA1}"'),
                  ("IPS_SHA1", f'"{hashlib.sha1(ipsd[:dol_len]).hexdigest()}" /* main.dol with the original IPS */'),
                  ("PATCHED_SHA1", f'"{sha}"'), ("SECTION_ADDR", f"{NEW:#010x}u")], words, section)
    print(f"section {NEW:#x}-{end:#x} ({len(section)} bytes), {stats['branch']} branches and {stats['pair']} "
          f"address pairs moved, {len(words)} words; main.dol SHA-1 {sha}")


def main_rtgp(args):
    D = open(args[0], "rb").read()
    out = args[1]
    if hashlib.sha1(D).hexdigest() != RTGP["data_sha1"]:
        raise SystemExit("DATA: not Retro Track Grand Prix 2.1's files/DATA")
    section, mapa, end, stats, entry = relocate(D, RTGP)
    # RTGP's hooks into DATA's code, as RTGP's main.dol has them: (address, old target, link)
    hooks = [(0x801D9BEC, 0x801D04EC, 0),   # NetGateApp::__ct tail
             (0x801E5DC4, 0x801CF8A4, 1),   # LANEntry::calc: the select state
             (0x801E63B8, 0x8034E2F0, 1),   # LANEntry::draw
             (0x801E659C, 0x801D062C, 0),   # LANEntry draw tail
             (0x801E6BA0, 0x801D068C, 0)]   # LANEntry: a loop's store
    words = [(a, branch(a, mapa(t), link)) for a, t, link in hooks]
    # the loader (stwu r1,-0x158 at 0x801722f0 stays: the entry's epilogue pops it): DVDOpen "DATA",
    # read it, bctrl into it -> nothing, then bl to the entry (which returns to 0x8017234c with r0 / r4 set)
    words += [(a, NOP) for a in range(0x801722F4, 0x80172344, 4)]
    words += [(0x80172344, branch(0x80172344, entry, 1)), (0x80172348, NOP)]
    words += arena_words(end)
    keys = {}
    for kv in args[2:]:
        k, path = kv.split("=", 1)
        if k not in RTGP_DOLS:
            raise SystemExit(f"{k}: not one of {', '.join(RTGP_DOLS)}")
        dol = bytearray(open(path, "rb").read())
        sha0 = hashlib.sha1(dol).hexdigest()
        if not sha0.startswith(RTGP_DOLS[k]):
            raise SystemExit(f"{path}: not {k}'s main.dol (SHA-1 {sha0})")
        secs = dol_sections(dol)
        for a, t, link in hooks:  # the hooks are where they should be
            w = rd(dol, file_off(secs, a))
            assert branch_target(a, w) == t and (w & 1) == link, f"{k} {a:#x}: {w:08x}, not a branch to {t:#x}"
        assert rd(dol, file_off(secs, 0x801722F0)) == 0x9421FEA8 and rd(dol, file_off(secs, 0x80172348)) == 0x4E800421, \
            f"{k}: the DATA loader is not at 0x801722f0"
        for a, w in words:
            wr(dol, file_off(secs, a), w)
        dol = add_section(dol, RTGP["text"], section)
        sha = hashlib.sha1(dol).hexdigest()
        os.makedirs(os.path.join(out, k), exist_ok=True)
        open(os.path.join(out, k, "main.dol"), "wb").write(dol)
        keys[k] = (sha0, sha)
        print(f"{k}: main.dol {sha0} -> {sha}")
    defs = [("SECTION_ADDR", f"{NEW:#010x}u"), ("TEXT", str(RTGP["text"]))]
    write_header(os.path.join(HERE, "..", "runtime", "lansel_rtgp.h"), "LANSEL_RTGP",
                 "/* Generated by tools/lansel.py --rtgp: Retro Track Grand Prix's LAN MODE character / kart\n"
                 " * selection (its files/DATA) moved to a text section of its own, its loader and hooks pointed\n"
                 " * there. machine.c applies it to RTGP's main.dol (2.1, Baby, Classic) at boot; the mods' C is\n"
                 " * generated from the result. */\n", defs, words, section)
    with open(os.path.join(HERE, "..", "runtime", "lansel_rtgp.h"), "a", newline="\n") as f:
        f.write("/* each mod's main.dol on the disc -> with the patch (the SHA-1 its C was generated from) */\n")
        f.write("static const struct { const char *disc, *patched; } LANSEL_RTGP_DOLS[] = {\n")
        for k, (a, b) in keys.items():
            f.write(f'    {{"{a}", "{b}"}}, /* {k} */\n')
        f.write("};\n")
    print(f"section {NEW:#x}-{end:#x} ({len(section)} bytes, entry at {entry:#x}), {stats['branch']} branches, "
          f"{stats['pair']} address pairs and {stats['pointer']} pointers moved, {len(words)} words")


if __name__ == "__main__":
    if len(sys.argv) >= 4 and sys.argv[1] == "--rtgp":
        main_rtgp(sys.argv[2:])
    elif len(sys.argv) == 5:
        main_v10(sys.argv[1:])
    else:
        raise SystemExit(__doc__)
