# Android packaging (arm64-v8a)

This Gradle project packages the repository's **root `CMakeLists.txt`**
unchanged: on Android the `skyroads` target is a shared library named
`libmain.so`, loaded by SDL's `SDLActivity`. Everything Android-specific
lives here; gameplay, rendering and the library launcher are the same C++
code as the desktop build.

```
android/
  build.ps1                     helper: picks JDK 17/21, writes local.properties, runs Gradle
  settings.gradle, build.gradle Gradle 8.14.3 wrapper + Android Gradle Plugin 8.13.0
  app/build.gradle              SDL3 AAR handling, CMake args, local-only game bundling
  app/src/main/AndroidManifest.xml
  app/src/main/java/com/skyroads/definitive/SkyRoadsActivity.java
```

Application id / namespace: `com.skyroads.definitive` (generic; change both
in `app/build.gradle` and the Java package if you want a different one).

## Toolchain

| component | version | notes |
|---|---|---|
| Gradle (wrapper) | 8.14.3 | must run on JDK 17 or 21. Gradle 8.14 cannot run on JDK 25 |
| Android Gradle Plugin | 8.13.0 | |
| compileSdk / targetSdk | 36 (Android 16) | minSdk 21 |
| NDK | 27.0.12077973 (r27, clang 18.0.1) | `ndkVersion` in `app/build.gradle` |
| CMake | 3.22.1 (SDK package) | root CMakeLists requires >= 3.20 |
| ABI | `arm64-v8a` only | `ANDROID_STL=c++_static` (libmain is the only C++ library) |
| SDL | 3.4.10, official Android release AAR | see below |

CMake arguments passed by Gradle: `-DSDL3_DIR=<reconstructed SDK>`,
`-DSKYROADS_BUILD_TOOLS=OFF`, `-DSKYROADS_BUILD_TESTS=OFF`,
`-DANDROID_STL=c++_static`, target `skyroads`. `SKYROADS_WERROR` keeps its
default (ON). The tree currently builds warning-free with NDK clang.

## SDL3 provenance

The same artifact the Forged Android scaffold used: the official SDL 3.4.10
Android release.

```text
https://github.com/libsdl-org/SDL/releases/download/release-3.4.10/SDL3-devel-3.4.10-android.zip
  SHA-256 f676e29b1b4eb990e24862b6af5f327379dc496c9f5f3e3f48ab75837f95844e
SDL3-3.4.10.aar (inside the zip)
  SHA-256 e80e8ab1bc969bed28192d34c2029f223ce06cf106aa3d1167220334b581ddb0
  SDL git 8e37db5e797b6167f3a00d697d816a684bd259c7, zlib licence
```

Nothing was downloaded for this project. The AAR was copied from the Forged
bootstrap cache (`%LOCALAPPDATA%\SkyRoadsForged\android-deps\SDL3-3.4.10\`,
fetched by Forged's `scripts\android\bootstrap_android.ps1`, zip digest
re-verified) to `third_party/packages/SDL3-3.4.10.aar` (16.8 MB), next to
the other pinned packages.

Gradle looks for the AAR in this order: `-PSDL3_AAR=<path>`, environment
variable `SDL3_AAR`, `third_party/packages/SDL3-3.4.10.aar`, and then the
Forged cache path above. The build **fails if the AAR's SHA-256 differs**
from the pinned value. Pass `-Psdl3AllowUnpinned` to use a different SDL
build deliberately.

How it is consumed:

* **Java glue** (`org.libsdl.app.SDLActivity`, SDLSurface, audio, controller
  and HID managers): `implementation files(<aar>)`.
* **Native**: the build does not use prefab, because the prefab CLI is not in
  the local Gradle cache and would have to be downloaded. When Gradle
  configures the project, `app/build.gradle` unpacks the AAR into
  `android/build/sdl3-android-sdk/3.4.10/`. The layout is the one the AAR's
  own `__main__.py` produces: `include/`, `lib/<abi>/libSDL3.so`,
  `lib/cmake/SDL3/SDL3Config.cmake`, `share/java/...`. `SDL3_DIR` points
  there, so `find_package(SDL3 CONFIG REQUIRED)` in the root CMakeLists works
  unchanged. A SHA stamp tells Gradle whether to unpack again. AGP packages
  the imported `libSDL3.so` into the APK automatically.

## Build

Requirements: Android SDK with `platforms;android-36`, `ndk;27.0.12077973`,
`cmake;3.22.1`, and JDK 17 or 21. On this machine these are in
`%LOCALAPPDATA%\Android\Sdk` and `C:\Program Files\Java\jdk-17`.

```powershell
powershell -ExecutionPolicy Bypass -File android\build.ps1            # debug APK
powershell -ExecutionPolicy Bypass -File android\build.ps1 -Offline   # no network at all
powershell -ExecutionPolicy Bypass -File android\build.ps1 -Install   # + adb install and start
```

Or by hand:

```sh
cd android
echo sdk.dir=C:/Users/<you>/AppData/Local/Android/Sdk > local.properties   # git-ignored
JAVA_HOME="C:/Program Files/Java/jdk-17" ./gradlew assembleDebug           # add --offline if you like
```

Output: `android/app/build/outputs/apk/debug/app-debug.apk` (about 5.5 MB:
`libmain.so`, `libSDL3.so`, dex; no assets).

Android Studio: open the `android/` directory. Gradle JDK must be 17 or 21.

### Signing

Only debug signing is used. AGP signs `assembleDebug` with the auto-generated
`~/.android/debug.keystore`. No release signing config exists, so
`assembleRelease` produces an unsigned APK. Add a `signingConfigs` block
backed by a keystore outside the repo if a release build is ever needed.

## Game data policy: nothing is bundled

**The APK ships no SkyRoads game data.** Redistribution rights for the
original files are unresolved (see `docs/PROVENANCE.md`). Users supply their
own distributions, the same as on desktop.

At startup `SkyRoadsActivity.getArguments()` gives the native launcher these
library roots as `--library` arguments, in this order:

| root | path on device | purpose |
|---|---|---|
| external app files | `/storage/emulated/0/Android/data/com.skyroads.definitive/files/games` | **where users put games**. Visible over USB (MTP) and via `adb push`. Created on first start with a `README.txt` in it |
| internal app files | `/data/user/0/com.skyroads.definitive/files/games` | same directory the native side derives from `SDL_GetPrefPath()`. For future in-app imports |
| bundled (local-only builds) | `/data/user/0/com.skyroads.definitive/files/bundled-games` | see below |

Each root may hold extracted distribution folders and/or `.zip` archives,
exactly like the desktop `games/` folder.

### Installing game data on a device

1. Install and start the app once, so it creates the folder. Then quit it
   (Escape or Back from the launcher).
2. Copy one or more distributions into the external `games` folder:
   * USB: on the PC, open the phone's storage at
     `Android/data/com.skyroads.definitive/files/games/` and copy folders or
     ZIPs into it. On Android 11+ some phones hide `Android/data` from MTP. If
     so, use adb.
   * adb:
     ```sh
     adb push games/skyroads-english /sdcard/Android/data/com.skyroads.definitive/files/games/
     adb push games/skyroads-french-zipped.zip /sdcard/Android/data/com.skyroads.definitive/files/games/
     ```
3. Start the app again, or press F5 (rescan) on a keyboard.

Uninstalling the app deletes these folders. So does "Clear storage" in the
app's settings.

### Local-only bundling for private test builds

```powershell
powershell -ExecutionPolicy Bypass -File android\build.ps1 -BundleGamesDir games
# or: ./gradlew assembleDebug -PskyroadsBundleGamesDir=../games   (relative to android/)
```

* Packages `<dir>/**` as `assets/games/**`, **into debug builds only**.
  Release variants never get it. Gradle prints a `LOCAL-ONLY BUILD` warning
  and the version name becomes `0.1.0-local-bundled-games`.
* At startup the activity copies `assets/games/**` to
  `files/bundled-games/`. It copies again only when the installed APK changes
  (`lastUpdateTime` + `versionName` stamp). The native library scanner uses
  `std::filesystem`, which cannot read inside the APK, so the copy is needed.
* Never distribute such an APK. A later build without the property drops the
  data from the APK again. `files/bundled-games/` on the device stays until
  the app's data is cleared.

## Contract with the native side (`src/platform/app_sdl.cpp`)

Nothing in `app_sdl.cpp` needs to change for the flow above. These points
were checked on the API 36 emulator (arm64 build under translation, with the
2026-12-01 tree) and from the SDL 3.4.10 headers and binary:

* **Library roots come from `--library`.** Because Java passes at least one,
  `default_library_roots()` returns early and its desktop defaults are never
  used on Android. Those defaults would be useless there anyway:
  `SDL_GetBasePath()` is `"./"`, and the process's current directory is `/`,
  so both `"./games"` and `current_path()/games` resolve to `/games`. If you
  want native code to own the roots instead, use
  `SDL_GetAndroidExternalStoragePath()` + `/games` (create it) and
  `SDL_GetPrefPath()` + `/games`, behind `#ifdef SDL_PLATFORM_ANDROID`.
* **`SDL_GetPrefPath(org, app)` ignores both arguments on Android.** It
  returns the internal files dir, `/data/user/0/<package>/files/`, which
  `weakly_canonical` shows as `/data/data/<package>/files/`. So the
  `UserDataStore` root (settings, per-installation data) is that directory,
  next to `games/` and `bundled-games/`.
* **`std::filesystem` works** for internal storage and for the app-specific
  external directory. This was verified: `directory_iterator` scanning,
  `weakly_canonical`, `create_directories`, and ZIP archives discovered and
  played from `/storage/emulated/0/Android/data/.../files/games`. Such paths
  need no storage permission. `std::filesystem` **cannot** see APK assets.
* **APK assets through SDL.** `SDL_IOFromFile("games/<dist>/ROADS.LZS", "rb")`
  with a relative path falls back to the asset manager. libSDL3 3.4.10 also
  implements `SDL_EnumerateDirectory` / `SDL_GetPathInfo` for assets: it has
  `Android_JNI_EnumerateAssetDirectory` / `Android_JNI_GetAssetPathInfo`,
  which parse the APK's central directory. Use relative paths with no leading
  `/` or `./`. This part was **not runtime-tested**. Only needed if you want a
  zero-copy asset-backed `AssetProvider` instead of the Java copy.
* `SKYROADS_PRODUCT_PACKAGED_ASSETS=1` now only affects
  `default_asset_directory()`, which is `[[maybe_unused]]`. The old
  single-distribution "flat assets in the APK" mode from Forged is gone.
* Suggested follow-ups (not required for the APK to work):
  * The empty-library message says "Drop a SkyRoads folder or ZIP here".
    Android delivers no `SDL_EVENT_DROP_FILE`, so on Android it should point
    at the external folder or adb instead.
  * A future document-picker import (`ACTION_OPEN_DOCUMENT_TREE` /
    `ACTION_OPEN_DOCUMENT`) yields `content://` URIs, which `std::filesystem`
    cannot read. The simplest approach is to copy in Java into `files/games/`
    and rescan. `SDL_IOFromFile` can also open `content://` URIs directly.

## Input and presentation

* Landscape only (`sensorLandscape`). The activity also overrides SDL's
  `setRequestedOrientation`. Immersive fullscreen, with system bars shown on
  swipe.
* Back maps to a held Escape (120 ms), fed through SDL's surface key path.
* Touch: native `android_touch_controls.hpp` (swipes to arrows, tap to
  Return). Gamepads and keyboards: SDL's normal mappings. `VIBRATE` is
  declared for rumble. Touchscreen, gamepad and USB host are optional
  features.
* `SKYROADS_PRODUCT_DEFAULT_ENHANCED=1`: a fresh install starts in enhanced
  presentation. Logcat shows
  `SDL/APP: SkyRoads Definitive presentation=enhanced widescreen=1 interpolation=1`.

## Debugging

```sh
adb logcat -s SDL:V SDL/APP:V SkyRoads:V
adb shell run-as com.skyroads.definitive ls -R files
```

The `SkyRoads` tag logs the exact `--library` arguments handed to native code.
