#!/system/bin/sh
set -eu
aot=$HOME/live/aot9
cache_name=devilmaycry5.exe-0029122912582b5f-0000000000000000
cache="$aot/cache/$cache_name"
mkdir -p "$aot/cache" "$aot/config/AppConfig" "$aot/codemap/new"
printf '%s\n' '{"Config":{}}' >"$aot/config/Config.json"
export FEX_APP_CONFIG_LOCATION='Z:\live\aot9\config\'
export FEX_APP_CACHE_LOCATION='Z:\live\aot9\'
export FEX_SILENTLOG=0
check_inputs() {
    cd "$HOME"
    sha256sum game/DevilMayCry5.exe live/fex-arm64.bin live/fexofc.exe live/addresses.bin >"$work/inputs.sha256" || return 1
    test "$(cut -c1-64 "$work/inputs.sha256" | head -n1)" = 1ba17bb03b4666be03e42fe04f214bea23898765a2d37934da73b045320ac6d5
}
cached() {
    test -s "$cache" && test -f "$aot/active.sha256" && cmp -s "$work/inputs.sha256" "$aot/active.sha256" && sha256sum -c "$aot/output.sha256"
}
prepare() {
    check_inputs || return 1
    test ! -L "$sys/libarm64ecfex.dll" || return 1
    cp "$HOME/live/fex-arm64.bin" "$sys/libarm64ecfex.dll" || return 1
    if cached; then
        echo "HOM25 cached ARM64"
        return 0
    fi
    mkdir "$work/compiled" || return 1
    echo "HOM25 offline start $(date +%s)"
    FEX_ENABLECODECACHINGWIP=0 timeout -k 3 180 "$lib/libversion.so" "$HOME/live/fexofc.exe" generate --outdir "Z:\\${work##*/}\\compiled" 'Z:\live\addresses.bin' >"$work/compile.log" 2>&1 || return 1
    out="$work/compiled/$cache_name"
    test -s "$out" && test "$(head -c4 "$out")" = FXCC || return 1
    grep -q 'Successfully populated cache' "$work/compile.log" || return 1
    echo "HOM25 offline done $(date +%s)"
    mv "$out" "$cache" || return 1
    sha256sum "$cache" >"$aot/output.sha256" || return 1
    cp "$work/inputs.sha256" "$aot/active.sha256" || return 1
    wc -c "$cache"
}
if prepare; then
    export FEX_ENABLECODECACHINGWIP=1
    echo 'HOM25 offline cache enabled'
else
    echo 'HOM25 offline setup failed, using original runtime'
    timeout -k 1 4 "$WINESERVER" -k >/dev/null 2>&1 || :
    unset FEX_ENABLECODECACHINGWIP FEX_APP_CACHE_LOCATION FEX_APP_CONFIG_LOCATION FEX_SILENTLOG
    test ! -L "$sys/libarm64ecfex.dll"
    cp ../hg02/usr/lib/wine/aarch64-windows/libarm64ecfex.dll "$sys/"
fi
