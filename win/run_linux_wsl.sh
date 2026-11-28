#!/bin/bash
# Test the Linux AppImage in WSL (WSLg) before a release: win/run_linux_wsl.sh [seconds]
# Copies build-linux/MKDD-NX-x86_64.AppImage to ~/mkdd-test in Ubuntu-24.04 (its own config, save and logs),
# links build-win/run/GM4E01.iso next to it and runs it on the GPU. WSL's d3d12 driver reports only
# GL 4.1 on older cards, so the version is overridden to 4.5: what the renderer uses is there.
# With a time limit the game is closed after that many seconds (a clean exit: logs written).
if [ -n "$WINDIR" ] && [ -z "$MKDD_IN_WSL" ]; then
    w=$(cd "$(dirname "$0")" && pwd -W); d="/mnt/$(echo "${w:0:1}" | tr 'A-Z' 'a-z')${w:2}"
    exec env MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- env MKDD_IN_WSL=1 bash "$d/run_linux_wsl.sh" "$@" </dev/null
fi
ROOT=$(cd "$(dirname "$0")/.." && pwd)
T=$HOME/mkdd-test
mkdir -p "$T/config"
cp "$ROOT/build-linux/MKDD-NX-x86_64.AppImage" "$T/"
[ -e "$T/GM4E01.iso" ] || ln -s "$ROOT/build-win/run/GM4E01.iso" "$T/GM4E01.iso"
cd "$T"
export GALLIUM_DRIVER=d3d12 MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450 APPIMAGE_EXTRACT_AND_RUN=1
if [ -n "$1" ]; then timeout -s INT -k 20 "$1" ./MKDD-NX-x86_64.AppImage >run.out 2>&1; else ./MKDD-NX-x86_64.AppImage >run.out 2>&1; fi
echo "exit $?; logs in \\wsl.localhost\Ubuntu-24.04$T/logs"
grep -E "OpenGL|first game|present:|exit:" logs/mkdd.log | tail -6
