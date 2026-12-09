# Platform build notes

## Windows CI

The Windows runner must use the MSVC environment matching the Qt package. The CI workflow initializes MSVC 2022 and explicitly selects `cl.exe`; mixing MinGW objects with Qt's MSVC import libraries causes unresolved Qt symbols at link time.

## macOS CI

The macOS job uses the Qt `clang_64` kit and packages the resulting app bundle with `macdeployqt`. A cancelled Actions job is not evidence of a compiler failure; inspect the new run's logs.

## Linux CI

Ubuntu uses the Qt GCC kit and Ninja.

## Device discovery

The device provider uses PowerShell Storage cmdlets on Windows, `lsblk`/ `findmnt` on Linux, and `diskutil` JSON output on macOS. Device enumeration must be tested on real hardware before release. Different OS versions and removable-drive bridges may report transport/removable metadata differently.

## Local VS Code environments

The repository includes CMake configure/build presets for Windows MSYS2 UCRT64 and WSL Ubuntu. The Windows preset assumes C:/msys64/ucrt64; update it if MSYS2 is installed elsewhere. Install Qt 6 Widgets in the same environment as the compiler. The WSL preset assumes Ubuntu packages under /usr and must be used from a VS Code WSL window. CMake Tools generates compile_commands.json; cpptools consumes it through the CMake Tools configuration provider to avoid stale or manually duplicated Qt include paths.

## USB acceptance test plan

**Do not test raw writes with valuable data or a disk containing backups.** Until the raw writer is implemented and independently reviewed, only test ISO validation and device discovery; the Start Writing button must remain disabled.

When writing is enabled in a future release, use a spare USB drive with no needed data and record its model/capacity before every run. Acceptance gates:

1. Build and launch on Windows/MSYS2, WSL Ubuntu, and each CI platform.
2. Select a known-good ISO: ISO-9660 descriptor is detected and SHA-256 matches an independently computed hash.
3. Select a renamed text file or corrupt/truncated ISO: validation rejects it and writing stays disabled.
4. Plug/unplug two USB drives: device list refreshes correctly and reports the correct model/capacity.
5. Confirm internal/system disks never appear as write targets; mounted/in-use targets are blocked until safely unmounted.
6. For the future writer, write only to the explicitly selected USB, verify byte-for-byte read-back, cancel during a controlled test, and confirm errors/short writes are reported.
7. Boot the USB on real UEFI hardware; verify the expected boot menu and OS startup. Repeat on legacy BIOS only if that boot mode is a stated product requirement.
8. Verify the persistence partition (if enabled) by creating a test file, rebooting, and confirming the file remains.

A CI-green build proves compilation/package steps only. A release is not considered USB-writing-successful until destructive-write, read-back, and real-hardware boot tests pass.

