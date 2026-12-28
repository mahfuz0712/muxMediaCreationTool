# MUX Media Creation Tool

Windows and Linux C++20 / Qt 6 application for preparing MUXOS bootable USB media.

## Implemented
- MUX black and neon-cyan UI.
- ISO-9660 primary volume descriptor validation, including mirrored endian fields and volume geometry.
- ISO system/volume identifiers, declared image capacity and logical block size inspection.
- Lightweight ISO-9660 metadata inspection in a background worker; no full-image checksum is calculated.
- Automated tests for ISO metadata, the write engine (fault injection), device safety gates, the Linux probe/helper and release parsing.
- External-device discovery using PowerShell Storage cmdlets (Windows) and lsblk/findmnt (Linux).
- Automatic external-device discovery runs until the first external device is found, then pauses; manual Rescan remains available.
- Mounted USB drives remain visible for identification; this does not make them writable.
- GitHub Actions build matrix for Windows and Ubuntu Linux.
- Platform-specific build output in `dist/windows` and `dist/linux`.

## Build
Requirements: CMake 3.24+, Ninja, C++20 compiler, Qt 6.4+ Widgets and Concurrent. Qt Test is required when `BUILD_TESTING=ON` (the default).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## muxOS only
This tool writes **muxOS images only**. The ISO-9660 volume label must start with `MUXOS` (for example `MUXOS-0.1.0`); any other image, including other Linux distributions and Windows, is rejected by both the GUI and the privileged helper. The label is a guard against picking the wrong file, not a security boundary: anyone can label an image `MUXOS`. When building the ISO set it explicitly (live-build: `lb config --iso-volume "MUXOS-<version>"`, 32 characters at most).

## Writing a stick (Linux)
Status: **implemented and tested on temp files, fixture trees and Linux loop devices; not yet tested on a real USB stick.**
See `docs/WRITE_ENGINE.md` for the threat model, every gate and the full tested / not-tested table.

- Mode: raw block copy (dd style) of a hybrid ISO to the whole disk. The muxOS ISO is hybrid, so the stick boots as the ISO's own MBR/GPT layout dictates.
- The GUI never runs as root. `mux-write-helper` is started with `pkexec`, re-validates the ISO and the device itself, unmounts partitions, writes 4 MiB sector-aligned chunks with `O_DIRECT`, flushes, reads the device back and compares SHA-256 with the image.
- Only removable/USB disks are listed. The system disk (including LVM/dm backing), any disk with a system mount or swap, the disk holding the ISO file, read-only disks and disks over 256 GiB (unless "show large disks" + extra confirmation) are refused. You must type the device name to confirm.
- Cancel stops at the next 4 MiB boundary. A cancelled or failed write leaves the stick **unusable until it is written again**; the app says so.
- Image sources: a local ISO (a sibling `<name>.iso.sha256` is used automatically) or "Download latest", which fetches the release from the URL in `src/core/ReleaseConfig.h` and refuses anything that does not match its published `.sha256`.
- **Windows (new in 0.4.0):** same raw copy + read-back SHA-256. The GUI runs as a normal user and starts `mux-write-helper.exe` with a UAC prompt (`ShellExecuteEx runas`); progress and CANCEL travel over a per-session named pipe. The helper re-probes the disk with Win32 IOCTLs (bus type must be USB, not the disk behind `System32`, not the disk holding the ISO or this program), then locks and dismounts every volume of the stick, opens `\\.\PhysicalDriveN` unbuffered/write-through, writes, flushes and verifies. CI proves the whole path on a VHD (including the GUI-side session over the pipe); **a real USB stick on real Windows hardware has not been tested yet.** USB-SATA/UAS bridges that report a non-USB bus type are not listed (safe default).
- **Secure Boot is not supported by muxOS yet.** Turn it off in the firmware settings.

### Not supported (honest list)
ISO-mode extraction (FAT32/NTFS + bootloader install), any non-muxOS image, non-hybrid ISOs, persistence partitions, Windows writing, macOS, ARM. Do not use this tool for those.

### Install (Linux)
```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build && sudo cmake --install build
```
This installs the helper to `/usr/libexec/mux-media-creation-tool/` and the polkit action to `/usr/share/polkit-1/actions/`. A developer build can run `dist/linux/MuxMediaCreationTool`; it finds `dist/linux/mux-write-helper` next to itself and `pkexec` asks for the password with a generic prompt.

### Troubleshooting
- **Stick does not appear in the list**: press RESCAN; it must be a USB or removable disk, not a partition, not the disk holding the ISO, and under 256 GiB (tick "show large disks" otherwise).
- **"Administrator authentication was cancelled"**: nothing was written. Make sure `pkexec` (polkit) is installed and a polkit agent is running in your desktop session.
- **The PC ignores the stick**: open the firmware boot menu (usually F12, F10, Esc or F2 right after power-on) and pick the USB entry (UEFI one if there are two). Turn **Secure Boot off**.
- **Write succeeded but boots badly**: try another USB port or stick; as a fallback write the same ISO in DD mode with Rufus or balenaEtcher.
- **Verification failed**: the data read back differs from the image; the stick or port is faulty. Do not boot from it.
- **Device is busy / cannot unmount**: close file managers and terminals using the stick and try again; the tool never force-unmounts.

## Tests
```sh
ctest --test-dir build --output-on-failure
sudo ctest --test-dir build -R MuxLinuxBackendTests --output-on-failure   # also runs the real loop-device tests
```
Without root the loop-device tests are reported as SKIPPED (not passed). No test touches a real disk.

## Build matrix
Windows CI initializes MSVC 2022 and uses the matching Qt MSVC kit. Ubuntu 24.04 uses its native Qt 6 Widgets and Concurrent development package and Ninja.

## Rufus
Rufus is a Windows-specific GPL-3.0-or-later application. This project uses Rufus only as a behavioral reference; the write engine, probe and helper are independent implementations and no Rufus source file has been copied or adapted (see THIRD_PARTY_NOTICES.md). Any future reuse must pin the upstream commit and preserve all license notices and corresponding-source obligations.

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
