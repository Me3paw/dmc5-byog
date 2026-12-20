#!/system/bin/sh
set -eu
cd "$(dirname "$0")/.."
work=$(cat live/active)
test -n "$work" && test -d "$work/p"
export WINEPREFIX="$work/p" TMPDIR="$work/tmp"
timeout 4 bin/wineserver -k
