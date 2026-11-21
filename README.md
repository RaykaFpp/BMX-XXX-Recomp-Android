# BMX XXX Recomp (Android)

![Android 9+](https://img.shields.io/badge/Android-9%2B-3DDC84)
![arm64-v8a](https://img.shields.io/badge/ABI-arm64--v8a-FF6B1A)
![version](https://img.shields.io/badge/version-1.0.0-FFC53D)

Native arm64 port of **BMX XXX (USA, original Xbox)**.

This isn't an emulator. The game's x86 XBE is statically recompiled ahead of time into C++, then built against an Xbox kernel / XDK 5028 reimplementation and a SDL3 + Vulkan host runtime. The result is a plain `libmain.so` that runs directly on your phone — no emulation layer in between.

> [!NOTE]
> No game files are bundled here. You need your own legally acquired copy: `default.xbe` plus the game data, placed in `/storage/emulated/0/BMX3X/`.

## Highlights

- **Native arm64-v8a** — recompiled C++, NDK r27c, no x86 translation at run time.
- **Fixed 60 fps** with VSync for a consistent game loop.
- **Touch controls** and an in-game settings overlay (`Display / Graphics / Cheats`), saved to `settings.toml`.
- **Bring your own disc** — import an `.iso` or an extracted `.zip` straight from the first-run screen, then move the data between internal storage and SD card whenever you want.
- **Cheats included** — speed control, unlock-all and the game's own cheats stay available in the overlay.
- **Attribution:** By RaykaFpp (KopexInd).

| | |
| --- | --- |
| Package | `com.rfpp.bmx3x` |
| XBE | `default.xbe` — SHA-1 `666619b4b103b41c33f66d07ed4ee9245e2df934` |
| XDK | 5028, region `Terserah` |
| Stack | XboxXBERecomp → generated C++ → SDL3 + Vulkan |
| Version | `1.0.0` (`versionCode 1`) |

## Install

Grab [`apk/BMX3X-v1.0.0-arm64-release.apk`](apk/BMX3X-v1.0.0-arm64-release.apk) and install it on Android 9+ arm64. The app asks for **All files access** on first launch.

If `/storage/emulated/0/BMX3X/` is empty, the first-run screen offers a file picker:

- pick an `.iso` and choose **Pindahkan** or **Salin**, or
- pick an extracted `.zip` (`NamaGame/Assets/...`) and choose **Hapus ZIP** or **Simpan ZIP**.

The files land in `/storage/emulated/0/BMX3X/Assets/` and the game starts. With data already in place, launching the app goes straight to the game. Later you can use **Game data / storage → Pindahkan data** in settings to move everything to an SD card (or back), with a **YA / TIDAK** confirmation.

> [!IMPORTANT]
> `1.0.0` resets `versionCode` to `1`. If you have an internal build with a higher `versionCode` installed, **uninstall it first** — Android won't install a downgrade over it.

## Build from source

The full walkthrough is [`docs/handoff.md`](docs/handoff.md) (same file as the master `XBOX_RECOMP_ANDROID_HANDOFF.md`). Short version:

```bash
ANDROID_HOME=... JAVA_HOME=... GRADLE_USER_HOME=... \
ANDROID_NDK_HOME=... XBE_HOST_TOOLS_DIR=... \
./android/build.sh --release
```

Output: `android/bmx3x/build/outputs/apk/release/bmx3x-release.apk`. `libmain.so` is stripped in the APK; the unstripped copy stays in the build tree for debugging.

## Layout

| Path | What's there |
| --- | --- |
| `sdk/` | Verified XboxXBERecomp snapshot (recompiler, kernel, XDK, host runtime) |
| `src/game/` | Game-specific hooks and replaced functions |
| `src/common/` | Host side: overlay, input, GameInfo |
| `config/` | Recompiler config, including the `0xAA405` game hook |
| `android/` | Gradle project, JNI bridge, first-run importer UI |
| `docs/` | Build notes, analysis write-ups, handoff |
| `apk/` | Signed release APK |

## Credits

Built on [`RaykaFpp/XboxXBERecomp`](https://github.com/RaykaFpp/XboxXBERecomp) (`bmx3x-android`, commit `4ffa2714`), a fork of [`TGP482/XboxXBERecomp`](https://github.com/TGP482/XboxXBERecomp) (MIT). [`abilliontokens/XboxXBERecomp`](https://github.com/abilliontokens/XboxXBERecomp) is credited for the Android runtime patch lineage — it is not the upstream of this repo. Dependencies and their licenses are listed in [`THIRD_PARTY.md`](THIRD_PARTY.md).
