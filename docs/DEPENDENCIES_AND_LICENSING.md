# Danji Cam — Dependency and Licensing Assessment

| Field | Value |
|---|---|
| Status | Draft v0.1. This is an engineering assessment, **not legal advice**. Final review is required before the first public release. |
| Date | 2026-12-15 |
| Assumed distribution model | Closed-source Windows desktop application (Q-10, unconfirmed) |

## 1. Policy (proposed)

1. **Allowed without review:** MIT, BSD-2/3, Apache-2.0, zlib, Boost, IJG, public domain/Unlicense, Microsoft SDK and redistributable components under their redistribution terms.
2. **Allowed with obligations:** LGPL-3.0, only through dynamic linking with relinking allowed (Qt).
3. **Not allowed:** GPL (any version), AGPL, SSPL, non-commercial or research-only licenses (code **or model weights**).
4. **Model weights** are dependencies. Each model needs the license of the weights, and a note on its training data where its terms restrict commercial use.
5. Every dependency is pinned (vcpkg baseline, exact Qt version, exact ORT version) and listed in `THIRD_PARTY_NOTICES.txt`, which ships with the installer.

## 2. Platform components (OS / SDK, no redistribution issue)

| Component | Use | License / terms | Notes |
|---|---|---|---|
| Windows SDK 10.0.26100 | Win32, COM, Media Foundation, `mfvirtualcamera.h`, D3D11, DXGI | Microsoft SDK license | Headers and import libs |
| Media Foundation | Capture, virtual camera | Part of Windows | N-editions of Windows lack Media Foundation until the Media Feature Pack is installed. **The installer must detect this.** |
| Direct3D 11, DXGI, `d3dcompiler_47.dll` | Rendering, runtime shader compile | Part of Windows | `d3dcompiler_47` ships in-box on Windows 10/11 |
| WIC | Image decoding | Part of Windows | |
| MSVC runtime (VC++ 2015–2022 redist) | C++ runtime | Microsoft redistributable | Ship the redist or app-local DLLs |

## 3. Build-time and first-party dependencies

| Dependency | Version (proposed) | Use | License | Linking | Status |
|---|---|---|---|---|---|
| CMake | ≥ 3.31 | Build | BSD-3 | Tool | Adopt |
| Ninja | ≥ 1.12 | Build | Apache-2.0 | Tool | Adopt |
| vcpkg | 2026-11 release | Package manager | MIT | Tool | Adopt |
| Qt 6 (Core, Gui, Quick, QuickControls2, Qml, Svg) | 6.8 LTS or current LTS | UI | **LGPL-3.0** / commercial | **Dynamic** | Adopt (ADR-0008). Avoid GPL-only modules. |
| WIL (Windows Implementation Library) | vcpkg | RAII for COM, handles, errors | MIT | Header-only | Adopt |
| spdlog (with `std::format`) | vcpkg | Logging | MIT | Static | Adopt |
| nlohmann/json | vcpkg | Settings and presets | MIT | Header-only | Adopt |
| GoogleTest | vcpkg | Tests (not shipped) | BSD-3 | Tests only | Adopt |
| DirectXMath | Windows SDK | Math | MIT | Header-only | Adopt |
| libjpeg-turbo | vcpkg (feature `prototypes` only) | MJPEG decode (P1 prototype) | IJG + BSD-3 + zlib | Static | **Not adopted** (P1: Frame Server NV12 at equal cost). Fallback only |

## 4. ML runtime (ADR-0006 accepted: Windows ML + TensorRT-RTX catalog EP + DirectML fallback)

| Candidate | License | Redistribution | Size impact | Notes |
|---|---|---|---|---|
| ONNX Runtime | MIT | Free | ~10–20 MB core | Adopt as the API (proposed) |
| CUDA runtime, cuBLAS, cuDNN (for the CUDA EP) | NVIDIA EULA / cuDNN SLA | Allowed for the listed redistributable DLLs, subject to EULA attachment terms | **1.9 GB measured (P5)** | **Rejected (P5):** largest, and slowest on nearly every model |
| TensorRT-RTX (EP) | NVIDIA SLA, delivered by Windows ML's EP catalog | Not redistributed by us: Windows downloads it (280 MB, shared) | 0 in installer | **Proposed primary EP (P5)**. Runtime cache on disk |
| DirectML | Microsoft license (redistributable NuGet) | Allowed; included in Windows ML | ~20 MB | **Proposed fallback EP (P5)**: offline, any vendor. Sustained-engineering status |
| Windows ML (`Microsoft.Windows.AI.MachineLearning` / Windows App SDK ≥ 1.8.1) | MIT (SDK) + Microsoft EP terms | Self-contained for C++ | ~41 MB (ORT + DirectML) | **Adopted (M2.1).** NuGet 2.6.93, fetched by CMake pinned by SHA-256 (`219bd786…`). Its DLLs are deployed next to the exe. FR-16: catalog EPs need one download; DirectML covers offline use (R-06) |
| NVIDIA Maxine AR/VFX SDK | NVIDIA proprietary SDK license | Per SDK terms (verify) | Large | Fallback only |

## 5. Model candidates (decision pending P6)

| Model | Code license | Weights license | Training data concerns | Status |
|---|---|---|---|---|
| MediaPipe Pose / Face / Hand Landmarker, Selfie & Multiclass Segmenter | Apache-2.0 | Apache-2.0 (official model downloads) | Model cards describe fairness evaluation | **Set A, in use for M2** (final choice gated on P6). Converted to ONNX by `tools/models` and shipped as the GitHub release asset `danji-models-v1.zip` (SHA-256 `8769cf9a…`), which includes the Apache-2.0 text and a NOTICE stating the modifications. Fetched by CMake into `<exe>/models` |
| MediaPipe Gesture Recognizer | Apache-2.0 | Per model card | | Optional |
| RTMPose / RTMW (OpenMMLab MMPose) | Apache-2.0 | Released with the repository | COCO-WholeBody etc.: annotations are CC-BY-4.0, images under Flickr terms. **Needs legal review for commercial use.** | Candidate |
| MODNet | Apache-2.0 | Verify the pretrained weight license | Portrait datasets: verify | Candidate |
| PP-HumanSeg v2 | Apache-2.0 | Apache-2.0 | Verify | Candidate |
| RobustVideoMatting | **GPL-3.0** | — | — | **Rejected** |
| Ultralytics YOLO (pose/seg) | **AGPL-3.0** | AGPL / commercial | — | **Rejected** |
| OpenPose | **Non-commercial** | — | — | **Rejected** |
| SAM 2 / BiRefNet | Apache-2.0 / MIT | — | — | Rejected (performance) |

## 6. Reference-only (no code reuse)

| Project | License | Use |
|---|---|---|
| OBS Studio virtual camera (DirectShow) | GPL-2.0 | **No reuse.** Behavioral reference only. |
| smourier/VCamSample | MIT | Reference for `IMFVirtualCamera` registration. Code may be adapted with attribution. |
| Microsoft Windows-Camera samples | MIT | Reference |

## 7. Qt LGPL-3.0 obligations (if no commercial license)

- Link Qt dynamically (ship the Qt DLLs and do not modify them, or publish any modifications).
- Provide the Qt license texts and a notice that the application uses Qt under the LGPL.
- Allow the user to replace the Qt DLLs (no anti-tamper on Qt binaries, no static linking).
- Provide Qt source or a written offer/link for the exact version used.
- Do not use modules that are GPL-only in the open-source edition. The module list is verified against the pinned Qt version in M0.

## 8. Actions

1. Owner decides the distribution model (Q-10).
2. M0 adds `THIRD_PARTY_NOTICES.txt` generation from the vcpkg manifest plus a manual list.
3. P5 and P6 each conclude with a license sign-off row for the chosen runtime and models.
