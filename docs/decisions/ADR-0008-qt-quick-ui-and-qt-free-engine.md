# ADR-0008: Qt 6 Quick UI on D3D11 RHI; engine libraries are Qt-free
- Status: Accepted (2026-12-15)
- Date: 2026-12-15
- Requirements: FR-03, FR-13, FR-01

## Decision
- The studio UI uses Qt Quick (QML) with C++ backends, with the RHI forced to Direct3D 11. The pinned Qt version is the current Qt 6 LTS, linked dynamically (LGPL-3.0 unless a commercial license is obtained, Q-10).
- The preview is either `QQuickRhiItem` consuming a shared texture or a native child swap chain (decided by P7).
- Engine libraries (`core`, `gpu`, `capture`, `tracking`, `gesture`, `vfx`, `compositor`, `output`) do not depend on Qt. The UI accesses the engine only through `app::EngineController`.

## Alternatives
- *Qt Widgets*: mature, but a less fluid editor UX and GPU preview embedding is clumsier. Widgets can still be used for dialogs if Antigravity prefers.

## Consequences
Engine code is unit-testable without Qt. The UI specialist (Antigravity) works against a stable controller API. Qt is ~40–60 MB of DLLs in the installer.
