# How to build Nanosaur

## The easy way: build.py (automated build script)

`build.py` can configure, build, and package the game from a fresh clone in a single command. It works on macOS, Windows, and Linux with Git, Python 3, CMake, and suitable C and C++ compilers installed.

```
git clone --recurse-submodules https://github.com/jm2/Nanosaur.git
cd Nanosaur
python3 build.py
```

With no step flags, `build.py` runs the complete pipeline, including packaging. To stop after compiling the executable, run:

```
python3 build.py --dependencies --configure --build
```

If you already cloned without `--recurse-submodules`, populate the pinned source dependencies with:

```
git submodule update --init --recursive
```

The repository pins SDL3 and Pomme as submodules. All platforms share the shader-based renderer (Windows/Linux require OpenGL 3.3 Core, macOS requires OpenGL 4.1 Core, and mobile targets require OpenGL ES 3.0). The default build compiles the pinned `extern/SDL3` checkout on every platform, so it does not silently select a different system SDL release. When updating a gitlink, review the dependency's license files and keep `THIRD-PARTY-LICENSES.md` in sync.

The game's version lives in one place, `version.properties`. CMake, `build.py`, Gradle, the Apple build scripts and the release workflow all read it.

If you want to build the game **manually** instead, the rest of this document describes how to do just that on each of the big 3 desktop operating systems.

## How to build the game manually on macOS

1. Install the prerequisites:
    - Xcode (preferably the latest version)
    - [CMake](https://formulae.brew.sh/formula/cmake) 3.21+ (installing via Homebrew is recommended)
1. Clone the repo **recursively**:
    ```
    git clone --recurse-submodules https://github.com/jm2/Nanosaur.git
    cd Nanosaur
    ```
1. Prep the Xcode project (SDL3 is compiled from `extern/SDL3` and linked statically):
    ```
    cmake -G Xcode -S . -B build
    ```
1. Now you can open `build/Nanosaur.xcodeproj` in Xcode, or you can just go ahead and build the game:
    ```
    cmake --build build --config RelWithDebInfo
    ```
1. The game gets built in `build/RelWithDebInfo/Nanosaur.app`. Enjoy!

## How to build the game manually on Windows

1. Install the prerequisites:
    - Visual Studio 2022 or 2026 with the C++ toolchain
    - [CMake](https://cmake.org/download/) 3.21+
1. Clone the repo **recursively**:
    ```
    git clone --recurse-submodules https://github.com/jm2/Nanosaur.git
    cd Nanosaur
    ```
1. Prep the Visual Studio solution (use `-A ARM64` for Windows on Arm):
    ```
    cmake -G "Visual Studio 17 2022" -A x64 -S . -B build
    ```
    For VS2026, use `-G "Visual Studio 18 2026"` instead; that generator needs CMake 4.2 or later. `build.py` picks the newest installed Visual Studio by itself.
1. Now you can open the solution in `build` with Visual Studio, or you can just go ahead and build the game:
    ```
    cmake --build build --config Release
    ```
1. The game gets built in `build/Release/Nanosaur.exe`, next to the `SDL3.dll` built from the submodule. Enjoy!

## How to build the game manually on Linux et al.

1. Install the prerequisites from your package manager:
    - C17 and C++20 compilers
    - CMake 3.21+
    - `pkg-config`
    - OpenGL development libraries (e.g. "libgl1-mesa-dev" on Ubuntu)
    - SDL's optional backend headers (X11, Wayland, ALSA, PulseAudio...); see
      [SDL's Linux README](https://github.com/libsdl-org/SDL/blob/main/docs/README-linux.md)
      or the package list in `.github/workflows/FullCompileCheck.yml`
1. Clone the repo **recursively**:
    ```
    git clone --recurse-submodules https://github.com/jm2/Nanosaur.git
    cd Nanosaur
    ```
1. Build the game:
    ```
    cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build
    ```
    SDL3 is built from the `extern/SDL3` submodule by default. Distribution packagers can
    opt into an installed SDL with `-DBUILD_SDL_FROM_SOURCE=OFF`; the installed package
    must provide a compatible `SDL3Config.cmake`.
    If you'd like to enable runtime sanitizers, append `-DSANITIZE=1` to the **first** `cmake` call above.
    To try the OpenGL ES 3.0 renderer that the mobile ports use, append `-DNANOSAUR_USE_GLES3=ON`.
1. The game gets built in `build/Nanosaur`. Enjoy!

## How to build for mobile (iOS / tvOS / Android)

The mobile/TV builds are produced by dedicated scripts (they are **not** part of `build.py`). They target **sideloading / GitHub Releases**, not the App Store or Google Play. Every platform builds the same pinned `extern/SDL3` checkout.

### iOS / tvOS (macOS with Xcode 15+ required)

```
./build_ios.sh  simulator    # or: device
./build_tvos.sh simulator    # or: device
```

A device build can be packaged as a sideloadable **unsigned** artifact:

```
PACKAGE=1 CODE_SIGNING_ALLOWED=NO ./build_ios.sh  device   # -> Nanosaur-<ver>-ios-unsigned.ipa
PACKAGE=1 CODE_SIGNING_ALLOWED=NO ./build_tvos.sh device   # -> Nanosaur-<ver>-tvos-unsigned.zip
```

The unsigned `.ipa` / `.app` must be re-signed (AltStore / Sideloadly, or your own Apple ID in Xcode) before it will install on hardware. `build_ios.sh` fetches and SHA-256 verifies prebuilt ANGLE Metal XCFrameworks from `jm2/angle-ios` into the gitignored `cache/angle-ios/` directory (set `ANGLE_IOS_DIR` to override with a local directory); tvOS uses Apple's native OpenGL ES 3.0 framework. See [iOSBuild/README.md](iOSBuild/README.md) for the full iOS walkthrough, manual CMake steps, and troubleshooting.

On tvOS the Siri Remote and game controllers drive the game; touch controls are not shown. Save files and preferences are kept in `NSUserDefaults` there because tvOS apps have no persistent writable documents folder.

### Android (Android SDK + NDK 29.0.14206865 required)

```
./build_android.sh           # builds x86_64 + arm64-v8a, then assembles a debug APK
./build_android.sh run       # also installs + launches on a connected device/emulator
```

`JAVA_HOME`, `ANDROID_HOME`, and the pinned NDK are auto-detected from a standard Android Studio install; set them explicitly if the build can't find them. Both wrappers require Ninja and share the same CMake generator, so switching shells preserves compatible incremental builds. Windows users can run `build_android.ps1`, which enforces the same SDK/NDK and staging rules. Environment knobs: `ABIS="arm64-v8a"` limits which supported ABIs are built, `GRADLE_TASK=assembleRelease` selects a different Gradle assembly task, and `SKIP_GRADLE=1` provides a local native-only compile check. Pull-request CI assembles and lints both arm64-v8a Debug and x86_64 Release APKs.

The game data is packed into the APK and copied to the app's private storage on first launch (and again whenever the packaged data changes, detected through `Data/content.sha256`).

## Touch controls

Touch controls appear automatically on phones and tablets, and on desktop computers with a touchscreen, as soon as a finger touches the screen. They hide again when you use a keyboard, mouse or gamepad. Mouse and pen input never trigger them.

**Settings > Touch Controls** chooses the movement control (fixed stick, floating stick or D-pad), the button opacity and size, or turns the overlay off.

On a desktop without a touchscreen you can preview the overlay with the `NANOSAUR_TOUCH_PREVIEW` environment variable, set to `menu`, `stick`, `floating` or `dpad`.

## CI and releases

`.github/workflows/FullCompileCheck.yml` runs on every pull request and on pushes to `master`: desktop builds plus unit tests on Linux (GCC, Clang, ARM64), Windows and macOS, a sanitizer run, an OpenGL ES 3.0 compile check, unsigned iOS/tvOS device and simulator builds, and Android Debug/Release APKs with lint.

`.github/workflows/ReleaseBuilds.yml` starts production builds when a `vMAJOR.MINOR.PATCH` tag is pushed and requires the Android keystore secrets. The tag must match `version.properties`, and the newest `<release>` in `packaging/io.jor.nanosaur.appdata.xml` must list the same version. Every build must succeed before a complete, checksummed artifact bundle is uploaded to a draft GitHub Release on this repository; publication happens only after downloading and verifying every draft asset. Failed builds or uploads leave no public incomplete release. Re-run the failed workflow to retry; already public releases are never overwritten. For macOS, it uses Developer-ID signing + notarization when all six Apple secrets are configured, and falls back to an ad-hoc-signed, un-notarized `-unsigned.dmg` disk image when none are set (the release notes disclose this); a partial Apple secret set fails the release instead of silently downgrading. Manual workflow runs are smoke builds and label credential-dependent outputs as **unsigned**. The iOS and tvOS jobs intentionally emit unsigned sideload artifacts that must be re-signed before installation on hardware.

To cut a release:

1. Bump `GAME_VERSION` (and `ANDROID_VERSION_CODE` / `APPLE_BUILD_NUMBER`) in `version.properties`.
1. Add the version to `CHANGELOG.md` and as the newest `<release>` in `packaging/io.jor.nanosaur.appdata.xml`.
1. Merge to `master`, then tag and push: `git tag v1.5.0 && git push origin v1.5.0`.

| Secret | Used for |
|--------|----------|
| `APPLE_CODE_SIGN_IDENTITY` | macOS `.app` codesigning identity |
| `APPLE_DEVELOPER_CERTIFICATE_P12_BASE64` / `…_PASSWORD` | macOS signing certificate (base64 `.p12` + password) |
| `APPLE_NOTARIZATION_USERNAME` / `…_PASSWORD` | macOS notarization (notarytool) |
| `APPLE_DEVELOPMENT_TEAM` | macOS notarization team ID |
| `ANDROID_SIGNING_KEY` | base64 Android release keystore |
| `ANDROID_KEY_ALIAS` / `ANDROID_KEYSTORE_PASSWORD` / `ANDROID_KEY_PASSWORD` | Android keystore alias + passwords |

## Tests

Configure with tests enabled (the default) and run `ctest`:

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
ctest --test-dir build --output-on-failure
```

The suite covers the touch-control layout and input logic, Android asset extraction and the Android build wrappers, version metadata consistency, and the release publisher.

## Licensing packaged builds

Distributions must include both [LICENSE.md](LICENSE.md) and [THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md). The latter contains the notices for the pinned SDL3 and Pomme sources, the ANGLE frameworks embedded in iOS builds, and vendored data. A system-provided SDL package remains subject to that package's own license-distribution rules.
