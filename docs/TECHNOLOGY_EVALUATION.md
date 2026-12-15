# Danji Cam — Technology Evaluation

| Field | Value |
|---|---|
| Status | Draft v0.1 |
| Date | 2026-12-15 |
| Reference machine | Windows 11 Pro (build 26300), NVIDIA RTX 4070 (driver 621.47), VS 2022 Pro (MSVC 14.44), Windows SDK 10.0.26100 |

Ratings:
- **Feasible**: well-understood, low risk.
- **Feasible with risk**: works, with a known hard part.
- **Unproven**: needs a prototype before we commit.
- **Not recommended**.

The conclusions are based on public documentation and engineering experience. Each "Unproven" item maps to a prototype in `RISKS_AND_PROTOTYPES.md`. **No ML or virtual camera implementation is committed by this document.**

---

## 1. Summary

| Area | Candidate | Rating | Recommendation | Gate |
|---|---|---|---|---|
| Camera capture | Media Foundation Source Reader (D3D11-aware) | Feasible with risk | Adopt (ADR-0004) | P1: Brio modes and MJPEG decode cost |
| Virtual camera | `MFCreateVirtualCamera` / `IMFVirtualCamera` | Unproven | Preferred, not committed (ADR-0005) | P3 transport, P4 Discord |
| GPU rendering | Direct3D 11.1+ / HLSL SM 5.0 (FXC) | Feasible | Adopt (ADR-0003) | P2 budget |
| UI | Qt 6 (Quick, D3D11 RHI) | Feasible | Adopt (ADR-0008) | P7 preview interop |
| ML runtime | ONNX Runtime (CUDA / TensorRT-RTX / DirectML EP) vs Windows ML | Unproven | ONNX Runtime as the API. EP choice is open (ADR-0006). | P5, Q-01 |
| Tracking models | MediaPipe framework vs MediaPipe models via ONNX vs RTMPose/RTMW vs NVIDIA Maxine | Unproven | Do not integrate the MediaPipe framework. Evaluate models (ADR-0007). | P6 |
| Segmentation | MediaPipe selfie/multiclass, MODNet, PP-HumanSeg, Maxine AIGS | Unproven | Evaluate on ORT (§7) | P6 |

---

## 2. Windows Media Foundation camera capture

**Approach:** `MFEnumDeviceSources` (video capture category) → `IMFMediaSource` → `IMFSourceReader` in async mode, with `MF_SOURCE_READER_D3D_MANAGER` set to an `IMFDXGIDeviceManager` wrapping our D3D11 device and `MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING` off. We control conversion ourselves. Alternative: `IMFCaptureEngine`. It is higher level, but its preview sink model does not fit an offscreen GPU pipeline. Not chosen.

**Brio 4K characteristics** (to be confirmed by enumeration in P1):
- USB 3 (UVC 1.5). Modes include MJPEG 3840×2160@30, MJPEG 1920×1080@60, MJPEG 1280×720 at high rates, and uncompressed YUY2/NV12 only at lower resolution × rate combinations, because of USB bandwidth.
- **Consequence:** the two modes that matter (2160p30 and 1080p60) are MJPEG, so **decoding MJPEG is on the critical path.**
- Field of view (65/78/90°), HDR, and an IR sensor for Windows Hello, which is a separate stream we ignore.

**MJPEG decode options:**
| Option | Notes | Risk |
|---|---|---|
| MF MJPEG decoder MFT (inserted by the Source Reader) | Simple. May use hardware acceleration depending on the driver/GPU; often CPU. 4K30 CPU decode is about 8–15 ms/frame on one core. | Medium. Measure in P1. |
| libjpeg-turbo on a worker thread pool + upload | Predictable, fast (SIMD), easy to parallelize (row restart intervals permitting) | Low; costs CPU (competes with games) |
| GPU hardware JPEG decode (NVDEC/nvJPEG, Intel QSV, D3D11 video decode JPEG profile where present) | Lowest CPU use. Vendor-specific. | Unproven, vendor-specific |
| Frame Server MJPEG handling (Windows 11 camera stack) | The OS may decode for us when reading through Frame Server | Unproven |

**Camera controls:** `IAMCameraControl` / `IAMVideoProcAmp` obtained from the `IMFMediaSource` (exposure, focus, white balance, zoom/pan), plus `IKsControl` for Logitech extension units if FoV or HDR are needed. Extension unit GUIDs are vendor-specific and must not be guessed. If needed, that work is deferred and documented.

**Concurrency:** Windows 11 Frame Server allows shared camera access in some modes. Danji Cam should open the Brio in exclusive (control) mode so nothing else changes its settings, and should report clearly when another app holds it.

**Rating:** Feasible with risk (MJPEG decode cost, which mode combinations the device actually exposes).

## 3. Native Windows virtual camera (`IMFVirtualCamera`)

**API facts** (Microsoft documentation):
- `MFCreateVirtualCamera(type, lifetime, access, friendlyName, sourceId, categories, count, &vcam)` → `IMFVirtualCamera::Start()`. Requires **Windows 11 build 22000+** (`mfsensorgroup.dll`).
- Lifetime: `Session` (removed when the creating process ends) or `System` (persists, re-created by the OS).
- Access: `CurrentUser`, or `AllUsers` (requires administrator).
- Our media source is a **COM in-proc server** activated by the Frame Server service. That service runs as **LocalService in Session 0**, with no desktop access and very limited file system or registry access. Community experience (for example smourier/VCamSample, MIT) reports that the COM class must be registered in **HKLM**, not HKCU. **Installation therefore needs admin rights** (Q-09). The DLL must live where LocalService can read it (Program Files).
- The same COM object is also loaded in-process by consumer apps and by the camera monitor during enumeration, so the DLL must be cheap to load and side-effect free.

**What is uncertain (drives P3/P4):**
1. **Frame transport** from the user-session app to the Session-0 source (ARCHITECTURE §4.9). Cross-session sharing of D3D11 textures through NT handles needs either handle duplication into the Frame Server process (normal users cannot get `PROCESS_DUP_HANDLE` on a service process) or a named shared handle visible across sessions. Creating `Global\` named objects needs `SeCreateGlobalPrivilege`, which services have but standard users do not, so the **source side** probably creates the shared objects with a DACL that allows the interactive user. Both the GPU path and the CPU shared-memory path must be prototyped.
2. **Discord visibility and negotiation.** Discord's capture stack (Chromium/WebRTC-based) enumerates cameras through Media Foundation, with DirectShow fallback in some versions. Frame-server-registered cameras appear in the standard capture categories, but we have **no first-hand confirmation** that current Discord lists and streams an MF virtual camera at 1080p60. There are historical community reports of black frames and endless spinners with other virtual cameras in Discord.
3. **Media type negotiation.** Which subtypes and frame rates Discord requests (NV12 vs YUY2 vs MJPEG, 30 vs 60).
4. **Sleep, resume and user-switch** behavior of a `System`-lifetime camera.

**Contingency (not committed, documented only):** a DirectShow virtual source filter (the approach OBS uses on Windows 10/11) works on Windows 10 and with DirectShow-only apps. Constraints: OBS's implementation is GPL-2.0 and **cannot be reused** in a closed-source product, so it would need a clean-room implementation. A DirectShow filter is arguably not the "native" Windows 11 virtual camera that FR-14 asks for. Adopting it would need product owner approval.

**Rating:** Unproven. Preferred direction, gated by P3 and P4.

## 4. Direct3D 11 and HLSL

| Criterion | D3D11 | D3D12 |
|---|---|---|
| Interop with Media Foundation | Native (`IMFDXGIDeviceManager` is D3D11) | Needs D3D11On12 or shared resources |
| Qt 6 RHI | Default backend on Windows | Supported, less mature |
| CUDA interop (if ORT-CUDA) | `cudaGraphicsD3D11RegisterResource` | Via external memory APIs |
| DirectML interop (if DML EP) | Needs D3D12 shared resources and fences | Native |
| Complexity | Low | High (explicit barriers, residency, descriptors) |
| Async compute and fine-grained priority | Limited | Yes |
| Shader toolchain | FXC, SM 5.0 (`d3dcompiler_47.dll`, in-box) | DXC, SM 6.x |

**Facts:**
- DXC does not target D3D11. D3D11 shaders compile with FXC to SM 5.0 (no wave intrinsics, no 16-bit types). The VFX workload (full-screen passes, compute particles, blurs, distortion) fits SM 5.0 comfortably.
- D3D11.4 offers `ID3D11Fence` (shared NT-handle fences) for cross-device and cross-process sync, which we need for the preview and possibly the virtual camera transport.
- WARP (software D3D11) makes shader and compositor tests runnable in CI without a GPU.

**Recommendation:** adopt D3D11 feature level 11_1 with the `ID3D11Device5` fence requirement. Revisit D3D12 only if the DirectML EP is chosen (P5) and D3D11↔D3D12 sharing proves too costly.

**Rating:** Feasible.

## 5. ONNX Runtime (CUDA / TensorRT) vs Windows ML (vs DirectML)

| | ORT + CUDA EP | ORT + TensorRT / TensorRT-RTX EP | ORT + DirectML EP | Windows ML (Windows App SDK) |
|---|---|---|---|---|
| Vendor | NVIDIA only | NVIDIA RTX only | Any D3D12 GPU | Any. Picks the EP per device (TensorRT-RTX on RTX 30xx+, OpenVINO, QNN, MIGraphX, DirectML/CPU fallback). |
| Perf on RTX 4070 | Good | Best (fused engines, FP16/INT8) | Fair to good | Best on RTX (uses TensorRT-RTX EP) |
| Startup | Fast | Engine build on first run (seconds to minutes); cacheable | Fast | EP download and engine compile; cacheable |
| Redistribution size | Large: CUDA runtime + cuBLAS + cuDNN DLLs (hundreds of MB to over 1 GB) | TensorRT-RTX runtime is smaller than full TensorRT; still large | Small (`DirectML.dll`) | Small app payload. **EPs are downloaded by Windows at runtime.** |
| GPU interop with our D3D11 | CUDA-D3D11 interop (register the texture and map it; no CPU copy) | Same as CUDA | D3D11→D3D12 shared resource + fence | IO binding on D3D12 / device-specific; unverified for D3D11 input |
| Maintenance status | Active | Active | **Sustained engineering only** (Microsoft directs new work to Windows ML) | Active, GA since Sept 2025 |
| OS | Win10/11 | Win10/11 | Win10/11 | Hardware EPs need **Windows 11 24H2 (build 26100)+** |
| FR-16 (no cloud) | ✓ bundled | ✓ bundled | ✓ bundled | ⚠ **Runtime EP download is a cloud dependency** unless EPs are pre-provisioned or bundled. Needs verification. |

**Assessment:**
- **Windows ML** is attractive (vendor-neutral, small, best-in-class EP on RTX). But its EP delivery model conflicts with FR-16 as written. It also raises the OS floor to 24H2 for hardware EPs. We cannot adopt it until we confirm that a fully offline install path exists (the standalone `Microsoft.Windows.AI.MachineLearning` package and bundling EP packages).
- **ORT + TensorRT-RTX** is likely the best performer on the reference GPU, with a first-run engine-build cost (cache to `%LOCALAPPDATA%`).
- **ORT + CUDA** is the most predictable fallback on NVIDIA but has a large install footprint.
- **ORT + DirectML** is the vendor-neutral option without a download dependency, but the API is in maintenance mode.

**Recommendation (not committed):** standardize on the **ONNX Runtime C++ API** as the inference interface. All the options above, Windows ML included, are ORT underneath, so the choice of EP becomes a packaging and configuration decision behind `src/tracking`'s backend adapter. Choose the shipping EP after P5 measures latency, VRAM, startup, install size, interop cost and offline behavior on the reference machine, and after the owner answers Q-01 (GPU vendor scope).

## 6. MediaPipe native integration vs alternatives

**MediaPipe framework (C++, graph and calculators):**
- Build system is **Bazel**. The official docs describe Windows support as **experimental** (MSYS2-based). It conflicts with FR-04 (CMake + Ninja). A prebuilt-binary approach would need us to maintain a Bazel build of MediaPipe as an external artifact.
- GPU calculators target OpenGL ES (Linux/Android) and Metal (iOS). **There is no Direct3D path.** On Windows, the GPU route is CPU-only (XNNPACK) or ANGLE-based community builds. Either way we lose zero-copy D3D11 integration and add a second GPU API.
- License: Apache-2.0 (compatible).
- **Verdict:** Not recommended as a runtime dependency.

**MediaPipe models without the framework:**
- Pose Landmarker (BlazePose, 33 points), Face Landmarker (478 points plus 52 ARKit-style **blendshapes**, which directly cover expression tracking), Hand Landmarker (21 points ×2), Selfie/Multiclass segmentation, Gesture Recognizer (canned gestures).
- Path: `.tflite` → ONNX (`tf2onnx`/`tflite2onnx`) → ORT. We reimplement pre- and post-processing in C++: anchors, detector→landmark ROI cascade, tracking ROI reuse.
- Risks: conversion fidelity (custom ops), accuracy parity, and model card licenses must be checked per model (the framework is Apache-2.0, and each model has its own card).
- **Verdict:** strong candidate. It is the only option with a ready expression (blendshape) model.

**RTMPose / RTMW (OpenMMLab, Apache-2.0):**
- RTMW is a whole-body model: 133 keypoints (body, feet, face, hands) in one network. ONNX export is official. It is fast on GPU.
- No blendshapes. Expressions would have to come from 68 face points (weaker) or a separate model.
- Weights are trained on COCO-WholeBody and other datasets. Dataset license terms for commercial use must be reviewed.
- **Verdict:** strong candidate for body and hands, possibly combined with a MediaPipe face/blendshape model.

**NVIDIA Maxine AR SDK / Video Effects SDK:**
- Body pose, face mesh, expression estimation, eye contact, and AI green screen (segmentation), optimized for RTX with TensorRT.
- Proprietary license, RTX-only, large runtime, and SDK distribution terms to review. It ties us to NVIDIA and the SDK's release cadence.
- **Verdict:** a fallback if open models miss the quality bar. Prototype only if P6 fails.

**Others considered and rejected:**
- Ultralytics YOLO-pose: **AGPL-3.0**, incompatible with closed distribution.
- OpenPose: non-commercial license.

**Recommendation (not committed):** run P6 as a bake-off between (A) a MediaPipe model set via ORT and (B) RTMW plus a MediaPipe face/blendshape model via ORT, measuring accuracy, latency and stability on recorded clips under the same EP. The canonical `TrackingResult` keeps this decision local to `src/tracking`.

## 7. Hardware-accelerated segmentation

Segmentation is needed for disappearance (FR-12) and for most effects (aura and rim effects around the silhouette).

| Option | License | Quality | Cost | Notes |
|---|---|---|---|---|
| MediaPipe Selfie Segmenter / Multiclass (hair, body, face, clothes) | Apache-2.0 (verify model card) | Good for calls, soft edges | Very low (256×256 / 256×144) | Multiclass is useful for effects (hair glow) |
| MODNet (portrait matting) | Apache-2.0 code; verify weights | Better hair edges | Low to medium (512²) | Single person |
| PP-HumanSeg v2 (PaddleSeg) | Apache-2.0 | Good | Low | ONNX export available |
| NVIDIA Maxine AIGS | Proprietary | Very good, temporally stable | Medium | RTX only |
| Windows Studio Effects (NPU) | OS feature | Good | NPU | **Not usable:** it is applied inside the camera driver pipeline, offers no matte to the app, and exists only on Copilot+ PCs |
| RobustVideoMatting | **GPL-3.0** | Excellent temporal matting | Medium | **Rejected** for licensing |
| BiRefNet / SAM 2 | MIT / Apache-2.0 | Excellent | **Too heavy** for 30 Hz alongside a game | Rejected for real-time use |

"Hardware-accelerated" here means GPU inference through the ORT EP, plus GPU post-processing in HLSL: upsampling with a guided or joint-bilateral filter to 1080p, temporal smoothing, dilation and feathering. The mask stays on the GPU end to end (shared buffer → texture). Whether ORT output can be bound directly to a D3D11-visible resource depends on the EP and is part of P5.

**Recommendation (not committed):** start P6 with MediaPipe Multiclass and MODNet. Add GPU edge refinement. Measure temporal stability, which is what makes disappearance look convincing.

## 8. Qt 6

- Qt 6.8 LTS (or the then-current LTS, pinned in M0). Qt Quick on the **D3D11 RHI** (`QSG_RHI_BACKEND=d3d11`, set programmatically) matches our GPU API.
- Preview integration options **[P7]**:
  1. `QQuickRhiItem` (Qt ≥ 6.7) importing our shared texture (NT handle + `ID3D11Fence`) into Qt's D3D11 device. Clean QML integration.
  2. A native child HWND with our own flip-model swap chain. This is the most isolated option (our device, our present), but it has QML z-order and airspace limitations.
- Licensing: open-source Qt is LGPLv3. We must link dynamically, let users relink, provide license texts, and avoid GPL-only modules (for example Qt Charts/Graphs under GPL in the open-source edition, Qt Virtual Keyboard, Qt Quick 3D, depending on version; check per module in M0). Q-10 decides whether we need a commercial license.
- Engine libraries do not depend on Qt (ADR-0008).

**Rating:** Feasible.

## 9. Build tooling

- CMake 3.31 (bundled with VS 2022 17.14) + Ninja (bundled). MSVC 14.44 supports `std::expected`, `std::print`, `std::format`, `std::span`, `std::jthread`. We do not use C++20 modules, because CMake and MSVC module support still causes friction with Qt's moc.
- Dependencies: vcpkg manifest mode (`C:\vcpkg` present) for small libraries (GoogleTest, spdlog, nlohmann-json, WIL, libjpeg-turbo if needed). We use official Qt binaries rather than vcpkg's Qt, which takes too long to build in CI. ONNX Runtime comes from official release packages (EP-specific) after P5.
- CI: GitHub Actions `windows-2022` or `windows-2025` hosted runners. No GPU and no Frame Server camera stack there, so GPU tests use WARP and virtual camera tests run on a self-hosted machine or manually.
