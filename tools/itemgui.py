"""The Double Dash item mods and Item Fever -> mods/items: the MKDD-NX Tools page "Items" (tools/mkddnx_tools.py).

Drop one mod's folder, several, the unpacked Item Fever download or a folder holding all of it on the window (or Add
folder): tools/itempack.py finds what is there and converts it, each item is a row with its icon and model, and Export
writes items/<name>/ in the output folder, for /switch/MKDD-NX/mods/ (on PC: the mods folder beside MKDD-NX.exe).

    py -3 tools/itemgui.py            (the window on its own)
"""
import json
import os
import struct
import sys
import threading
import types

import charpack
import itempack
import wiichar
import ui_theme  # noqa: E402

TITLE = "Convert Items (beta)"
# converted, but the game has no behaviour for them yet
NOT_YET = {"snowball", "penguin_suit", "question_block", "pull_star", "magic_wand", "ice_flower", "dd_boonana"}
PART = {"rock_ball"}  # not an item of its own: what the Rock Mushroom turns the kart into


def status(key, out, bad):
    if any(b.startswith(key + ":") for b in bad):
        return "failed"
    if key in NOT_YET:
        return "not in the game yet"
    if "model.bmd" not in out or "icon.bti" not in out:
        return "no model" if "model.bmd" not in out else "no icon"
    return "part of Rock Mushroom" if key in PART else "ready"


def gui(root=None):
    """the window; in root, a frame (MKDD-NX Tools' page), when given: then returns the tool (its can_close())"""
    import tkinter as tk
    from tkinter import ttk, filedialog, messagebox

    cfg_path = os.path.join(os.path.expanduser("~"), ".mkdd_nx_charpack.json")  # shared with the other pages
    try:
        cfg = json.load(open(cfg_path))
    except (OSError, ValueError):
        cfg = {}
    own = root is None
    root = root or tk.Tk()
    if own:
        root.title("MKDD-NX " + TITLE)
        root.geometry("1100x720")
    paths = []
    state = {"items": [], "notes": [], "bad": [], "busy": False, "again": False}

    top = ttk.Frame(root, padding=8)
    top.pack(fill="x")
    out_v = tk.StringVar(value=cfg.get("items_out", ""))

    def pick_out():
        p = filedialog.askdirectory(title="Where to write the items folder")
        if p:
            out_v.set(p)
            try:
                cfg.update(json.load(open(cfg_path)))
            except (OSError, ValueError):
                pass
            cfg.update(items_out=p)
            try:
                json.dump(cfg, open(cfg_path, "w"))
            except OSError:
                pass

    ttk.Label(top, text="Converts the Double Dash item mods and the Mario Kart Wii mod Item Fever into extra items (the mods are "
                        "their authors': convert your own downloaded copy, don't share the result). 1) Unzip the downloads and drop "
                        "them on this window: one mod's folder, several, all of Item Fever, or one folder with everything in it. "
                        "2) Export. 3) Copy the items folder into mods (Switch: /switch/MKDD-NX/mods/, PC: mods beside MKDD-NX.exe), "
                        "then turn on MODS > EXTRA ITEMS in the game.", wraplength=1000, justify="left"
              ).grid(row=0, column=0, columnspan=3, sticky="w", pady=(0, 6))
    ttk.Label(top, text="Output folder:").grid(row=1, column=0, sticky="w")
    ttk.Entry(top, textvariable=out_v, width=90).grid(row=1, column=1, sticky="we", padx=4)
    ttk.Button(top, text="Browse…", command=pick_out).grid(row=1, column=2)
    top.columnconfigure(1, weight=1)

    bar = ttk.Frame(root, padding=(8, 0))
    bar.pack(fill="x")
    count_v = tk.StringVar(value="Drop the mod folders on this window" if sys.platform == "win32" else "Add the mod folders")
    mid = ttk.PanedWindow(root, orient="vertical")
    mid.pack(fill="both", expand=True, padx=8, pady=8)
    tree = ttk.Treeview(mid, columns=("name", "status", "from"), show="headings", selectmode="browse")
    for col, title, w in (("name", "Item", 240), ("status", "Status", 200), ("from", "From", 240)):
        tree.heading(col, text=title)
        tree.column(col, width=w)
    mid.add(tree, weight=3)
    detail = ttk.Frame(mid, padding=4)
    mid.add(detail, weight=2)
    pics = ttk.Frame(detail)
    pics.pack(side="right", anchor="n", padx=(8, 0))
    pic = tk.Label(pics, text="Pick an item", width=46, height=14, relief="groove",
                   background=ui_theme.PREVIEW[0], foreground=ui_theme.PREVIEW[1])
    pic.pack()
    notes = tk.Text(detail, height=8, wrap="word")
    notes.pack(side="left", fill="both", expand=True)
    for level, colour in ui_theme.NOTES.items():
        notes.tag_configure(level, foreground=colour)
    photo = {}

    def show(_=None):
        sel = tree.selection()
        notes.delete("1.0", "end")
        for n in state["notes"] + state["bad"]:
            notes.insert("end", n + "\n", "warn")
        if not sel:
            pic.configure(image="", text="Pick an item", width=46, height=14)
            return
        out = state["items"][int(sel[0])][3]
        from PIL import Image, ImageTk
        img = Image.new("RGBA", (330, 190), (70, 80, 95, 255))
        try:
            if "icon.bti" in out:
                b = out["icon.bti"]
                w, h = struct.unpack_from(">HH", b, 2)
                icon = Image.new("RGBA", (w, h))
                data = b[struct.unpack_from(">I", b, 0x1C)[0] or 0x20:]
                icon.putdata([tuple(c) for row in wiichar.decode_texture(b[0], w, h, data) for c in row])
                img.alpha_composite(icon.resize((128, 128), Image.NEAREST), (10, 31))
            if "model.bmd" in out:
                mesh = wiichar.Mesh(out["model.bmd"])
                img.alpha_composite(wiichar.render([(mesh, mesh.matrices({}))], 170), (150, 10))
        except Exception as e:  # only the preview
            notes.insert("end", f"no preview ({type(e).__name__}: {e})\n", "warn")
        photo["p"] = ImageTk.PhotoImage(img)
        pic.configure(image=photo["p"], text="", width=330, height=190)

    def done(result):
        state["busy"] = False
        if state["again"]:
            state["again"] = False
            return run()
        state["items"], state["notes"], state["bad"] = result
        tree.delete(*tree.get_children())
        for i, (key, name, source, out) in enumerate(state["items"]):
            tree.insert("", "end", iid=str(i), values=(name, status(key, out, state["bad"]), source))
        n = len(state["items"])
        count_v.set(f"{n} items found" if n else "No item mods found there")
        if not n and paths and not state["notes"]:
            state["notes"] = ["Nothing to convert in what was added. Drop an unzipped Double Dash item mod folder "
                              "(it has files/MRAM.arc/... inside) or the unzipped Item Fever download."]
        if n:
            tree.selection_set("0")
        show()

    def work(ps):
        try:
            result = itempack.convert(ps)
        except Exception as e:  # a file this doesn't understand: say so, don't take the window with it
            result = [], [f"can't convert ({type(e).__name__}: {e})"], []
        root.after(0, lambda: done(result))

    def run():
        if state["busy"]:
            state["again"] = True
            return
        state["busy"] = True
        count_v.set("Converting…")
        threading.Thread(target=work, args=(list(paths),), daemon=True).start()

    def add_paths(new):
        for p in new:
            if p not in paths:
                paths.append(p)
        run()

    def add_folder():
        p = filedialog.askdirectory(title="An item mod, Item Fever, or a folder holding them")
        if p:
            add_paths([p])

    def clear():
        if state["busy"]:
            return
        paths.clear()
        state["items"], state["notes"], state["bad"] = [], [], []
        tree.delete(*tree.get_children())
        count_v.set("Drop the mod folders on this window")
        show()

    def do_export():
        if state["busy"]:
            messagebox.showinfo(TITLE, "Still converting: export when the list is done.")
            return
        if not state["items"]:
            messagebox.showinfo(TITLE, "Add the mod folders first.")
            return
        if not out_v.get():
            pick_out()
        if not out_v.get():
            return
        good = [it for it in state["items"] if status(it[0], it[3], state["bad"]) != "failed"]
        dest = out_v.get()
        if os.path.basename(os.path.normpath(dest)).lower() != "items":
            dest = os.path.join(dest, "items")
        try:
            itempack.write(good, dest)
        except OSError as e:
            messagebox.showerror(TITLE, str(e))
            return
        messagebox.showinfo(TITLE, f"{len(good)} item folders written to\n{dest}\n\nCopy the items folder into the SD card's "
                                   "/switch/MKDD-NX/mods/ (on PC: the mods folder beside MKDD-NX.exe), then turn on "
                                   "MODS > EXTRA ITEMS in the game.")

    for text, cmd in (("Add folder…", add_folder), ("Clear", clear), ("Export…", do_export)):
        ttk.Button(bar, text=text, command=cmd).pack(side="left", padx=(0, 6))
    ttk.Label(bar, textvariable=count_v).pack(side="left", padx=12)
    charpack.enable_drop(root.winfo_toplevel(), add_paths, root.winfo_ismapped)
    tree.bind("<<TreeviewSelect>>", show)

    def can_close():
        return not state["busy"] or messagebox.askyesno(TITLE, "A conversion is running. Close anyway?")
    if own:
        root.mainloop()
    return types.SimpleNamespace(open=lambda p: add_paths([p]), can_close=can_close)


if __name__ == "__main__":
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    gui()
