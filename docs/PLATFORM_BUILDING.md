# Platform build notes

## Windows CI
The Windows runner initializes MSVC 2022 and uses the matching Qt MSVC package. Mixing MinGW objects with Qt's MSVC import libraries causes unresolved Qt symbols.

## macOS CI
The macOS job uses the Qt clang_64 kit and packages the app bundle with macdeployqt. Device enumeration uses `diskutil list -plist external physical`, converted with the built-in `plutil` utility; the JSON switch is not assumed to be supported.

## Linux CI
Ubuntu 24.04 installs CMake, Ninja, GCC and Qt 6 Widgets from its native packages. The project minimum is Qt 6.4 to match Ubuntu 24.04 and the WSL Ubuntu package baseline.

## Device discovery
Windows uses PowerShell Storage cmdlets, Linux uses `lsblk` and `findmnt`, and macOS uses `diskutil` plist output. Mounted removable devices are intentionally listed with a mounted-state label so the user can identify their USB. No device is writable in this phase. Device enumeration must be tested on real hardware because USB bridges and OS versions report transport metadata differently.

Linux system-disk filtering follows the backing-device chain reported by `lsblk --inverse`, which also handles common mapper/LVM layouts. This is a discovery safeguard, not a substitute for a second safety check immediately before any future write.

## Local VS Code environments
The repository includes CMake configure/build presets for Windows MSYS2 UCRT64 and WSL Ubuntu. The Windows preset assumes C:/msys64/ucrt64; update it if MSYS2 is installed elsewhere. Install Qt 6 Widgets in the same environment as the compiler. The WSL preset assumes Ubuntu packages under /usr and must be used from a VS Code WSL window. CMake Tools provides the active preset's compile commands and include paths to cpptools.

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

**Success criteria:** CI build and artifact upload pass for all three platforms; local MSYS2 and WSL builds pass; known-good/bad ISO cases behave correctly; real USB identification is correct and internal disks are excluded. USB-writing success is a separate gate requiring successful destructive-write, read-back, and real-hardware boot tests. Persistence success is a further separate gate.
