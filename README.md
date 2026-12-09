# MUX Media Creation Tool

Cross-platform C++20 / Qt 6 application for preparing MUXOS bootable USB media.

## Implemented
- MUX black and neon-cyan UI.
- ISO-9660 primary volume descriptor validation, including mirrored endian fields and volume geometry.
- ISO system/volume identifiers, declared image capacity and logical block size inspection.
- SHA-256 hashing in bounded 4 MiB chunks after structural validation; inspection runs in a background worker so large ISO files do not freeze the UI.
- Automated core tests for valid ISO metadata, digest calculation and malformed/truncated image rejection.
- External-device discovery using PowerShell Storage cmdlets (Windows), lsblk/findmnt (Linux), and diskutil plist output (macOS).
- Automatic external-device refresh every five seconds while the application is open; manual Rescan remains available.
- Mounted USB drives remain visible for identification; this does not make them writable.
- GitHub Actions build matrix for Windows, Ubuntu and macOS.
- Platform-specific build output in `dist/windows`, `dist/linux`, and `dist/mac`.

## Build
Requirements: CMake 3.24+, Ninja, C++20 compiler, Qt 6.4+ Widgets and Concurrent. Qt Test is required when `BUILD_TESTING=ON` (the default).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## Safety status
Raw disk writing is deliberately disabled. The device list is discovery-only. Do not use this build to write USB devices. Enabling writes requires reviewed platform-specific volume locking/unmounting, administrator/root privilege handling, system-disk protection, capacity checks, cancellation semantics, flush and read-back verification. It must first pass destructive tests against disposable virtual disks and then test hardware.

## Build matrix
Windows CI initializes MSVC 2022 and uses the matching Qt MSVC kit. macOS uses the Qt clang_64 kit and macdeployqt. Ubuntu 24.04 uses its native Qt 6 Widgets and Concurrent development package and Ninja.

## Rufus
Rufus is a Windows-specific GPL-3.0-or-later application. This project currently uses Rufus as a behavioral/architecture reference and does not copy its source files. Any future reuse must pin the upstream commit and preserve all license notices and corresponding-source obligations.

## Local development environments

### Windows — MSYS2 UCRT64
Install the UCRT64 C++ toolchain, CMake, Ninja and Qt 6 Widgets/Concurrent in the same MSYS2 UCRT64 environment. The default VS Code preset expects MSYS2 at C:/msys64.

```sh
cmake --preset windows-ucrt64
cmake --build --preset windows-ucrt64
ctest --test-dir build/windows-ucrt64 --output-on-failure
```

### WSL Ubuntu
Install build-essential, cmake, ninja-build and qt6-base-dev inside WSL, then open the repository in a VS Code WSL window.

```sh
cmake --preset wsl-ubuntu
cmake --build --preset wsl-ubuntu
ctest --test-dir build/wsl-ubuntu --output-on-failure
```

CMake Tools supplies the active preset's compiler and Qt include paths to cpptools. If MSYS2 is installed outside C:/msys64, update CMakePresets.json.
