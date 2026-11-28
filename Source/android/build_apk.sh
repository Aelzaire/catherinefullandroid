#!/usr/bin/env bash
# Package libmain.so, libcatherine_shaders.so, SDL2 and FFmpeg into a signed APK without Gradle.
# CATHERINE_ANDROID_WORK: the native build's work folder (default Build/android). ANDROID_TOOLCHAINS: default ~/toolchains
# (sdk with build-tools 35.0.0 and platforms/android-34, android-ndk-r27c). Signs with KEYSTORE (default: a debug key
# made in the work folder). The game's own files are never packaged: players choose theirs in the app.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); R=$(cd "$HERE/../.." && pwd)
P=${CATHERINE_ANDROID_WORK:-$R/Build/android}; T=${ANDROID_TOOLCHAINS:-$HOME/toolchains}
A=$HERE/apk; SDK=$T/sdk; BT=$SDK/build-tools/35.0.0; JAR=$SDK/platforms/android-34/android.jar
W=$P/apk-work; rm -rf "$W"; mkdir -p "$W/classes" "$W/dex" "$W/lib/arm64-v8a" "$W/assets/bundled"
cp -r "$R/Source/CathAssets" "$W/assets/bundled/"   # the port's own prompt art and tutorials
"$BT/aapt2" compile --dir "$A/res" -o "$W/res.zip"
"$BT/aapt2" link -o "$W/base.apk" -I "$JAR" --manifest "$A/AndroidManifest.xml" --java "$W/gen" "$W/res.zip" --auto-add-overlay -A "$W/assets"
javac -nowarn --release 8 -g -encoding UTF-8 -cp "$JAR" -d "$W/classes" $(find "$A/src" "$W/gen" -name '*.java') 2>&1 | grep -v "^Note:\|warning" || true
"$BT/d8" --release --min-api 29 --lib "$JAR" --output "$W/dex" $(find "$W/classes" -name '*.class')
cp "$P/out/libmain.so" "$P/sdl2-install/lib/libSDL2.so" "$P/ffmpeg/install/lib/libavcodec.so" "$P/ffmpeg/install/lib/libavutil.so" \
   "$P/ffmpeg/install/lib/libswscale.so" "$P/out/shaderlib/libcatherine_shaders.so" "$W/lib/arm64-v8a/"
NDKBIN=$T/android-ndk-r27c/toolchains/llvm/prebuilt/linux-x86_64/bin
for f in "$W"/lib/arm64-v8a/*.so; do "$NDKBIN/llvm-strip" --strip-unneeded "$f"; done
cp "$W/base.apk" "$W/unsigned.apk"
(cd "$W/dex" && zip -q "$W/unsigned.apk" classes.dex)
(cd "$W" && zip -q -r "$W/unsigned.apk" lib)
"$BT/zipalign" -f -p 16 "$W/unsigned.apk" "$W/aligned.apk"
KS=${KEYSTORE:-$P/debug.keystore}; KS_PASS=${KEYSTORE_PASS:-android}; KS_ALIAS=${KEYSTORE_ALIAS:-debug}
[ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storepass "$KS_PASS" -keypass "$KS_PASS" -alias "$KS_ALIAS" -keyalg RSA \
    -keysize 2048 -validity 10000 -dname "CN=Catherine Port Debug" >/dev/null 2>&1
mkdir -p "$P/out"
"$BT/apksigner" sign --ks "$KS" --ks-key-alias "$KS_ALIAS" --ks-pass "pass:$KS_PASS" --key-pass "pass:$KS_PASS" --out "$P/out/CatherineFullBody.apk" "$W/aligned.apk"
ls -la "$P/out/CatherineFullBody.apk"
