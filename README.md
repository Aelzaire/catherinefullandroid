<p align="center">
  <img src="Source/android/apk/res/drawable-nodpi/logo.png" alt="Catherine: Full Body" width="420">
</p>

<h1 align="center">Catherine: Full Body for Android</h1>

An Android build of [ThreeToucansInATrenchcoat](https://github.com/ThreeToucansInATrenchcoat)'s
[Catherine: Full Body PC port](https://github.com/ThreeToucansInATrenchcoat/catherinefullbody), for arm64 handhelds
and phones with Vulkan. It is developed and tested on an **AYN Thor** (Snapdragon 8 Gen 2, Adreno 740, Android 13).

> **Credit:** the recompilation, renderer, 60 FPS patches, PC menus and options, prompt artwork and everything else
> that makes the game run are ThreeToucansInATrenchcoat's work. This fork only brings that port to Android.
> Please support and star [the original project](https://github.com/ThreeToucansInATrenchcoat/catherinefullbody).

No game files, keys or copyrighted game content are included. You need your own copy of the game, dumped from your
own Switch.

## Features

Everything from the PC port (60 FPS, the in-game PC options menu, local co-op, updated tutorials), plus:

- **Play from your own XCI or NSP files.** Pick the game and the 1.0.1 update with your console's `prod.keys`. They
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

## Screenshots

Captured on an AYN Thor.

| | |
| --- | --- |
| ![The pink start screen](screenshots/android/start-screen.webp)<br>Start screen | ![The in-game Back menu](screenshots/android/in-game-menu.webp)<br>In-game Back menu |
| ![Xbox button prompts in the options](screenshots/android/xbox-prompts.webp)<br>Xbox prompt style | ![Switch prompts and 60 FPS in the display options](screenshots/android/switch-prompts-60fps.webp)<br>Switch prompts, 60 FPS |
| ![The title screen](screenshots/android/title-screen.webp)<br>Title screen | |

## Required game version

Only this exact release works:

| | |
| --- | --- |
| Game | Catherine: Full Body (Nintendo Switch) |
| Region | **US release**, title ID `0100BF00112C0000` |
| Update | **1.0.1** (v131072), update title ID `0100BF00112C0800` |
| Build ID | `93A79C77DA81F7F15DB021C5C7431EB46863D89C` |

Other regions or versions won't load. The start screen shows this too, and if the files don't match it says what's
wrong.

## How to get the game running

### What you need

- An arm64 Android device with Vulkan 1.3 (Android 10 or newer). Around 16 GB of free space for the game files.
- Your own dump of the game in one of these forms:
  - **Base game NSP + 1.0.1 update NSP**, or
  - **an XCI with the 1.0.1 update built in** (an XCI without it needs the update NSP as well), or
  - **an extracted folder** with `exefs` and `romfs`, the update applied.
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
   are filled in from it. You can also pick each file with the Game, Update and Keys buttons. If your XCI has the
   update built in, the Update button greys out by itself. Tap **Use these files**.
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
| "These files are not the US Catherine: Full Body" | You have another region. Only the US release works. |
| "The 1.0.1 update was not found" | Add the update NSP (`0100BF00112C0800`), or use an XCI with the update built in. |
| "prod.keys has no ..." | Your keys are older than the game. Dump them again from an up-to-date console. |
| "personalized ticket" | That NSP's ticket is tied to the console that bought it. Use a dump with a common ticket. |
| "can't be opened by path" | Pick the file from the device's storage rather than Recent, or use Choose folder. |

## Building from source

See [Source/android/README.md](Source/android/README.md). The Android build compiles the PC port's own sources with
the Android NDK, and adds the start screen, the XCI/NSP reader and on-device shader translation
(`Source/shader_translator_android/`).

For the Windows and Linux PC port, its features, screenshots and build instructions, see
[the original repository](https://github.com/ThreeToucansInATrenchcoat/catherinefullbody).
