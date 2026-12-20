#!/usr/bin/env bash
set -euo pipefail
umask 077
src=$(cd "$(dirname "$0")/../src" && pwd)
build=$1/build
out=$2
sdk=${ANDROID_HOME:-$HOME/Android/Sdk}
ndk=$sdk/ndk/28.2.13676358
tools=$sdk/build-tools/36.0.0
jar=$sdk/platforms/android-34/android.jar
ec=$build/ec/bin/arm64ec-w64-mingw32-clang
x64=$build/ec/bin/x86_64-w64-mingw32-clang
cc=$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang
native=$src/native
export TMPDIR="$out" PATH="${JAVA_HOME:?Set JAVA_HOME to JDK 17}/bin:$PATH"
cd "$out"
lib=$out/lib/arm64-v8a
mkdir -p "$lib" classes
cp "$src"/shell/*.sh assets/
for f in assets/*.sh; do sh -n "$f"; done
cp "$build"/dxvk/{d3d11,dxgi}.dll assets/
cp "$build/fex/windows/Bin/libarm64ecfex.dll" assets/fex-arm64.bin
cp "$build/fex/fexofc.exe" assets/
cp "$build/wine/lib/wine/aarch64-unix/ntdll.so" "$lib/libntdll.so"
cp "$build/wine/bin/wineserver" "$lib/libwineserver.so"
patchelf --page-size 16384 --add-needed libserverpath.so --add-rpath '$ORIGIN' "$lib/libwineserver.so"
"$ec" -DHOM25_FRAME_END -ffreestanding -fno-stack-protector -Wall -Wextra -Werror -O3 -DHOM25_NATIVE_CLOCK -march=armv8.1-a+lse -mno-outline-atomics -I"$out" -I"$native" -c "$src/controller/xinput.c" -o xinput.obj
"$ec" -shared -Wl,--no-insert-timestamp xinput.obj "$src/controller/pad.def" -o assets/xinput1_3.dll
"$x64" -ffreestanding -fasynchronous-unwind-tables -fno-stack-protector -Wall -Werror -O2 -c "$src/controller/window.c" -o window.obj
"$build/ec/bin/lld-link" /timestamp:0 /entry:entry /subsystem:console /nodefaultlib /out:window.exe window.obj "$build/ec/x86_64-w64-mingw32/lib/"lib{kernel32,user32,msvcrt}.a
cmake=$sdk/cmake/3.22.1/bin/cmake
"$cmake" -S "$build/adrenotools" -B "$build/driver" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON
"$cmake" --build "$build/driver" -j "${JOBS:-4}"
cp "$build/driver/libadrenotools.so" "$build"/driver/src/hook/*.so "$lib/"
flags=(-std=gnu11 -DHOM25_OBSERVE=1 -Wall -Werror -Wl,-z,max-page-size=16384 -Wl,-z,defs)
"$cc" "${flags[@]}" -O2 -fPIE -pie "$native/entry.c" -ldl -o "$lib/libversion.so"
"$cc" "${flags[@]}" -O2 -fPIC -shared "$native/serverpath.c" -ldl -o "$lib/libserverpath.so"
"$cc" "${flags[@]}" -O3 -fPIE -pie "$native/guard.c" -llog -o "$lib/libbudget.so"
flags+=(-O3 -fPIC -shared)
"$cc" "${flags[@]}" "$native/view.c" "$native/publisher.c" -landroid -llog -lEGL -lGLESv2 -o "$lib/libhom25view.so"
"$cc" "${flags[@]}" -I"$build/adrenotools/include" "$native/wsi-live.c" -L"$lib" -ladrenotools -Wl,-soname,libvulkan.so.1 -lmediandk -landroid -ldl -llog -o assets/libvulkan.so.1
ln -s /usr/include/alsa alsa
plugin=libasound_module_pcm_hom27.so
"$cc" "${flags[@]}" -DPIC -I. -Wl,-soname,$plugin "$native/aaudio.c" -L"$build" -lasound -laaudio -llog -o "$lib/$plugin"
javac --release 8 -classpath "$jar" -d classes "$src"/android/*.java
"$tools/d8" --lib "$jar" --min-api 29 --output "$out" classes/io/github/dmc5byog/player/*.class
"$tools/aapt2" link -I "$jar" -A assets --manifest "$src/android/AndroidManifest.xml" -o package.apk
zip -q package.apk classes.dex lib/arm64-v8a/*.so
"$tools/zipalign" -f -P 16 4 package.apk aligned.apk
key=$1/local.p12
if [[ ! -e $key ]]; then
    keytool -genkeypair -keystore "$key" -storetype PKCS12 -alias local -storepass:env BYOG_PASS -keyalg RSA -keysize 3072 -validity 10000 -dname "CN=Local BYOG"
fi
"$tools/apksigner" sign --ks "$key" --ks-pass env:BYOG_PASS --ks-key-alias local --out player.apk aligned.apk
"$tools/apksigner" verify --print-certs player.apk
"$tools/aapt2" dump badging player.apk | grep -E '^package:|^launchable-activity:|^native-code:'
