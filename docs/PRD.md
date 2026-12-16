# Danji Cam — Product Requirements Document

| Field | Value |
|---|---|
| Status | Draft v0.1, awaiting owner approval |
| Date | 2026-12-15 |
| Source of truth for finalized requirements | `CLAUDE.md` (project root) |
| Related | `ARCHITECTURE.md`, `TECHNOLOGY_EVALUATION.md`, `RISKS_AND_PROTOTYPES.md`, `decisions/` |

## How to read this document

This PRD keeps three kinds of statement apart:

- **Finalized requirements (FR-xx, EM-xx).** These are copied word for word from `CLAUDE.md`. They are not reworded or narrowed, and nothing has been removed.
- **Elaboration and proposed acceptance criteria.** This is engineering's reading of how each finalized requirement can be verified. Every item is marked *Proposed* until the product owner approves it. If an elaboration seems to conflict with a finalized requirement, the finalized requirement wins.
- **Open questions (Q-xx).** These are points the finalized requirements leave unspecified. Engineering does not fill these gaps silently. Each has a proposed default that applies only once approved.

---

## 1. Product summary

Danji Cam is a native Windows virtual camera studio built around the Logitech Brio 4K camera.

It processes camera footage locally, performs face, body and hand tracking, recognizes gestures, and applies real-time cinematic anime-inspired visual effects. The processed feed is delivered to Discord through a virtual camera.

### 1.1 Target user and primary scenario

A creator or gamer on a video call (primarily Discord) who wants a stylized live camera feed. Examples: an aura that flares on a gesture, speed lines, the user vanishing and reappearing on command. They may be playing a game in fullscreen at the same time. They need a guaranteed panic switch back to a plain camera feed.

### 1.2 Product principles (from the finalized requirements)

- Everything runs locally. No cloud dependencies (FR-16).
- Effects exist only in the camera feed. Nothing is drawn onto the desktop or a game (FR-18, FR-19).
- Clean output must always be reachable instantly (FR-20, EM-xx).

---

## 2. Finalized requirements (verbatim)

| ID | Requirement |
|---|---|
| FR-01 | Native Windows application. |
| FR-02 | C++23. |
| FR-03 | Qt 6 desktop UI. |
| FR-04 | CMake + Ninja. |
| FR-05 | GPU-accelerated rendering. |
| FR-06 | Logitech Brio support. |
| FR-07 | 4K capture with adaptive camera modes. |
| FR-08 | 1080p60 virtual camera output target. |
| FR-09 | Full body, face, hand and expression tracking. |
| FR-10 | Gesture recognition and configurable mappings. |
| FR-11 | Multiple simultaneous VFX layers. |
| FR-12 | Persistent disappearance and gesture-controlled reappearance. |
| FR-13 | Visual effect editor and custom asset importing. |
| FR-14 | Native virtual camera output. |
| FR-15 | Discord compatibility. |
| FR-16 | Local processing without cloud dependencies. |
| FR-17 | Gaming support including exclusive fullscreen and borderless fullscreen. |
| FR-18 | No game injection, hooks or mandatory overlays. |
| FR-19 | No effects rendered onto the desktop or game. |
| FR-20 | Emergency clean-camera output toggle. |

### 2.1 Emergency camera behavior (verbatim)

| ID | Requirement |
|---|---|
| EM-01 | The output pipeline must support two independently selectable sources: **Processed** (complete VFX-composited camera) and **Clean** (original camera feed without VFX). |
| EM-02 | The emergency toggle must bypass the compositor without stopping camera capture. |
| EM-03 | Default shortcut: **Ctrl+Alt+0**. |
| EM-04 | It must not be confused with the disappearance state. |

### 2.2 Architecture principles (verbatim, binding on engineering)

Independent subsystems · explicit ownership and lifetimes · RAII · GPU resource reuse · bounded frame queues · monotonic timestamps · no unnecessary CPU/GPU readbacks · testable components · clear error handling · no unnecessary abstractions.

---

## 3. Requirement elaboration and proposed acceptance criteria

All acceptance criteria below are **Proposed** and need approval.

### FR-01 Native Windows application
- A Win32/x64 executable built with MSVC. No web runtime, Electron or managed runtime hosts the product.
- **Derived constraint (pending prototype P3):** the native virtual camera API (`MFCreateVirtualCamera`) requires Windows 11 (build 22000) or later. If ADR-0005 is accepted, the minimum supported OS is Windows 11. See Q-02.
- AC: installs and runs on a clean Windows 11 x64 machine with only the shipped redistributables.

### FR-02 C++23
- All first-party code compiles as C++23 (`CMAKE_CXX_STANDARD 23`, which maps to `/std:c++latest` on current MSVC).
- AC: CI enforces the C++23 standard setting, and `std::expected` is used for error returns at subsystem boundaries.

### FR-03 Qt 6 desktop UI
- The studio UI is built with Qt 6. The engine libraries are Qt-free so that the subsystems stay independent and testable (ADR-0008).
- AC: the UI runs on Qt's Direct3D 11 RHI backend, matching the engine's GPU API.

### FR-04 CMake + Ninja
- AC: `cmake --preset <preset>` followed by `cmake --build` produces the application and tests with the Ninja generator, both locally and in CI.

### FR-05 GPU-accelerated rendering
- Color conversion, scaling, VFX, compositing, output format conversion and preview all run on the GPU (Direct3D 11, ADR-0003).
- AC: there is no CPU pixel loop in the per-frame steady-state render path. Necessary CPU↔GPU transfers are documented (see ARCHITECTURE §6.3).

### FR-06 Logitech Brio support
- The primary device is the Logitech Brio 4K (UVC). The application detects it, enumerates its native modes, and exposes the controls needed for effect stability (exposure, white balance, focus, field of view where the device supports them).
- AC: with a Brio connected, the app lists it, starts it in each supported mode, and can lock exposure and white balance.
- Other UVC cameras: see Q-11.

### FR-07 4K capture with adaptive camera modes
- The app captures at 3840×2160 when the active mode calls for it and adapts the camera mode (resolution, frame rate, encoding) to the scenario and to system load.
- **Engineering fact affecting this requirement:** the Brio 4K's 2160p modes are limited to 30 fps (with 1080p at 60 fps), while the output target is 1080p60 (FR-08). A 4K capture therefore cannot provide 60 unique frames per second. See Q-03; engineering does not resolve this alone.
- Proposed mode set (pending Q-03):
  - **Quality**: 2160p30 capture. Supersampled 1080p output, frames presented at 60 Hz (each camera frame shown twice; effects still animate at 60 Hz).
  - **Motion**: 1080p60 capture, 1080p60 output.
  - **Adaptive**: the app switches between Quality and Motion based on the resource governor (ARCHITECTURE §9) and user policy.
- AC: all three modes run on the reference machine, and switching modes does not interrupt the virtual camera output (it holds the last frame during the switch).

### FR-08 1080p60 virtual camera output target
- The virtual camera exposes 1920×1080 at 60 fps (NV12 primary, ADR-0005).
- AC: on the reference machine with effects active, frame pacing at the consumer stays within ±2 ms jitter and fewer than 0.5% of frames are dropped over 10 minutes. Thresholds are proposed.

### FR-09 Full body, face, hand and expression tracking
- Body pose (full skeleton), face landmarks, hand landmarks (both hands), facial expression coefficients, and person segmentation (needed by FR-12 and most VFX).
- AC: tracking results carry the source frame's timestamp. Their accuracy and latency are measured against a recorded test set. Thresholds are set after prototype P6.
- Thresholds (set 2026-12-16 after P6, ADR-0007), on the reference machine (RTX 4070), at 1080p, against MediaPipe's own landmarkers on the same frames:
  - face landmarks ≤ 2 px median; pose ≤ 4 px median on visible joints; hands ≤ 6 px median, with the correct side;
  - segmentation IoU ≥ 0.93 at 0.5;
  - tracking ≥ 27 Hz; capture-to-result p95 ≤ 50 ms on TensorRT-RTX and on DirectML;
  - with tracking on, the 60 fps output keeps 0 late ticks and makes no per-frame heap allocation.

### FR-10 Gesture recognition and configurable mappings
- Static and dynamic gestures recognized from tracking data. The user maps a gesture to an action (trigger effect, toggle layer, disappear, reappear, switch preset, and so on).
- AC: the user can create, edit, remove, import and export mappings in the UI. Mappings persist and are validated on load.

### FR-11 Multiple simultaneous VFX layers
- An ordered layer stack with per-layer enable, opacity, blend mode and anchor (screen, body joint, face, hand, segmentation mask).
- AC: at least 8 simultaneous layers on the reference machine at 1080p60 without dropping output frames (proposed figure).

### FR-12 Persistent disappearance and gesture-controlled reappearance
- **Disappearance** removes the user from the processed output and shows the background in their place. The state persists until an explicit reappearance, triggered by a mapped gesture or a UI/hotkey action.
- This depends on a background plate (an image of the scene without the user) and a stable person segmentation (ARCHITECTURE §8).
- AC: once disappeared, the user stays hidden while moving, leaving and re-entering the frame, until the reappearance gesture is recognized. See Q-04 for edge cases.
- Must be separate from the emergency toggle (EM-04).

### FR-13 Visual effect editor and custom asset importing
- An editor in the studio UI to compose effects and presets (layers, parameters, anchors, timing, gesture triggers) with a live preview.
- Asset import: see Q-07 for the format list. The proposed baseline is PNG/JPEG images, PNG sequences and sprite sheets. Video with alpha and custom shaders are pending.
- AC: an imported asset can be placed on a layer, anchored to a tracked joint, saved in a preset, and reloaded after an app restart.

### FR-14 Native virtual camera output
- The output is a native Windows virtual camera, not a screen-capture overlay. The proposed mechanism is the Media Foundation virtual camera API (`MFCreateVirtualCamera`). It is **not committed** until prototypes P3 and P4 pass (ADR-0005).
- AC: the camera appears in Windows camera enumeration as "Danji Cam", streams 1080p60, and is removed or disabled cleanly when the app uninstalls.

### FR-15 Discord compatibility
- Discord desktop (Windows) lists the Danji Cam camera, starts it, and shows the feed in a call and in camera preview.
- Note: Discord may send video below 1080p60 depending on the user's plan and network. FR-08 is a target for the virtual camera output; Discord's encode is outside our control.
- AC: verified in prototype P4, then in every release smoke test, against the current Discord stable build.

### FR-16 Local processing without cloud dependencies
- No network access is needed to install models, run tracking, render or output. Models ship with the app.
- **Flag:** Windows ML downloads execution providers at runtime. That conflicts with this requirement unless the providers are pre-provisioned (TECHNOLOGY_EVALUATION §5).
- AC: the full feature set works with networking disabled, after installation from an offline installer.

### FR-17 Gaming support including exclusive fullscreen and borderless fullscreen
- Danji Cam keeps producing virtual camera output while a game runs in exclusive or borderless fullscreen. The emergency hotkey keeps working while a game has focus.
- AC: verified against a test matrix of D3D11, D3D12 and Vulkan games in exclusive and borderless fullscreen (ARCHITECTURE §9.5). The output frame rate stays at or above the governor's floor, and the hotkey responds within 1 output frame interval of receipt.

### FR-18 No game injection, hooks or mandatory overlays
- Danji Cam never injects DLLs into other processes and never installs Windows hooks (`SetWindowsHookEx`, including low-level keyboard hooks). It requires no overlay window. Global shortcuts use `RegisterHotKey` (ADR-0011).
- AC: static check in CI that bans the hook and injection APIs (`SetWindowsHookEx*`, `CreateRemoteThread`, `WriteProcessMemory`, AppInit/IFEO registration).

### FR-19 No effects rendered onto the desktop or game
- All effects render to offscreen GPU textures that feed only the virtual camera and the app's own preview window.
- AC: no layered, topmost or click-through windows. The preview exists only inside the studio window.

### FR-20 / EM-01..04 Emergency clean-camera output toggle
- See ARCHITECTURE §7 for the design.
- AC (proposed):
  1. Pressing Ctrl+Alt+0 switches the virtual camera to Clean within 1 output frame interval of the hotkey message being received by the app, and pressing it again returns to Processed.
  2. Camera capture keeps running throughout (no device stop or restart, no gap in frame IDs).
  3. Clean output keeps flowing even if the compositor is stalled, faulted or disabled.
  4. Toggling does not change the disappearance state, and changing the disappearance state does not change the output source.
  5. The current output source is always visible in the studio UI.

---

## 4. Non-functional requirements (proposed)

| Area | Proposed target |
|---|---|
| Reference machine | Owner's dev PC: RTX 4070, Windows 11. Minimum spec to be defined after prototypes (Q-01). |
| Output | 1920×1080 @ 60 fps, NV12 |
| Latency (camera exposure to virtual camera sample) | ≤ 100 ms p95 in Motion mode (to be measured in P2/P4) |
| GPU frame budget | ≤ 8 ms of GPU time per output frame for VFX, compositing and conversion at 1080p, leaving headroom for a running game |
| Tracking | Body, hands and face at ≥ 30 Hz. Rendering interpolates or predicts up to 60 Hz. |
| Stability | 4-hour soak with no leaks (GPU or CPU memory growth < 1%) |
| Privacy | No telemetry or network calls by default (FR-16). Frames never leave the machine. |
| Startup | Virtual camera available ≤ 3 s after app start (proposed) |

## 5. Out of scope (from the finalized requirements)

- Injecting into, hooking or overlaying games or other apps (FR-18).
- Rendering effects onto the desktop or a game (FR-19).
- Cloud processing, cloud model download or online accounts (FR-16).
- Not in the finalized list, so out of scope unless added: audio processing, recording or streaming to platforms, non-Windows platforms, mobile.

## 6. Primary workflows

1. **First run:** install (admin consent needed to register the virtual camera, Q-09) → select the Brio → capture a background plate → choose a preset → select "Danji Cam" in Discord.
2. **Live session:** the user performs gestures → effects trigger → the user disappears or reappears by gesture → at any moment, Ctrl+Alt+0 switches to the clean camera.
3. **Authoring:** open the effect editor → import assets → build the layer stack → bind gestures → preview → save the preset.
4. **Gaming:** game in fullscreen, Danji Cam minimized or in the tray → output continues → the governor reduces quality if the GPU is contended.

## 7. Open questions (require owner decision)

**Resolution 2026-12-15:** the owner approved every proposed default below (Q-01..Q-11). Q-12 is resolved as GitHub. The defaults are now binding requirements. Changing one needs an owner decision and an update here.

| ID | Question | Why it matters | Decision (approved default) |
|---|---|---|---|
| Q-01 | Must non-NVIDIA GPUs (AMD, Intel) be supported, or is NVIDIA RTX the only target? | Decides the ML execution provider (CUDA/TensorRT vs DirectML/Windows ML) and the minimum spec. | Support NVIDIA RTX 20-series or newer first. Keep a vendor-neutral path designed in but not shipped in v1. |
| Q-02 | Is Windows 11 as the minimum OS acceptable? | The native virtual camera API does not exist on Windows 10. | Windows 11 22H2+. |
| Q-03 | 4K capture runs at 30 fps but output is 60 fps. Which takes priority in "adaptive camera modes"? | FR-07 and FR-08 cannot both be met with unique frames at 4K. | Quality, Motion and Adaptive modes as in FR-07. Default: Motion. |
| Q-04 | What exactly does "persistent" disappearance mean? Should it survive an app restart, a camera mode switch, and a Clean/Processed toggle? What happens to a second person in frame? | Defines the state machine and its persistence. | It persists until explicit reappearance, and survives mode switches and Clean/Processed toggles. It does not survive an app restart. Only the primary subject is affected. |
| Q-05 | Emergency toggle details: should a gesture be able to trigger it? Should it engage automatically on pipeline faults? What is the output source at startup? | Safety semantics. | Hotkey and UI only (no gesture), to avoid false positives. Clean on any compositor fault. Start in Processed. |
| Q-06 | Number of tracked people? | Model choice and GPU cost. | One primary subject with full tracking; others are only segmented. |
| Q-07 | Which custom asset formats? (images, sequences, video with alpha, user HLSL shaders, 3D models?) | User shaders raise GPU timeout (TDR) and security risk. 3D models add a renderer. | PNG/JPEG, PNG sequences and sprite sheets for v1. Video and shaders after v1. |
| Q-08 | Should the virtual camera also offer lower formats (720p30, etc.) for apps that request them? | Compatibility with Discord's negotiation. | Yes: 1080p60, 1080p30 and 720p30 media types, all from the same 1080p60 render. |
| Q-09 | Is an installer that needs admin rights acceptable? | Virtual camera COM registration must be in HKLM. | Yes. |
| Q-10 | Project license and distribution model (commercial, closed source, open source)? | Qt LGPL obligations, NVIDIA redistribution terms. | Closed source, Qt under LGPLv3 with dynamic linking. |
| Q-11 | Should other UVC cameras be supported? | Test matrix. | Any UVC camera works on a best-effort basis. Only the Brio is certified. |
| Q-12 | Where is the repository hosted (GitHub?) for CI and Antigravity pull requests? | CI implementation. | **Resolved 2026-12-15:** GitHub (`KamiDanji/DanjiCam`). CI on GitHub Actions per M0.11. |

## 8. Glossary

- **Processed / Clean:** the two output sources (EM-01).
- **Disappearance:** the user-hidden state of the processed output (FR-12). It is not related to the output source.
- **Background plate:** a stored image of the scene without the user, used to fill in the area where the user was.
- **Governor:** the runtime component that adapts quality to the available resources.
- **Frame Server:** the Windows camera service that hosts virtual camera media sources.
