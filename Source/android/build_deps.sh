#!/usr/bin/env bash
# Builds the Android dependencies into the work folder: SDL2 2.30.9 (with sdl2-aaudio-fix.patch) and a minimal
# FFmpeg 7.1.5 (H.264 decoder + swscale, for the game's movies). Needs ANDROID_TOOLCHAINS/android-ndk-r27c, cmake,
# make, and the SDL2 and FFmpeg sources (fetched here if missing).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); R=$(cd "$HERE/../.." && pwd)
P=${CATHERINE_ANDROID_WORK:-$R/Build/android}; T=${ANDROID_TOOLCHAINS:-$HOME/toolchains}
NDK=$T/android-ndk-r27c; BIN=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
mkdir -p "$P"; cd "$P"

# libucontext (getcontext/makecontext/swapcontext, which bionic lacks) into the toolchain folder.
if [ ! -f "$T/libucontext/libucontext.a" ]; then
  [ -d "$T/libucontext" ] || git clone --depth 1 https://github.com/kaniini/libucontext "$T/libucontext"
  make -C "$T/libucontext" -s ARCH=aarch64 CC="$BIN/clang --target=aarch64-linux-android29" AR="$BIN/llvm-ar" \
       EXPORT_UNPREFIXED=yes FREESTANDING=no libucontext.a
fi

[ -d SDL2 ] || { git clone --depth 1 --branch release-2.30.9 https://github.com/libsdl-org/SDL.git SDL2; git -C SDL2 apply "$HERE/sdl2-aaudio-fix.patch"; }
cmake -S SDL2 -B sdl2-build -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a \
      -DANDROID_PLATFORM=android-29 -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$P/sdl2-install" -DSDL_STATIC=OFF
cmake --build sdl2-build -j"$(nproc)" && cmake --install sdl2-build

[ -d ffmpeg/ffmpeg-7.1.5 ] || { mkdir -p ffmpeg; curl -L https://ffmpeg.org/releases/ffmpeg-7.1.5.tar.xz | tar -xJ -C ffmpeg; }
mkdir -p ffmpeg/obj; cd ffmpeg/obj
../ffmpeg-7.1.5/configure --prefix="$P/ffmpeg/install" --target-os=android --arch=aarch64 --enable-cross-compile \
  --cc="$BIN/aarch64-linux-android29-clang" --cxx="$BIN/aarch64-linux-android29-clang++" --ar="$BIN/llvm-ar" \
  --ranlib="$BIN/llvm-ranlib" --strip="$BIN/llvm-strip" --nm="$BIN/llvm-nm" --disable-everything --disable-autodetect \
  --disable-programs --disable-doc --disable-static --enable-shared --disable-avformat --disable-avdevice \
  --disable-avfilter --disable-swresample --disable-postproc --enable-decoder=h264 --enable-parser=h264 \
  --enable-swscale --enable-neon
make -j"$(nproc)" && make install
