# Agent Ownership

| Field | Value |
|---|---|
| Status | Active |
| Established | 2026-12-15 |
| Related | [GIT_WORKFLOW.md](GIT_WORKFLOW.md), [ARCHITECTURE.md §14](../ARCHITECTURE.md#14-ownership-and-collaboration) |

Ownership decides who writes code in an area and who has the final say in reviews. It does not restrict reading. Either agent may read any file and raise issues anywhere.

## 1. Areas

### Claude: lead engineer and integration lead

- Architecture, PRD upkeep, ADRs, development status.
- Core C++: `danji::core`, `danji::gpu` (device, texture pool, fences, colour conversion).
- Camera capture: `danji::capture`.
- Computer vision and tracking: `danji::tracking`.
- Gesture engine: `danji::gesture`.
- Compositor and output routing: `danji::compositor`, `danji::output`, including the Clean/Processed emergency path (ARCHITECTURE §7).
- Virtual camera: `src/vcam`.
- App orchestration: `src/app` (pipeline, governor, hotkeys, settings).
- Build infrastructure: CMake, presets, vcpkg, CI, tooling.
- Integration and code review of all PRs into `develop`.

### Antigravity: UI and VFX specialist

- Qt studio UI: `src/ui`, QML.
- VFX rendering: `danji::vfx` effect implementations and the layer stack.
- HLSL shaders for effects.
- Particle system.
- Effect library and presets.
- Effect editor and custom asset importing (FR-13).

## 2. Path ownership

| Path | Owner | Notes |
|---|---|---|
| `include/danji/core/`, `gpu/`, `capture/`, `tracking/`, `gesture/`, `compositor/`, `output/` | Claude | Shared contracts. See §3. |
| `include/danji/vfx/` | Antigravity | Shared contract. See §3. Claude drafted the initial version for Antigravity's review. |
| `include/danji/app/engine_controller.h` | Claude | The UI ↔ engine boundary. Antigravity is the primary consumer and co-reviewer. |
| `src/core`, `src/gpu`, `src/capture`, `src/tracking`, `src/gesture`, `src/compositor`, `src/output`, `src/vcam`, `src/app` | Claude | |
| `src/vfx`, `src/ui` | Antigravity | |
| `apps/danjicam/` | Claude | Composition root. Antigravity may add UI registration code by PR. |
| `resources/shaders/vfx/`, `resources/effects/`, `resources/ui/` | Antigravity | Effect HLSL, presets, icons and QML assets. |
| `resources/shaders/pipeline/`, `resources/models/` | Claude | Colour conversion and compositor shaders, tracking models. |
| `tests/**` | Owner of the code under test | |
| `CMakeLists.txt` (root), `CMakePresets.json`, `cmake/`, `vcpkg.json`, `.github/` | Claude | Shared build files. See §3. |
| `docs/PRD.md`, `docs/ARCHITECTURE.md`, `docs/decisions/`, `docs/development/` | Claude | Antigravity proposes changes by PR. |
| `docs/api/vfx.md` | Antigravity | |
| `CLAUDE.md` | Owner | Agents do not edit it unless asked. |

The shader subfolders are a proposal. They come into effect when the first shader lands.

## 3. Shared items that require coordination

A change to any of these needs both agents to review the PR, even when the author owns the file:

1. **Public interfaces:** anything under `include/danji/**`. The PR also updates the matching `docs/api/*.md`. A semantic change (threading, ownership, lifetimes or timing) also needs an ADR.
2. **Build graph:** the root `CMakeLists.txt`, `CMakePresets.json`, `vcpkg.json` (new dependencies also need an entry in `docs/DEPENDENCIES_AND_LICENSING.md`) and `.github/workflows/`.
3. **Architectural invariants:** the dependency rule (ARCHITECTURE §3, for example no Qt in engine libraries), the Clean/Processed invariants (§7.2), the no-hooks rule (ADR-0011) and the readback rules (§6.3).

The process for an interface change:

1. The requesting agent opens a PR (or an issue for larger changes) that describes the change and why it is needed.
2. The interface owner agrees or proposes an alternative.
3. The change lands in `develop` on its own, before code that depends on it. That way both agents build against the same contract.

## 4. Working in another agent's area

- **Never** edit another agent's files on your own branch to unblock yourself. Open an issue or a PR that describes what you need.
- A one-line fix that breaks the build is the exception. It may go into the integration PR, with the change called out in the PR description for the owner's acknowledgement.
- Review findings on another agent's code are fixed by that agent, on its branch.
