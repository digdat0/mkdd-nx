#!/usr/bin/env python3
"""The item converter against the real downloads, dropped every way a person might: one mod, several, all of it,
a folder too high or too low, renamed, with non-English names, and things that aren't mods at all.

    py -3 tools/itempack_test.py                              (tools/itempack.py)
    py -3 tools/itempack_test.py dist/MKDD-NX-Tools.exe       (the packaged app)

Needs the downloads in E:\\MK Item Mods and known good output in E:\\MKDD\\itempack\\items; neither is in the repository.
"""
import filecmp
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

MODS = Path(r"E:\MK Item Mods")
GOOD = Path(r"E:\MKDD\itempack\items")
DD = MODS / "MKDD Item Mods"
FEVER = MODS / "MKWii item-fever-112_f426b"
fever_keys = {p.name for p in GOOD.iterdir() if "source=Item Fever" in (p / "item.ini").read_text()}
dd_keys = {p.name for p in GOOD.iterdir() if "source=Double Dash mod" in (p / "item.ini").read_text()}

exe = sys.argv[1] if len(sys.argv) > 1 else None
base = [os.path.abspath(exe), "--items"] if exe else [sys.executable, str(Path(__file__).with_name("itempack.py"))]
tmp = Path(tempfile.mkdtemp(prefix="itempack-test-"))
failed = n = 0


def case(name, paths, want):
    """want: the item folders that must come out, each the same bytes as the known good one; empty: nothing, exit 1"""
    global failed, n
    n += 1
    out = tmp / f"out{n}"
    code = subprocess.run(base + [str(out)] + [str(p) for p in paths], capture_output=True).returncode
    got = {p.name for p in out.iterdir()} if out.is_dir() else set()
    bad = []
    if got != set(want):
        bad.append(f"missing {sorted(set(want) - got)}, unexpected {sorted(got - set(want))}")
    for k in sorted(got & set(want)):
        files = sorted(os.listdir(GOOD / k))
        _, diff, err = filecmp.cmpfiles(GOOD / k, out / k, files, shallow=False)
        if diff or err:
            bad.append(f"{k}: differs in {diff + err}")
    if code != (0 if want else 1):
        bad.append(f"exit code {code}")
    failed += bool(bad)
    print(f"{'FAIL' if bad else 'PASS'}  {name}  ({len(got)} items)", flush=True)
    for b in bad:
        print("        " + b)


try:
    renamed = tmp / "asdf"
    shutil.copytree(DD / "Pac-Man By Crow8028", renamed)
    foreign = tmp / "Téléchargements ミニ" / "new folder (2)"
    shutil.copytree(DD / "DK Barrel by Crow8028", foreign)
    empty = tmp / "empty"
    empty.mkdir()
    case("everything, one folder", [MODS], fever_keys | dd_keys)
    case("everything, two folders", [DD, FEVER], fever_keys | dd_keys)
    case("Item Fever download", [FEVER], fever_keys)
    case("Item Fever, inner folder", [FEVER / "ItemFever"], fever_keys)
    case("Item Fever, Assets only", [FEVER / "ItemFever" / "Assets"], fever_keys)
    case("all Double Dash mods", [DD], dd_keys)
    case("one mod", [DD / "Pac-Man By Crow8028"], {"dd_pac_man"})
    case("one mod, its files folder", [DD / "Pac-Man By Crow8028" / "files"], {"dd_pac_man"})
    case("mod with a code folder beside it", [DD / "Metal Box By Crow8028"], {"dd_metal_box"})
    case("mod with no icon", [DD / "mkdd_life_shroom_v1"], {"dd_life_shroom"})
    case("three mods at once", [DD / "Mini Mushroom", DD / "DK Barrel by Crow8028", DD / "Boonana by Crow8028"],
         {"dd_mini_mushroom", "dd_dk_barrel", "dd_boonana"})
    case("same mod dropped twice", [DD / "Pac-Man By Crow8028", DD / "Pac-Man By Crow8028"], {"dd_pac_man"})
    case("a mod plus Item Fever", [DD / "Bullet Bill By AdolescentSeagull and Crow8028", FEVER], fever_keys | {"dd_bullet_bill"})
    case("renamed folder", [renamed], {"dd_pac_man"})
    case("non-English path", [foreign], {"dd_dk_barrel"})
    case("code-only folder", [DD / "Mini Mushroom" / "Mini Mushroom Code"], set())
    case("empty folder", [empty], set())
finally:
    shutil.rmtree(tmp, ignore_errors=True)
print(f"{n - failed} of {n} passed")
sys.exit(1 if failed else 0)
