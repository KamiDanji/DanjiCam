// danji_clip_eval: runs Danji Cam's tracking engine on every frame of a video
// clip, as the live pipeline would see it, and writes one JSON line per frame
// (M2.7, P6). Compare with tools/models/mediapipe_video_reference.py using
// tools/models/compare_clip.py.
//
//   danji_clip_eval <clip.mp4> <out.jsonl>
//
// Frames are decoded by Media Foundation into NV12, uploaded and converted on the
// GPU into a 1920x1080 linear RGBA16F frame (the Clean frame, ScaleMode::Fill),
// and submitted to the engine one at a time: each frame is tracked before the
// next is submitted, so results do not depend on the machine's speed. The
// gesture recognizer runs on the results. The matte is read back (tool only) for
// its person fraction and frame-to-frame stability.
#include <danji/gesture/gesture.h>
#include <danji/gpu/color_converter.h>
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>
#include <danji/tracking/tracking_engine.h>

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <nlohmann/json.hpp>
#include <wrl/client.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace danji;
using namespace std::chrono_literals;
using json = nlohmann::json;

namespace {

constexpr Size2D kFrame{1920, 1080};  // the output size the live engine tracks

[[noreturn]] void fail(const std::string& what) {
    std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    std::exit(1);
}

void check(HRESULT hr, const char* what) {
    if (FAILED(hr)) fail(std::string(what) + " (hr " + std::to_string(static_cast<long>(hr)) + ")");
}

double round4(float v) { return std::round(static_cast<double>(v) * 1e4) / 1e4; }

json points(std::span<const tracking::Landmark> lms, bool withConfidence) {
    json a = json::array();
    for (const auto& l : lms) {
        a.push_back(withConfidence ? json{round4(l.x), round4(l.y), round4(l.confidence)}
                                   : json{round4(l.x), round4(l.y)});
    }
    return a;
}

// Reads the matte back: person fraction and the mask above 0.5.
std::vector<std::uint8_t> readMatte(gpu::GpuDevice& device, const gpu::GpuFrame& matte) {
    D3D11_TEXTURE2D_DESC d{};
    matte.texture->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ, d.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    check(device.device().CreateTexture2D(&d, nullptr, &staging), "matte staging");
    auto& ctx = device.immediateContext();
    ctx.CopyResource(staging.Get(), matte.texture.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    check(ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m), "map matte");
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(d.Width) * d.Height);
    for (UINT y = 0; y < d.Height; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(m.pData) + y * m.RowPitch;
        for (UINT x = 0; x < d.Width; ++x) mask[y * d.Width + x] = row[x] > 127;
    }
    ctx.Unmap(staging.Get(), 0);
    return mask;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: danji_clip_eval <clip.mp4> <out.jsonl>\n");
        return 2;
    }
    check(::CoInitializeEx(nullptr, COINIT_MULTITHREADED), "COM");
    check(::MFStartup(MF_VERSION), "MFStartup");

    auto device = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::HighPerformance});
    if (!device) fail(device.error().message);
    gpu::GpuDevice& dev = **device;
    auto converter = gpu::ColorConverter::create(dev.device());
    if (!converter) fail(converter.error().message);
    gpu::TexturePool pool(dev.device(), 4);

    // ---- the clip, decoded to NV12
    ComPtr<IMFAttributes> attrs;
    check(::MFCreateAttributes(&attrs, 2), "attributes");
    attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    ComPtr<IMFSourceReader> reader;
    const std::wstring      clip = std::filesystem::path(argv[1]).wstring();
    check(::MFCreateSourceReaderFromURL(clip.c_str(), attrs.Get(), &reader), "open clip");
    ComPtr<IMFMediaType> nv12;
    check(::MFCreateMediaType(&nv12), "media type");
    nv12->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    nv12->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    check(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, nv12.Get()),
          "NV12 output");
    ComPtr<IMFMediaType> current;
    check(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &current), "type");
    UINT32 w = 0, h = 0;
    check(::MFGetAttributeSize(current.Get(), MF_MT_FRAME_SIZE, &w, &h), "frame size");
    const UINT32 matrix = ::MFGetAttributeUINT32(current.Get(), MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    const UINT32 range = ::MFGetAttributeUINT32(current.Get(), MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    const Size2D size{w, h};
    std::fprintf(stderr, "clip %ux%u, %s, %s range\n", w, h, matrix == MFVideoTransferMatrix_BT601 ? "BT.601" : "BT.709",
                 range == MFNominalRange_0_255 ? "full" : "limited");

    D3D11_TEXTURE2D_DESC ud{w, h, 1, 1, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE,
                            D3D11_CPU_ACCESS_WRITE, 0};
    ComPtr<ID3D11Texture2D>          upload;
    ComPtr<ID3D11ShaderResourceView> uploadY, uploadUV;
    check(dev.device().CreateTexture2D(&ud, nullptr, &upload), "upload texture");
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels = 1;
    sv.Format = DXGI_FORMAT_R8_UNORM;
    check(dev.device().CreateShaderResourceView(upload.Get(), &sv, &uploadY), "Y view");
    sv.Format = DXGI_FORMAT_R8G8_UNORM;
    check(dev.device().CreateShaderResourceView(upload.Get(), &sv, &uploadUV), "UV view");

    // ---- the engine: every frame, no rate limit
    auto engine = tracking::createTrackingEngine(dev, {.config = {.targetRateHz = 0.f}});
    if (!engine) fail(engine.error().message);
    tracking::ITrackingEngine& e = **engine;
    const auto loadDeadline = std::chrono::steady_clock::now() + 180s;
    while (e.status().state == tracking::TrackingState::Loading) {
        if (std::chrono::steady_clock::now() > loadDeadline) fail("models did not load");
        std::this_thread::sleep_for(50ms);
    }
    if (e.status().state != tracking::TrackingState::Running) fail("tracking unavailable: " + e.status().lastError);
    std::fprintf(stderr, "tracking on %s\n", e.status().provider.c_str());

    gesture::GestureRecognizer recognizer;
    std::ofstream              out(argv[2]);
    if (!out) fail("open output");
    std::vector<std::uint8_t> previousMatte;
    auto&                     ctx = dev.immediateContext();
    std::uint64_t             index = 0;
    double                    inferenceMs = 0.0;

    for (;;) {
        DWORD               flags = 0;
        LONGLONG            time100ns = 0;
        ComPtr<IMFSample>   sample;
        check(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags,
                                 &time100ns, &sample),
              "read frame");
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        if (!sample) continue;
        ComPtr<IMFMediaBuffer> buffer;
        check(sample->ConvertToContiguousBuffer(&buffer), "frame buffer");
        BYTE* data = nullptr;
        DWORD length = 0;
        check(buffer->Lock(&data, nullptr, &length), "lock frame");
        // The decoder may pad rows and planes; derive the pitch and the plane height.
        LONG stride = static_cast<LONG>(::MFGetAttributeUINT32(current.Get(), MF_MT_DEFAULT_STRIDE, w));
        if (stride <= 0) stride = static_cast<LONG>(w);
        const std::size_t pitch = static_cast<std::size_t>(stride);
        const std::size_t planeRows = std::max<std::size_t>(h, length * 2 / (3 * pitch));
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx.Map(upload.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "map upload");
        auto* dst = static_cast<std::byte*>(m.pData);
        for (UINT32 row = 0; row < h; ++row) std::memcpy(dst + row * m.RowPitch, data + row * pitch, w);
        std::byte* dstUV = dst + static_cast<std::size_t>(m.RowPitch) * h;
        const BYTE* srcUV = data + pitch * planeRows;
        for (UINT32 row = 0; row < h / 2; ++row) std::memcpy(dstUV + row * m.RowPitch, srcUV + row * pitch, w);
        ctx.Unmap(upload.Get(), 0);
        buffer->Unlock();

        const FrameId   id{++index};
        const Timestamp t = Timestamp{} + std::chrono::duration_cast<Duration>(std::chrono::nanoseconds(time100ns * 100));
        auto frame = pool.acquire({kFrame, gpu::PixelFormat::RGBA16F}, id, t);
        if (!frame) fail(frame.error().message);
        (*converter)->nv12ToRgb(ctx, uploadY.Get(), uploadUV.Get(), size,
                                matrix == MFVideoTransferMatrix_BT601 ? gpu::YuvMatrix::BT601 : gpu::YuvMatrix::BT709,
                                range == MFNominalRange_0_255, (*frame)->rtv.Get(), kFrame, gpu::ScaleMode::Fill);

        // Submit, then tick until this frame's result is published.
        e.submit(std::move(*frame));
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        std::shared_ptr<const tracking::TrackingResult> r;
        for (;;) {
            ctx.Flush();
            r = e.latest();
            if (r && r->sourceFrame == id) break;
            if (std::chrono::steady_clock::now() > deadline) fail("no result for frame " + std::to_string(index));
            std::this_thread::sleep_for(1ms);
            e.submit(nullptr);  // publishes the finished run
        }
        inferenceMs += e.status().inferenceMs;

        json line;
        line["i"] = index - 1;
        line["t"] = std::round(time100ns / 1e4) / 1e3;  // seconds
        line["degraded"] = r->degraded;
        if (r->subject && r->subject->face) {
            const auto& f = *r->subject->face;
            json expr = json::object();
            for (std::size_t k = 0; k < f.expressions.size(); ++k) {
                if (f.expressions[k]) expr[std::to_string(k)] = round4(*f.expressions[k]);
            }
            line["face"] = {{"points", points(f.landmarks, false)},
                            {"yaw", round4(f.yaw)}, {"pitch", round4(f.pitch)}, {"roll", round4(f.roll)},
                            {"expressions", expr}};
        }
        if (r->subject && r->subject->body) line["pose"] = points(r->subject->body->joints, true);
        if (r->subject && r->subject->leftHand) line["left"] = points(r->subject->leftHand->landmarks, false);
        if (r->subject && r->subject->rightHand) line["right"] = points(r->subject->rightHand->landmarks, false);
        if (r->segmentation) {
            const auto mask = readMatte(dev, *r->segmentation);
            std::size_t person = 0, inter = 0, uni = 0;
            for (std::size_t k = 0; k < mask.size(); ++k) {
                person += mask[k];
                if (!previousMatte.empty()) {
                    inter += mask[k] && previousMatte[k];
                    uni += mask[k] || previousMatte[k];
                }
            }
            line["person"] = round4(static_cast<float>(person) / static_cast<float>(mask.size()));
            if (!previousMatte.empty()) line["matteIoU"] = uni ? round4(static_cast<float>(inter) / uni) : 1.0;
            previousMatte = mask;
        }
        json events = json::array();
        for (const auto& ev : recognizer.update(*r)) {
            if (ev.phase == gesture::GesturePhase::Hold) continue;
            events.push_back({{"gesture", ev.gesture.value},
                              {"phase", ev.phase == gesture::GesturePhase::Begin ? "begin" : "end"},
                              {"hand", ev.hand ? (*ev.hand == tracking::Handedness::Left ? "left" : "right") : ""}});
        }
        if (!events.empty()) line["events"] = events;
        out << line.dump() << '\n';
    }
    std::fprintf(stderr, "%llu frames, %.2f ms inference per frame on average\n",
                 static_cast<unsigned long long>(index), index ? inferenceMs / static_cast<double>(index) : 0.0);
    ::MFShutdown();
    return 0;
}
