# Android packaging (arm64-v8a)

This Gradle project packages the repository's root `CMakeLists.txt`
unchanged: on Android the `skyroads` target is a shared library named
`libmain.so`, loaded by SDL's `SDLActivity`. Everything Android-specific
lives here; gameplay, rendering, the launcher and the editor are the same
C++ code as the desktop build, which tells Android apart with `__ANDROID__`.

The Android build is experimental and not part of a release.

```
android/
  build.ps1                     helper: picks a JDK, writes local.properties, runs Gradle
  settings.gradle, build.gradle Gradle wrapper and Android Gradle Plugin versions
  app/build.gradle              SDL3 AAR handling, CMake arguments, local-only game bundling
  app/src/main/AndroidManifest.xml
  app/src/main/java/com/skyroads/definitive/SkyRoadsActivity.java
```

Application id and namespace: `com.skyroads.definitive` (in
`app/build.gradle` and the Java package).

## Toolchain

| Component | Version | Notes |
|---|---|---|
| Gradle (wrapper) | 8.14.3 | runs on JDK 17 or 21, not on JDK 25 |
| Android Gradle Plugin | 8.13.0 | |
| compileSdk / targetSdk | 36 | minSdk 21 |
| NDK | 27.0.12077973 | `ndkVersion` in `app/build.gradle` |
| CMake | 3.22.1 (SDK package) | |
| ABI | `arm64-v8a` only | `ANDROID_STL=c++_static` |
| SDL | 3.4.10, the official Android release AAR | below |

Gradle passes CMake `-DSDL3_DIR=<unpacked SDK>`, `-DSKYROADS_BUILD_TOOLS=OFF`,
`-DSKYROADS_BUILD_TESTS=OFF` and `-DANDROID_STL=c++_static`, and builds the
targets `skyroads` and `nuked-opl3`. The APK holds `libmain.so`,
`libnuked-opl3.so` (Nuked OPL3 as its own library, so it can be replaced:
LGPL), `libSDL3.so` and the Java classes; no assets.

## SDL3

The official SDL 3.4.10 Android release, committed as
`third_party/packages/SDL3-3.4.10.aar`:

```text
https://github.com/libsdl-org/SDL/releases/download/release-3.4.10/SDL3-devel-3.4.10-android.zip
  SHA-256 f676e29b1b4eb990e24862b6af5f327379dc496c9f5f3e3f48ab75837f95844e
SDL3-3.4.10.aar (inside the zip)
  SHA-256 e80e8ab1bc969bed28192d34c2029f223ce06cf106aa3d1167220334b581ddb0
  zlib licence
```

Gradle takes the AAR from `-PSDL3_AAR=<path>`, else the environment variable
`SDL3_AAR`, else `third_party/packages/`, else a per-user download folder of
the earlier project if one exists. The build **fails if the AAR's SHA-256
differs** from the pinned value; `-Psdl3AllowUnpinned` allows another SDL
build deliberately.

How it is used:

* **Java** (`org.libsdl.app.SDLActivity` and its helpers):
  `implementation files(<aar>)`.
* **Native**: when Gradle configures the project, `app/build.gradle` unpacks
  the AAR into `android/build/sdl3-android-sdk/3.4.10/` (`include/`,
  `lib/<abi>/libSDL3.so`, `lib/cmake/SDL3/`), the layout the AAR's own
  `SDL3Config.cmake` expects, and points `SDL3_DIR` there. Prefab is not
  used. A hash stamp decides whether to unpack again.

## Build

Requirements: an Android SDK with `platforms;android-36`,
`ndk;27.0.12077973` and `cmake;3.22.1`, and JDK 17 or 21.

```powershell
powershell -ExecutionPolicy Bypass -File android\build.ps1            # debug APK
powershell -ExecutionPolicy Bypass -File android\build.ps1 -Offline   # no network
powershell -ExecutionPolicy Bypass -File android\build.ps1 -Install   # + adb install and start
```

`build.ps1` finds the SDK from `ANDROID_SDK_ROOT`, `ANDROID_HOME` or the
default SDK folder (`-SdkRoot`), and a JDK from `JAVA_HOME` or the usual
install folders (`-JavaHome`). By hand:

```sh
cd android
echo sdk.dir=<path to the Android SDK> > local.properties   # git-ignored
JAVA_HOME=<JDK 17 or 21> ./gradlew assembleDebug
```

Output: `android/app/build/outputs/apk/debug/app-debug.apk`. Android Studio
opens the `android/` directory; its Gradle JDK must be 17 or 21.

Only debug signing exists: AGP signs `assembleDebug` with its generated debug
keystore, and `assembleRelease` produces an unsigned APK.

## Game data: nothing is bundled

**The APK ships no SkyRoads game data** (`docs/PROVENANCE.md`). Users supply
their own distributions, as on desktop.

At startup `SkyRoadsActivity.getArguments()` hands the native side these
library folders as `--library` arguments:

| Folder | Path on a device | Purpose |
|---|---|---|
| external app files | `/storage/emulated/0/Android/data/com.skyroads.definitive/files/games` | **where users put games**: visible over USB (MTP) and to `adb push`. Created on first start, with a `README.txt` in it |
| internal app files | `/data/user/0/com.skyroads.definitive/files/games` | beside the app's own data |
| bundled (local-only builds) | `/data/user/0/com.skyroads.definitive/files/bundled-games` | below |

Each may hold distribution folders and `.zip` archives, like the desktop
`games/` folder. The empty library names the folder to copy games into.

### Putting game data on a device

1. Install and start the app once, so that it creates the folder; then
   leave it (Back from the library).
2. Copy distributions into the external `games` folder:
   * USB: `Android/data/com.skyroads.definitive/files/games/` in the phone's
     storage. Some phones hide `Android/data` from MTP; use adb then.
   * adb:
     ```sh
     adb push games/skyroads-english /sdcard/Android/data/com.skyroads.definitive/files/games/
     ```
3. Start the app again.

Uninstalling the app, or clearing its storage, deletes these folders.

### Local-only bundling for private test builds

```powershell
powershell -ExecutionPolicy Bypass -File android\build.ps1 -BundleGamesDir games
# or: ./gradlew assembleDebug -PskyroadsBundleGamesDir=../games   (relative to android/)
```

* Packages `<dir>/**` as `assets/games/**` into **debug builds only**. Gradle
  prints a `LOCAL-ONLY BUILD` warning and the version name gets the suffix
  `-local-bundled-games`.
* The native side lists each `assets/games/<name>/` that holds a `ROADS.LZS`
  as a game, read straight from the APK through SDL's file functions. The
  activity also copies `assets/games/**` to `files/bundled-games/` when the
  installed APK changes, and passes that folder as a library folder.
* Never distribute such an APK. A build without the property has no game
  data again; `files/bundled-games/` on a device stays until the app's data
  is cleared.

## On the device

* **User data.** SDL's preference path is the app's internal files folder
  (`/data/user/0/com.skyroads.definitive/files/`): settings, packs, and the
  data of each installation, beside `games/` and `bundled-games/`.
* **Files.** `std::filesystem` reads internal storage and the app-specific
  external folder without a storage permission. It cannot see APK assets;
  those go through SDL.
* **Display.** Landscape only (`sensorLandscape`; the activity also overrides
  SDL's orientation request), immersive fullscreen with the system bars
  shown on a swipe. A fresh install starts in the 3D view, like the desktop.
* **Input.** Touch: the launcher, settings, replay player and editor take
  taps, long presses and drags (`src/app/touch_gestures.hpp`); driving and
  the original's own menus use `src/app/android_touch_controls.hpp`. Back is
  a held Escape (120 ms). Gamepads and keyboards use SDL's mappings. `VIBRATE`
  is declared; OpenGL ES 3.0 is required, and touchscreen, gamepad and USB
  host are optional features.

## Debugging

```sh
adb logcat -s SDL:V SDL/APP:V SkyRoads:V
adb shell run-as com.skyroads.definitive ls -R files
```

The `SkyRoads` tag logs the `--library` arguments handed to native code.
