"""MKDD-NX mod picker: a page with every converted character, kart and custom track (with pictures), pick the
ones you want, and Copy puts their folders into a destination (the SD card's mods folders, say).

usage: py -3 charpicker.py [--mods DIR] [--tools DIR] [--port N] [--rerender]

Pictures are drawn once by the MKDD-NX Tools' own model reader/renderer (tools/wiichar.py; previews.py adds
karts with tires and tracks from above) and cached in charpicker/thumbs, so later starts are instant.
The page runs on this PC only (127.0.0.1)."""
import argparse
import hashlib
import json
import os
import shutil
import struct
import sys
import threading
import webbrowser
from concurrent.futures import ProcessPoolExecutor
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import unquote

HERE = os.path.dirname(os.path.abspath(__file__))
THUMBS = os.path.join(HERE, "thumbs")
STATE = os.path.join(HERE, "picker_state.json")  # last destinations + selection
MODS = ""  # the mods folder (main)
CHAR_SOURCES = {"wii": "Characters_Wii_Converted_MKDD-NX", "gc": "Characters_Gamecube_Converted_MKDD-NX"}
KART_SOURCES = {"wii": "Karts_Wii_Converted_MKDD-NX", "gc": "Karts_GameCube_Converted_MKDD-NX"}
SIZE = 200  # character picture size (px)
# the game's limits: mods/characters/readme.txt (256), runtime/charpack.c KP_MAX (128); tracks: no limit
KINDS = {"chars": ("characters", 256), "karts": ("karts", 128), "tracks": ("tracks", 0)}
KART_BASES = {"mario": "Mario", "dk": "DK", "yoshi": "Yoshi", "noko": "Koopa Troopa", "peach": "Peach",
              "baby": "Baby Mario", "wario": "Wario", "koopa": "Bowser", "luigi": "Luigi", "diddy": "Diddy Kong",
              "cathy": "Birdo", "pata": "Paratroopa", "daisy": "Daisy", "bblui": "Baby Luigi", "walui": "Waluigi",
              "jr": "Bowser Jr.", "kpio": "Toad", "kpico": "Toadette", "teres": "King Boo", "pakku": "Petey",
              "extra": "Parade Kart"}  # tools/wiikart.py BASES: the kart folder's <prefix>_all -> its character


def read_ini(path):
    """character.ini / modinfo.ini / trackinfo.ini -> {key: value} ([sections] ignored)"""
    out = {}
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                if "=" in line and not line.lstrip().startswith(("#", ";", "[")):
                    k, v = line.split("=", 1)
                    out[k.strip().lower()] = v.strip()
    except OSError:
        pass
    return out


def hashed(kind, path):
    return f"{kind}/{hashlib.sha1(path.lower().encode()).hexdigest()[:16]}"


def scan_chars(mods):
    out = []
    for src, sub in CHAR_SOURCES.items():
        root = os.path.join(mods, sub)
        if not os.path.isdir(root):
            continue
        for d in sorted(os.listdir(root), key=str.lower):
            p = os.path.join(root, d)
            if not os.path.isfile(os.path.join(p, "driver.bmd")):
                continue  # logs and other non-character files
            ini = read_ini(os.path.join(p, "character.ini"))
            face = os.path.isfile(os.path.join(p, "face.bti"))
            out.append({"id": f"{src}/{d}", "kind": "chars", "src": src, "copy": d, "path": p,
                        "name": ini.get("name") or d, "base": ini.get("base", "").replace("_", " ").title(),
                        "author": ini.get("author", ""),
                        "thumb": f"{src}/{d}.png", "inset": f"{src}/{d}.face.png" if face else "",
                        "inset_bti": os.path.join(p, "face.bti") if face else ""})
    return out


def scan_karts(mods):
    out = []
    for src, sub in KART_SOURCES.items():
        root = os.path.join(mods, sub)
        if not os.path.isdir(root):
            continue
        for d in sorted(os.listdir(root), key=str.lower):
            p = os.path.join(root, d)
            if not os.path.isdir(p):
                continue
            prefix = ""
            for r, dirs, _ in os.walk(p):
                hit = next((x for x in dirs if x.lower().endswith("_all")), None)
                if hit:
                    prefix = hit[:-4].lower()
                    break
            ini = read_ini(os.path.join(p, "modinfo.ini"))
            h = hashed("karts", p)
            out.append({"id": f"kart:{src}/{d}", "kind": "karts", "src": src, "copy": d, "path": p,
                        "name": ini.get("modname") or d, "base": KART_BASES.get(prefix, prefix.title()),
                        "author": ini.get("author", ""), "thumb": h + ".png", "inset": "", "inset_bti": ""})
    return out


def scan_tracks(mods):
    """each folder with a trackinfo.ini (downloads often hold it a level or two down, sometimes in versions)"""
    root = os.path.join(mods, "tracks")
    out = []
    if not os.path.isdir(root):
        return out
    for top in sorted(os.listdir(root), key=str.lower):
        tp = os.path.join(root, top)
        if not os.path.isdir(tp):
            continue
        found = []
        for r, dirs, files in os.walk(tp):
            dirs[:] = sorted(x for x in dirs if x != "__MACOSX")
            if "trackinfo.ini" in files and os.path.isfile(os.path.join(r, "track.arc")):
                found.append(r)
        for i, p in enumerate(found):
            ini = read_ini(os.path.join(p, "trackinfo.ini"))
            copy = top
            if len(found) > 1:  # versions of one track: told apart by the folder that differs
                rel = os.path.relpath(p, tp).replace("\\", "/").split("/")
                copy = f"{top} ({rel[0]})" if len({os.path.relpath(f, tp).split(os.sep)[0] for f in found}) == len(found) else f"{top} ({i + 1})"
            img = os.path.join(p, "course_images", ini.get("main_language", "English") or "English", "track_image.bti")
            if not os.path.isfile(img):
                img = next((os.path.join(dp, "track_image.bti") for dp, _, fs in os.walk(os.path.join(p, "course_images"))
                            if "track_image.bti" in fs), "")
            h = hashed("tracks", p)
            out.append({"id": f"track:{os.path.relpath(p, root)}", "kind": "tracks", "src": "", "copy": copy, "path": p,
                        "name": ini.get("trackname") or top, "base": ini.get("replaces", ""),
                        "author": ini.get("author", ""), "thumb": h + ".jpg",
                        "inset": h + ".shot.png" if img else "", "inset_bti": img})
    return out


# ---- .bti -> PNG (the Tools' decode_texture, plus palette formats it doesn't draw) ----
def palette_color(fmt, v):
    if fmt == 0:  # IA8
        return (v & 255,) * 3 + (v >> 8,)
    if fmt == 1:  # RGB565
        return ((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31, 255)
    if v & 0x8000:  # RGB5A3
        return ((v >> 10 & 31) * 255 // 31, (v >> 5 & 31) * 255 // 31, (v & 31) * 255 // 31, 255)
    return ((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, (v >> 12 & 7) * 255 // 7)


def decode_bti(b, wiichar):
    fmt, w, h = b[0], struct.unpack_from(">H", b, 2)[0], struct.unpack_from(">H", b, 4)[0]
    data = struct.unpack_from(">I", b, 0x1C)[0]
    if fmt in (8, 9):  # C4 / C8 with a palette
        pfmt, n, po = b[9], struct.unpack_from(">H", b, 0xA)[0], struct.unpack_from(">I", b, 0xC)[0]
        pal = [palette_color(pfmt, struct.unpack_from(">H", b, po + 2 * i)[0]) for i in range(n)]
        bw, bh = (8, 8) if fmt == 8 else (8, 4)
        px = [[(0, 0, 0, 0)] * w for _ in range(h)]
        p = data
        for ty in range(0, h, bh):
            for tx in range(0, w, bw):
                for k in range(bw * bh):
                    i = (b[p + k // 2] >> (0 if k & 1 else 4) & 15) if fmt == 8 else b[p + k]
                    x, y = tx + k % bw, ty + k // bw
                    if x < w and y < h and i < len(pal):
                        px[y][x] = pal[i]
                p += bw * bh // (2 if fmt == 8 else 1)
        return w, h, px
    return w, h, wiichar.decode_texture(fmt, w, h, b[data:])


def render_one(job):
    """(tools dir, item) -> error text or '' (runs in a worker process)"""
    tools, c = job
    if tools not in sys.path:
        sys.path.insert(0, tools)
    if HERE not in sys.path:
        sys.path.insert(0, HERE)
    import wiichar
    import previews
    from PIL import Image
    model = os.path.join(THUMBS, c["thumb"])
    os.makedirs(os.path.dirname(model), exist_ok=True)
    err = ""
    try:
        if c["kind"] == "chars":
            files = {n: open(os.path.join(c["path"], n), "rb").read()
                     for n in ("driver.bmd", "kinoko_hair.bmd") if os.path.isfile(os.path.join(c["path"], n))}
            img = wiichar.preview(files, size=SIZE)
        elif c["kind"] == "karts":
            img = previews.render_kart(c["path"], tools)
        else:
            img = previews.render_track(os.path.join(c["path"], "track.arc"), tools)
        if model.endswith(".jpg"):
            img.convert("RGB").save(model, quality=88)
        else:
            img.save(model)
    except Exception as e:
        err = f"picture: {type(e).__name__}: {e}"
        Image.new("RGB", (1, 1)).save(model)  # don't retry it every start
    if c["inset_bti"]:
        try:
            w, h, px = decode_bti(open(c["inset_bti"], "rb").read(), wiichar)
            img = Image.new("RGBA", (w, h))
            img.putdata([p for row in px for p in row])
            img.save(os.path.join(THUMBS, c["inset"]))
        except Exception as e:
            err += f" inset: {type(e).__name__}: {e}"
    return err


def newest(path, kind):
    """the newest time of what the picture is drawn from"""
    if kind == "chars":
        return os.path.getmtime(os.path.join(path, "driver.bmd"))
    if kind == "tracks":
        return os.path.getmtime(os.path.join(path, "track.arc"))
    return max((os.path.getmtime(os.path.join(r, f)) for r, _, fs in os.walk(path) for f in fs), default=0)


def render_all(items, tools, rerender):
    todo = []
    for c in items:
        model = os.path.join(THUMBS, c["thumb"])
        if rerender or not os.path.isfile(model) or os.path.getmtime(model) < newest(c["path"], c["kind"]):
            todo.append(c)
    if not todo:
        return
    todo.sort(key=lambda c: c["kind"] != "tracks")  # the slow ones first, so the workers end together
    print(f"drawing {len(todo)} pictures (once; cached in {THUMBS})...", flush=True)
    workers = max(1, min(10, (os.cpu_count() or 2) - 2))
    with ProcessPoolExecutor(workers) as ex:
        for i, (c, err) in enumerate(zip(todo, ex.map(render_one, [(tools, c) for c in todo], chunksize=2)), 1):
            if err:
                print(f"  {c['kind']} {c['id']}: {err}")
            if i % 100 == 0 or i == len(todo):
                print(f"  {i}/{len(todo)}", flush=True)


# ---- the page's server ----
def load_state():
    try:
        with open(STATE, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def save_state(s):
    with open(STATE, "w", encoding="utf-8") as f:
        json.dump(s, f, indent=1)


def make_handler(items, mods):
    by_id = {c["id"]: c for c in items}
    def ver(c):  # the picture's time: a redrawn picture gets a new URL past the browser's cache
        try:
            return int(os.path.getmtime(os.path.join(THUMBS, c["thumb"])))
        except OSError:
            return 0
    listing = json.dumps([dict({k: v for k, v in c.items() if k not in ("path", "inset_bti")}, v=ver(c)) for c in items])
    kinds = json.dumps({k: {"limit": lim} for k, (_, lim) in KINDS.items()})
    sources = source_roots(mods)

    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def send(self, code, body, ctype="application/json"):
            if isinstance(body, str):
                body = body.encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "max-age=3600" if ctype.startswith("image/") else "no-store")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            path = unquote(self.path.split("?")[0])
            if path in ("/", "/index.html"):
                return self.send(200, open(os.path.join(HERE, "charpicker.html"), "rb").read(), "text/html; charset=utf-8")
            if path == "/api/list":
                st = load_state()
                if "dest" in st and "dest_chars" not in st:  # the characters-only version's state
                    st["dest_chars"] = st.pop("dest")
                for k, (sub, _) in KINDS.items():
                    # mods/tracks is where the tracks come from: never the default place to copy them to
                    default = os.path.join(os.path.dirname(mods), "selected", "tracks") if k == "tracks" else os.path.join(mods, sub)
                    if not st.get("dest_" + k) or any(inside(st["dest_" + k], s) for s in sources):
                        st["dest_" + k] = default
                return self.send(200, '{"items":' + listing + ',"kinds":' + kinds + ',"state":' + json.dumps(st) + "}")
            if path == "/api/dest":  # folders already in a destination (for the limits)
                return self.send(200, json.dumps(dest_info(unquote(self.headers.get("X-Dest", "")))))
            if path.startswith("/thumb/"):
                full = os.path.normpath(os.path.join(THUMBS, path[len("/thumb/"):]))
                if full.startswith(THUMBS) and os.path.isfile(full):
                    return self.send(200, open(full, "rb").read(), "image/jpeg" if full.endswith(".jpg") else "image/png")
                return self.send(404, "{}")
            self.send(404, "{}")

        def do_POST(self):
            n = int(self.headers.get("Content-Length", "0"))
            req = json.loads(self.rfile.read(n) or b"{}")
            if self.path == "/api/state":
                save_state(req)
                return self.send(200, "{}")
            if self.path == "/api/copy":
                return self.send(200, json.dumps(copy(req, by_id)))
            self.send(404, "{}")

    return H


def dest_info(dest):
    dest = dest.strip().strip('"')
    if not dest or not os.path.isdir(dest):
        return {"exists": False, "folders": []}
    return {"exists": True, "folders": sorted(d for d in os.listdir(dest) if os.path.isdir(os.path.join(dest, d)))}


def source_roots(mods):
    """the folders the mods are read from (a destination must not be one of them or inside one)"""
    return [os.path.join(mods, s) for s in (*CHAR_SOURCES.values(), *KART_SOURCES.values(), "tracks")]


def inside(path, root):
    """path is root or somewhere under it"""
    try:
        a, b = os.path.normcase(os.path.abspath(path)), os.path.normcase(os.path.abspath(root))
        return os.path.commonpath([a, b]) == b
    except ValueError:  # other drive
        return False


def copy(req, by_id):
    """copy the picked folders into req['dest'] (made if missing); existing folders are replaced"""
    dest = req.get("dest", "").strip().strip('"')
    if not dest:
        return {"ok": False, "error": "no destination folder"}
    srcs = source_roots(MODS)
    if any(inside(dest, s) for s in srcs) or any(inside(c["path"], dest) for c in by_id.values() if c["id"] in req.get("ids", [])):
        return {"ok": False, "error": f"{dest} is where these mods are read from: pick another folder (nothing copied)"}
    try:
        os.makedirs(dest, exist_ok=True)
    except OSError as e:
        return {"ok": False, "error": f"can't make {dest}: {e}"}
    done, errors = [], []
    junk = shutil.ignore_patterns(".DS_Store", "__MACOSX", "Thumbs.db")
    for cid in req.get("ids", []):
        c = by_id.get(cid)
        if not c:
            continue
        out = os.path.join(dest, c["copy"])
        try:
            if os.path.isdir(out):
                shutil.rmtree(out)
            shutil.copytree(c["path"], out, ignore=junk)
            done.append(c["copy"])
        except OSError as e:
            errors.append(f"{c['copy']}: {e}")
    return {"ok": not errors, "copied": len(done), "errors": errors, "dest": dest}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mods", default="D:/MKDD-NX Mod Pack/mods", help="the mod pack's mods folder")
    ap.add_argument("--tools", default=os.path.dirname(HERE), help="MKDD-NX tools folder (wiichar.py)")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--rerender", action="store_true", help="draw every picture again")
    ap.add_argument("--no-browser", action="store_true")
    a = ap.parse_args()
    if not os.path.isfile(os.path.join(a.tools, "wiichar.py")):
        sys.exit(f"no wiichar.py in {a.tools} (pass --tools)")
    global MODS
    MODS = a.mods = os.path.normpath(a.mods)
    chars, karts, tracks = scan_chars(a.mods), scan_karts(a.mods), scan_tracks(a.mods)
    print(f"{len(chars)} characters, {len(karts)} karts, {len(tracks)} tracks in {a.mods}")
    items = chars + karts + tracks
    render_all(items, a.tools, a.rerender)
    srv = ThreadingHTTPServer(("127.0.0.1", a.port), make_handler(items, a.mods))
    url = f"http://127.0.0.1:{a.port}/"
    print(f"open {url}  (Ctrl+C here to stop)", flush=True)
    if not a.no_browser:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
