<p align="center">
  <img src="Source/android/apk/res/drawable-nodpi/logo.png" alt="Catherine: Full Body" width="420">
</p>

<h1 align="center">Catherine: Full Body for Android</h1>

An Android build of [ThreeToucansInATrenchcoat](https://github.com/ThreeToucansInATrenchcoat)'s
[Catherine: Full Body PC port](https://github.com/ThreeToucansInATrenchcoat/catherinefullbody), for arm64 handhelds
and phones with Vulkan. It is developed and tested on an **AYN Thor** (Snapdragon 8 Gen 2, Adreno 740, Android 13) and a
**Samsung Galaxy Z Fold 7** (Snapdragon 8 Elite for Galaxy, Adreno 830, Android 16).

> **Credit:** the recompilation, renderer, 60 FPS patches, PC menus and options, prompt artwork and everything else
> that makes the game run are ThreeToucansInATrenchcoat's work. This fork only brings that port to Android.
> Please support and star [the original project](https://github.com/ThreeToucansInATrenchcoat/catherinefullbody).

No game files, keys or copyrighted game content are included. You need your own copy of the game, dumped from your
own Switch.

## Features

Everything from the PC port (60 FPS, native gameplay movement, animation and cameras, 21:9 ultrawide, the in-game
PC options menu, local co-op, updated tutorials), plus:

- **Play from your own XCI or NSP files.** Pick the game (and the optional update) with your console's `prod.keys`. They
  are read where they are, decrypted on the fly. Nothing is extracted or copied. An extracted game folder works too.
- **Shaders translated on the device** the first time you play, in the background, then cached.
- **Switch-layout controls** for handhelds like the Thor (A right, B bottom, X top, Y left), with prompts that match
  the labels, and a choice of Switch, Xbox or PlayStation prompt art in the game's options.
- **Controller vibration** through Android's haptics.
- **Pink Catherine-themed start screen**, with an option to launch straight into the game.
- **In-game menu on Back** (or Select + Start): resume, toggle auto-launch, go back to the game files and saves
  screen, or quit cleanly (saves are finished first).
- **Switch save import and export** (`system_dat`, the same file JKSV and Checkpoint use), so you can carry a save
  between your Switch and Android.
- Sleep/wake and app switching keep the game running.
- **Advanced options tab** in the game's settings: anti-aliasing, internal resolution, shadow and texture quality,
  FMV interpolation, classic font, skip intro (no startup logos) and disable cutscene watermark.
- **Fills wide phone screens.** The picture matches the screen's shape up to 21:9. Wider screens get thin side bars.
- **On-screen touch controls** that show when no controller is connected, with an editor to move and resize them.
- **Western, Japanese and Chinese/Korean releases**, found automatically from the game files. The Western release
  works with or without the 1.0.1 update.
- **Saves survive an uninstall.** A copy is kept in `Documents/Catherine Full Body`, and it is restored automatically
  after a reinstall.

## Changelog

### v0.5.2: launch crash fix
- **Fixed a random crash at launch.** Since v0.5.1 the game could sometimes close by itself right as it started,
  until it was opened again. The new audio setup swapped its sound stream at the same moment the game checked it.
  That can no longer happen. Audio and its delay are the same as in v0.5.1.
- **Fewer "assets.pak" memory errors at launch.** If the game files can't be opened because the phone is briefly
  short on memory, the game now waits and tries again instead of stopping.
- **Better crash reports.** If the game closes unexpectedly, the next log says why, including Android's own crash
  report, and the log from that run is kept as `catherine-log-previous.txt` next to the new one.

Thanks to everyone who kept testing and sending logs.

### v0.5.1: audio fixes
- **Less audio delay.** Some phones refused Android's low-latency audio path, which
  added well over 100 ms between an action and its sound. The game now asks for audio the same way emulators do, so
  those phones get the fast path too. Phones that already had it are unchanged.
- **No more crackling or choppy audio on phones with large audio buffers.** The game now feeds audio at a steady
  rate and keeps a small reserve sized to the phone.
- **Audio adapts when the output changes**, for example when headphones or Bluetooth connect mid-game.
- **Fixed a crash in the Stray Sheep** that could happen on some devices.
- The log now reports the audio delay, to help with bug reports.

Thanks to everyone who sent logs and videos.

### v0.5
> **Experimental:** the Japanese, Chinese/Korean and update-free Western versions haven't been tested on a device
> yet. If you play one of them, please let us know how it goes, working or not, in the
> [issues](../../issues) or on Reddit.

- **More game versions.** The Western release now works with or without the 1.0.1 update, and the Japanese and
  Chinese/Korean releases work too, the same versions the PC port supports. The game finds the region by itself
  from your files; there's nothing to set.
- The start screen lists the supported versions, and the update is now optional.

### v0.4: major update
Brings in the PC port's 2.0 release, plus Android fixes and new features.

**From the PC port**
- Native gameplay 2.0: movement, animation and cameras run natively at 60 FPS everywhere, including puzzles,
  cutscenes and Rapunzel. This replaces this port's own Rapunzel fix.
- Native 21:9 ultrawide support, with the HUD, menus, dialogue, tutorials and cutscenes laid out for the wider picture.
- The new **Advanced** tab in the game's options menu:
  - Image quality: anti-aliasing (FXAA, SMAA, MSAA up to 8x), internal resolution, shadow resolution and
    filtering, anisotropic filtering, depth of field quality, distortion filter.
  - General: FMV interpolation (smoother cutscene videos), classic font, **skip intro** (skips the startup logos),
    and **disable cutscene watermark**.

**New on Android**
- The picture fills the screen automatically, up to 21:9 (for example 20:9 phones and the Galaxy Z Fold cover
  screen). 16:9 devices like the AYN Thor are unchanged.
- Character skinning runs on the CPU on ARM, as the PC port now does. Without it the new version drew broken geometry.
- A copy of your save is kept in `Documents/Catherine Full Body` (the previous one as `save.dat.bak`). It is
  restored automatically if the app's own save is missing, for example after a reinstall. Android also offers to keep
  the app's data when you uninstall.
- On-screen controls editor: move and resize the touch controls from the start screen or the paused menu.
- Works on phones where the game's usual memory address is taken (for example the Galaxy Z Fold 7).
- The in-game Back menu opens from a handheld's own Back button and from gamepads with a separate Select key.
- Supersampling is hidden on Android, as it is too heavy for a phone GPU.
- The game stays in landscape regardless of the rotation lock.

### v0.3
- On-screen touch controls in the Switch layout, shown automatically when no controller is connected.
- Always landscape.
- Rapunzel: fixed the climber jumping ahead and back on block steps.
- Audio buffer sized per device.

### v0.2
- First release: plays from XCI/NSP or an extracted folder, on-device shader translation, Switch-layout controls,
  vibration, in-game Back menu, save import and export.

## Screenshots

Captured on an AYN Thor.

| | |
| --- | --- |
| ![The pink start screen](screenshots/android/start-screen.webp)<br>Start screen | ![The in-game Back menu](screenshots/android/in-game-menu.webp)<br>In-game Back menu |
| ![Xbox button prompts in the options](screenshots/android/xbox-prompts.webp)<br>Xbox prompt style | ![Switch prompts and 60 FPS in the display options](screenshots/android/switch-prompts-60fps.webp)<br>Switch prompts, 60 FPS |
| ![The title screen](screenshots/android/title-screen.webp)<br>Title screen | |

Galaxy Z Fold 7, 21:9 with the on-screen controls:

| | |
|---|---|
| ![A puzzle stage at 21:9 with the on-screen controls](screenshots/android/fold-ultrawide-puzzle.webp)<br>21:9 gameplay, on-screen controls | ![The on-screen controls over the opening screen](screenshots/android/fold-touch-controls.webp)<br>On-screen controls |
| ![The on-screen controls editor](screenshots/android/fold-touch-editor.webp)<br>On-screen controls editor | |

## Supported game versions

The same versions as the PC port. The region is found automatically from your files.

| Release | Update |
| --- | --- |
| **Western** (North America / Europe), title ID `0100BF00112C0000` | Optional: **1.0.1** or 1.0.1a (`0100BF00112C0800`) |
| **Japanese** | Base game only (updates are ignored) |
| **Chinese / Korean** | Base game only (updates are ignored) |

Other versions won't load, and the start screen says what's wrong if the files don't match.

## How to get the game running

### What you need

- An arm64 Android device with Vulkan 1.3 (Android 10 or newer). Around 16 GB of free space for the game files.
- Your own dump of the game in one of these forms:
  - **a base game NSP or XCI**, optionally with the 1.0.1 update NSP (Western release only), or
  - **an XCI with the 1.0.1 update built in**, or
  - **an extracted folder** with `exefs` and `romfs` (with the update applied, if you use it).
- **`prod.keys`** from your own console (only for XCI/NSP files), dumped with Lockpick_RCM.

NSZ/XCZ compressed files aren't supported; decompress them to NSP/XCI first.

### Steps

1. **Install the app.** Download `CatherineFullBody.apk` from the [releases](../../releases) page and install it
   (allow installs from your browser or file manager when Android asks).
2. **Copy your files to the device.** Put the XCI/NSP files (or the extracted folder) and `prod.keys` in one folder,
   for example `Games/Catherine`. Internal storage or an SD card both work. `prod.keys` is also found automatically
   in `switch/prod.keys`, where emulators keep it.
3. **Open Catherine Full Body** and tap **Choose game files**.
4. **Allow "All files access"** when asked, then come back to the app. This lets the game read your files where they
   are.
5. **Pick your files.** The easiest way is **Choose folder** on the folder from step 2: the game, update and keys
   are filled in from it. You can also pick each file with the Game, Update and Keys buttons. The update is optional.
   If your XCI has the update built in, the Update button greys out by itself. Tap **Use these files**.
6. **Tap Play.** The first start prepares the game (a few seconds) and translates shaders in the background, so the
   first minutes can stutter a little. Later starts are quick.

To carry on a Switch save, tap **Import save** on the start screen and pick your `system_dat` (or a JKSV zip
holding it) before playing. **Export save** writes it back out for your Switch.

### Tips

- Press **Back** (or Select + Start) in the game for the menu: resume, launch-straight-in toggle, game files &
  saves, quit.
- Tick **Launch straight into the game** to skip the start screen. If the files go missing or fail to open, it
  pauses itself until the game starts again.
- Button prompt style (Switch, Xbox, PlayStation) is in the game's own options menu.

### If something goes wrong

| Message | What to do |
| --- | --- |
| "This version of Catherine: Full Body is not supported" | The files are a version the PC port doesn't support either. Check the table above. |
| "Only an update was found" | Add the base game XCI or NSP as well as the update. |
| "prod.keys has no ..." | Your keys are older than the game. Dump them again from an up-to-date console. |
| "personalized ticket" | That NSP's ticket is tied to the console that bought it. Use a dump with a common ticket. |
| "can't be opened by path" | Pick the file from the device's storage rather than Recent, or use Choose folder. |

## Building from source

See [Source/android/README.md](Source/android/README.md). The Android build compiles the PC port's own sources with
the Android NDK, and adds the start screen, the XCI/NSP reader and on-device shader translation
(`Source/shader_translator_android/`).

For the Windows and Linux PC port, its features, screenshots and build instructions, see
[the original repository](https://github.com/ThreeToucansInATrenchcoat/catherinefullbody).
