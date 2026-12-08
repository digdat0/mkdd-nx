"""LAN MODE character / kart selection: AdolescentSeagull's "LAN Character/Kart Selection v1.0" patch
(NTSC-U), made static for the recompiled build.

usage: py -3 tools/lansel.py <clean main.dol> <patch's NTSC-U/DATA> <patch's NTSC-U/main.ips> <out dir>

The original patch is an IPS for main.dol plus a file (DATA) the game loads from the disc after boot:
code that copies itself over code the game no longer needs by then (LogoApp, System::init: 0x801cf878,
English names after it) and over .data (0x8034e2f0), and the IPS's hooks in LANEntry / NetGateApp
branch there. The recompiled build cannot run code loaded at run time, and the boot code it overwrites
is still needed at boot, so this script:
  - moves DATA's code and data to a new text section at 0x803e3340 (past MKDD Plus / RTGP's section at
    0x803e2300, so their addresses never collide), fixing every branch out of it and every lis/addi
    (or lis/ori) pair that points into it, and checks each one;
  - writes the IPS's hooks with their targets moved there (all but the DATA loader at 0x801722f0,
    which stays the game's own; the AppMgr words DATA wrote are not needed: LogoApp stays intact);
  - moves the arena start (OSInit's two __ArenaLo constants) past the new section, as MKDD Plus does.
Out: <out dir>/main.dol (the DOL the C is generated from: Ghidra export -> sheets -> gen_c.py) and
runtime/lansel_patch.h (the same changes, which machine.c applies to the disc's clean main.dol at boot).
"""
import hashlib
import os
import struct
import sys

NEW = 0x803e3340                       # the new section (MKDD Plus / RTGP end at 0x803e3324)
OLD_A, OLD_C = 0x801cf878, 0x8034e2f0  # where DATA puts its two blocks
# the parts of each block that are code (the rest: tables, strings, floats)
CODE_A = [(0x801cf878, 0x801d032c), (0x801d03f8, 0x801d04ac)]
CODE_C = [(0x8034e2f0, 0x8034e8b8), (0x8034e934, 0x8034eaf8)]
STOCK_SHA1 = "e389e50357d4a5076ab3d38672204658f411123d"


def rd(b, i): return struct.unpack(">I", b[i:i + 4])[0]
def wr(b, i, w): b[i:i + 4] = struct.pack(">I", w & 0xFFFFFFFF)
def sx16(v): return v - 0x10000 if v & 0x8000 else v


def branch(frm, to, link):
    d = to - frm
    assert -0x2000000 <= d < 0x2000000
    return 0x48000000 | (d & 0x3FFFFFC) | (1 if link else 0)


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


def relocate(D):
    """DATA -> (section bytes, map old address -> new, END)."""
    base, tab = 0x1B0, 0x1B0 + 0xC60
    off, cnt = struct.unpack(">HH", D[tab:tab + 4])  # language 0's block (English names): right after A
    A = bytearray(D[base:base + 0xC80] + D[tab + off:tab + off + 4 * cnt])
    C = bytearray(D[0x1060:0x1060 + 0x244 * 4])
    new_a = NEW
    new_c = (new_a + len(A) + 0x1F) & ~0x1F
    end = (new_c + len(C) + 0x1F) & ~0x1F
    rng = [(OLD_A, OLD_A + len(A), new_a), (OLD_C, OLD_C + len(C), new_c)]

    def mapa(v):
        for s, e, n in rng:
            if s <= v < e:
                return n + v - s
        return None

    blocks = [(A, OLD_A, new_a, CODE_A), (C, OLD_C, new_c, CODE_C)]
    stats = {"branch": 0, "pair": 0}
    for b, ob, nb, code in blocks:
        def is_code(i): return any(s <= ob + i < e for s, e in code)
        for i in range(0, len(b), 4):
            if not is_code(i):
                if mapa(rd(b, i)) is not None:
                    raise SystemExit(f"data word at {ob + i:#x} points into the payload: not handled")
                continue
            w = rd(b, i); op = w >> 26
            if op == 18 and not (w & 2):  # b / bl: relative, fixed when it leaves the block
                li = w & 0x3FFFFFC
                li = li - 0x4000000 if li & 0x2000000 else li
                t = (ob + i + li) & 0xFFFFFFFF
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
                his = {((mapa(v) + 0x8000) >> 16) if k == "ha" else (mapa(v) >> 16) for j, k, v in uses}
                assert len(his) == 1, f"lis at {ob + i:#x}: uses need different high halves"
                wr(b, i, (w & 0xFFFF0000) | (his.pop() & 0xFFFF))
                for j, k, v in uses:
                    wr(b, j, (rd(b, j) & 0xFFFF0000) | (mapa(v) & 0xFFFF))
                stats["pair"] += 1
    section = bytearray(end - new_a)
    section[0:len(A)] = A
    section[new_c - new_a:new_c - new_a + len(C)] = C
    return bytes(section), mapa, end, stats


def main():
    if len(sys.argv) != 5:
        raise SystemExit(__doc__)
    dol = bytearray(open(sys.argv[1], "rb").read())
    D = open(sys.argv[2], "rb").read()
    ips = open(sys.argv[3], "rb").read()
    out = sys.argv[4]
    if hashlib.sha1(dol).hexdigest() != STOCK_SHA1:
        raise SystemExit("not the clean USA main.dol (GM4E01)")
    if hashlib.sha1(D).hexdigest() != "94825ae57b7793440b5ebec48d67c234dceac7bb":
        raise SystemExit("DATA: not the NTSC-U file of LAN Character/Kart Selection v1.0")
    section, mapa, end, stats = relocate(D)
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
    assert end - 0x803E0000 < 0x8000
    words += [(0x800E5CA0, 0x38630000 | (end - 0x803E0000)),        # OSInit: arena past the section
              (0x800E5CD8, 0x38630000 | (end - 0x803E0000))]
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
    fo = (len(dol) + 0x1F) & ~0x1F
    assert secs[2][2] == 0, "text section 2 is in use"
    dol += bytes(fo - len(dol)) + section
    struct.pack_into(">I", dol, 0x08, fo)
    struct.pack_into(">I", dol, 0x50, NEW)
    struct.pack_into(">I", dol, 0x98, len(section))
    sha = hashlib.sha1(dol).hexdigest()
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, "main.dol"), "wb").write(dol)

    hdr = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "runtime", "lansel_patch.h")
    with open(hdr, "w", newline="\n") as f:
        f.write("/* Generated by tools/lansel.py: LAN MODE character / kart selection, from AdolescentSeagull's\n"
                " * \"LAN Character/Kart Selection v1.0\" (NTSC-U), its DATA code moved to a section of its own.\n"
                " * machine.c applies it to the clean main.dol at boot; the generated C is from the result. */\n")
        f.write(f'#define LANSEL_STOCK_SHA1 "{STOCK_SHA1}"\n')
        f.write(f'#define LANSEL_IPS_SHA1 "{hashlib.sha1(ipsd[:dol_len]).hexdigest()}" /* main.dol with the original IPS */\n')
        f.write(f'#define LANSEL_PATCHED_SHA1 "{sha}"\n')
        f.write(f"#define LANSEL_SECTION_ADDR {NEW:#010x}u\n")
        f.write("static const struct { uint32_t addr, word; } LANSEL_WORDS[] = {\n")
        for a, w in words:
            f.write(f"    {{{a:#010x}u, {w:#010x}u}},\n")
        f.write("};\nstatic const uint8_t LANSEL_SECTION[] = {\n")
        for i in range(0, len(section), 16):
            f.write("    " + ", ".join(f"{x:#04x}" for x in section[i:i + 16]) + ",\n")
        f.write("};\n")
    print(f"section {NEW:#x}-{end:#x} ({len(section)} bytes), {stats['branch']} branches and {stats['pair']} "
          f"address pairs moved, {len(words)} words; main.dol SHA-1 {sha}")


if __name__ == "__main__":
    main()
