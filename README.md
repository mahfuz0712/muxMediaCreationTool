# MUX Media Creation Tool

A cross-platform desktop application for creating bootable MUXOS USB media, designed with the MUX black-and-neon-cyan visual language.

> **Current status: Phase 1 — foundation and UI prototype.** USB device enumeration, partitioning and image writing are intentionally not implemented yet. The Start button is disabled to prevent accidental data loss.

## Technology

- C++20
- Qt 6 Widgets
- CMake
- Ninja
- GitHub Actions build matrix (Windows, Linux, macOS)

## Directory layout

```text
mux-media-creation-tool/
├── .github/workflows/       # CI builds
├── docs/                    # Project phases and technical notes
├── dist/
│   ├── windows/             # Windows executable output
│   ├── linux/               # Linux executable output
│   └── mac/                 # macOS application output
├── public/                  # Public assets and UI styles
├── src/                     # All application source code
├── metadata.json
├── CMakeLists.txt
└── README.md
```

## Build locally

Requirements: CMake 3.24+, Ninja, a C++20 compiler and Qt 6.5+ with the Widgets module.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The executable is placed under the platform-specific `dist/` directory.

### Windows

Use a Qt 6 kit matching the selected compiler (MSVC or MinGW). Configure with Ninja from the matching developer environment. The GitHub Actions workflow currently uses the official Qt MSVC kit and deploys Qt runtime dependencies with `windeployqt`.

### Linux

Install the Qt 6 Widgets development package, CMake, Ninja and a C++20 compiler, then run the commands above.

### macOS

Install Qt 6, CMake and Ninja. Build with the matching Qt kit. The CI workflow uses `macdeployqt` to bundle Qt frameworks into the `.app` bundle.

## Four development phases

1. **Foundation & UI:** repository, project layout, build system, MUX UI and Windows/Linux/macOS CI builds.
2. **ISO & USB engine:** image inspection, removable-device enumeration, safe target selection and writing backend.
3. **Advanced features:** UEFI/GPT handling, verification, persistence layout and robust failure recovery.
4. **Release:** platform packaging, hardware testing, documentation and signed/reproducible releases where possible.

See [docs/PHASES.md](docs/PHASES.md) and [docs/RUFUS_REUSE.md](docs/RUFUS_REUSE.md).

## Safety

No raw disk-writing code is enabled in Phase 1. USB writing must not be implemented without explicit target confirmation, system-disk protection, privilege separation and post-write verification.

## Licensing

The project is planned to use GPL-3.0-or-later because the intended Rufus-derived functionality is GPL-3.0-or-later. Preserve upstream notices and publish corresponding source for distributed binaries. See `LICENSE` and `THIRD_PARTY_NOTICES.md` before incorporating upstream code.
