# MUX Media Creation Tool

Cross-platform C++20 / Qt 6 application for preparing MUXOS bootable USB media.

## Implemented
- MUX black and neon-cyan UI.
- ISO-9660 primary volume descriptor validation.
- SHA-256 hashing of selected ISO images.
- External-device discovery using PowerShell Storage cmdlets (Windows), lsblk/findmnt (Linux), and diskutil JSON (macOS).
- GitHub Actions build matrix for Windows, Ubuntu and macOS.
- Platform-specific build output in `dist/windows`, `dist/linux`, and `dist/mac`.

## Build
Requirements: CMake 3.24+, Ninja, C++20 compiler, Qt 6.5+ Widgets.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## Safety status
Raw disk writing is deliberately disabled in this branch. The device list is discovery-only. Before enabling writes, implement and test platform-specific volume locking/unmounting, administrator/root privilege handling, system-disk protection, capacity checks, write cancellation semantics, flush and read-back verification. Do not use this preview to write USB devices.

## Build matrix
Windows CI initializes MSVC 2022 and uses the matching Qt MSVC kit; this avoids mixing MinGW objects with MSVC Qt import libraries. macOS uses the Qt clang_64 kit and macdeployqt. Linux uses Qt GCC.

## Rufus
Rufus is a Windows-specific GPL-3.0-or-later application. This project currently uses Rufus as a behavioral/architecture reference and does not copy its source files. Any future reuse must pin the upstream commit and preserve all license notices and corresponding-source obligations.
