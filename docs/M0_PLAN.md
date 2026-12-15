# M0 Implementation Plan — Architecture, Bootstrap, Dependencies, CI, Windows Build

| Field | Value |
|---|---|
| Status | **Approved 2026-12-15** (owner approved the plan as proposed, including §5 items 2–4) |
| Date | 2026-12-15 |
| Scope rule | M0 delivers a compiling, tested skeleton. It does **not** implement capture, tracking, VFX or the virtual camera, and it does not commit to an ML or virtual camera implementation. |

## 1. Deliverables

| # | Work item | Output | Done when |
|---|---|---|---|
| M0.1 | Repo hygiene | `.gitignore`, `.gitattributes`, `.editorconfig`, `.clang-format`, `.clang-tidy`, `README.md` | Files present. CRLF/LF policy enforced. |
| M0.2 | CMake root + presets | `CMakeLists.txt`, `CMakePresets.json` (`windows-msvc-{debug,relwithdebinfo,release}`, Ninja), `cmake/` modules (warnings `/W4 /WX /permissive- /utf-8 /Zc:__cplusplus`, C++23, Windows defines `NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _WIN32_WINNT=0x0A00`) | `cmake --preset windows-msvc-debug && cmake --build --preset windows-msvc-debug` succeeds from a VS Developer shell |
| M0.3 | vcpkg manifest | `vcpkg.json` with a pinned baseline: `wil`, `spdlog`, `nlohmann-json`, `gtest`. Triplet `x64-windows-static-md`. | Clean configure installs dependencies automatically |
| M0.4 | Qt integration | Qt 6 LTS located with `CMAKE_PREFIX_PATH`. `qt_standard_project_setup()`. `windeployqt` post-build step. | App links Qt6::Quick dynamically |
| M0.5 | `danji_core` library | `types.h` (done), `BoundedQueue<T>`, `LatestValue<T>`, logging facade (spdlog), HRESULT→`Error` helper | Unit tests: queue bounds and drop-oldest, LatestValue concurrency, error conversion |
| M0.6 | `danji_gpu` library (minimal) | `GpuDevice` (hardware or WARP adapter, FL 11_1, `ID3D11Device5` check), `TexturePool` | GPU tests on WARP: device creation, pool reuse with zero allocations after warm-up |
| M0.7 | `danji_output` (router only) | `OutputRouter` (header done) + tests | Tests: toggle semantics, lock-free assert, concurrent toggles |
| M0.8 | Interface targets | One INTERFACE/STATIC CMake target per subsystem with the headers from `include/danji/**`, plus empty `src/<subsystem>` targets wired with the dependency rules (ARCHITECTURE §3) | All headers compile in a CMake build. An illegal dependency (e.g. `core`→Qt) fails to link. |
| M0.9 | `danjicam` app shell | Qt Quick window forced to the D3D11 RHI, showing build info and GPU adapter name. **No camera, no effects.** | Launches. Log shows the D3D11 RHI and the adapter. |
| M0.10 | Banned-API check | `tools/check_banned_apis.ps1` (ADR-0011) run as a CTest test and in CI | Fails on a seeded violation |
| M0.11 | CI | `.github/workflows/windows.yml`: windows-2022 runner, MSVC dev env, Qt via `jurplel/install-qt-action`, vcpkg binary cache, configure, build, test (labels `unit;gpu`), artifact upload | Green on a pull request (needs a GitHub remote, Q-12) |
| M0.12 | Docs | Update `DEVELOPMENT_STATUS.md`, `docs/api/*`, `BUILDING.md` (local setup: Qt install path, vcpkg, presets) | Docs match the build |

## 2. Prerequisites the owner needs to install or decide

- **Qt 6 LTS for MSVC 2022 x64** (not currently installed), from the Qt Online Installer. Alternatively, M0 can use `aqtinstall` into `C:\Qt` if you approve that.
- Git remote and hosting (Q-12) for CI.
- Project license or distribution model (Q-10). This affects Qt linkage notes and `THIRD_PARTY_NOTICES`.

## 3. Prototype track (parallel to M0, gates M1–M4)

Proposed: run prototypes as separate throwaway spikes in `tools/prototypes/` right after M0.2/M0.3 land, in risk order:

1. **P4 + P3** (virtual camera + Discord): highest product risk, needs an elevated shell for HKLM registration.
2. **P1** (Brio modes and MJPEG decode).
3. **P5 + P6** (inference runtime and models). Needs Q-01, plus CUDA/TensorRT-RTX installs if chosen for evaluation.
4. **P2, P7, P8.**

Each prototype ends with `docs/prototypes/Pn.md`, and its ADR moves from Proposed to Accepted or Rejected.

## 4. Out of scope for M0
Camera capture, tracking, gestures, VFX, compositor, virtual camera, installer, settings UI.

## 5. Approval requested
1. Approve this M0 plan (or amend it).
2. Answer or approve defaults for PRD open questions, at minimum **Q-01 (GPU vendor scope), Q-02 (Windows 11 minimum), Q-03 (4K30 vs 1080p60), Q-05 (emergency toggle semantics), Q-10 (license), Q-12 (hosting)**.
3. Approve the prototype track ordering and whether prototypes are part of M0 or a separate M0.5.
4. Approve ADRs 0001–0003 and 0008–0014. ADRs 0004–0007 stay gated.
