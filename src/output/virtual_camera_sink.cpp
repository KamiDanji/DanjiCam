#include <danji/output/virtual_camera_sink.h>

#include <danji/core/log.h>
#include <danji/gpu/color_converter.h>

#include <wrl/client.h>

#include <array>
#include <cstring>
#include <mutex>

namespace danji::output {

using Microsoft::WRL::ComPtr;
namespace tp = vcam::transport;

namespace {

constexpr std::size_t kStaging = 3;

struct Target {
    tp::PixelFormat format = tp::PixelFormat::None;
    Size2D          size{};
    ComPtr<ID3D11Texture2D>          scaled;  // RGBA16F at the target size, when it differs from the frame
    ComPtr<ID3D11ShaderResourceView> scaledSrv;
    ComPtr<ID3D11RenderTargetView>   scaledRtv;
    ComPtr<ID3D11Texture2D>          texture;  // NV12 or BGRA8 sRGB, the consumer's format
    ComPtr<ID3D11RenderTargetView>   rtv, rtvUV;
    std::array<ComPtr<ID3D11Texture2D>, kStaging> staging;
};

Result<void> check(HRESULT hr, const char* what) {
    if (FAILED(hr)) return makeHResultError(hr, what);
    return {};
}

}  // namespace

struct VirtualCameraSink::Impl {
    gpu::GpuDevice*                       device = nullptr;
    std::unique_ptr<gpu::ColorConverter>  converter;
    std::unique_ptr<vcam::TransportWriter> writer;
    OutputFormat                          format{};
    bool                                  open = false;

    // Output thread only.
    Target         target;
    std::uint32_t  generation = ~0u;
    bool           targetValid = false;
    std::array<bool, kStaging> pending{};
    std::size_t    next = 0;      // staging texture for the next copy
    std::size_t    oldest = 0;    // oldest pending copy
    Duration       period{};      // consumer frame period
    Timestamp      due{};         // next frame the consumer should get
    std::uint64_t  published = 0, busy = 0;

    mutable std::mutex      statusMutex;
    VirtualCameraSinkStatus status;

    Result<void> configure(const vcam::ConsumerRequest& req) {
        targetValid = false;
        pending = {};
        next = oldest = 0;
        target = {};
        target.format = req.format;
        target.size = {req.width, req.height};
        ID3D11Device5& dev = device->device();
        const bool nv12 = req.format == tp::PixelFormat::NV12;
        if (target.size != format.size) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = req.width;
            d.Height = req.height;
            d.MipLevels = d.ArraySize = 1;
            d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.SampleDesc.Count = 1;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            if (auto r = check(dev.CreateTexture2D(&d, nullptr, &target.scaled), "vcam scaled texture"); !r) return r;
            if (auto r = check(dev.CreateShaderResourceView(target.scaled.Get(), nullptr, &target.scaledSrv), "vcam SRV"); !r) return r;
            if (auto r = check(dev.CreateRenderTargetView(target.scaled.Get(), nullptr, &target.scaledRtv), "vcam RTV"); !r) return r;
        }
        D3D11_TEXTURE2D_DESC d{};
        d.Width = req.width;
        d.Height = req.height;
        d.MipLevels = d.ArraySize = 1;
        d.Format = nv12 ? DXGI_FORMAT_NV12 : DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (auto r = check(dev.CreateTexture2D(&d, nullptr, &target.texture), "vcam target texture"); !r) return r;
        D3D11_RENDER_TARGET_VIEW_DESC rv{};
        rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rv.Format = nv12 ? DXGI_FORMAT_R8_UNORM : d.Format;
        if (auto r = check(dev.CreateRenderTargetView(target.texture.Get(), &rv, &target.rtv), "vcam target RTV"); !r) return r;
        if (nv12) {
            rv.Format = DXGI_FORMAT_R8G8_UNORM;
            if (auto r = check(dev.CreateRenderTargetView(target.texture.Get(), &rv, &target.rtvUV), "vcam chroma RTV"); !r) return r;
        }
        d.BindFlags = 0;
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (auto& s : target.staging) {
            if (auto r = check(dev.CreateTexture2D(&d, nullptr, &s), "vcam staging texture"); !r) return r;
        }
        period = std::chrono::duration_cast<Duration>(std::chrono::duration<double>(
            static_cast<double>(req.fpsDenominator) / static_cast<double>(req.fpsNumerator)));
        due = {};
        targetValid = true;
        log::info("virtual camera: consumer wants {} {}x{} at {}/{} fps", nv12 ? "NV12" : "RGB32", req.width,
                  req.height, req.fpsNumerator, req.fpsDenominator);
        return {};
    }

    // Finished readbacks, oldest first, up to the first still in flight; only the
    // newest of them is published (older ones are superseded).
    void collect(ID3D11DeviceContext4& ctx) {
        std::size_t              newest = kStaging;
        D3D11_MAPPED_SUBRESOURCE newestMap{};
        while (pending[oldest]) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            const HRESULT hr =
                ctx.Map(target.staging[oldest].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING) break;
            if (SUCCEEDED(hr)) {
                if (newest != kStaging) ctx.Unmap(target.staging[newest].Get(), 0);
                newest = oldest;
                newestMap = mapped;
            }
            pending[oldest] = false;
            oldest = (oldest + 1) % kStaging;
        }
        if (newest != kStaging) {
            (void)publish(newestMap);
            ctx.Unmap(target.staging[newest].Get(), 0);
        }
    }

    // Copies a mapped staging texture into the transport. False if the writer refused.
    bool publish(const D3D11_MAPPED_SUBRESOURCE& mapped) {
        const Size2D s = target.size;
        auto span = writer->beginFrame(target.format, s.width, s.height);
        if (span.empty()) return false;
        const auto*  src = static_cast<const std::byte*>(mapped.pData);
        std::byte*   dst = span.data();
        const bool   nv12 = target.format == tp::PixelFormat::NV12;
        const std::size_t row = nv12 ? s.width : static_cast<std::size_t>(s.width) * 4;
        for (std::uint32_t y = 0; y < s.height; ++y, dst += row) std::memcpy(dst, src + y * mapped.RowPitch, row);
        if (nv12) {
            const std::byte* uv = src + static_cast<std::size_t>(mapped.RowPitch) * s.height;  // chroma follows luma
            for (std::uint32_t y = 0; y < s.height / 2; ++y, dst += row) std::memcpy(dst, uv + y * mapped.RowPitch, row);
        }
        writer->endFrame();
        ++published;
        return true;
    }
};

VirtualCameraSink::VirtualCameraSink() : impl_(std::make_unique<Impl>()) {}
VirtualCameraSink::~VirtualCameraSink() = default;

Result<std::unique_ptr<VirtualCameraSink>> VirtualCameraSink::create(gpu::GpuDevice& device,
                                                                     const VirtualCameraSinkOptions& options) {
    std::unique_ptr<VirtualCameraSink> sink(new VirtualCameraSink());
    Impl& s = *sink->impl_;
    s.device = &device;
    auto converter = gpu::ColorConverter::create(device.device());
    if (!converter) return std::unexpected(converter.error());
    s.converter = std::move(*converter);
    auto writer = vcam::TransportWriter::create({.nameSuffix = options.nameSuffix});
    if (!writer) return std::unexpected(writer.error());
    s.writer = std::move(*writer);
    return sink;
}

Result<void> VirtualCameraSink::open(const OutputFormat& format) {
    impl_->format = format;
    impl_->open = true;
    return {};
}

void VirtualCameraSink::close() noexcept {
    impl_->open = false;
    impl_->targetValid = false;
    impl_->pending = {};
    impl_->generation = ~0u;
}

bool VirtualCameraSink::connected() const noexcept { return impl_->open && impl_->writer->consumerAlive(); }

VirtualCameraSinkStatus VirtualCameraSink::status() const {
    std::scoped_lock lock(impl_->statusMutex);
    return impl_->status;
}

void VirtualCameraSink::push(const gpu::GpuFrame& frame, const OutputFrameInfo& info) {
    Impl& s = *impl_;
    if (!s.open) return;
    s.writer->heartbeat();
    const vcam::ConsumerRequest req = s.writer->request();
    const bool streaming = req.streaming && s.writer->consumerAlive();
    {
        std::scoped_lock lock(s.statusMutex);
        s.status.streaming = streaming;
        s.status.request = req;
        s.status.counters = s.writer->counters();
        s.status.published = s.published;
        s.status.readbackBusy = s.busy;
    }
    if (!streaming) {
        s.pending = {};  // nothing is read back while nobody watches
        return;
    }
    if (req.generation != s.generation) {
        s.generation = req.generation;
        if (auto r = s.configure(req); !r) log::error("virtual camera: {}", r.error().message);
    }
    if (!s.targetValid || !frame.srv) return;

    ID3D11DeviceContext4& ctx = s.device->immediateContext();
    s.collect(ctx);

    // The consumer's rate: 30 fps takes every other 60 Hz frame.
    if (s.due != Timestamp{} && info.outputTime + s.period / 4 < s.due) return;
    s.due = (s.due == Timestamp{} || info.outputTime - s.due > s.period * 2) ? info.outputTime + s.period : s.due + s.period;
    if (s.pending[s.next]) {
        ++s.busy;  // the GPU is 3 frames behind: skip rather than stall
        return;
    }
    Target&      t = s.target;
    const Size2D size = t.size;
    ID3D11ShaderResourceView* src = frame.srv.Get();
    if (t.scaled) {
        s.converter->blit(ctx, src, frame.size, t.scaledRtv.Get(), size, gpu::ScaleMode::Fill);
        src = t.scaledSrv.Get();
    }
    if (t.format == tp::PixelFormat::NV12) {
        s.converter->rgbToNv12(ctx, src, t.rtv.Get(), t.rtvUV.Get(), size);
    } else {
        s.converter->blit(ctx, src, size, t.rtv.Get(), size, gpu::ScaleMode::Fill);
    }
    ctx.CopyResource(t.staging[s.next].Get(), t.texture.Get());
    s.pending[s.next] = true;
    s.next = (s.next + 1) % kStaging;
}

}  // namespace danji::output
