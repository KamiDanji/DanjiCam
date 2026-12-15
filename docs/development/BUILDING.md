# Building Danji Cam

| Field | Value |
|---|---|
| Status | Active (M0) |
| Applies to | Windows 10/11 x64, MSVC (VS 2022 17.14 or newer) |
| Related | ADR-0009 (dependencies), ADR-0013 (testing), `CMakePresets.json` |

## 1. Prerequisites

| Tool | Version | Notes |
|---|---|---|
| Visual Studio 2022 | 17.14+ with *Desktop development with C++* | Provides MSVC, the Windows SDK, and the bundled CMake and Ninja |
| CMake | 3.28+ | Bundled with VS. It is on `PATH` in a Developer shell. |
| Ninja | 1.11+ | Bundled with VS |
| vcpkg | Any recent clone | Set `VCPKG_ROOT` (for example `C:\vcpkg`). Packages are pinned by `builtin-baseline` in `vcpkg.json`. |
| Qt | 6.8.3, `msvc2022_64` | Needed only for the app (`DANJI_BUILD_APP=ON`). The presets look in `C:\Qt\6.8.3\msvc2022_64` by default. Override with `-DCMAKE_PREFIX_PATH=<dir>`. |
| PowerShell 7 | 7.x (`pwsh`) | Runs the lint checks. Windows PowerShell 5.1 is used as a fallback. |

Optional: *Graphics Tools* (Windows optional feature) enables the D3D11 debug layer in Debug builds. Without it, the device is created without the layer.

### Installing Qt (once per machine)

```powershell
python -m venv C:\Qt\.aqt-venv
C:\Qt\.aqt-venv\Scripts\pip install aqtinstall
C:\Qt\.aqt-venv\Scripts\aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -O C:\Qt
```

## 2. Build

Open a **Developer PowerShell for VS 2022** (this puts `cl`, `cmake` and `ninja` on `PATH`). Then run:

```powershell
cd C:\Dev\DanjiCam-Claude                     # or your worktree
$env:VCPKG_ROOT = 'C:\vcpkg'                  # once per shell, or set it permanently

# Full build including the Qt app (Qt from C:\Qt\6.8.3\msvc2022_64):
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug

# Engine and tests only, without Qt:
cmake --preset windows-msvc-debug-engine
cmake --build --preset windows-msvc-debug-engine
ctest --preset windows-msvc-debug-engine
```

The first configure builds the vcpkg dependencies, which takes a few minutes. Later configures reuse vcpkg's binary cache.

| Preset | Use |
|---|---|
| `windows-msvc-debug` | Day-to-day development, with the D3D11 debug layer when available |
| `windows-msvc-relwithdebinfo` | Profiling |
| `windows-msvc-release` | Release builds and the CI artifact |
| `windows-msvc-debug-engine` | Machines without Qt (engine libraries, tests, lint) |

Output goes to `out/build/<preset>/`. The app is `apps/danjicam/danjicam.exe`, with the Qt runtime copied next to it by `windeployqt`. Logs go to `%LOCALAPPDATA%\DanjiCam\Danji Cam\logs\danjicam.log`.

## 3. Tests

`ctest` runs every label except `hardware`:

| Label | What | Needs |
|---|---|---|
| `unit` | Core primitives, output router | Nothing |
| `gpu` | Device and texture pool on the WARP adapter | Nothing (WARP is part of Windows) |
| `lint` | Banned APIs (ADR-0011), dependency rule (ARCHITECTURE §3), and seeded-violation self-tests | `pwsh` |
| `hardware` | Real camera, GPU and virtual camera (from M1) | A dev machine. Run with `ctest --preset <p> -L hardware`. |

The build also compiles every public header on its own (`danji_header_check`), so a header that does not include what it uses fails the build.

## 4. Continuous integration

**Currently disabled on GitHub (2026-12-15, owner decision): builds and tests run locally.** Re-enable with `gh workflow enable windows`. When enabled, `.github/workflows/windows.yml` runs on pushes to `main`, `develop` and `agent/**`, and on PRs into `main`/`develop`. It runs the Debug and Release presets on `windows-2025`, with Qt from `jurplel/install-qt-action`, vcpkg checked out at the manifest baseline, and a cached binary store. Release builds upload `danjicam` with its Qt runtime as an artifact.

## 5. Troubleshooting

| Symptom | Fix |
|---|---|
| `Could not find a package configuration file provided by "Qt6"` | Install Qt as in §1, pass `-DCMAKE_PREFIX_PATH=<Qt>\msvc2022_64`, or use the `-engine` preset. |
| `CMAKE_CXX_COMPILER: cl ... not found` or Ninja missing | Use a Developer PowerShell for VS 2022. |
| `VCPKG_ROOT` is empty, or the toolchain file is not found | Set `$env:VCPKG_ROOT` before configuring. |
| Test discovery times out on the first run | Antivirus scanning a freshly linked executable. Discovery allows 30 s. Re-run `ctest`. |
