# Danji Cam — Development Status

_Last updated: 2026-12-15_

## Current milestone: M0 — Architecture & foundation

| Item | Status |
|---|---|
| PRD (`docs/PRD.md`) | Draft v0.1, **awaiting owner approval and answers to Q-01..Q-12** |
| Architecture (`docs/ARCHITECTURE.md`) | Draft v0.1 |
| Technology evaluation | Draft v0.1 |
| Risks and prototypes | Draft v0.1 (P1–P8 defined, none started) |
| Dependency and licensing assessment | Draft v0.1 |
| ADRs 0001–0014 | Proposed (0004–0007 gated on prototypes) |
| Interface headers (`include/danji/**`) | Draft. Syntax-checked with MSVC C++23 `/W4 /WX`. Not yet built by CMake. |
| API docs (`docs/api/`) | Draft |
| Build system, CMake, vcpkg, CI | **Not started, awaiting M0 plan approval** |

## Environment (reference dev machine)
Windows 11 Pro build 26300 · VS 2022 Professional (MSVC 14.44.35207) · bundled CMake 3.31.6 and Ninja 1.12.1 (not on PATH) · Windows SDK 10.0.26100 · vcpkg 2026-11-30 at `C:\vcpkg` · NVIDIA RTX 4070 (driver 621.47) · **Qt not installed** · no CUDA toolkit installed.

## Milestones (from CLAUDE.md)
| # | Milestone | Status |
|---|---|---|
| M0 | Architecture, bootstrap, dependencies, CI, Windows build | In progress (docs done; build pending approval) |
| M1 | Camera capture and preview | Not started (needs P1, P7) |
| M2 | Tracking integration | Not started (needs P5, P6) |
| M3 | VFX integration | Not started (Antigravity) |
| M4 | Virtual camera output | Not started (needs P3, P4) |
| M5 | Studio UI | Not started (Antigravity) |
| M6 | Optimize and release | Not started (needs P8) |

## Blocking decisions
See PRD §7 (Q-01..Q-12) and `docs/M0_PLAN.md` §5.
