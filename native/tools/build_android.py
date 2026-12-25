#!/usr/bin/env python3
"""The Android build (native/ANDROID.md): builds SDL3 and glslang for Android with the NDK (into build/android/deps), copies
libSDL3.so to build/android/jniLibs/<abi>/, then runs the Gradle wrapper (native/android) to build the APK. The APK's native
library (libtwinsanity.so) is made by Gradle from native/CMakeLists.txt's Android branch.

    python native/tools/build_android.py [--ndk PATH] [--sdk PATH] [--abi arm64-v8a] [--api 24] [--ffmpeg DIR]
                                         [--deps-only] [--release] [gradle arguments...]

Prerequisites (native/ANDROID.md): the Android SDK (compileSdk 35, build-tools 35.0.0, CMake >= 3.24, platform-tools), an NDK
r27+ (set ANDROID_NDK_HOME or --ndk), a JDK 17, and the desktop native build's generated files in build/native/ (data.cpp,
scriptlayouts.cpp, vu1programs*.cpp, vu0programs*.cpp, stubs.cpp): run the desktop native configure/build (or tools/split.py
first) before this on a fresh checkout.
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tarfile
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parents[2]
DEPS = HERE / "build" / "android" / "deps"
JNILIBS = HERE / "build" / "android" / "jniLibs"
PROJECT = HERE / "native" / "android"
SDL_VERSION = "3.4.18"
SDL_URL = f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL_VERSION}/SDL3-{SDL_VERSION}.tar.gz"
GLSLANG_VERSION = "16.6.0"
GLSLANG_URL = f"https://github.com/KhronosGroup/glslang/archive/refs/tags/{GLSLANG_VERSION}.tar.gz"
GLSLANG_SHA256 = "9c09b901149c729df745057dafa815278aaa101b84d2b6e14f16a42de52f97f2"
# The generated files the Android build reuses from the desktop native configure (native/CMakeLists.txt's Android branch)
GENERATED = ["data.cpp", "scriptlayouts.cpp", "stubs.cpp", "vu0programs.cpp", "vu0programs_0.cpp", "vu0programs_1.cpp"]
GENERATED += ["vu1programs.cpp"] + [f"vu1programs_{shard}.cpp" for shard in range(8)]


def download(url, target):
    if target.exists():
        return
    print(f"downloading {url}")
    target.parent.mkdir(parents=True, exist_ok=True)
    partial = target.with_suffix(target.suffix + ".part")
    with urllib.request.urlopen(url) as response, open(partial, "wb") as out:
        shutil.copyfileobj(response, out)
    partial.rename(target)


def find_ndk(argument):
    candidates = [argument, os.environ.get("ANDROID_NDK_HOME"), os.environ.get("ANDROID_NDK_ROOT"), os.environ.get("NDK_HOME")]
    for candidate in candidates:
        if candidate and (Path(candidate) / "source.properties").exists():
            return Path(candidate)
    # An NDK installed as a side by side package of the SDK, or unpacked by hand under %LOCALAPPDATA%/Android/ndk
    sdk = find_sdk(None)
    if sdk is not None and (sdk / "ndk").is_dir():
        versions = sorted((sdk / "ndk").iterdir(), reverse=True)
        if versions:
            return versions[0]
    for pattern in ("Android/ndk/android-ndk-*", "Android/Sdk/ndk/*"):
        for folder in sorted((Path.home() / "AppData" / "Local").glob(pattern), reverse=True):
            if (folder / "source.properties").exists():
                return folder
    return None


def find_sdk(argument):
    candidates = [argument, os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT")]
    for candidate in candidates:
        if candidate and (Path(candidate) / "cmdline-tools").exists():
            return Path(candidate)
    for candidate in (r"C:\Program Files (x86)\Android\android-sdk", r"C:\Android\android-sdk", "/opt/android-sdk",
                      str(Path.home() / "Android" / "Sdk")):
        if (Path(candidate) / "cmdline-tools").exists():
            return Path(candidate)
    return None


def tool(name, extra=()):
    found = shutil.which(name)
    if found:
        return found
    for candidate in extra:
        if candidate and Path(candidate).exists():
            return str(candidate)
    sys.exit(f"{name} isn't found: put it on the PATH (native/ANDROID.md)")


def run(command, env=None):
    print("+ " + " ".join(str(part) for part in command), flush=True)
    result = subprocess.run([str(part) for part in command], env=env)
    if result.returncode != 0:
        sys.exit(result.returncode)


def cmake_configure(build, source, args):
    if (build / "build.ninja").exists():
        return
    run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja"] + args)


def build_sdl3(ndk, abi, api, cmake, ninja):
    source = DEPS / f"SDL3-{SDL_VERSION}"
    if not source.exists():
        archive = DEPS / f"SDL3-{SDL_VERSION}.tar.gz"
        download(SDL_URL, archive)
        with tarfile.open(archive) as tar:
            tar.extractall(DEPS, filter="data")
    prefix = DEPS / "sdl3-install"
    build = DEPS / "sdl3-build"
    tc = (ndk / "build" / "cmake" / "android.toolchain.cmake").as_posix()
    cmake_configure(build, source, [
        "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={Path(ninja).as_posix()}", f"-DCMAKE_TOOLCHAIN_FILE={tc}",
        f"-DANDROID_ABI={abi}", f"-DANDROID_PLATFORM=android-{api}", "-DCMAKE_BUILD_TYPE=Release",
        f"-DCMAKE_INSTALL_PREFIX={prefix.as_posix()}", "-DSDL_SHARED=ON", "-DSDL_STATIC=OFF", "-DSDL_TESTS=OFF",
        "-DSDL_EXAMPLES=OFF", "-DSDL_INSTALL_TESTS=OFF"])
    run(["cmake", "--build", str(build), "--target", "install"])
    # Gradle packages jniLibs/<abi>/*.so into the APK
    target = JNILIBS / abi
    target.mkdir(parents=True, exist_ok=True)
    shutil.copy2(prefix / "lib" / "libSDL3.so", target / "libSDL3.so")
    return prefix


def build_glslang(ndk, abi, api, cmake, ninja):
    prefix = DEPS / "glslang-install"
    if (prefix / "lib" / "cmake" / "glslang" / "glslang-config.cmake").exists():
        return prefix
    source = DEPS / f"glslang-{GLSLANG_VERSION}"
    if not source.exists():
        archive = DEPS / f"glslang-{GLSLANG_VERSION}.tar.gz"
        download(GLSLANG_URL, archive)
        if hashlib.sha256(archive.read_bytes()).hexdigest() != GLSLANG_SHA256:
            sys.exit(f"{archive} isn't glslang {GLSLANG_VERSION}'s release")
        with tarfile.open(archive) as tar:
            tar.extractall(DEPS, filter="data")
    build = DEPS / "glslang-build"
    tc = (ndk / "build" / "cmake" / "android.toolchain.cmake").as_posix()
    cmake_configure(build, source, [
        "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={Path(ninja).as_posix()}", f"-DCMAKE_TOOLCHAIN_FILE={tc}",
        f"-DANDROID_ABI={abi}", f"-DANDROID_PLATFORM=android-{api}", "-DCMAKE_BUILD_TYPE=Release",
        f"-DCMAKE_INSTALL_PREFIX={prefix.as_posix()}", "-DBUILD_SHARED_LIBS=OFF", "-DENABLE_OPT=OFF", "-DENABLE_HLSL=OFF",
        "-DENABLE_GLSLANG_BINARIES=OFF", "-DGLSLANG_TESTS=OFF", "-DBUILD_EXTERNAL=OFF", "-DENABLE_SPVREMAPPER=OFF",
        "-DGLSLANG_ENABLE_INSTALL=ON"])
    run(["cmake", "--build", str(build), "--target", "install"])
    return prefix


def ndk_revision(ndk):
    for line in (ndk / "source.properties").read_text().splitlines():
        if line.startswith("Pkg.Revision"):
            return line.split("=", 1)[1].strip()
    return "27.3.13750724"


def link_ndk_into_sdk(ndk, sdk):
    """AGP finds the NDK as <sdk>/ndk/<version>: a directory junction (Windows) or symlink to the NDK build_android.py found"""
    version = ndk_revision(ndk)
    link = sdk / "ndk" / version
    if link.exists():
        return
    try:
        link.parent.mkdir(parents=True, exist_ok=True)
        if os.name == "nt":
            subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(ndk)], check=True, capture_output=True)
        else:
            os.symlink(ndk, link)
        print(f"SDK NDK {version}: {link} -> {ndk}")
    except (OSError, subprocess.CalledProcessError) as error:
        print(f"warning: couldn't link the NDK into the SDK ({error}): AGP needs it as {link}")


def write_local_properties(sdk):
    path = PROJECT / "local.properties"
    lines = path.read_text().splitlines() if path.exists() else []
    lines = [line for line in lines if not line.startswith("sdk.dir=")]
    lines.append("sdk.dir=" + sdk.as_posix().replace(":", "\\:"))
    path.write_text("\n".join(lines) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--ndk", help="the Android NDK r27+ folder (else ANDROID_NDK_HOME, else an SDK or default install)")
    parser.add_argument("--sdk", help="the Android SDK folder (else ANDROID_HOME, else the usual place)")
    parser.add_argument("--abi", default="arm64-v8a", help="the Android ABI (arm64-v8a only: see native/ANDROID.md)")
    parser.add_argument("--api", default="24", help="the minimum Android API level")
    parser.add_argument("--ffmpeg", help="an Android FFmpeg build to link (include/, lib/libavcodec.a, lib/libavutil.a)")
    parser.add_argument("--deps-only", action="store_true", help="only build SDL3 and glslang for Android")
    parser.add_argument("--release", action="store_true", help="assembleRelease instead of assembleDebug")
    parser.add_argument("gradle", nargs=argparse.REMAINDER)
    args = parser.parse_args()

    ndk = find_ndk(args.ndk)
    if ndk is None:
        sys.exit("No Android NDK found: set ANDROID_NDK_HOME or pass --ndk (NDK r27+, native/ANDROID.md)")
    sdk = find_sdk(args.sdk)
    if sdk is None:
        sys.exit("No Android SDK found: set ANDROID_HOME or pass --sdk")
    print(f"NDK: {ndk} ({ndk_revision(ndk)}), SDK: {sdk}, ABI: {args.abi}, API: {args.api}")

    cmake = tool("cmake", [sdk / "cmake" / "3.31.6" / "bin" / "cmake.exe"])
    ninja = tool("ninja", [Path(cmake).parent / "ninja.exe"])
    write_local_properties(sdk)
    link_ndk_into_sdk(ndk, sdk)
    build_sdl3(ndk, args.abi, args.api, cmake, ninja)
    build_glslang(ndk, args.abi, args.api, cmake, ninja)
    if args.deps_only:
        print("dependencies built (build/android/deps)")
        return

    missing = [name for name in GENERATED if not (HERE / "build" / "native" / name).exists()]
    if missing:
        print("warning: build/native/" + ", ".join(missing[:4]) + ("..." if len(missing) > 4 else "") +
              " missing: run the desktop native configure/build first (native/ANDROID.md), or the Gradle CMake configure "
              "will stop on them", file=sys.stderr)

    wrapper = PROJECT / ("gradlew.bat" if os.name == "nt" else "gradlew")
    if os.name != "nt":
        wrapper.chmod(0o755)
    task = "assembleRelease" if args.release else "assembleDebug"
    env = dict(os.environ)
    env["ANDROID_HOME"] = str(sdk)
    env.setdefault("JAVA_HOME", os.environ.get("JAVA_HOME", ""))
    gradle = [str(wrapper), task]
    if args.ffmpeg:
        gradle.append(f"-Ptwinsanity.ffmpegDir={Path(args.ffmpeg).resolve().as_posix()}")
    gradle += args.gradle
    result = subprocess.run(gradle, cwd=PROJECT, env=env)
    if result.returncode == 0:
        apk = PROJECT / "app" / "build" / "outputs" / "apk" / ("release" if args.release else "debug")
        print(f"built the APK in {apk}")
    sys.exit(result.returncode)


if __name__ == "__main__":
    main()
