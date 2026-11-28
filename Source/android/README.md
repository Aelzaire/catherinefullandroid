# Building the Android port

The Android build compiles the same unit list as the PC port (`Source/build-manifest.json`) for arm64 Android with the
NDK, links it as `libmain.so` behind SDL2's Android activity, and adds:

- `Source/shader_translator_android/`: the shader translator, game-folder setup and XCI/NSP reader as a NativeAOT
  library (`libcatherine_shaders.so`), since Android has no separate setup program.
- `apk/`: the Java side (start screen, "Choose game files" screen, in-game Back menu, vibration, SDL's activity).
- `native/`: Android stubs, crash log and profiler hooks. `shim/`: headers that map the PC build's x86 intrinsics and
  a few desktop libraries onto Android (with [sse2neon](https://github.com/DLTcollab/sse2neon)).

## Toolchain

Put these in `ANDROID_TOOLCHAINS` (default `~/toolchains`):

| Folder | What |
| --- | --- |
| `android-ndk-r27c` | Android NDK r27c |
| `sdk` | Android SDK with `build-tools/35.0.0` and `platforms/android-34` |
| `sse2neon` | https://github.com/DLTcollab/sse2neon |
| `libucontext` | https://github.com/kaniini/libucontext (cloned and built by `build_deps.sh` if missing) |
| `Vulkan-Headers` | https://github.com/KhronosGroup/Vulkan-Headers |

Also needed: Python 3, CMake, make, a JDK (javac, keytool), and the .NET 10 SDK for the NativeAOT library.

## Build

```sh
Source/android/build_all.sh
```

This builds SDL2 2.30.9 and a minimal FFmpeg 7.1.5 once (`build_deps.sh`), then `libmain.so` (`build_native.py`),
`libcatherine_shaders.so` (`Source/shader_translator_android/build_android_lib.sh`) and the APK (`build_apk.sh`).
Everything goes to `CATHERINE_ANDROID_WORK` (default `Build/android`); the APK is `out/CatherineFullBody.apk`.

The APK is signed with a debug key made on first build. Set `KEYSTORE`, `KEYSTORE_PASS` and `KEYSTORE_ALIAS` to sign
with your own. Installing an APK signed with a different key over an existing install needs an uninstall first (export
your save from the start screen before that).

No game files, keys or decrypted content are part of the build or the APK. Players choose their own on the device.
