# Write engine design (Phase 3)

Status: design + implementation notes. The status table at the bottom is the
source of truth for what is tested where; update it with every change.

Raw writing stays **disabled in the GUI until every gate below exists and has a
test that proves it refuses**. Nothing here has been run against a real USB
stick unless the status table says so.

## 1. Goal and non-goals

Goal: write a hybrid ISO (the muxOS Debian live ISO) byte-for-byte to a whole
removable disk, flush it, read it back and prove it matches, without ever
touching a disk the user did not intend.

Non-goals (this phase): ISO-mode extraction (FAT32 + bootloader install),
Windows installation media, persistence partitions, macOS, ARM, Secure Boot.
The ISO must be a hybrid image; a plain El Torito-only ISO is *not* made
bootable by a raw copy, and the tool does not claim otherwise.

## 2. Threat model

| Threat | Consequence | Mitigation (gate) |
|---|---|---|
| User picks the wrong disk | Data loss | Only USB/removable disks listed; typed confirmation of device name; size and model shown |
| Device list is stale (stick swapped, disk re-enumerated) | Wrong disk overwritten | Helper re-probes the device itself and re-derives the confirmation token from fresh facts (G5) |
| Target is the system disk, holds a system mount, backs `/` through LVM/dm, holds the ISO file | Unbootable machine / data loss | G1 (pure policy function, unit tested) |
| Path trickery (`/dev/disk/by-id/..` symlink, `/dev/sda1`, `../`, regular file as root) | Arbitrary file/partition overwritten as root | G2 strict path regex, `lstat` must be a block device, no symlinks, whole disk only |
| GUI run as root | Whole UI attack surface is privileged | GUI stays unprivileged; only `mux-write-helper` runs via `pkexec` |
| Helper abused through pkexec to overwrite files | Root file overwrite | Production helper has **no** `--test-device` code compiled in; test binary is never installed and refuses to run under pkexec |
| ISO is read as root | Reads a root-only file | ISO is opened with `setfsuid(PKEXEC_UID)`; must be a regular file and pass ISO-9660 inspection |
| Partial write reported as success | User boots a corrupt stick | Success only after flush + read-back SHA-256 equal to the SHA-256 of the bytes read from the ISO |
| Cancel / removal / I/O error mid-write | Half-written stick | Result carries `deviceModified=true` and an explicit "unusable until rewritten" message; never reported as success |
| Image tampered or corrupted in download | Bad media | Download verified against `.sha256` before it can be selected; engine re-hashes if an expected hash is given |
| ISO changes on disk between check and write | Unverified content written | Hash computed during the write pass is compared with the pre-flight hash |

Honest limits: the confirmation token binds the user's typed confirmation to a
specific device identity (path, size, model). It is **not** a secret and does
not stop a local attacker who can already authenticate through polkit; polkit
authentication is the authorisation boundary.

## 3. Components

```
GUI (unprivileged, Qt Widgets)
  WriteSession ──QProcess──▶ pkexec ─▶ mux-write-helper (root, Qt Core only)
                                         │ re-probes + re-checks everything
core/write (std C++20, no Qt):           ▼
  PathPolicy        strict device-path grammar
  DeviceFacts       what we know about a disk (filled by a probe)
  evaluateDevice()  pure gate function: facts + policy -> refusal or OK
  confirmationToken()
  IBlockDevice      open/size/sector/readonly/write/read/flush (mockable)
  WriteEngine       validate -> write -> flush -> verify -> result
  Sha256            self-contained, tested against NIST vectors
Platform backends:
  Linux:   LinuxDeviceProbe (sysfs, /proc/self/mountinfo), PosixBlockDevice
  Windows: WinDeviceProbe, WinBlockDevice (added after Linux is stable)
```

`WriteEngine` only sees an `IBlockDevice`, so every failure mode (short write,
I/O error, device vanishing, read-back corruption) is injected in unit tests
with a fault-injecting wrapper around a temp file. No test needs real hardware.

## 4. Gates

All gates live in `evaluateDevice()` (pure function, one unit test per gate
that proves it refuses) unless noted.

- **G1 device eligibility** – refuse when any of: not removable and not on the
  USB bus; flagged system/boot disk; disk backing `/` (including through
  dm/LVM `slaves`); any partition mounted at a system path (`/`, `/boot`,
  `/boot/efi`, `/usr`, `/var`, `/etc`, `/home`, `/opt`, `/srv`, swap); disk that
  holds the ISO file; read-only; size unknown/zero; bigger than the configurable
  limit (default 256 GB) unless `allowLargeDisks`; device is a partition rather
  than a whole disk; has holders (dm/md on top of its partitions).
- **G2 path grammar** – Linux `^/dev/(sd[a-z]{1,3}|mmcblk[0-9]{1,3})$`, Windows
  `^\\.\PhysicalDrive[0-9]{1,3}$`. Checked in the GUI, the helper and the
  backends. Linux additionally requires `lstat` → block device, not a symlink.
- **G3 image checks** – ISO-9660 inspection ok, **muxOS only** (ISO volume label must start with `MUXOS`; the real build uses `MUXOS_0_1`; checked in the GUI and again in the helper; a label is a guard against mistakes, not a security boundary), `image size <= device size`,
  non-empty, regular file, and if a SHA-256 is supplied the whole file hashes to
  it before the first byte is written.
- **G4 mounted partitions** – non-system mounts of the target are unmounted by
  the helper (`umount2`, no `MNT_FORCE`, no shell). Any failure aborts. The
  device is then opened `O_EXCL` so the kernel refuses if something still holds
  it, and the probe is repeated after the open.
- **G5 re-check + token** – the helper probes the device again after
  authentication and recomputes
  `SHA-256("MUXWRITE1\n"+path+"\n"+sizeBytes+"\n"+model+"\n"+typedName)`.
  A mismatch with the token the GUI sent aborts. `typedName` is the device
  short name the user had to type (`sdb`, `PhysicalDrive2`) and must equal the
  one derived from the path.
- **G6 cancel** – checked between 4 MiB chunks (and during verify). A cancel
  after the first write yields `Cancelled` with `deviceModified=true`.

## 5. Write algorithm

1. validate (G1–G3, G5) → `Validating`
2. unmount / lock (G4) → `Preparing`
3. open device exclusively; sector size from the device (`BLKSSZGET`); chunk =
   4 MiB (always a multiple of the sector size); aligned buffer (4 KiB
   alignment) so `O_DIRECT` is valid
4. loop: read chunk from ISO → feed SHA-256 → zero-pad the final chunk up to
   the sector size → `pwrite` fully (loop on short writes; a zero-progress
   write is an error) → progress callback (bytes written, speed, ETA)
5. `fsync` / `fdatasync`, `BLKFLSBUF` best-effort → `Flushing`
6. verify: read the device back with `O_DIRECT` (so the page cache cannot
   answer for the device), hash exactly `imageSize` bytes, compare with the
   write-pass hash → `Verifying`
7. result: `Ok`, `Cancelled`, `ValidationFailed`, `IoError`, `VerifyFailed`,
   `DeviceRemoved`, each with `deviceModified`, bytes written and a message.

The padding after the last ISO byte (up to one sector) is zero and not part of
the verification, which is defined over the image bytes only.

## 6. Linux privilege model

The GUI never runs as root. It starts
`pkexec /usr/libexec/mux-media-creation-tool/mux-write-helper …` (or the helper
next to the executable in a developer build). A polkit action file
(`data/linux/org.muxos.mediatool.write.policy`) names that exact path with
`auth_admin`. The helper reads control commands on stdin (`CANCEL`, and EOF is
also treated as cancel so a crashed GUI never leaves a runaway root writer) and
prints one JSON object per line on stdout:

```
{"event":"phase","phase":"write"}
{"event":"progress","phase":"write","done":123,"total":456,"bps":78}
{"event":"result","status":"ok","deviceModified":true,"written":456,"message":"…"}
```

## 7. Test strategy

- Unit (no disk): SHA-256 vectors, path grammar, token, every G1 refusal.
- Engine on temp files with a fault-injecting `IBlockDevice`: success + byte
  equality, too small, read-only, cancel (before/after first write), write
  failure, short writes, verify corruption, device removal, empty/invalid
  image, large sparse image with bounded RSS.
- Linux probe on real kernel objects: loop devices (when root + loop
  available; otherwise skipped *visibly*), mountinfo parsing from fixtures.
- Helper end-to-end: test-mode helper binary (never installed) writes a temp
  file/loop device and the test parses the JSON protocol, including cancel.
- Not possible in CI: real USB behaviour, pkexec prompt, Windows API calls on
  real disks, boot tests. These are listed as *not tested* until someone does
  them.

## 8. Status table

"Unit" = automated, no disk. "Virtual" = automated against temp files, fixture sysfs trees or real
Linux loop devices (root only; CI runs them with sudo). "Hardware" = a real USB stick on a real machine.

| Area | Unit | Virtual | Hardware |
|---|---|---|---|
| SHA-256 (NIST vectors, odd splits vs Qt) | yes | - | - |
| Write engine: byte-exact write, padding, 512/4K sectors | yes | yes (temp files) | **not tested** |
| Too small / read-only / empty / invalid image | yes | yes | not tested |
| muxOS-only gate (label rule; helper refuses Ubuntu/Debian-live/Windows/unlabelled ISOs untouched) | yes | yes | - |
| Download picks newest non-draft release incl. pre-releases (parsing) | yes | - | not tested against the live API |
| Cancel before write, mid-write, during verify | yes | yes (helper over stdin, EOF) | not tested |
| Write error, short writes, zero-progress, partial sector, flush failure | yes (injected) | - | not tested |
| Verify failure (silent corruption), device removal in write/verify | yes (injected) | - | **not tested** (real unplug) |
| Bounded memory (512 MiB image, RSS < +64 MiB) | yes | yes | - |
| Gates G1 (system disk, system mount, holds ISO, non-removable, holders, large disk, read-only, partitions) | yes (one test each) | yes (fixture sysfs; helper refuses without touching the file) | not tested on real system disks |
| dm/LVM root resolves to its backing disk | - | yes (fixture tree only) | **not tested** on a real LVM/LUKS machine |
| Swap-on-target detection | no (code exists, untested) | no | no |
| G2 path grammar / symlink / regular-file refusal | yes | yes | - |
| G5 token + typed name, stale size/model | yes | yes | - |
| Real block-device path: O_EXCL\|O_DIRECT, BLK ioctls, unmount, write, read-back | - | yes (loop device, root) | **not tested** on USB bridges |
| Unmount of a mounted target before writing | - | yes (ext4 on loop) | not tested (udisks automount races) |
| Refusing a system mount on the target without unmounting it | - | yes (loop mounted on /opt) | - |
| pkexec / polkit prompt, helper path discovery | no | no | **not tested** |
| GUI wizard (confirm dialog, progress, cancel) | no automated tests | started offscreen only | **not tested** |
| Download + .sha256 verification | parsing only | no network test | **not tested** |
| Boot of the written stick (UEFI, Secure Boot off) | - | - | **not tested** |
| Windows backend (probe, volume lock/dismount, unbuffered write, runas helper, named pipe) | yes, on a VHD in CI (helper and GUI-side WriteSession) | - | real USB stick, real UAC prompt on a desktop session |

Known limitations: see README.
