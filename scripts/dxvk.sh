#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
tool=$root/patches/dxvk
cache=$1/cache
export PATH="$1/build/ec/bin:$PATH"
cd "$cache"
sha256sum -c "$tool/inputs.sha256"
components=(
    "include/spirv KhronosGroup/SPIRV-Headers 8b246ff75c6615ba4532fe4fde20f1be090c3764"
    "include/vulkan KhronosGroup/Vulkan-Headers 234c4b7370a8ea3239a214c9e871e4b17c89f4ab"
    "subprojects/libdisplay-info doitsujin/libdisplay-info 275e6459c7ab1ddd4b125f28d0440716e4888078"
)
stage=$1/build/dxvk
mkdir -p "$stage"
if [[ ! -e "$stage/source" ]]; then
    src=$(mktemp -d "$stage/src.XXXXXXXX")
    tar -xf source.tar.gz --strip-components=1 -C "$src"
    for row in "${components[@]}"; do
        read -r dest repo hash <<<"$row"
        tar -xf "$hash.tar.gz" --strip-components=1 -C "$src/$dest"
    done
    cd "$src"
    for p in adreno clock pools; do
        patch --batch --forward --fuzz=0 -p1 <"$tool/$p.patch"
    done
    sed -n '/^--- a\/src\/wsi\/win32\/wsi_platform_win32.cpp$/,$p' "$tool/adreno.patch" | patch --batch --fuzz=0 -R -p1
    grep -Fq 'return { VK_KHR_WIN32_SURFACE_EXTENSION_NAME };' src/wsi/win32/wsi_platform_win32.cpp
    mv "$src" "$stage/source"
fi
cd "$stage/source"
optimizations=(-Doptimization=3 "-Dc_args=-march=armv8.1-a+lse -mno-outline-atomics" "-Dcpp_args=-march=armv8.1-a+lse -mno-outline-atomics")
meson setup ../out --buildtype=release --cross-file build-winarm64ec.txt -Denable_d3d8=false -Denable_d3d9=false -Denable_d3d10=false -Db_lto=false "${optimizations[@]}" -Dstrip=true -Dcpp_link_args=-Wl,--no-insert-timestamp
nice -n 8 ninja -C ../out -j "${JOBS:-4}"
cp ../out/src/{d3d11/d3d11,dxgi/dxgi}.dll "$stage/"
cd "$stage"
sha256sum dxgi.dll d3d11.dll
