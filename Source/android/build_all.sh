#!/usr/bin/env bash
# Full Android build: dependencies (once), libmain.so, libcatherine_shaders.so, then the APK in <work>/out.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); R=$(cd "$HERE/../.." && pwd)
P=${CATHERINE_ANDROID_WORK:-$R/Build/android}; T=${ANDROID_TOOLCHAINS:-$HOME/toolchains}
[ -f "$P/sdl2-install/lib/libSDL2.so" ] && [ -f "$P/ffmpeg/install/lib/libavcodec.so" ] && [ -f "$T/libucontext/libucontext.a" ] || "$HERE/build_deps.sh"
JOBS=${JOBS:-$(nproc)} python3 "$HERE/build_native.py"
"$R/Source/shader_translator_android/build_android_lib.sh" "$T/android-ndk-r27c" "$P/out/shaderlib"
"$HERE/build_apk.sh"
