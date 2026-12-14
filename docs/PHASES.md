# MUX Media Creation Tool — Four-phase plan

## Phase 1 — Foundation & UI

- Establish repository and directory conventions.
- Set up C++20, Qt 6 Widgets, CMake and Ninja.
- Implement the first MUX black/cyan desktop UI.
- Add ISO file selection UI.
- Keep USB writing disabled until a safe backend exists.
- Add CI builds for Windows and Linux.
- Validate that Windows CI emits `dist/windows/MuxMediaCreationTool.exe`.

## Phase 2 — ISO & USB engine

- Inspect ISO metadata without calculating a full-image checksum.
- Enumerate removable devices using platform-specific backends.
- Show model, capacity, bus, partitions and mount state.
- Add privilege-separated raw-device access.
- Add safe target confirmation and system-disk protection.
- Implement image writing with cancellation and progress reporting.

## Phase 3 — Write engine (Linux DD mode) and advanced features

- UEFI/GPT and hybrid ISO compatibility.
- MUXOS Live USB persistence partition/layout.
- Post-write verification and read-back checks.
- Windows Fast Startup advisory (read-only detection where possible).
- Error recovery, structured logs and device revalidation immediately before writes.

## Phase 4 — Release

- Windows portable package.
- Linux packages (AppImage and/or DEB after dependency review).
- Hardware and VM test matrix.
- Reproducible release builds, checksums, documentation and release notes.

## Phase gates

A phase is complete only when its acceptance tests pass. A CI build is not proof that raw USB writing is safe; destructive operations require dedicated tests against disposable virtual disks and test hardware.
