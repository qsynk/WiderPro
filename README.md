# WiderPro

A cross-platform desktop application built with **C++20** and **Qt 6** (Qt Widgets).

> **Status:** project skeleton. The window, build system, tests and packaging for every
> platform are in place; the app's features come next.

## Supported platforms

| Platform | CPU | Package | Built on |
|---|---|---|---|
| Windows 10/11 | x64 | `.zip` (portable) | `windows-2025` |
| Windows 11 | ARM64 | `.zip` (portable) | `windows-11-arm` |
| macOS 12+ | Apple Silicon + Intel (universal) | `.dmg` | `macos-15` |
| Linux (glibc 2.35+, e.g. Ubuntu 22.04+) | x86_64 | `.AppImage` | `ubuntu-22.04` |
| Linux (glibc 2.38+, e.g. Ubuntu 24.04+) | ARM64 | `.AppImage` | `ubuntu-24.04-arm` |

Every push to `main` builds all five on GitHub Actions. Download them from the run's
**Artifacts** section on the [Actions tab](../../actions). Pushing a tag such as `v0.1.0`
also publishes them as a GitHub Release.

Builds are not code-signed yet:
- **macOS:** right-click the app and choose **Open** the first time.
- **Windows:** in the SmartScreen warning, choose **More info → Run anyway**.

## Building locally

### Requirements

- CMake 3.22 or newer
- A C++20 compiler: MSVC 2022, Xcode 15+ (Apple Clang), or GCC 11+ / Clang 14+
- Qt 6.5 or newer (CI uses **6.8.3**). Install it with the
  [Qt Online Installer](https://www.qt.io/download-qt-installer-oss) or
  [aqtinstall](https://github.com/miurahr/aqtinstall), e.g.
  `aqt install-qt linux desktop 6.8.3 linux_gcc_64 --archives qtbase icu`

### Build, test and run

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<compiler>
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The app is then at `build/src/WiderPro` (Linux), `build/src/WiderPro.app` (macOS) or
`build/src/Release/WiderPro.exe` (Windows).

You can also open `CMakeLists.txt` directly in **Qt Creator**, **CLion** or **Visual Studio**.

### Packaging

| Platform | Command |
|---|---|
| Linux | `scripts/package-linux.sh build /path/to/Qt/6.8.3/gcc_64 packages` |
| Windows / macOS | Configure with `-DWIDERPRO_DEPLOY=ON`, then `cmake --install build --config Release --prefix install` |

On Windows and macOS the install step copies Qt's libraries next to the app
(`windeployqt` / `macdeployqt`). See `.github/workflows/build.yml` for the exact steps CI uses.

## Project layout

```
CMakeLists.txt            Top-level build (version number lives here)
src/                      Application code
  main.cpp                Entry point
  MainWindow.{h,cpp}      Main window
tests/                    Qt Test unit tests (run headless)
resources/
  icons/                  App icon (SVG source + PNG)
  windows/                .ico and version-info resource
  macos/                  .icns
  linux/                  .desktop entry
scripts/package-linux.sh  Builds the AppImage
.github/workflows/        CI: build, test and package for every platform
```

## Licensing note

Qt is used under the **LGPL v3**: the app links to Qt dynamically, and the packages ship
Qt's libraries as separate files, as the LGPL requires. Avoid adding GPL-only Qt modules
unless the project's license allows it. A license for WiderPro itself has not been chosen yet.
