#!/system/bin/sh
set -eu
cd "$(dirname "$0")/.."
work=$(cat current)
test ! -e "$work/rc"
export HOME=$PWD TMPDIR=$work/tmp WINEPREFIX=$work/p HOM25_NTDLL=$PWD/lib/wine/aarch64-unix/ntdll.so
export HOM25_SERVER_EXE=$PWD/bin/wineserver WINESERVER=$(readlink -f bin/wineserver) WINELOADERNOEXEC=1 WINEDEBUG=-all LD_LIBRARY_PATH=$PWD/game:$PWD/lib/wine/aarch64-unix
if test "$1" = restore; then export HOM25_RESTORE=1; else export KEY="$1" HOLD="$2"; fi
echo "input $*" >>"$work/inputs.log"
tail -1 "$work/frames.log" >>"$work/inputs.log"
timeout 24 "$(readlink -f lib/wine/aarch64-unix/wine)" "$PWD/window.exe" | tee -a "$work/inputs.log"
tail -1 "$work/frames.log" >>"$work/inputs.log"
