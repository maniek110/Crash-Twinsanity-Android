# The Android port

The native build's `src/platform/native/` layer with Android branches, an Android Gradle project in `native/android/` and a
helper script, `native/tools/build_android.py`. Like the desktop build it is a native program of its own: it reads the game's
data from your own disc image and needs no emulator or PS2 BIOS. **Bring your own copy** (README.md).

This is the port's first cut: it builds against the NDK and follows the design below, but it hasn't been tested on a device
yet. Treat the status section as what to expect, and reports of what works and what doesn't are welcome.

## What it does

| Part | On Android |
|---|---|
| Game C++ (`src/game/`, `src/main.cpp`, the reused PS2 files) | Unchanged, built for arm64 with the NDK's clang (`native/CMakeLists.txt`'s Android branch) |
| Entry | `entry.cpp`'s `main`, renamed `SDL_main` by `<SDL3/SDL_main.h>`; `SDLActivity` loads `libSDL3.so` and `libtwinsanity.so` and calls it (`native/android/app/src/main/java/org/twinsanity/port/MainActivity.java`) |
| Graphics | **Vulkan only**, through SDL's GPU API (`graphics/hw/sdlgpu.cpp`) with glslang compiled for Android (GLSL to SPIR-V while the game runs). `graphicsapi.cpp` always picks Vulkan on Android; the desktop OpenGL 3.3 path isn't available (Android has OpenGL ES, not desktop GL) |
| Window | `system.cpp`: a `SDL_WINDOW_VULKAN` window, no OpenGL fallback |
| Low memory | `lowmemory.cpp`'s arm64 signal handler: the faulting instruction is decoded and done on `g_NativeLowMemory` for null-pointer reads/writes (the same code as Linux arm64; bionic's `ucontext` has the same `regs`/`sp`/`pc`/FPSIMD layout) |
| Calling convention | None needed: AAPCS64 (like the PS2's EABI) passes integers and floats in their own register lists in order, which is what `include/abi.h`'s non-Windows path assumes. `TWIN_EABI_CC` and `RETAIL_N32` are empty |
| Audio | SDL3's audio stream (AAudio / OpenSL ES on Android) |
| Input | SDL3 gamepads (Bluetooth/USB) and keyboard as on the desktop, **plus touch controls** (below) |
| Disc image | No file dialog on Android: `system.cpp` looks for `.iso`/`.bin`/`.img` in the app's internal files folder (`getFilesDir()`), its external files folder (`Android/data/org.twinsanity.port/files`, `SDL_GetAndroidExternalStoragePath()`), and `/sdcard/Download`. The first one that's a disc this program plays is used and remembered in `disc_image.txt` |
| Settings and saves | `getFilesDir()/Crash Twinsanity/` (the same layout as the desktop's settings folder) |
| UI fonts | `MainActivity` copies the bundled fonts from the APK's assets (`native/third_party/fonts`) to `getFilesDir()/fonts/`; `ui/overlay.cpp` reads them there |
| Movies | **Off unless FFmpeg for Android is supplied** (`--ffmpeg DIR`, `TWIN_FFMPEG_DIR`): without it `movie/movie_stub.cpp` (`TWIN_NO_MOVIE`) leaves every movie unopened, so cutscenes are skipped |
| Update check, profiler, Windows ABI shims | Windows-only files, compile to nothing on Android (`updatecheck.cpp` returns "not supported") |

### Touch controls

The game's pad (`Platform::Pads::Read`, `pads.cpp`) adds the fingers on the screen to the bound keys/controller. Places are given
in window **heights** from the top left (across is multiplied by the window's aspect, width / height), so the layout scales with
the screen and fits 4:3 to 20:9. `$TWIN_TOUCH=0` turns them off (a Bluetooth controller is then the only input).

```
  +--------------------------------------------------------------------------+
  |   [L1] [L2]              [Start]              [R1] [R2]                   |
  |                                                                          |
  |                                                                 [Tri]    |
  |                                                          [Sq]  [Circ]    |   [Tri]  Status (triangle)
  |      (Left stick)                                         [Cross]        |   [Sq]   Spin (square)
  |     bottom-left, drag to move                            (Right stick)   |   [Circ] Crouch/slide (circle)
  |                                                          bottom-right,   |   [Cross] Jump (cross)
  |                                                          drag to look    |
  +--------------------------------------------------------------------------+
```

- **Left stick**: touch anywhere within 1.4 radii of the bottom-left stick centre and drag: the left stick is centred where
  the finger landed and deflects by the drag.
- **Right stick** (camera): the same at the bottom right.
- **Face buttons**: the diamond above the right stick: Cross (bottom) jumps, Square (left) spins, Circle (right) crouches/slides,
  Triangle (top) shows the status.
- **Shoulders/triggers**: L1, L2 at the top left; R1, R2 at the top right; **Start** at the top middle (pause).
- A finger is matched to its control where it lands; the controls' circles win where a stick's pickup area meets one. There are
  no on-screen button drawings yet (the overlay is the desktop UI's and isn't recorded during play); the zones above are fixed.

## Building

### Prerequisites

- **Android SDK** with platform `android-35`, build-tools `35.0.0`, CMake 3.24 or newer (`cmake;3.31.6` from the SDK manager
  works) and platform-tools. The SDK folder must be writable (Gradle installs into it); `ANDROID_HOME` or `--sdk PATH`.
- **Android NDK r27 or newer** (`27.3.13750724` is what was used). `ANDROID_NDK_HOME` or `--ndk PATH`. If the NDK isn't under
  `<sdk>/ndk/<version>`, `build_android.py` links it there (a junction on Windows).
- **JDK 17** on the PATH (`JAVA_HOME`), and **Python 3** on the PATH (`python`).
- **CMake** and **Ninja** on the PATH, or the SDK's CMake (`cmake;3.31.6`).
- **A PAL disc — the build is made from the PAL executable, `SLES_525.68`** (Europe/Australia, v1.01, SHA-1
  `d41b8d53f733f930cf03d8ea944bec24429fe57c`, the same requirement as the desktop build: README_DECOMP.md). The North American
  v2.00 disc (`SLUS_209.09`) is supported **for playing** only (the port lays its executable out at PAL addresses at runtime
  through `native/discs/region_map_SLUS-20909.json`); it can't produce the build's data.
- **The generated data**: `build/native/data.cpp`, `scriptlayouts.cpp`, `vu1programs*.cpp`, `vu0programs*.cpp` and `stubs.cpp`.
  They come from the split (`asm/`, `assets/`) and the tools below; either run the desktop native configure once (Windows:
  `python native/tools/build_windows.py --configure`; Linux: `cmake -S native -B build/native/cmake ...` as `native/LINUX.md`
  says) or generate them directly with the commands in the next section.
- A device with **Vulkan** (Android 7.0 / API 24 and up) and an arm64 CPU.

### Generating the split and data without the desktop build

What the Android build needs can be made directly on a Windows host (this is how the first APK was built):

```powershell
# Python packages for the split (splat) and the C++ tools' helpers
py -3 -m venv .venv
.venv\Scripts\python.exe -m pip install -r requirements.txt

# The toolchains (anywhere; the ps2dev release unpacks a ps2dev folder)
#   ps2dev-windows-latest.tar.gz (ps2dev/ps2dev releases), LLVM-MinGW (mstorsjo/llvm-mingw releases) and the SDL3 MinGW
#   development package (libsdl-org/SDL releases, SDL3-devel-<version>-mingw.tar.gz)
$env:PS2DEV = "F:/ps2dev"                                    # run tools\toolchain_dlls.py once on Windows
.venv\Scripts\python.exe tools\toolchain_dlls.py
$env:TWIN_CLANG = "F:/llvm-mingw/bin/clang++.exe"            # the host clang the data tools run
$env:TWIN_HOST_INCLUDES = "E:/SDL3-devel/x86_64-w64-mingw32/include"

# The PAL executable from your own disc (it stays out of git: .gitignore)
tar -xf "Crash Twinsanity (Europe, Australia) ....iso" SLES_525.68

# The split: asm\ (the game's data and code listings) and assets\ (the VU microcode)
.venv\Scripts\python.exe tools\split.py

# The build's data, the script commands' layouts and the VU programs
.venv\Scripts\python.exe -X utf8 native\tools\data_types.py
.venv\Scripts\python.exe -X utf8 native\tools\convert_data.py
.venv\Scripts\python.exe -X utf8 native\tools\script_layouts.py
.venv\Scripts\python.exe -X utf8 native\tools\vu1_translate.py build\native\vu1programs.cpp
.venv\Scripts\python.exe -X utf8 native\tools\vu1_translate.py --vu0 build\native\vu0programs.cpp
```

`stubs.cpp` (weak stand-ins for what the platform layer doesn't do) is made from the compiled objects, and the Android CMake
needs the file to exist before it configures: write a placeholder line into `build\native\stubs.cpp`, run the Gradle build once
(it compiles every object, then links), generate the real file from those objects and build again:

```powershell
Set-Content build\native\stubs.cpp "// placeholder"
# first gradle build (see Steps below), then:
$objects = Get-ChildItem native\android\app\.cxx\Debug\*\arm64-v8a\CMakeFiles -Recurse -Filter *.o | ForEach-Object FullName
$objects | Set-Content build\android\stubs-objects.txt
$env:TWIN_HOST_LIBS = "E:/SDL3-devel/x86_64-w64-mingw32/lib/libSDL3.dll.a"
.venv\Scripts\python.exe -X utf8 native\tools\make_stubs.py build\native\stubs.cpp @build\android\stubs-objects.txt
```

### Steps

```
python native/tools/build_android.py --ndk <ndk> --sdk <sdk> [--ffmpeg <android-ffmpeg>] [--release]
```

It:

1. downloads SDL3 3.4.18 and glslang 16.6.0 into `build/android/deps` when they aren't there and builds them for Android with
   the NDK's CMake toolchain (`build/android/deps/sdl3-install`, `glslang-install`), copying `libSDL3.so` to
   `build/android/jniLibs/arm64-v8a/`;
2. writes `native/android/local.properties` (`sdk.dir`), links the NDK into the SDK;
3. runs `native/android/gradlew assembleDebug` (or `assembleRelease`). Gradle's CMake step configures `native/CMakeLists.txt`
   with the NDK toolchain and builds `libtwinsanity.so`; the APK lands in `native/android/app/build/outputs/apk/debug/`.

Useful flags: `--deps-only` stops after SDL3 and glslang; `--abi arm64-v8a` (only arm64-v8a is supported so far); `--api 24`;
gradle arguments after `--` are passed through.

### Install and the disc image

```
adb install -r native/android/app/build/outputs/apk/debug/app-debug.apk
adb push path\to\your-disc.iso /sdcard/Android/data/org.twinsanity.port/files/
```

The game finds the image itself on its first start (see the table above; `Settings > Game > Disc`'s file dialog has no Android
equivalent, so it is only found at start-up). `adb logcat` shows the game's log (`[native]` lines go to stderr, which SDL sends
to logcat); `getFilesDir()` is `/data/user/0/org.twinsanity.port/files` (debug builds can also `adb push` there with
`run-as org.twinsanity.port`).

### FFmpeg (optional, for the movies)

There is no Android FFmpeg build in the tree. Cross-compile the decode-only LGPL configuration (`native/tools/build_ffmpeg.sh`
shows the flags) with the NDK toolchain for `aarch64-linux-android24`, then pass the install prefix to
`build_android.py --ffmpeg DIR` (it expects `DIR/include/libavcodec/avcodec.h` and `DIR/lib/libavcodec.a`,
`libavutil.a`). Without it the build sets `TWIN_NO_MOVIE` and plays no movies.

## Known gaps and things to check first

- **Untested on hardware.** The first complete APK was built (PAL 1.01 split, `data.cpp` + VU programs generated, 336 objects
  compiled with the NDK, `libtwinsanity.so` linked with no missing symbols and packaged with `libSDL3.so`), but it hasn't been
  run on a device or emulator yet.
- **Vulkan only.** A device without Vulkan can't run it (the desktop build is OpenGL by default; an OpenGL ES backend would be
  new work: the shaders are `#version 330 core` and several calls are desktop-only).
- **No file picker.** The disc image must be in the app's own folders (or `/sdcard/Download`, which scoped storage may block on
  Android 11+). SAF integration is new work; the game's `Options > Game > Disc` row relies on `SDL_ShowOpenFileDialog`, which
  Android's SDL backend doesn't have.
- **Generated data comes from the host's tools.** The retail data's layout is computed for the host that runs the tools. On a
  Windows host that's the LLP64 layout; Android is LP64 (like Linux/macOS). The split's data is built from fixed-size types and
  pointers, so the first APK's Windows-generated `data.cpp` has no `long`-sized records to differ; on an LP64 host generation
  gives the Android/Linux layout directly, and if a record ever depends on the difference generate the data there.
- **Debug variant flags.** Gradle configures its debug variant with `CMAKE_BUILD_TYPE=Debug`; `native/CMakeLists.txt` adds
  `-O2 -gline-tables-only -DNDEBUG` for Android on top (so the game is playable and clang keeps the `RETAIL` asm labels on the
  pool specializations' callers — with full `-g` the link fails on `ItemPool`/`PoolsWalk` symbols). `stubs.cpp` is generated
  from the Android objects (the first build needed 0 stand-ins).
- **Suspend/resume**: `SDL_HINT_ANDROID_BLOCK_ON_PAUSE=1` pauses the frame loop while the app is in the background. The back
  button and the home/app-switch path haven't been checked; the game doesn't currently offer a Quit item on Android.
- **Touch visuals** aren't drawn (see above); `$TWIN_UI_FONTS`/`$TWIN_TOUCH` environment variables are for tests/adb
  (`adb shell setprop` doesn't set the app's environment; they're read from the app's process environment, so set them in a
  debug launch).

## Files added or changed for Android

- `native/CMakeLists.txt`: the `ANDROID` branches (prebuilt SDL3/glslang, optional FFmpeg with `TWIN_NO_MOVIE`, `libtwinsanity.so`,
  reusing `build/native/`'s generated files, no OpenGL/Python codegen).
- `native/tools/build_android.py`: the build helper above.
- `native/android/`: the Gradle project (module `app`, `MainActivity.java`, SDL's `org.libsdl.app` Java classes from SDL 3.4.18,
  manifest, resources, Gradle wrapper).
- `src/platform/native/entry.cpp`: includes `<SDL3/SDL_main.h>` on Android, sets `SDL_HINT_ANDROID_BLOCK_ON_PAUSE`.
- `src/platform/native/system.cpp`: `SettingsFolder()` and `PickDiscImage()` Android branches; Android window loop (Vulkan only,
  no OpenGL fallback); the "no Vulkan" fatal message.
- `src/platform/native/graphics/graphicsapi.cpp`: Android always chooses Vulkan when built.
- `src/platform/native/ui/overlay.cpp`: looks for the UI fonts in the app's files folder too.
- `src/platform/native/pads.cpp`: touch controls (`#if defined(__ANDROID__)`).
- `src/platform/native/lowmemory.cpp`: `WriteBacktrace()` (bionic's `backtrace()` needs API 33; older Androids log the fatal
  message without the frame names).
- `src/platform/native/movie/movie.cpp` (`#if !defined(TWIN_NO_MOVIE)`) and `src/platform/native/movie/movie_stub.cpp`
  (`TWIN_NO_MOVIE`): the no-decoder build.
