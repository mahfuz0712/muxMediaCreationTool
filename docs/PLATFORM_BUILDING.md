# Platform build notes

## Windows CI

The Windows runner must use the MSVC environment matching the Qt package. The CI workflow initializes MSVC 2022 and explicitly selects `cl.exe`; mixing MinGW objects with Qt's MSVC import libraries causes unresolved Qt symbols at link time.

## macOS CI

The macOS job uses the Qt `clang_64` kit and packages the resulting app bundle with `macdeployqt`. A cancelled Actions job is not evidence of a compiler failure; inspect the new run's logs.

## Linux CI

Ubuntu uses the Qt GCC kit and Ninja.

## Device discovery

The device provider uses PowerShell Storage cmdlets on Windows, `lsblk`/ `findmnt` on Linux, and `diskutil` JSON output on macOS. Device enumeration must be tested on real hardware before release. Different OS versions and removable-drive bridges may report transport/removable metadata differently.
