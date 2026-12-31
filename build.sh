#!/usr/bin/env bash
# Pakai:  ANDROID_NDK=/path/ke/ndk ./build.sh
set -euo pipefail
: "${ANDROID_NDK:?set ANDROID_NDK ke folder NDK}"
cd "$(dirname "$0")"
for f in third_party/zygisk/zygisk.hpp third_party/imgui/imgui.h \
         third_party/imgui/backends/imgui_impl_opengl3.cpp third_party/Dobby/include/dobby.h; do
  [ -f "$f" ] || { echo "Kurang: $f  (lihat README.md bagian Dependensi)"; exit 1; }
done
cmake -S . -B build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
rm -rf pack && mkdir -p pack/zygisk
cp module/module.prop pack/
cp -r module/META-INF pack/
cp build/arm64-v8a.so pack/zygisk/arm64-v8a.so
rm -f motormenu_zygisk.zip
(cd pack && zip -r9 ../motormenu_zygisk.zip .)
echo "Selesai: $(pwd)/motormenu_zygisk.zip"
