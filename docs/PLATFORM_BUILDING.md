# Platform build notes

## Windows CI
The Windows runner initializes MSVC 2022 and uses the matching Qt MSVC package. Mixing MinGW objects with Qt's MSVC import libraries causes unresolved Qt symbols.

## macOS CI
The macOS job uses the Qt clang_64 kit and packages the app bundle with macdeployqt. Device enumeration uses `diskutil list -plist external physical`, converted with the built-in `plutil` utility; the JSON switch is not assumed to be supported.

## Linux CI
Ubuntu 24.04 installs CMake, Ninja, GCC and Qt 6 Widgets from its native packages. The project minimum is Qt 6.4 to match Ubuntu 24.04 and the WSL Ubuntu package baseline.

## ISO inspection
The core engine validates the ISO-9660 primary volume descriptor at sector 16, checks mirrored little-/big-endian volume geometry fields, requires 2048-byte logical blocks, and rejects declared volume sizes larger than the actual file. It extracts system and volume identifiers and calculates SHA-256 using bounded 4 MiB reads. Qt Test fixtures cover valid images and malformed/truncated inputs. These checks establish structural consistency; they do not prove that an image is bootable or trusted.

## Device discovery
Windows uses PowerShell Storage cmdlets, Linux uses `lsblk` and `findmnt`, and macOS uses `diskutil` plist output. Mounted removable devices are intentionally listed with a mounted-state label so the user can identify their USB. No device is writable in this phase. Device enumeration must be tested on real hardware because USB bridges and OS versions report transport metadata differently.

Linux system-disk filtering follows the backing-device chain reported by `lsblk --inverse`, which also handles common mapper/LVM layouts. This is a discovery safeguard, not a substitute for a second safety check immediately before any future write.

## Local VS Code environments
The repository includes CMake configure/build presets for Windows MSYS2 UCRT64 and WSL Ubuntu. Install the CMake Tools and C/C++ extensions recommended by the workspace.

### Windows — MSYS2 UCRT64
Install the UCRT64 GCC/G++, CMake, Ninja and Qt 6 Widgets packages in the UCRT64 environment. The preset and IntelliSense fallback assume MSYS2 is installed at `C:/msys64`; update both `CMakePresets.json` and `.vscode/c_cpp_properties.json` if it is elsewhere. Open the folder in ordinary Windows VS Code (not a WSL remote window).

1. Run **CMake: Select Configure Preset** from the Command Palette and choose **windows-ucrt64**.
2. Run **CMake: Configure**. This generates the compilation database and CMake Tools supplies Qt's actual include paths and compiler flags to IntelliSense.
3. Run **CMake: Build** or use the workspace task **MUX: Build (Windows MSYS2 UCRT64)**.
4. Run `ctest --test-dir build/windows-ucrt64 --output-on-failure`.

### WSL Ubuntu
Install `build-essential cmake ninja-build qt6-base-dev` inside Ubuntu. Open the repository using **WSL: Reopen Folder in WSL** so the VS Code window and CMake Tools run inside Linux.

1. Run **CMake: Select Configure Preset** and choose **wsl-ubuntu**.
2. Run **CMake: Configure**, then **CMake: Build** or use **MUX: Build (WSL Ubuntu)**.
3. Run `ctest --test-dir build/wsl-ubuntu --output-on-failure`.

The workspace settings copy the active preset's `compile_commands.json` to `build/compile_commands.json`. The C/C++ extension uses CMake Tools as its configuration provider; `.vscode/c_cpp_properties.json` supplies platform-specific Qt include paths as a fallback. Do not open the WSL build from ordinary Windows VS Code or reuse the Windows build directory in WSL.

## USB acceptance test plan
**Do not test raw writes with valuable data or a disk containing backups.** Until the raw writer is implemented and independently reviewed, test only ISO validation and device discovery. The Start Writing button must remain disabled.

1. Build and launch on Windows/MSYS2 and WSL Ubuntu; verify there are no missing Qt/header diagnostics in VS Code.
2. Select a known-good ISO. Confirm ISO-9660 validation succeeds and SHA-256 matches an independently computed hash.
3. Select a renamed text file and a truncated/corrupt ISO. Both must be rejected; writing must remain disabled.
4. Plug in and unplug the spare USB, press RESCAN, and confirm the model/capacity/path match the physical drive. Mounted USBs should appear labelled MOUNTED; internal/system disks must not appear.
5. Repeat device discovery on each supported OS before enabling any raw write operation.
6. Future writer acceptance: verify target identity and capacity again immediately before write; safely unmount/lock; write exact bytes; flush; read back and compare; test cancellation and injected short-write/I/O errors on disposable virtual disks.
7. Boot the test USB on UEFI hardware. Record firmware, boot menu result, and OS startup. Test legacy BIOS only if it is an explicit product requirement.
8. If persistence is implemented, create a test file, reboot, and verify it survives.

**Success criteria:** CI build and core tests pass for all three platforms; local MSYS2 and WSL builds pass; known-good/bad ISO cases behave correctly; real USB identification is correct and internal disks are excluded. USB-writing success is a separate gate requiring successful destructive-write, read-back, and real-hardware boot tests. Persistence success is a further separate gate.
