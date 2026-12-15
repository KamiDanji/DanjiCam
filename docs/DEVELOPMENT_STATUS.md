# Danji Cam — Development Status

_Last updated: 2026-12-15_

## Current milestone: M0 — Architecture & foundation

| Item | Status |
|---|---|
| Git workflow and agent collaboration (`docs/development/`) | **Active.** Branches `main`, `develop`, `agent/claude/core-foundation`, `agent/antigravity/ui-vfx-studio`; one worktree per agent. |
| PRD (`docs/PRD.md`) | v0.1. All open questions resolved 2026-12-15 (proposed defaults approved; Q-12 = GitHub) |
| Architecture (`docs/ARCHITECTURE.md`) | v0.2: compose thread split from output after PR #1 review |
| Technology evaluation | Draft v0.1 |
| Risks and prototypes | Draft v0.1 (P1–P8 defined, none started) |
| Dependency and licensing assessment | Draft v0.1 |
| ADRs 0001–0014 | 0001–0003 and 0008–0014 Accepted. 0004–0007 Proposed, gated on prototypes |
| Interface headers (`include/danji/**`) | Draft. Syntax-checked with MSVC C++23 `/W4 /WX`. Not yet built by CMake. |
| API docs (`docs/api/`) | Draft |
| Build system, CMake, vcpkg, CI | M0 plan approved 2026-12-15. In progress on `agent/claude/core-foundation` |

## Environment (reference dev machine)
Windows 11 Pro build 26300 · VS 2022 Professional (MSVC 14.44.35207) · bundled CMake 3.31.6 and Ninja 1.12.1 (not on PATH) · Windows SDK 10.0.26100 · vcpkg 2026-11-30 at `C:\vcpkg` · NVIDIA RTX 4070 (driver 621.47) · **Qt not installed** · no CUDA toolkit installed.

## Milestones (from CLAUDE.md)
| # | Milestone | Status |
|---|---|---|
| M0 | Architecture, bootstrap, dependencies, CI, Windows build | In progress (docs done; build in progress) |
| M1 | Camera capture and preview | Not started (needs P1, P7) |
| M2 | Tracking integration | Not started (needs P5, P6) |
| M3 | VFX integration | Not started (Antigravity) |
| M4 | Virtual camera output | Not started (needs P3, P4) |
| M5 | Studio UI | Not started (Antigravity) |
| M6 | Optimize and release | Not started (needs P8) |

## Blocking decisions
None for M0. Qt 6 is not installed on the dev machine, so the app target (M0.4, M0.9) builds in CI until it is.

## Repository state
- M0 documentation and interface headers are committed on `agent/claude/core-foundation` and are the baseline for Antigravity. They reach `develop` through the M0 PR.
- The integration workspace `C:\Dev\DanjiCam` has been cleaned of the untracked M0 copies.
