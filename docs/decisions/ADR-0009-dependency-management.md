# ADR-0009: vcpkg manifest mode + official Qt binaries
- Status: Accepted (2026-12-15)
- Date: 2026-12-15
- Requirements: FR-04

## Decision
- `vcpkg.json` (manifest mode, pinned `builtin-baseline`) for small C/C++ libraries: WIL, spdlog, nlohmann-json, GoogleTest, and libjpeg-turbo if P1 chooses it. Triplet `x64-windows-static-md` (static libs, dynamic CRT).
- Qt comes from official prebuilt binaries (Qt Online Installer locally, `aqtinstall` in CI), located with `CMAKE_PREFIX_PATH`.
- ONNX Runtime comes from official release packages after P5 (EP-specific builds are not well served by vcpkg).
- CMake presets (`CMakePresets.json`) define `windows-msvc-debug` / `-release` / `-relwithdebinfo` with the Ninja generator.

## Alternatives
- Qt via vcpkg: builds take hours and CI caching is fragile. Rejected.
- Conan: workable, but vcpkg is already installed and integrates with MSVC.
