# Danji Cam — Development Status

_Last updated: 2026-12-16_

## Current milestone: M4, virtual camera (`docs/M4_PLAN.md`, approved 2026-12-16). M2 complete 2026-12-16 (`docs/M2_PLAN.md`); M1 complete 2026-12-16

| M2 step | Status |
|---|---|
| M2.1 Inference runtime | Done (PR #37). TensorRT-RTX, then DirectML, then CPU. The D3D11 interop gives bit-identical outputs on all 7 image models, at 0.4–2.2 ms p50 on the RTX 4070 |
| M2.2 Model pipeline | Done (PR #37). `tools/models`; release `models-v1`, fetched pinned by SHA-256 |
| M2.3a Decoders | Done (PR #40). Detection, ROI rules, face/pose/hand/blendshape decoding, One-Euro smoothing. MediaPipe parity: face 0.8 px, pose 1.6 px median |
| M2.3b Segmentation matte | Done (PR #41). GPU-resident logits (double-buffered, output fence) to an R8 matte; MediaPipe IoU 0.99/0.95 |
| M2.4 Tracking engine | Done (PR #44). Tracking thread fed by the output thread's frame tap; detectors only on loss; 30 Hz, 5–9 ms inference, 30 ms capture-to-result on the RTX 4070 |
| M2.5 Gestures | Done (PR #46). 6 static gestures with hold/hysteresis, wave and swipes, mapper with cooldowns, actions applied by the engine |
| M2.6 Tracking in the Studio | Done. Engine side PR #49; UI wiring by Antigravity in PR #50 (reviewed, #47 closed) |
| M2.7 P6 | Done without Brio clips (owner decision). Clip tools and pose-crop smoothing (PR #51); exit checks: no allocations or late ticks with tracking on, latency p95 38 ms (PR #53). ADR-0007 accepted (set A); FR-09 thresholds recorded |

| Item | Status |
|---|---|
| Git workflow and agent collaboration (`docs/development/`) | **Active.** Branches `main`, `develop`, `agent/claude/core-foundation`, `agent/antigravity/ui-vfx-studio`; one worktree per agent. |
| PRD (`docs/PRD.md`) | v0.1. All open questions resolved 2026-12-15 (proposed defaults approved; Q-12 = GitHub) |
| Architecture (`docs/ARCHITECTURE.md`) | v0.2: compose thread split from output after PR #1 review |
| Technology evaluation | Draft v0.1 |
| Risks and prototypes | Draft v0.1. **P4 passed** (Discord; `docs/prototypes/P4.md`). **P3 passed** (shared-memory transport, 30 min 1080p60 with 0 drops; `docs/prototypes/P3.md`). **P1 passed** (Frame Server NV12, ≤ 0.42 cores; exposure limits the frame rate; `docs/prototypes/P1.md`). **P2 passed** (about 1.5 ms p50 and 4 ms p99 of GPU time per frame with RGBA16F, 0 allocations; `docs/prototypes/P2.md`). **P5 measured** (Windows ML: TensorRT-RTX, DirectML fallback; `docs/prototypes/P5.md`); **P5b passed** (D3D11 → TensorRT-RTX/DirectML on the GPU, bit-identical outputs). P6 done without Brio clips (ADR-0007 accepted). P7–P8 not started |
| Dependency and licensing assessment | Draft v0.1 |
| ADRs 0001–0014 | 0001–0014 Accepted (0007 on 2026-12-16, set A) |
| Interface headers (`include/danji/**`) | Draft contracts. Each header is compiled on its own in every build (`danji_header_check`). |
| API docs (`docs/api/`) | Core, GPU and output match the M0 implementation. `EngineController` rev 2 (issue #3) is in review. The others are draft. |
| M0.1 Repo hygiene | Done |
| M0.2 CMake + presets | Done: 4 presets including `windows-msvc-debug-engine` (no Qt) |
| M0.3 vcpkg manifest | Done: baseline `b108317a`, triplet `x64-windows-static-md` |
| M0.4 Qt integration | Done. Qt 6.8.3 at `C:\Qt` (preset default), `windeployqt` runtime deployed |
| M0.5 `danji_core` | Done: BoundedQueue, LatestValue, log facade, `Error::fromHResult` and tests |
| M0.6 `danji_gpu` | Done: GpuDevice (hardware/WARP), TexturePool and WARP tests |
| M0.7 `danji_output` router | Done: router tests, including concurrent toggles |
| M0.8 Interface targets | Done: one target per subsystem. The dependency rule is enforced by DEPS and by the lint check. |
| M0.9 App shell | Done. Local Debug build: log shows `Qt Quick RHI: Direct3D 11`, engine adapter RTX 4070, D3D11 debug layer active, clean exit 0 |
| M0.10 Banned-API check | Done: `tools/check_banned_apis.ps1` plus a seeded-violation test |
| M0.11 CI | Workflow written and was green on PR #4. **Disabled on GitHub 2026-12-15 (owner decision): verification is local.** `gh workflow enable windows` to restore |
| M0.12 Docs | Done: `docs/development/BUILDING.md`, API docs, this page |
| Local verification | `windows-msvc-debug` (full, with app): clean `/W4 /WX` build, 33/33 tests (20 unit, 9 gpu on WARP, 4 lint) |

## Environment (reference dev machine)
Windows 11 Pro build 26300 · VS 2022 Professional (MSVC 14.44.35207) · bundled CMake 3.31.6 and Ninja 1.12.1 (on PATH in a Developer shell) · Windows SDK 10.0.26100 · vcpkg 2026-11-30 at `C:\vcpkg` · NVIDIA RTX 4070 (driver 621.47) · Qt 6.8.3 msvc2022_64 at `C:\Qt` (aqtinstall, venv `C:\Qt\.aqt-venv`) · no CUDA toolkit installed.

## Milestones (from CLAUDE.md)
| # | Milestone | Status |
|---|---|---|
| M0 | Architecture, bootstrap, dependencies, CI, Windows build | **Done.** PR #1 (docs), PR #4 (build) merged into `develop` |
| M1 | Camera capture and preview | **Done** 2026-12-16. PRs #24–#29 and #32. The Studio shows the live Brio at 1080p60 and 4K30; output 60.0 fps with 0 late ticks; replug recovery and steady-state zero allocations verified |
| M2 | Tracking integration | **Done** 2026-12-16. PRs #37–#53. Face, pose, hands, expressions and segmentation at 30 Hz on the GPU, gestures driving actions, p95 latency 38 ms, output unaffected |
| M3 | VFX integration | **In progress.** Plan approved 2026-12-16 (`docs/M3_PLAN.md`; background capture button, 0.5 s dissolve). M3.1–M3.3 compositor, compose thread and Processed fault policy done (PR #66); disappearance (M3.4) in review; validation (M3.5) next. Effects library by Antigravity |
| M4 | Virtual camera output | **In progress.** Plan approved 2026-12-16. M4.1 transport done (PR #59); M4.2 media source DLL done (PR #60); M4.3–M4.5 done (PR #62); owner verified Discord 2026-12-16 (camera listed, live video, Ctrl+Alt+0, offline card). M4.6 soak pending |
| M5 | Studio UI | Not started (Antigravity) |
| M6 | Optimize and release | Not started (needs P8) |

## Blocking decisions
None for M0. CI is disabled, so every PR must state its local `ctest` result (INTEGRATION_GUIDE §1). P4, P3, P1 and P2 passed; P5 measured; ADR-0004, 0005 and 0006 accepted (2026-12-15). P5b passed. P6 (model bake-off) waits for the owner's recorded Brio clips; set A is favoured on licensing. #22 contract half in PR #24. M1.1 (capture, PR #25) and M1.2 (output engine, ColorConverter, PreviewSink, PR #26) implemented. M1.3: `app::createEngine` drives the Studio; `PreferFrameRate` runs its own gain loop. M1 hardware checks passed 2026-12-16. Hardware tests skip with a "camera busy" message while another app holds the Brio in a different mode.

## Repository state
- M0 documentation and interface headers: `agent/claude/core-foundation` → PR #1 → `develop`. This is the baseline for Antigravity.
- M0 build system and foundation libraries: merged via PR #4.
- Open: issue #3 (EngineController additions, Claude) and issue #5 (restore the deferred-context contract in `vfx/effect.h`, Antigravity).
- The integration workspace `C:\Dev\DanjiCam` has been cleaned of the untracked M0 copies.
