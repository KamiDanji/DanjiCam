# src/ui — Qt 6 Quick Studio UI

Owner: Antigravity. Architecture: `docs/ARCHITECTURE.md` §4.10, `ADR-0008`.

## Component Structure (`DanjiCam.Studio` QML Module)

- `qml/Theme.qml` — Dark professional studio design tokens (singleton).
- `qml/StudioWindow.qml` — Responsive top-level studio shell (`1380×840`, `Ctrl+Alt+0` emergency shortcut).
- `qml/TopStatusBar.qml` — Camera status, virtual camera status, FPS/GPU telemetry, and Emergency Clean-Camera Output Switch (`PROCESSED` vs `CLEAN`).
- `qml/SidebarNav.qml` — Left navigation rail (`Studio`, `Effects`, `Layers`, `Presets`, `Assets`, `Config`).
- `qml/PreviewCanvas.qml` — 16:9 live preview stage hosting `SyntheticPreview`, effective source badge, presence toggle, and one-shot burst trigger.
- `qml/EffectLibraryPanel.qml` — Searchable, category-filtered Effect Quick-Access Panel driven by `danji::vfx::EffectDescriptor`.
- `qml/ActiveLayersPanel.qml` — Active Effects & Layers stack (enable toggle, reorder, opacity, blend mode, anchor, delete) + auto-generated Parameter Inspector driven by `danji::vfx::ParamSpec`.
- `qml/StudioToggle.qml`, `qml/StudioSlider.qml` — Custom Qt Quick controls (no extra Qt modules beyond `Qt6::Gui` / `Qt6::Qml` / `Qt6::Quick`).

## C++ Bridge

- `StudioViewModel` (`studio_view_model.h/.cpp`) — Qt-side view model managing the immutable `danji::vfx::LayerStack` snapshot, `EffectRegistry` catalog, and telemetry; designed to bind directly to `danji::app::EngineController` once Claude's M1/M3 engine implementation lands (Issue #3).
- `SyntheticPreviewItem` (`synthetic_preview_item.h/.cpp`) — `QQuickItem` using `QSGSimpleTextureNode` on Qt Quick's D3D11 RHI to render 60 Hz synthetic camera frames and live Heart Particles preview, bypassing all VFX immediately when `CLEAN` output is active.
