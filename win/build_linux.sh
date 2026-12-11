#!/bin/bash
# Linux x64 build (MKDD-NX-x86_64.AppImage), the same front end as Windows (main_win.c, SDL2 there).
#   win/build_linux.sh <generated C dir> [jobs]
# From Git Bash it re-enters itself in WSL (Ubuntu-24.04: build-essential libsdl2-dev libzstd-dev liblzma-dev
# libgl-dev, and appimagetool in ~/bin); on a Linux machine it runs as it is.
# Objects stay in ~/mkdd-linux (the Linux file system: much faster than the Windows drive); the
# AppImage lands in build-linux/. Only recompiles sources newer than their object (everything after a header change).
set -e
GEN=${1:?usage: win/build_linux.sh <generated C dir> [jobs]}
JOBS=${2:-$(nproc 2>/dev/null || echo 8)}
if [ -n "$WINDIR" ] && [ -z "$MKDD_IN_WSL" ]; then
    to_wsl() { local w; w=$(cd "$1" && pwd -W); echo "/mnt/$(echo "${w:0:1}" | tr 'A-Z' 'a-z')${w:2}"; } # E:/x -> /mnt/e/x
    exec env MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- env MKDD_IN_WSL=1 bash "$(to_wsl "$(dirname "$0")")/build_linux.sh" "$(to_wsl "$GEN")" "$JOBS"
fi
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
OUT=$ROOT/build-linux
OBJ=$HOME/mkdd-linux/obj
cd "$HERE"
mkdir -p "$OUT" "$OBJ" "$HOME/mkdd-linux/version"
VER=$(tr -d '\r' < ../switch/CMakeLists.txt | sed -n 's/^set(MKDD_VERSION "\(.*\)")/\1/p') # (a Windows checkout has CRLF)
VH=$HOME/mkdd-linux/version/mkdd_version.h
LINE="#define MKDD_VERSION \"$VER\""
[ "$(cat "$VH" 2>/dev/null)" = "$LINE" ] || echo "$LINE" > "$VH"
# the battle routes built in (as switch/CMakeLists.txt and build_win.sh): routes/<key>.txt, embedded whole, with a table of keys
RS=$HOME/mkdd-linux/routes_data.S
{
    echo '    .section .rodata'
    n=0; tab=""
    for f in $(ls ../routes/*.txt 2>/dev/null | sort); do
        k=$(basename "$f" .txt)
        [[ "$k" =~ ^[0-9a-f][0-9a-f]_[0-9a-f]+$ ]] || continue
        echo "route_key_$n:"; echo "    .asciz \"$k\""; echo "    .balign 4"
        echo "route_data_$n:"; echo "    .incbin \"$k.txt\""; echo "route_end_$n:"
        tab="$tab    .quad route_key_$n, route_data_$n, route_end_$n\n"; n=$((n+1))
    done
    echo '    .data'; echo '    .balign 8'; echo '    .global route_builtin'; echo 'route_builtin:'
    printf "$tab"; echo '    .quad 0, 0, 0'
    echo '    .section .note.GNU-stack,"",@progbits'
} > "$RS.new"
cmp -s "$RS.new" "$RS" || mv "$RS.new" "$RS"; rm -f "$RS.new"
# the pause screen's pictures and the Trick Style pack (data_win.S, with ELF's read-only section)
DS=$HOME/mkdd-linux/data_linux.S
{ sed 's/\.section \.rdata,"dr"/.section .rodata/' data_win.S; echo '    .section .note.GNU-stack,"",@progbits'; } > "$DS.new"
cmp -s "$DS.new" "$DS" || mv "$DS.new" "$DS"; rm -f "$DS.new"

CF="-std=gnu11 -O2 -ffp-contract=off -fwrapv -fno-strict-aliasing -fno-math-errno -fno-trapping-math -I../runtime -I$GEN -I$HOME/mkdd-linux/version"
RTF="$CF -Wall -Wno-unused-function $(pkg-config --cflags sdl2)"
GENF="$CF -w -fomit-frame-pointer"
jobs=()
newer_h() { [ -n "$(find ../runtime ../switch . "$HOME/mkdd-linux/version" -maxdepth 1 -name '*.h' -newer "$1" 2>/dev/null | head -1)" ]; }
for f in ../runtime/*.c ../switch/tev_gen.c ../switch/menu.c ../switch/ui_font.c ../switch/pause_art.c ../switch/charpack_art.c \
         ../switch/hdtex.c ../switch/mods_setup.c main_win.c render_gl.c gl_load.c update_linux.c pad_sdl.c gcadapter_linux.c wincfg.c; do
    o=$OBJ/rt_$(basename "${f%.c}").o
    if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || newer_h "$o"; then jobs+=("gcc $RTF -c $f -o $o"); fi
done
for f in "$GEN"/part_*.c "$GEN"/table.c; do
    o=$OBJ/gen_$(basename "${f%.c}").o
    if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ ../runtime/gc_core.h -nt "$o" ] || [ ../runtime/native.h -nt "$o" ]; then jobs+=("gcc $GENF -c $f -o $o"); fi
done
jobs+=("gcc -c $DS -I../switch -I../assets -o $OBJ/data_linux.o" "gcc -c $RS -I../routes -o $OBJ/routes_data.o")
echo "${#jobs[@]} files to compile"
printf '%s\n' "${jobs[@]}" | xargs -P "$JOBS" -I{} sh -c '{} || exit 255'
# zstd and xz linked in; SDL2 is the system's (libSDL2-2.0.so.0: every desktop distro and SteamOS have it, with their own X11 / Wayland / audio)
BIN=$HOME/mkdd-linux/mkdd-nx
gcc -o "$BIN" "$OBJ"/*.o -lSDL2 -Wl,-Bstatic -lzstd -llzma -Wl,-Bdynamic -lm -lpthread -ldl
# the AppImage: AppRun + the program + desktop entry + icon
APPDIR=$HOME/mkdd-linux/AppDir
rm -rf "${APPDIR:?}"
mkdir -p "$APPDIR/usr/bin"
cp "$BIN" "$APPDIR/usr/bin/mkdd-nx"
cp appimage/AppRun "$APPDIR/AppRun"; chmod +x "$APPDIR/AppRun"
cp appimage/mkdd-nx.desktop appimage/mkdd-nx.png "$APPDIR/"
TOOL=$HOME/bin/appimagetool
if [ -x "$TOOL" ]; then
    ARCH=x86_64 "$TOOL" --appimage-extract-and-run -n "$APPDIR" "$OUT/MKDD-NX-x86_64.AppImage" >/dev/null
    echo "built $OUT/MKDD-NX-x86_64.AppImage ($VER)"
else
    cp "$BIN" "$OUT/mkdd-nx"
    echo "built $OUT/mkdd-nx ($VER; no appimagetool in ~/bin, so no AppImage)"
fi
