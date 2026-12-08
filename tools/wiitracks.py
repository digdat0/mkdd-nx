"""Mario Kart Wii custom tracks (.szs) -> MKDD-NX custom tracks: the MKDD-NX Tools tab "Convert WiiMK Tracks"
(tools/mkddnx_tools.py), laid out as the Batch WiiMK tab (tools/wiibatch.py).

Add .szs course files or folders of them (a track pack's Tracks folder, or the whole pack), or drop them on the
window: each course becomes a row, converted by tools/wiitrack.py with its lap music when the pack has it
(Music/**/<name>_n.brstm, _f.brstm). Check each row and its map preview, name it, then Export: tracks/<name>/ in
the output folder, for the SD card's /switch/MKDD-NX/mods/tracks/ (the course page's custom tiles).

The tracks are community made: convert your own downloaded copy, don't share the converted files.

    py -3 tools/wiitracks.py            (the window on its own)
"""
import json
import os
import re
import sys
import threading
import types

import charpack
import wiichar
import wiitrack
import ui_theme  # noqa: E402

TITLE = "Convert WiiMK Tracks (beta)"


class Item:
    def __init__(self, szs):
        self.szs = szs
        self.name = wiitrack.track_name(szs)
        self.author = ""
        self.files, self.notes, self.map = None, [], None
        self.music = None  # (normal, fast) .brstm paths found
        self.status = "queued"


def candidates(paths):
    """the course files under paths: *.szs, battle arenas and the pack's menu/character files left out"""
    out = []
    for p in paths:
        if os.path.isfile(p):
            if p.lower().endswith(".szs"):
                out.append(p)
            continue
        for d, _, fs in os.walk(p):
            for f in sorted(fs):
                n = f.lower()
                if n.endswith(".szs") and not n.endswith("_battle.szs") and ("course" in n or "tracks" in d.lower()):
                    out.append(os.path.join(d, f))
    return out


def convert(it, disc):
    it.status = "converting"
    try:
        if not disc:
            raise wiichar.ConvertError("pick your disc image first (the course the track takes the place of)")
        it.music = wiitrack.find_music(it.szs, os.path.basename(it.szs))
        it.files, it.notes, it.map = wiitrack.build(it.szs, disc, it.name, author=it.author, music=it.music)
        it.notes = [("info", n) if not n.startswith("no lap music") else ("warn", n) for n in it.notes]
        it.notes.append(("info", "takes the place of Luigi Circuit (its intro banner still says so); Wii objects are left out"))
        it.status = "check" if any(lv == "warn" for lv, _ in it.notes) else "ok"
    except (wiichar.ConvertError, OSError, ValueError, KeyError) as e:
        it.files, it.map, it.notes, it.status = None, None, [("error", f"can't convert: {e}")], "error"
    except Exception as e:  # a file this doesn't understand: say so, don't take the window with it
        it.files, it.map, it.notes, it.status = None, None, [("error", f"can't convert ({type(e).__name__}: {e})")], "error"


def folder_name(name, taken):
    s = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "", name).strip(" .") or "Wii Track"
    k, n = s, 2
    while k.lower() in taken:
        k, n = f"{s} {n}", n + 1
    taken.add(k.lower())
    return k


def export(items, out):
    """writes tracks/<name>/ for each converted item -> number written"""
    taken, n = set(), 0
    for it in items:
        if not it.files:
            continue
        files = dict(it.files)
        files["trackinfo.ini"] = wiitrack.trackinfo(it.name, it.author)  # the name and author as edited
        wiitrack.write(os.path.join(out, "tracks", folder_name(it.name, taken)), files)
        n += 1
    return n


def gui(root=None):
    """the window; in root, a frame (MKDD-NX Tools' tab), when given: then returns the tool (its can_close())"""
    import tkinter as tk
    from tkinter import ttk, filedialog, messagebox

    cfg_path = os.path.join(os.path.expanduser("~"), ".mkdd_nx_charpack.json")  # shared with the other tabs
    try:
        cfg = json.load(open(cfg_path))
    except (OSError, ValueError):
        cfg = {}
    own = root is None
    root = root or tk.Tk()
    if own:
        root.title("MKDD-NX " + TITLE)
        root.geometry("1100x720")
    items = []
    state = {"disc": None, "queue": [], "busy": False, "stop": False}

    top = ttk.Frame(root, padding=8)
    top.pack(fill="x")
    iso_v = tk.StringVar(value=cfg.get("iso", ""))
    out_v = tk.StringVar(value=cfg.get("wii_tracks_out", cfg.get("wii_batch_out", "")))

    def save_cfg():
        try:  # the other tabs' settings, as saved since this one opened
            cfg.update(json.load(open(cfg_path)))
        except (OSError, ValueError):
            pass
        cfg.update(iso=iso_v.get(), wii_tracks_out=out_v.get())
        try:
            json.dump(cfg, open(cfg_path, "w"))
        except OSError:
            pass

    def pick_iso():
        p = filedialog.askopenfilename(title="Your MKDD disc image (only read)", filetypes=[("Disc image", "*.iso *.gcm"), ("All", "*.*")])
        if p:
            iso_v.set(p)
            open_disc(again=True)

    def open_disc(again=False):
        state["disc"] = None
        if iso_v.get():
            try:
                state["disc"] = charpack.Disc(iso_v.get())
            except (OSError, ValueError) as e:
                messagebox.showerror("Disc image", str(e))
        save_cfg()
        if again:
            reconvert_all()

    def pick_out():
        p = filedialog.askdirectory(title="Where to write the tracks/ folder")
        if p:
            out_v.set(p)
            save_cfg()

    ttk.Label(top, text="Converts Mario Kart Wii custom tracks (community made: convert your own downloaded copy, don't share the "
                        "result). 1) Pick your disc image (only read: the course a track takes the place of). 2) Add course .szs "
                        "files or a track pack's folder, or drop them on this window: the lap music comes along when the pack has "
                        "it. 3) Check each one's map and notes, and name it. 4) Export, then copy tracks/ to the SD card's "
                        "/switch/MKDD-NX/mods/ (the course page's custom tiles).", wraplength=1000, justify="left"
              ).grid(row=0, column=0, columnspan=3, sticky="w", pady=(0, 6))
    for r, (label, var, cmd) in enumerate((("Disc image (stock course):", iso_v, pick_iso), ("Output folder:", out_v, pick_out)), start=1):
        ttk.Label(top, text=label).grid(row=r, column=0, sticky="w")
        ttk.Entry(top, textvariable=var, width=90).grid(row=r, column=1, sticky="we", padx=4)
        ttk.Button(top, text="Browse…", command=cmd).grid(row=r, column=2)
    top.columnconfigure(1, weight=1)

    bar = ttk.Frame(root, padding=(8, 0))
    bar.pack(fill="x")
    mid = ttk.PanedWindow(root, orient="vertical")
    mid.pack(fill="both", expand=True, padx=8, pady=8)
    tree = ttk.Treeview(mid, columns=("name", "author", "music", "status", "from"), show="headings", selectmode="extended")
    for col, title, w in (("name", "Name", 200), ("author", "Author", 120), ("music", "Lap music", 200),
                          ("status", "Status", 80), ("from", "From", 400)):
        tree.heading(col, text=title)
        tree.column(col, width=w)
    mid.add(tree, weight=3)

    detail = ttk.Frame(mid, padding=4)
    mid.add(detail, weight=2)
    name_v, author_v = tk.StringVar(), tk.StringVar()
    fields = ttk.Frame(detail)
    fields.pack(fill="x")
    for col, (label, var) in enumerate((("Name", name_v), ("Author", author_v))):
        ttk.Label(fields, text=label).grid(row=0, column=2 * col, sticky="w")
        ttk.Entry(fields, textvariable=var, width=34).grid(row=0, column=2 * col + 1, padx=4)
    body = ttk.Frame(detail)
    body.pack(fill="both", expand=True, pady=(6, 0))
    pics = ttk.Frame(body)
    pics.pack(side="right", anchor="n", padx=(8, 0))
    notes = tk.Text(body, height=8, wrap="word")
    notes.pack(side="left", fill="both", expand=True)
    for level, colour in ui_theme.NOTES.items():
        notes.tag_configure(level, foreground=colour)

    # the preview: the minimap the game will show (the driveable collision from above: road white, off-road grey)
    MAP_H = 300
    ttk.Label(pics, text="Map").pack(side="top")
    map_label = tk.Label(pics, text="Pick a row", width=20, height=14, relief="groove",
                         background=ui_theme.PREVIEW[0], foreground=ui_theme.PREVIEW[1])
    map_label.pack(side="top")
    prev = {"it": None, "files": None, "photo": None}

    def preview(it):
        if not it or it.map is None:
            prev["photo"] = None
            text = "" if not it else "converting…" if it.status in ("queued", "converting") else "(no picture)"
            map_label.configure(image="", text=text, width=20, height=14)
            return
        from PIL import Image, ImageTk
        w = MAP_H * it.map.width // it.map.height
        sheet = Image.new("RGBA", (w, MAP_H), (70, 80, 95, 255))
        sheet.alpha_composite(it.map.convert("RGBA").resize((w, MAP_H), Image.LANCZOS))
        prev["photo"] = ImageTk.PhotoImage(sheet)
        map_label.configure(image=prev["photo"], text="", width=w, height=MAP_H)

    def music_text(it):
        if it.music is None:
            return ""
        nm, fm = it.music
        return os.path.basename(nm) + (" + fast" if fm else "") if nm else "(none found)"

    def row_values(it):
        return (it.name, it.author, music_text(it), it.status, it.szs)

    def refresh():
        sel = tree.selection()
        tree.delete(*tree.get_children())
        for i, it in enumerate(items):
            tree.insert("", "end", iid=str(i), values=row_values(it))
        keep = [s for s in sel if tree.exists(s)]
        if keep:
            tree.selection_set(keep)
        counts()

    def counts():
        left = sum(it.status in ("queued", "converting") for it in items)
        done = sum(bool(it.files) for it in items)
        count_v.set(f"{len(items)} tracks, {done} converted" + (f" ({left} converting)" if left or state["busy"] else ""))

    def update_row(it):
        if it in items:
            i = str(items.index(it))
            if tree.exists(i):
                tree.item(i, values=row_values(it))
        counts()
        if prev["it"] is it:
            show()

    def current():
        s = tree.selection()
        return items[int(s[0])] if s and int(s[0]) < len(items) else None

    def show(_=None):
        it = current()
        notes.delete("1.0", "end")
        if it is not prev["it"] or (it and prev["files"] is not it.files):
            preview(it)
        prev["it"], prev["files"] = it, it.files if it else None
        if not it:
            return
        name_v.set(it.name), author_v.set(it.author)
        for level, text in it.notes:
            notes.insert("end", f"{level.upper():6}{text}\n", level)
        if it.files:
            notes.insert("end", "\nFiles: " + ", ".join(sorted(it.files)))
        elif it.status in ("queued", "converting"):
            notes.insert("end", "converting…", "info")

    def apply(*_):
        it = current()
        if not it:
            return
        it.name, it.author = name_v.get().strip() or it.name, author_v.get().strip()
        update_row(it)

    def worker():
        while True:
            if state["stop"] or not state["queue"]:
                state["busy"] = False
                root.after(0, counts)
                return
            it = state["queue"].pop(0)
            root.after(0, lambda j=it: update_row(j))
            convert(it, state["disc"])
            root.after(0, lambda j=it: update_row(j))

    def queue(jobs):
        for j in jobs:
            j.status = "queued"
            update_row(j)
        state["queue"] += jobs
        if not state["busy"]:
            state["busy"] = True
            state["stop"] = False
            threading.Thread(target=worker, daemon=True).start()
        counts()

    def add_paths(paths):
        have = {os.path.normcase(os.path.abspath(it.szs)) for it in items}
        new = [Item(p) for p in candidates(paths) if os.path.normcase(os.path.abspath(p)) not in have]
        if not new:
            messagebox.showinfo(TITLE, "No new course .szs files there.")
            return
        items.extend(new)
        refresh()
        if not tree.selection():
            tree.selection_set(str(items.index(new[0])))
        queue(new)

    def add_files():
        ps = filedialog.askopenfilenames(title="Mario Kart Wii course files", filetypes=[("Wii archive", "*.szs"), ("All", "*.*")])
        if ps:
            add_paths(list(ps))

    def add_folder():
        p = filedialog.askdirectory(title="A track pack, or a folder of course files")
        if p:
            add_paths([p])

    def remove():
        gone = [items[int(s)] for s in tree.selection() if int(s) < len(items)]
        for it in gone:
            if it in state["queue"]:
                state["queue"].remove(it)
            items.remove(it)
        if gone:
            prev["it"] = None
            refresh()
            show()

    def reconvert_all():
        queue([it for it in items if it.status not in ("queued", "converting")])

    def do_export():
        if state["busy"]:
            messagebox.showinfo(TITLE, "Still converting: export when the list is done.")
            return
        if not out_v.get():
            pick_out()
        if not out_v.get() or not items:
            return
        bad = [it.name for it in items if not it.files]
        if bad and not messagebox.askyesno(TITLE, f"{len(bad)} rows didn't convert and are left out:\n" + "\n".join(bad[:20]) +
                                           ("\n…" if len(bad) > 20 else "") + "\n\nExport the rest?"):
            return
        try:
            n = export(items, out_v.get())
        except (OSError, ValueError) as e:
            messagebox.showerror(TITLE, str(e))
            return
        messagebox.showinfo(TITLE, f"{n} tracks (tracks/) written to\n{out_v.get()}\n\nCopy tracks/ into the SD card's "
                                   "/switch/MKDD-NX/mods/ (on PC: the mods folder beside MKDD-NX.exe). They are on the course "
                                   "page's custom tiles (SINGLE RACE / CUSTOM CUP).")

    for text, cmd in (("Add .szs files…", add_files), ("Add folder…", add_folder), ("Remove", remove),
                      ("Convert again", reconvert_all), ("Export…", do_export)):
        ttk.Button(bar, text=text, command=cmd).pack(side="left", padx=(0, 6))
    count_v = tk.StringVar(value="Drop course .szs files or a track pack on this window" if sys.platform == "win32" else "Add course .szs files")
    ttk.Label(bar, textvariable=count_v).pack(side="left", padx=12)
    charpack.enable_drop(root.winfo_toplevel(), add_paths, root.winfo_ismapped)
    tree.bind("<<TreeviewSelect>>", show)
    for w in fields.winfo_children():
        if isinstance(w, ttk.Entry):
            w.bind("<Return>", apply)
            w.bind("<FocusOut>", apply)
    if iso_v.get():
        root.after(100, open_disc)

    def can_close():
        if state["busy"] and not messagebox.askyesno(TITLE, "A conversion is running. Close anyway?"):
            return False
        state["stop"] = True
        return True
    if own:
        root.mainloop()
    return types.SimpleNamespace(open=lambda p: add_paths([p]), can_close=can_close)


if __name__ == "__main__":
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    gui()
