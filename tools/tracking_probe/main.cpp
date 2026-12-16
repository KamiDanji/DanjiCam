// danji_tracking_probe: runs Danji Cam's set-A cascade on one image and writes JSON,
// for comparison with MediaPipe's own landmarkers (tools/models/compare_tracking.py).
//
//   danji_tracking_probe <image> <out.json> [--gpu]
//
// The image goes through the real preprocessing shader (as a linear RGBA16F frame,
// like the Clean frame). Inference runs on the CPU provider unless --gpu is given.
// Detector -> ROI -> landmarks, as MediaPipe does in IMAGE mode (no tracking).
#include "detection.h"
#include "inference_runtime.h"
#include "landmarks.h"
#include "matte.h"
#include "preprocess.h"

#include <danji/gpu/gpu_device.h>

#include <DirectXPackedVector.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace danji;
using namespace danji::tracking;
using namespace danji::tracking::detail;

namespace {

[[noreturn]] void fail(const std::string& what) {
    std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    std::exit(1);
}

std::filesystem::path exeDir() {
    wchar_t path[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(path).parent_path();
}

// Loads an image as linear-light RGBA16F (the Clean frame's format).
ComPtr<ID3D11ShaderResourceView> loadImage(ID3D11Device& device, const std::wstring& path, Size2D& size) {
    ComPtr<IWICImagingFactory> wic;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))))
        fail("WIC");
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad,
                                              &decoder)))
        fail("open image");
    ComPtr<IWICBitmapFrameDecode> frame;
    decoder->GetFrame(0, &frame);
    ComPtr<IWICFormatConverter> conv;
    wic->CreateFormatConverter(&conv);
    conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                     WICBitmapPaletteTypeCustom);
    UINT w = 0, h = 0;
    conv->GetSize(&w, &h);
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * h * 4);
    conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(rgba.size()), rgba.data());
    std::vector<std::uint16_t> half(rgba.size());
    for (std::size_t i = 0; i < rgba.size(); ++i) {
        const float c = static_cast<float>(rgba[i]) / 255.f;
        const float lin = (i % 4 == 3) ? c : (c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f));
        half[i] = DirectX::PackedVector::XMConvertFloatToHalf(lin);
    }
    D3D11_TEXTURE2D_DESC d{w, h, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, {1, 0}, D3D11_USAGE_IMMUTABLE,
                           D3D11_BIND_SHADER_RESOURCE, 0, 0};
    const D3D11_SUBRESOURCE_DATA init{half.data(), w * 8, 0};
    ComPtr<ID3D11Texture2D>          tex;
    ComPtr<ID3D11ShaderResourceView> srv;
    if (FAILED(device.CreateTexture2D(&d, &init, &tex)) ||
        FAILED(device.CreateShaderResourceView(tex.Get(), nullptr, &srv)))
        fail("image texture");
    size = {w, h};
    return srv;
}

struct Probe {
    gpu::GpuDevice*                   device;
    Preprocessor*                     pre;
    ID3D11ShaderResourceView*         image;
    Size2D                            size;
    bool                              gpuInput;

    // Preprocesses `roi` into the model's input and runs it.
    void run(InferenceModel& m, const Roi& roi, Normalization norm, InferenceRuntime& rt) {
        auto& ctx = device->immediateContext();
        if (gpuInput) {
            pre->run(ctx, *image, size, roi, norm, *m.inputUav(), m.inputSize());
            if (!m.run(rt.signalInputs(ctx))) fail("run");
            return;
        }
        // CPU provider: same shader into a scratch texture, read back.
        const std::size_t n = m.input().elements;
        D3D11_TEXTURE2D_DESC d{kTensorRowFloats, tensorTextureRows(n), 1, 1, DXGI_FORMAT_R32_FLOAT, {1, 0},
                               D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, 0};
        ComPtr<ID3D11Texture2D>           tex, staging;
        ComPtr<ID3D11UnorderedAccessView> uav;
        device->device().CreateTexture2D(&d, nullptr, &tex);
        device->device().CreateUnorderedAccessView(tex.Get(), nullptr, &uav);
        pre->run(ctx, *image, size, roi, norm, *uav.Get(), m.inputSize());
        d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        device->device().CreateTexture2D(&d, nullptr, &staging);
        ctx.CopyResource(staging.Get(), tex.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
        std::vector<float> host(n);
        for (std::size_t i = 0; i < n; ++i) {
            host[i] = reinterpret_cast<const float*>(static_cast<const std::byte*>(mapped.pData) +
                                                     (i / kTensorRowFloats) * mapped.RowPitch)[i % kTensorRowFloats];
        }
        ctx.Unmap(staging.Get(), 0);
        if (!m.runHost(host)) fail("runHost");
    }
};

std::unique_ptr<InferenceModel> load(InferenceRuntime& rt, const char* file, const ModelOptions& options = {}) {
    auto m = InferenceModel::load(rt, exeDir() / "models" / file, options);
    if (!m) fail(m.error().message);
    return std::move(*m);
}

void writeLandmarks(std::FILE* f, std::span<const Landmark> lms) {
    std::fputs("[", f);
    for (std::size_t i = 0; i < lms.size(); ++i) {
        std::fprintf(f, "%s[%.6f,%.6f,%.6f,%.4f]", i ? "," : "", lms[i].x, lms[i].y, lms[i].z, lms[i].confidence);
    }
    std::fputs("]", f);
}

void writeRoi(std::FILE* f, const char* name, const Roi& r) {
    std::fprintf(f, "\"%s\":[%.2f,%.2f,%.2f,%.2f,%.4f]", name, r.centerX, r.centerY, r.width, r.height, r.rotation);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: danji_tracking_probe <image> <out.json> [--gpu]\n");
        return 2;
    }
    const bool gpuInput = argc > 3 && std::string(argv[3]) == "--gpu";
    ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto device = gpu::GpuDevice::create({.adapter = gpuInput ? gpu::AdapterPreference::HighPerformance
                                                              : gpu::AdapterPreference::Warp,
                                          .videoSupport = false});
    if (!device) fail(device.error().message);
    auto pre = Preprocessor::create((*device)->device());
    if (!pre) fail(pre.error().message);
    RuntimeOptions options;
    options.preference = gpuInput ? std::vector{Provider::TensorRtRtx, Provider::DirectML} : std::vector{Provider::Cpu};
    auto rt = InferenceRuntime::create(**device, options);
    if (!rt) fail(rt.error().message);

    Size2D size;
    auto   image = loadImage((*device)->device(), std::filesystem::path(argv[1]).wstring(), size);
    Probe  probe{device->get(), pre->get(), image.Get(), size, gpuInput};
    const Roi frameRoi = fullFrameRoi(size, 1.f);

    std::FILE* f = nullptr;
    if (::fopen_s(&f, argv[2], "w") != 0 || f == nullptr) fail("open output");
    std::fprintf(f, "{\"width\":%u,\"height\":%u", size.width, size.height);
    std::vector<Detection> scratch, dets;

    // ---- Face: detector -> ROI -> mesh -> blendshapes.
    {
        auto det = load(**rt, "face_detector.onnx");
        const auto anchors = ssdAnchors(kFaceDetector);
        probe.run(*det, frameRoi, kFaceDetector.norm, **rt);
        decodeDetections(kFaceDetector, anchors, det->output(0), det->output(1), frameRoi, scratch, dets);
        std::fprintf(stderr, "face detections: %zu (best %.3f)\n", dets.size(), dets.empty() ? 0.f : dets[0].score);
        if (!dets.empty()) {
            auto       mesh = load(**rt, "face_landmarks.onnx");
            const Roi  roi = faceRoiFromDetection(dets[0]);
            probe.run(*mesh, roi, kZeroToOne, **rt);
            std::fprintf(stderr, "face mesh outputs: presence raw %.4f, output2 raw %.4f\n", mesh->output(1)[0],
                         mesh->output(2)[0]);
            const float presence = sigmoid(mesh->output(1)[0]);
            Face        face;
            decodeFace(mesh->output(0), presence, roi, size, face);
            auto               bs = load(**rt, "face_blendshapes.onnx");
            std::vector<float> in(kBlendshapeInputPoints * 2);
            blendshapeInput(face, size, in);
            if (!bs->runHost(in)) fail("blendshapes");
            if (presence < 0.5f) {
                std::fprintf(stderr, "face rejected by the mesh (presence %.3f)\n", presence);
            } else {
            std::fputs(",\"face\":{", f);
            writeRoi(f, "detectionRoi", roi);
            std::fprintf(f, ",\"detectionScore\":%.4f,\"yaw\":%.4f,\"pitch\":%.4f,\"roll\":%.4f,", dets[0].score,
                         face.yaw, face.pitch, face.roll);
            writeRoi(f, "nextRoi", faceRoiFromLandmarks(face, size));
            std::fputs(",\"landmarks\":", f);
            writeLandmarks(f, face.landmarks);
            std::fputs(",\"blendshapes\":{", f);
            const auto names = blendshapeNames();
            for (std::size_t i = 0; i < names.size(); ++i) {
                std::fprintf(f, "%s\"%s\":%.5f", i ? "," : "", names[i], bs->output(0)[i]);
            }
            std::fputs("}}", f);
            }
        }
    }
    // ---- Pose: detector -> ROI -> landmarks.
    {
        auto det = load(**rt, "pose_detector.onnx");
        const auto anchors = ssdAnchors(kPoseDetector);
        probe.run(*det, frameRoi, kPoseDetector.norm, **rt);
        decodeDetections(kPoseDetector, anchors, det->output(0), det->output(1), frameRoi, scratch, dets);
        std::fprintf(stderr, "pose detections: %zu (best %.3f)\n", dets.size(), dets.empty() ? 0.f : dets[0].score);
        if (!dets.empty()) {
            auto      lm = load(**rt, "pose_landmarks.onnx");
            const Roi roi = poseRoiFromDetection(dets[0]);
            probe.run(*lm, roi, kZeroToOne, **rt);
            std::fprintf(stderr, "pose presence raw %.4f\n", lm->output(1)[0]);
            BodyPose              pose;
            std::array<Point2, 2> align{};
            decodePose(lm->output(0), lm->output(3), roi, size, pose, align);
            std::fputs(",\"pose\":{", f);
            writeRoi(f, "detectionRoi", roi);
            std::fputs(",", f);
            writeRoi(f, "nextRoi", poseRoiFromLandmarks(align));
            std::fputs(",\"landmarks\":", f);
            writeLandmarks(f, pose.joints);
            std::fputs("}", f);
        }
    }
    // ---- Hands: palm detector -> up to 2 ROIs -> landmarks.
    {
        auto det = load(**rt, "hand_detector.onnx");
        const auto anchors = ssdAnchors(kPalmDetector);
        probe.run(*det, frameRoi, kPalmDetector.norm, **rt);
        decodeDetections(kPalmDetector, anchors, det->output(0), det->output(1), frameRoi, scratch, dets);
        std::fprintf(stderr, "palm detections: %zu (best %.3f)\n", dets.size(), dets.empty() ? 0.f : dets[0].score);
        auto lm = load(**rt, "hand_landmarks.onnx");
        std::fputs(",\"hands\":[", f);
        int written = 0;
        for (std::size_t h = 0; h < std::min<std::size_t>(dets.size(), 2); ++h) {
            const Roi roi = handRoiFromPalm(dets[h]);
            probe.run(*lm, roi, kZeroToOne, **rt);
            std::fprintf(stderr, "hand %zu: presence raw %.4f, handedness raw %.4f\n", h, lm->output(1)[0],
                         lm->output(2)[0]);
            if (lm->output(1)[0] < 0.5f) {
                std::fprintf(stderr, "hand %zu rejected (presence %.3f)\n", h, lm->output(1)[0]);
                continue;
            }
            Hand hand;
            decodeHand(lm->output(0), lm->output(1)[0], lm->output(2)[0], /*mirrored*/ true, roi, size, hand);
            std::fprintf(f, "%s{\"label\":\"%s\",", written++ ? "," : "",
                         hand.handedness == Handedness::Right ? "Right" : "Left");
            writeRoi(f, "detectionRoi", roi);
            std::fputs(",", f);
            writeRoi(f, "nextRoi", handRoiFromLandmarks(hand, size));
            std::fputs(",\"landmarks\":", f);
            writeLandmarks(f, hand.landmarks);
            std::fputs("}", f);
        }
        std::fputs("]", f);
    }
    // ---- Segmentation: the whole frame stretched to 256x256 -> R8 matte (written as PGM).
    {
        auto       seg = load(**rt, "selfie_multiclass.onnx", {.gpuOutputs = {0}});
        const Roi  stretched{.centerX = size.width * 0.5f, .centerY = size.height * 0.5f,
                             .width = static_cast<float>(size.width), .height = static_cast<float>(size.height)};
        auto&      dev = (*device)->device();
        auto&      ctx = (*device)->immediateContext();
        probe.run(*seg, stretched, kMinusOneToOne, **rt);
        ComPtr<ID3D11Texture2D>          upload;
        ComPtr<ID3D11ShaderResourceView> uploadSrv;
        ID3D11ShaderResourceView*        tensor = nullptr;
        if (gpuInput) {
            const GpuTensorView view = seg->gpuOutput(0);
            (*rt)->waitForOutputs(ctx, view.fence);
            tensor = view.srv;
        } else {
            const auto logits = seg->output(0);
            std::vector<float> padded(static_cast<std::size_t>(tensorTextureRows(logits.size())) * kTensorRowFloats);
            std::ranges::copy(logits, padded.begin());
            D3D11_TEXTURE2D_DESC td{kTensorRowFloats, tensorTextureRows(logits.size()), 1, 1, DXGI_FORMAT_R32_FLOAT,
                                    {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
            const D3D11_SUBRESOURCE_DATA init{padded.data(), kTensorRowFloats * sizeof(float), 0};
            dev.CreateTexture2D(&td, &init, &upload);
            dev.CreateShaderResourceView(upload.Get(), nullptr, &uploadSrv);
            tensor = uploadSrv.Get();
        }
        if (tensor == nullptr) fail("no segmentation output");
        auto matte = MatteRenderer::create(dev);
        if (!matte) fail(matte.error().message);
        D3D11_TEXTURE2D_DESC md{kSegmenterInput.width, kSegmenterInput.height, 1, 1, DXGI_FORMAT_R8_UNORM, {1, 0},
                                D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        ComPtr<ID3D11Texture2D>        target, staging;
        ComPtr<ID3D11RenderTargetView> rtv;
        dev.CreateTexture2D(&md, nullptr, &target);
        dev.CreateRenderTargetView(target.Get(), nullptr, &rtv);
        (*matte)->render(ctx, *tensor, *rtv.Get(), kSegmenterInput);
        md.Usage = D3D11_USAGE_STAGING, md.BindFlags = 0, md.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        dev.CreateTexture2D(&md, nullptr, &staging);
        ctx.CopyResource(staging.Get(), target.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
        const std::string pgm = std::string(argv[2]) + ".matte.pgm";
        std::FILE*        g = nullptr;
        if (::fopen_s(&g, pgm.c_str(), "wb") != 0 || g == nullptr) fail("open matte output");
        std::fprintf(g, "P5\n%u %u\n255\n", kSegmenterInput.width, kSegmenterInput.height);
        for (std::uint32_t y = 0; y < kSegmenterInput.height; ++y) {
            std::fwrite(static_cast<const std::byte*>(mapped.pData) + y * mapped.RowPitch, 1, kSegmenterInput.width, g);
        }
        std::fclose(g);
        ctx.Unmap(staging.Get(), 0);
        std::fprintf(f, ",\"matte\":\"%s\"", pgm.c_str());
    }
    std::fputs("}\n", f);
    std::fclose(f);
    return 0;
}
