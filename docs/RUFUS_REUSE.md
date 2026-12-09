# Rufus source review and reuse plan

Upstream project: https://github.com/pbatard/rufus
Official project information: https://rufus.ie/

Rufus is GPL-3.0-or-later. The project is primarily a Windows application and uses Windows-specific APIs and build infrastructure. Its existing GUI must not be assumed to be portable to Linux or macOS.

## Phase 1 decision

This initial scaffold uses a native Qt 6 Widgets interface. It does not yet copy or embed Rufus source files. This keeps the UI and cross-platform build foundation independent while upstream source and component provenance are reviewed.

## Before importing upstream code

1. Pin a specific upstream tag/commit and record its SHA.
2. Review the exact source files and their platform dependencies.
3. Identify reusable algorithms/components separately from Win32 UI and device APIs.
4. Preserve copyright notices and source headers.
5. Keep a provenance list for every imported or modified file.
6. Retain GPL-3.0-or-later obligations for a derivative distribution.
7. Implement platform-specific device enumeration and privileged writes behind a shared interface.
8. Do not copy code based only on feature descriptions; inspect the actual implementation and tests.

## Suggested backend boundaries

- `ImageInspector`: image metadata, partition map and checksum validation.
- `DeviceProvider`: platform-specific removable device discovery.
- `DeviceWriter`: safe raw/image writing.
- `WriteVerifier`: post-write verification.
- `PrivilegeBroker`: narrow privileged operations; never run the whole GUI as root/admin by default.

These are planned interfaces, not implemented Phase 1 features.
