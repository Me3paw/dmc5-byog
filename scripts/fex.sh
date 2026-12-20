#!/usr/bin/env bash
set -euo pipefail
umask 077
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1/build/fex
src=$out/fex-source
sdk=$1/build/ec
report=$out
patch=$root/patches/compiler-init.patch
commit=e869aa644a16e4332cdc15c1ea0b4d13d482385d
mkdir -p "$out" "$report"
export TMPDIR=$out
export PATH="$sdk/bin:$PATH"
if [[ ! -d $src/.git ]]; then
    git clone --depth 1 --branch FEX-2608 https://github.com/FEX-Emu/FEX.git "$src"
fi
test "$(git -C "$src" rev-parse HEAD)" = "$commit"
git -C "$src" submodule update --init --depth 1 --jobs 4 \
    External/fmt External/range-v3 External/rpmalloc External/unordered_dense External/xxhash Source/Common/cpp-optparse
if git -C "$src" apply --check "$patch" 2>/dev/null; then
    git -C "$src" apply "$patch"
else
    git -C "$src" apply -R --check "$patch"
fi
git -C "$src" diff --binary --exit-code -- . ':!Source/Tools/FEXOfflineCompiler/Main.cpp'
cmake -S "$src" -B "$out/windows" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$src/Data/CMake/toolchain_mingw.cmake" -DMINGW_TRIPLE=arm64ec-w64-mingw32 \
    -DENABLE_LTO=OFF -DENABLE_CCACHE=OFF -DENABLE_JEMALLOC_GLIBC_ALLOC=OFF -DENABLE_ASSERTIONS=OFF \
    -DTUNE_CPU=none -DBUILD_TESTING=OFF -DCMAKE_DISABLE_FIND_PACKAGE_fmt=TRUE 2>&1 | tee "$report/configure.log"
nice -n 9 cmake --build "$out/windows" --target FEXOfflineCompiler arm64ecfex --parallel "${JOBS:-4}" 2>&1 | tee "$report/build-tools.log"
cp "$out/windows/Bin/FEXOfflineCompiler64.exe" "$out/fexofc.exe"
python3 -B - "$commit" "$out/windows/Bin/libarm64ecfex.dll" "$out/fexofc.exe" <<'PY'
import sys
from pathlib import Path

expected = bytes.fromhex(sys.argv[1])
for path in map(Path, sys.argv[2:]):
    if expected not in path.read_bytes():
        raise SystemExit(f"Missing common FEX version bytes in {path}")
PY
sha256sum "$out/windows/Bin/libarm64ecfex.dll" "$out/fexofc.exe" "$patch" | tee "$report/matched-tools.sha256"
