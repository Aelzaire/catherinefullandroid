#!/usr/bin/env bash
# Builds libcatherine_shaders.so (NativeAOT, linux-bionic-arm64) with the Android NDK's clang/lld.
# usage: build_android_lib.sh <ndk dir> <output dir>
set -euo pipefail
NDK=$1/toolchains/llvm/prebuilt/linux-x86_64
export PATH=$NDK/bin:$PATH DOTNET_CLI_TELEMETRY_OPTOUT=1
HERE=$(dirname "$(readlink -f "$0")"); cd /tmp  # outside the repository's global.json
dotnet publish "$HERE/ShaderTranslatorAndroid.csproj" -c Release -o "$2" \
  -p:CppCompilerAndLinker=clang -p:ObjCopyName=llvm-objcopy -p:SysRoot="$NDK/sysroot" -p:LinkerFlavor=lld \
  "-p:LinkerArg=--target=aarch64-linux-android29"
