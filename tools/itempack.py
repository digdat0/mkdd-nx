#!/usr/bin/env python3
"""Custom items: the Double Dash item mods and the Mario Kart Wii mod Item Fever -> mods/items folders.

    py -3 tools/itempack.py OUT/items PATH... [--sheet sheet.png]

PATH: anything that holds the mods, in any number: one mod's folder, a folder of them, the unpacked
Item Fever download, a folder above all of it. They are told apart by their files, not their names.
(MKDD-NX Tools' Items page, tools/itemgui.py, is the same with drag and drop.)

One folder per item: model.bmd (J3D), icon.bti (64 x 64, as the game's item pictures) and item.ini.
The mods are their authors'; they agreed to this for the user's own play. Neither the mods' files nor
what this writes belongs in the repository or in a release. Sources are only read.
"""
import argparse
import os
import struct
import sys

import charpack
import wiichar
from wiichar import ConvertError

# Item Fever: key, name, (its archive, the .brres, the model in it) or None, the race icon in Race.szs.
# Not listed: Chain Chomp, Bowser Shell, Giant Banana and Golden Mushroom, which Double Dash has.
A1, A2 = "CommonAssets.szs", "CommonAssets2.szs"
FEVER = (
    ("black_shell", "Black Shell", (A2, "black-shell", "togezo_koura"), "mkwci_23"),
    ("purple_shell", "Purple Shell", (A2, "koura_purple", "koura_purple"), "mkwci_16"),
    ("explosive_shell", "Explosive Shell", (A2, "explosiveshell", "explosiveShell"), "mkwci_05"),
    ("boonana", "Boonana", (A2, "boonane", "banana"), "mkwci_08"),
    ("boo", "Boo", (A2, "boo", "boo"), "mkwci_04"),
    ("boo_mushroom", "Boo Mushroom", (A2, "mkwciboomushroom", "kinoko"), "mkwci_13"),
    ("rainbow_mushroom", "Rainbow Mushroom", (A2, "mkwcirainbowmushroom", "kinoko"), "mkwci_11"),
    ("rock_mushroom", "Rock Mushroom", (A2, "mkwcirockmushroom", "kinoko"), "mkwci_10"),
    ("giga_mushroom", "Giga Mushroom", (A2, "gigamushroom", "big_kinoko"), "mkwci_00"),
    ("rock_ball", "Boulder", (A2, "mkwcirockball", "DKrockGC"), "mkwci_10"),  # what a Rock Mushroom's kart turns into
    ("snowball", "Snowball", (A2, "mkwcisnowball", "DKrockGC"), "mkwci_15"),
    ("penguin_suit", "Penguin Suit", (A2, "mkwcipenguin", "penguin_m"), "mkwci_19"),
    ("feather", "Feather", (A1, "feather", "gesso"), "mkwci_07"),
    ("question_block", "? Block", (A2, "mkwciquestionblock", "question_bloc"), "mkwci_18"),
    ("pull_star", "Pull Star", (A2, "mkwcipullstar", "koura_green"), "mkwci_17"),
    ("magic_wand", "Magic Wand", (A2, "magic_rod", "magic_rod"), "mkwci_21"),
    ("banzai_bill", "Banzai Bill", (A2, "mkwcibanzaibill", "kart_killer"), "mkwci_09"),
    ("ice_flower", "Ice Flower", None, "mkwci_06"),  # its model is not among the mod's item files
    # the original Mario Kart Wii's, as Item Fever carries them
    ("bullet_bill", "Bullet Bill", (A2, "kart_killer", "kart_killer"), "tt_item_killer"),
    ("mega_mushroom", "Mega Mushroom", (A2, "big_kinoko", "big_kinoko"), "fm_item_kinoko_l"),
    ("thunder_cloud", "Thunder Cloud", (A2, "kumo", "kumo"), "fm_item_pikakumo"),
    ("blooper", "Blooper", (A2, "gesso", "gesso"), "fm_item_gesso"),
    ("pow_block", "POW Block", (A2, "pow_bloc", "pow_bloc"), "fm_item_pow"),
)
# the Double Dash mods (MKDD Patcher layout, already in the game's formats): key, name, folder, model, icon
DD = (
    ("dd_boonana", "Boonana", "Boonana by Crow8028", "item_banana", "item_banana"),
    ("dd_bullet_bill", "Homing Bill", "Bullet Bill By AdolescentSeagull and Crow8028/Bullet Bill Model",
     "item_koura_yellow", "item_kame_wing"),
    ("dd_dk_barrel", "DK Barrel", "DK Barrel by Crow8028", "item_banana_sp", "item_big_banana"),
    ("dd_life_shroom", "Life Mushroom", "mkdd_life_shroom_v1", "item_kinoko", None),
    ("dd_metal_box", "Metal Box", "Metal Box By Crow8028/Metal Box Main", "item_star", "item_star"),
    ("dd_mini_mushroom", "Mini Mushroom", "Mini Mushroom/Mini Mushroom Main", "item_thunder", "item_thunder"),
    ("dd_pac_man", "Pac-Man", "Pac-Man By Crow8028", "wanwan", "item_wanwan"),
)
# half widths (the wider of x and z) of the items the game draws: its own green shell is 30. A shell the game
# draws is one shape, one material, so a model given a size here must be that too
SIZE = {"black_shell": 30.0}
MODEL_LIMIT = 192 << 10 # a model's bytes at most: textures are halved until it fits
ICON = 64


def archive(path):
    """{lower case name without folders: bytes} of a Yaz0 / U8 archive"""
    files = wiichar.u8_files(charpack.yaz0(open(path, "rb").read()))
    return {k.split("/")[-1]: v for k, v in files.items()}


def tpl_image(b):
    """the first picture of a TPL -> a Pillow image"""
    from PIL import Image
    image = struct.unpack_from(">I", b, struct.unpack_from(">I", b, 8)[0])[0]
    h, w, fmt, data = struct.unpack_from(">HHII", b, image)
    img = Image.new("RGBA", (w, h))
    img.putdata([tuple(c) for row in wiichar.decode_texture(fmt, w, h, b[data:]) for c in row])
    return img


def resize(built, half):
    """scale the model so its wider half width (x or z) is half"""
    k = half / max(max(abs(v[0]), abs(v[2])) for v in built.pos)
    built.pos = [tuple(c * k for c in v) for v in built.pos]
    built.bbox = [[c * k for c in side] for side in built.bbox] if built.bbox else built.bbox
    built.shapes = [(*sh[:4], [[c * k for c in side] for side in sh[4]] if sh[4] else sh[4]) for sh in built.shapes]


def convert_model(brres, name, what, notes, half=None):
    """one MDL0 of a BRRES -> BMD bytes, every vertex on one joint"""
    fold = wiichar.brres_folders(brres)
    at = next((o for n, o in fold.get("3DModels(NW4R)", []) if n == name), None)
    if at is None:
        raise ConvertError(f"{what}: no model {name}")
    model = wiichar.Model(brres, at, name)
    tex = {n: wiichar.Tex(brres, o) for n, o in fold.get("Textures(NW4R)", [])}
    pals = dict(fold.get("Palettes(NW4R)", []))
    for n, t in tex.items():
        if t.ci and n in pals and t.fmt in (8, 9, 10):
            t.depalette(wiichar.palette(brres, pals[n]))
    for m in model.mats:  # a texture from another file: that layer is left out
        m.layers = [x for x in m.layers if x.tex in tex]
    skel = wiichar.Skeleton([model.bones[0].name if model.bones else "item"], [-1], [0])
    built = wiichar.build(model, skel, tex, [], what, flat=True, one_piece=True)
    if half:
        resize(built, half)
        if len(built.shapes) != 1 or len(built.mats) != 1 or built.shapes[0][0] or len(built.drw) != 1:
            raise ConvertError(f"{what}: the game draws it as one piece, it has {len(built.shapes)} shapes")
    data = wiichar.write_bmd(built)
    if len(data) > MODEL_LIMIT:
        small = []
        new = wiichar.shrink_textures(built, small, MODEL_LIMIT, what, smallest=16, partial=True)
        if len(new) < len(data):
            data = new
        notes.extend(n for _, n in small)
    return data


def check(key, out):
    """what every written item must satisfy -> its problems"""
    bad = []
    if "model.bmd" in out:
        mesh = wiichar.Mesh(out["model.bmd"])
        if not mesh.tris:
            bad.append("the model has no triangles")
        # the game's simple draw sets only matrix 0: a vertex on another one is stretched across the screen (the Boo, 2026-12-15)
        if not key.startswith("dd_") and (len(mesh.drw) != 1 or any(v[0] for _, t in mesh.tris for v in t)):
            bad.append("the model uses more than one draw matrix")
        if len(out["model.bmd"]) > 512 << 10:
            bad.append(f"the model is {len(out['model.bmd']) >> 10} KB")
    if "icon.bti" in out and struct.unpack_from(">HH", out["icon.bti"], 2) != (ICON, ICON):
        bad.append(f"the icon is not {ICON} x {ICON}")
    return [f"{key}: {b}" for b in bad]


def fever_items(assets, race_path, notes):
    """assets: the folder with CommonAssets*.szs; race_path: Item Fever's Race.szs (the icons) or None"""
    def load(path, what):
        if path and os.path.isfile(path):
            try:
                return archive(path)
            except Exception as e:  # a damaged download: the other files still convert
                notes.append(f"Item Fever: {what} could not be read ({type(e).__name__}: {e})")
        else:
            notes.append(f"Item Fever: {what} not found")
        return {}
    race = load(race_path, "Race.szs (the item icons)")
    arcs = {a: load(os.path.join(assets, a), a) for a in (A1, A2)}
    for key, name, src, icon in FEVER:
        out = {}
        try:
            if src:
                arc, brres, model = src
                out["model.bmd"] = convert_model(arcs[arc][brres + ".brres"], model, key, notes, SIZE.get(key))
        except (ConvertError, KeyError, IndexError, struct.error) as e:
            notes.append(f"{key}: model left out ({e})")
        try:
            out["icon.bti"] = wiichar.bti(tpl_image(race[icon.lower() + ".tpl"]), ICON)
        except (ConvertError, KeyError, struct.error) as e:
            notes.append(f"{key}: icon left out ({e})")
        if out:
            yield key, name, "Item Fever", out


def chrome(w, h):
    """liquid metal: what a mirror ball shows in a studio (a bright sky, a dark horizon, two lamps). The game puts
    each point of the Metal Box where it falls on the ball (gx.c, GX_CHROME_MARK)"""
    def ramp(t, stops):
        for (p0, c0), (p1, c1) in zip(stops, stops[1:]):
            if t <= p1:
                k = max(0.0, (t - p0) / (p1 - p0))
                k = k * k * (3 - 2 * k)
                return [x + (y - x) * k for x, y in zip(c0, c1)]
        return list(stops[-1][1])
    room = [(-1.0, (120, 126, 136)), (-0.55, (188, 194, 202)), (-0.22, (58, 61, 68)), (-0.02, (22, 24, 29)),
            (0.10, (150, 158, 170)), (0.45, (232, 237, 244)), (0.75, (170, 182, 198)), (1.0, (245, 248, 252))]
    out = []
    for y in range(h):
        row = []
        for x in range(w):
            nx, ny = (x + 0.5) / w * 2 - 1, 1 - (y + 0.5) / h * 2
            r = (nx * nx + ny * ny) ** 0.5
            if r > 0.999:
                nx, ny, r = nx / r * 0.999, ny / r * 0.999, 0.999
            nz = (1 - r * r) ** 0.5
            rx, ry, rz = 2 * nz * nx, 2 * nz * ny, 2 * nz * nz - 1
            c = ramp(ry + 0.10 * rx, room)
            for lx, ly, lz, tight, power in ((-0.55, 0.62, 0.56, 40, 1.0), (0.72, 0.18, 0.67, 90, 0.8)):
                k = power * max(0.0, rx * lx + ry * ly + rz * lz) ** tight
                c = [v + (255 - v) * k for v in c]
            row.append(tuple(max(0, min(255, int(v))) for v in c) + (255,))
        out.append(row)
    return out


def steel(px):
    """the icon of the Metal Box mod (the old games' green and white box) as chrome, the same light and dark"""
    w, h = len(px[0]), len(px)
    ball = chrome(w, h)
    out = []
    for y, row in enumerate(px):
        new = []
        for x, (r, g, b, a) in enumerate(row):
            white = min(r, b) / 255  # 0 on the green, near 1 on the checks and the "!"
            new.append(tuple(min(255, int(c * 0.85 + 90 * white)) for c in ball[y][x][:3]) + (a,))
        out.append(new)
    return out


def steel_item(out):
    from PIL import Image
    b = bytearray(out["model.bmd"])
    o = 0x20
    while b[o:o + 4] != b"TEX1":
        o += struct.unpack_from(">I", b, o + 4)[0]
    first = o + struct.unpack_from(">I", b, o + 0x0C)[0]
    done = set()
    for i in range(struct.unpack_from(">H", b, o + 8)[0]):
        t = first + 0x20 * i
        w, h = struct.unpack_from(">HH", b, t + 2)
        at = t + struct.unpack_from(">I", b, t + 0x1C)[0]
        if b[t] != 14:
            raise ConvertError(f"dd_metal_box: texture {i} is format {b[t]}, expected CMPR")
        for _ in range(max(1, b[t + 0x18])):  # the mipmaps follow the picture
            size = (w + 7) // 8 * ((h + 7) // 8) * 32
            if at not in done:
                b[at:at + size] = wiichar.cmpr(chrome(w, h), w, h)
                done.add(at)
            at, w, h = at + size, max(1, w // 2), max(1, h // 2)
    out["model.bmd"] = bytes(b)
    ic = out["icon.bti"]
    w, h = struct.unpack_from(">HH", ic, 2)
    img = Image.new("RGBA", (w, h))
    img.putdata([c for row in steel(wiichar.decode_texture(ic[0], w, h, ic[struct.unpack_from(">I", ic, 0x1C)[0] or 0x20:])) for c in row])
    out["icon.bti"] = wiichar.bti(img, ICON)


def dd_items(found, notes):
    """found: {key: the path of that mod's model}, as scan() gives it"""
    for key, name, folder, model, icon in DD:
        p = found.get(key)
        if not p:
            continue
        out = {}
        with open(p, "rb") as f:
            out["model.bmd"] = f.read()
        files = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(p))))
        ip = os.path.join(files, "race2d.arc", "mram_race2d", "timg", f"{icon}.bti") if icon else ""
        if icon and os.path.isfile(ip):
            with open(ip, "rb") as f:
                out["icon.bti"] = f.read()
        try:
            if "icon.bti" not in out:  # the mod brings no picture: one of its model
                mesh = wiichar.Mesh(out["model.bmd"])
                out["icon.bti"] = wiichar.bti(wiichar.render([(mesh, mesh.matrices({}))], ICON), ICON)
            # (steel_item(out) made the Metal Box liquid chrome: dropped 2026-12-17, the mod's own box is kept)
        except (ConvertError, KeyError, IndexError, ValueError, struct.error) as e:
            notes.append(f"{key}: left out ({e})")
            continue
        yield key, name, "Double Dash mod", out


def scan(paths):
    """what is under the dropped paths -> ({"fever": (assets folder, Race.szs or None) or None, "dd": {key: model path}}, notes).
    A Double Dash mod is known by the model it replaces (each replaces a different one), Item Fever by its asset archives."""
    dd_models = {f"{m}.bmd".lower(): key for key, _, _, m, _ in DD}
    assets, races, dd, notes = [], [], {}, []

    def see(path):
        parts = os.path.normpath(path).split(os.sep)
        n = parts[-1].lower()
        if n == A2.lower() and os.path.isfile(os.path.join(os.path.dirname(path), A1)):
            if os.path.dirname(path) not in assets:
                assets.append(os.path.dirname(path))
        elif n == "race.szs" and len(parts) > 2 and parts[-2].lower() == "ui":
            races.append(path)
        elif n in dd_models and [x.lower() for x in parts[-4:-1]] == ["mram.arc", "mram", "item"]:
            key = dd_models[n]
            if key not in dd:
                dd[key] = path
            elif os.path.normcase(dd[key]) != os.path.normcase(path):
                notes.append(f"{key}: found twice, using {dd[key]}")

    def walk(top):
        for d, ds, fs in os.walk(top):
            ds.sort()
            for f in sorted(fs):
                see(os.path.join(d, f))

    for p in paths:
        p = os.path.abspath(p)
        if os.path.isdir(p):
            walk(p)
        elif p.lower().endswith((".zip", ".7z", ".rar")):
            notes.append(f"{os.path.basename(p)} is still zipped: unzip it first, then drop the folder")
        elif os.path.isfile(p):  # one file of a mod
            see(p)
            if os.path.basename(p).lower() == A1.lower():
                see(os.path.join(os.path.dirname(p), A2))
    fever = None
    if assets:
        a = assets[0]
        race = os.path.join(os.path.dirname(a), "Disc", "Scene", "UI", "Race.szs")
        if not os.path.isfile(race):  # not laid out as downloaded: any Race.szs that came with it
            race = races[0] if races else None
        fever = (a, race)
        if len(assets) > 1:
            notes.append(f"Item Fever found {len(assets)} times, using {a}")
    return {"fever": fever, "dd": dd}, notes


def convert(paths):
    """everything under paths, converted -> ([(key, name, source, {file: bytes})], notes, failed checks)"""
    found, notes = scan(paths)
    items = []
    if found["fever"]:
        items += fever_items(*found["fever"], notes)
    items += dd_items(found["dd"], notes)
    bad = []
    for key, _, _, out in items:
        bad += check(key, out)
    return items, notes, bad


def write(items, folder):
    for key, name, source, out in items:
        d = os.path.join(folder, key)
        os.makedirs(d, exist_ok=True)
        for fname, data in out.items():
            with open(os.path.join(d, fname), "wb") as f:
                f.write(data)
        with open(os.path.join(d, "item.ini"), "w", encoding="utf-8", newline="\n") as f:
            f.write(f"name={name}\nsource={source}\n")


def sheet(items, path):
    """a picture of every item: its icon beside its model, to look over what was converted"""
    from PIL import Image, ImageDraw
    cols, w, h = 4, 320, 180
    img = Image.new("RGBA", (cols * w, (len(items) + cols - 1) // cols * h), (60, 60, 70, 255))
    d = ImageDraw.Draw(img)
    for i, (key, _, _, out) in enumerate(items):
        x, y = i % cols * w, i // cols * h
        if "icon.bti" in out:
            b = out["icon.bti"]
            iw, ih = struct.unpack_from(">HH", b, 2)
            icon = Image.new("RGBA", (iw, ih))
            data = b[struct.unpack_from(">I", b, 0x1C)[0] or 0x20:]
            icon.putdata([tuple(c) for row in wiichar.decode_texture(b[0], iw, ih, data) for c in row])
            img.alpha_composite(icon.resize((128, 128), Image.NEAREST), (x + 8, y + 20))
        if "model.bmd" in out:
            mesh = wiichar.Mesh(out["model.bmd"])
            img.alpha_composite(wiichar.render([(mesh, mesh.matrices({}))], 160), (x + 150, y + 10))
        d.text((x + 8, y + 4), key, fill="white")
    img.convert("RGB").save(path)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("paths", nargs="+", help="folders holding the mods")
    ap.add_argument("--sheet", help="also write a picture of every item here")
    a = ap.parse_args(argv)
    items, notes, bad = convert(a.paths)
    write(items, a.out)
    for key, _, _, out in items:
        print(f"{key:18} " + "  ".join(f"{k} {len(v) >> 10 or 1} KB" for k, v in sorted(out.items())))
    if a.sheet:
        sheet(items, a.sheet)
    for n in notes:
        print("note:", n)
    for b in bad:
        print("FAILED:", b)
    print(f"{len(items)} items, {len(bad)} failed checks")
    return 1 if bad or not items else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
