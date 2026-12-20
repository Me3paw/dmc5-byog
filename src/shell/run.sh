#!/system/bin/sh
set -eu
umask 077
ulimit -c 0
cd "$(dirname "$0")/.."
export HOME="$PWD"
lib=$HOM25_NATIVE
if test "$#" = 1; then exec "$lib/libbudget.so" "$1"; fi
test "$#" = 2 && test "$2" = monitored && test -n "$HOM25_LIMIT_LOG" || exit 101
test -x "$lib/libversion.so"
ln -sfn "$lib/libversion.so" lib/wine/aarch64-unix/wine
test -x "$lib/libversion.so"
ln -sfn "$lib/libwineserver.so" bin/wineserver
work=$(mktemp -d "$PWD/session.XXXXXXXX")
echo "$work" >current
echo "$work" >live/active
export HOM25_CLOCK=on
if test -e "$PWD/live/stock-clock"; then export HOM25_CLOCK=off; fi
echo "$work"
export HOM25_OUT="$work" WINEPREFIX="$work/p" TMPDIR="$work/tmp"
mkdir "$TMPDIR"
cp -R seed "$WINEPREFIX"
sys="$WINEPREFIX/drive_c/windows/system32"
cp ../hg02/usr/lib/wine/aarch64-windows/libarm64ecfex.dll "$sys/"
printf 'disable\n' > "$WINEPREFIX/.update-timestamp"
for dir in lib/wine/aarch64-windows display extra; do
    for file in "$PWD/$dir"/*; do
        case "$file" in
          *.dll|*.drv|*.exe|*.sys) ln -sfn "$file" "$sys/" ;;
        esac
    done
done
mkdir "$sys/wbem"
ln -s "$PWD"/extra/wbem*.dll "$sys/wbem/"
printf '%s\n' '' '[Software\\Wine\\Drivers]' '"Graphics"="null"' '"Audio"="alsa"' >>"$WINEPREFIX/user.reg"
mkdir "$WINEPREFIX/dosdevices"
ln -s ../drive_c "$WINEPREFIX/dosdevices/c:"
ln -s "$PWD" "$WINEPREFIX/dosdevices/z:"
if test ! -d live/player/users; then
    mkdir -p live/player/users/public/documents
fi
ln -s "$PWD/live/player/users" "$WINEPREFIX/drive_c/users"
export HOM25_NTDLL="$PWD/lib/wine/aarch64-unix/ntdll.so"
export HOM25_SERVER_EXE="$PWD/bin/wineserver"
export WINESERVER="$lib/libwineserver.so" WINELOADERNOEXEC=1
export WINEDEBUG=-all,err+all,+loaddll
export WINEDLLOVERRIDES='wbemprox,mscoree,mshtml,winemenubuilder.exe,winedbg.exe=;dxgi,d3d11,xinput1_3=n'
export TU_DEBUG=sysmem
export LD_LIBRARY_PATH="$lib:$PWD/live:$PWD/game:$PWD/lib/wine/aarch64-unix"
export ALSA_CONFIG_PATH="$work/aaudio.conf" ALSA_PLUGIN_DIR="$lib"
echo 'pcm.!default { type hom27 }' >"$ALSA_CONFIG_PATH"
export DXVK_LOG_PATH="$work" DXVK_LOG_LEVEL=info DXVK_STATE_CACHE_PATH="$PWD/game"
latency=1
if test -f "$HOME/live/latency-two"; then latency=2; fi
export DXVK_CONFIG="dxvk.numCompilerThreads = 3; d3d11.floatControls = False; dxvk.useRawSsbo = False; dxgi.syncInterval = 0; dxgi.maxFrameLatency = $latency; dxgi.maxFrameRate = 60; dxgi.maxDeviceMemory = 1152; dxgi.maxSharedMemory = 1152"
export WINE_DISABLE_FULLSCREEN_HACK=1
export HOM25_WIDTH=1030 HOM25_HEIGHT=748
exe=DevilMayCry5.exe
if test "$1" = game && test ! -f "$HOME/live/no-aot"; then
    . "$HOME/live/prepare.sh"
fi
cd game
watch_pid=
if test "$1" = game; then
    (
        cd "$HOME"
        count=0
        for tick in $(seq 1 200); do
            sleep 1
            test ! -f "$work/rc" || break
            test -e "$work/frames.log" || continue
            total=$(grep -c "Surface does not allow swapchain creation" "$work/stderr" || :)
            if test "$total" -gt "$count"; then
                count=$total
                /system/bin/sh live/key.sh restore 180 >>"$work/restore.log" 2>&1 || :
            fi
        done
    ) </dev/null &
    watch_pid=$!
fi
stop_lab() {
    if test -n "$watch_pid"; then kill "$watch_pid" 2>/dev/null || :; fi
    timeout -k 1 3 "$WINESERVER" -k >/dev/null 2>&1 || :
}
trap stop_lab EXIT
rc=0
"$lib/libversion.so" "$PWD/$exe" >"$work/stdout" 2>"$work/stderr" || rc=$?
stop_lab
trap - EXIT
tail -16 "$work/stderr"
head -c 1300 "$work/stdout"
echo "rc=$rc"
echo "$rc" >"$work/rc"
exit "$rc"
