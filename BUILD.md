# Trichrome Lab 0.6 — build instructions

Windows x64 and macOS build sources for Trichrome Lab, a film digitization
workspace. This archive corresponds to the Windows 0.6 release based on revision
`ed4fdf2`. It is not the installer.

- [工作区与三拍配组](STUDIO-0.5-ZH.md) · [光源校准](docs/LIGHT-CALIBRATION-ZH.md)
- [macOS build instructions](docs/MACOS14_BUILD_ZH.md) · [Windows packaging](packaging/windows/README.md)

## Windows x64

Use CMake 3.22+, Ninja, a C++20 compiler, Qt 6 (including SerialPort,
Qt Quick, Quick Controls, Quick Dialogs, Widgets and the TIFF plugin), OpenCV,
TIFF, LittleCMS 2 and zlib. Use matching MinGW dependencies. The release used
Qt 6.11.1 and MinGW 13.1. The patched LibRaw, Adobe DNG SDK and lens data are
included under `third_party/`. Use an out-of-tree build.

Two directories named `build-lab-06-3dce17b/` and `build-studio-1220/` are
source inputs, **not** build output. The Windows release uses the first
directory's CMake overlay to select the included Windows decoder and cache
sources. That overlay also includes the test-assertion settings from the
second directory. Keep these directories together.

PowerShell example from this source root with the toolchain on PATH and Qt,
Qt SerialPort and the image-library installation prefixes on CMAKE_PREFIX_PATH:

```powershell
$overlay = (Resolve-Path 'build-lab-06-3dce17b/win-overlay/win.cmake').Path
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PROJECT_SoftLoafTrichrome_INCLUDE=$overlay"
cmake --build build-win --parallel
ctest --test-dir build-win --output-on-failure
```

For TIFF tests, make the matching Qt imageformats plugins available. To test
capture-time grouping use Python 3 with a deployed EXE and its Qt runtime:

```powershell
python tests/studio_tri_order.py 'path/to/Trichrome Lab.exe'
```

Real camera test fixtures are not distributed. Set
`SOFTLOAF_TRICHROME_RAW_FIXTURE_ROOT` to the directory corresponding to
`tests/fixtures/raw_compat_manifest.tsv` to enable the optional regression test.
Release packaging scripts that call `git archive` need the source files committed
in a clean checkout, including both Windows build-instruction directories.
For macOS follow the separate build guide above, **without** the Windows overlay.

## Source and notices

This is a modified application based on
[SoftLoaf-Trichrome](https://github.com/Flemyng1999/SoftLoaf-Trichrome),
not an official upstream release. See [source attribution](SOURCE_ATTRIBUTION.md),
[GNU GPL v3](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md).
Dependencies retain their own notices and terms.

This public snapshot omits internal hand-off notes and old release materials.
Examples of local paths and the test fixture fallback have been made portable.
The application source, including both Windows overlay files, is unchanged.
