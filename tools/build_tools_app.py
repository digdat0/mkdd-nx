"""Packages MKDD-NX Tools (tools/mkddnx_tools.py: the Characters, Wii Characters, HD Textures, Battle Routes and Coins
apps in one window): Windows -> dist/MKDD-NX-Tools.exe (one file, no console), macOS ->
dist/MKDD-NX-Tools-<arch>.dmg (the .app inside). Python, Pillow, zstandard (for .rvz images), the
BC7 encoder and the repository's routes/ (the ones built into the .nro, the route editor's start)
are bundled, so it needs nothing installed. Run on the platform being built for:

    py -3 -m pip install -r tools/apps_requirements.txt
    py -3 tools/build_tools_app.py [--zstd-from DIR]

Needs a C compiler for the encoder (Windows: MSYS2 ucrt64 gcc or any MinGW gcc; macOS: Xcode's
command line tools). --zstd-from: a folder holding the zstandard package, when the Python running
this has none. (A Python with the obsolete enum34 package can't run PyInstaller: use a venv, e.g.
build-tools/venv.) Output goes to build-tools-app/ and dist/ (both ignored by git);
.github/workflows/apps.yml builds it for each platform.
"""
import argparse
import os
from pathlib import Path

import hdtex_pack
import pyi_app
import tools_update

ROOT = Path(__file__).resolve().parent.parent
WORK = ROOT / "build-tools-app"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--zstd-from", help="a folder holding the zstandard package, added to the search path")
    a = ap.parse_args()
    WORK.mkdir(exist_ok=True)
    lib = WORK / hdtex_pack.LIB.name
    hdtex_pack.build_encoder(lib, native=False)  # any CPU of this architecture, not just this one
    extra = ["--paths", a.zstd_from] if a.zstd_from else []
    ver = WORK / "tools_version.txt"  # the updater's own version (tools/tools_update.py)
    ver.write_text(tools_update.version())
    hidden = ["charpack", "wiichar", "wiikart", "wiibatch", "wiitrack", "wiitracks", "bcolib", "lib.libbol", "lib.rarc", "lib.yaz0", "lib.vectors", "route_editor", "coin_editor", "battle_routes", "build_from_iso", "nrobuild", "runpy", "langpack", "rvz", "zstandard", "hdtex_gui", "hdtex_pack", "ui_theme", "tools_update"]
    # optional imports of Pillow and the standard library the tools never use (numpy alone was ~30 MB)
    unused = ["numpy", "clr", "clr_loader", "pythonnet", "pyreadline3", "pydoc", "pydoc_data", "unittest", "doctest"]
    pyi_app.build("MKDD-NX Tools", "MKDD-NX-Tools", ROOT / "tools" / "mkddnx_tools.py", WORK, "io.github.digdat0.mkddnx.tools",
                  ["--paths", str(ROOT / "tools"), "--paths", str(ROOT / "tools" / "hdtex_app"),
                   "--paths", str(ROOT / "tools" / "tricktracks"), *extra,  # tricktracks: wiitrack's Track Editor lib/ and bcolib
                   *[x for h in hidden for x in ("--hidden-import", h)],
                   *[x for m in unused for x in ("--exclude-module", m)],
                   "--add-binary", f"{lib}{os.pathsep}.", "--add-data", f"{ver}{os.pathsep}.",
                   "--add-data", f"{ROOT / 'routes' / '*.txt'}{os.pathsep}routes",
                   "--add-data", f"{ROOT / 'tools' / 'tricktracks' / 'lib' / '*.json'}{os.pathsep}lib"])


if __name__ == "__main__":
    main()
