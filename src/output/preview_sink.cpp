#include <danji/output/preview_sink.h>

#include <danji/core/log.h>
#include <danji/gpu/color_converter.h>

#include <atomic>
#include <mutex>

using Microsoft::WRL::ComPtr;

namespace danji::output {

struct PreviewSink::Impl {
    gpu::GpuDevice*                       device = nullptr;
    std::unique_ptr<gpu::ColorConverter>  converter;
    Size2D                                size{};
    std::array<ComPtr<ID3D11Texture2D>, kPreviewSlotCount>        textures;
    std::array<ComPtr<ID3D11RenderTargetView>, kPreviewSlotCount> rtvs;
    ComPtr<ID3D11Fence>                   fence;
    PreviewSurfaceHandles                 handles;
    std::uint64_t                         fenceValue = 0;  // output thread only
    std::uint32_t                         next = 0;        // output thread only
    std::atomic<bool>                     enabled{true};
    std::atomic<bool>                     open{false};
    mutable std::mutex                    latestMutex;
    std::optional<PreviewSlot>            latest;

    ~Impl() {
        for (HANDLE h : handles.textures) {
            if (h != nullptr) ::CloseHandle(h);
        }
        if (handles.fence != nullptr) ::CloseHandle(handles.fence);
    }
};

PreviewSink::PreviewSink() : impl_(std::make_unique<Impl>()) {}
PreviewSink::~PreviewSink() = default;

Result<std::unique_ptr<PreviewSink>> PreviewSink::create(gpu::GpuDevice& device, Size2D size) {
    std::unique_ptr<PreviewSink> sink(new PreviewSink());
    Impl& s = *sink->impl_;
    s.device = &device;
    s.size = size;
    auto converter = gpu::ColorConverter::create(device.device());
    if (!converter) return std::unexpected(converter.error());
    s.converter = std::move(*converter);

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = size.width;
    desc.Height = size.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;  // docs/api/app.md: same family as Qt's RGBA8 (#22)
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    for (std::size_t i = 0; i < kPreviewSlotCount; ++i) {
        if (const HRESULT hr = device.device().CreateTexture2D(&desc, nullptr, &s.textures[i]); FAILED(hr)) {
            return makeHResultError(hr, "preview slot texture");
        }
        if (const HRESULT hr = device.device().CreateRenderTargetView(s.textures[i].Get(), nullptr, &s.rtvs[i]); FAILED(hr)) {
            return makeHResultError(hr, "preview slot RTV");
        }
        ComPtr<IDXGIResource1> resource;
        s.textures[i].As(&resource);
        if (const HRESULT hr = resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ, nullptr,
                                                            &s.handles.textures[i]);
            FAILED(hr)) {
            return makeHResultError(hr, "preview slot shared handle");
        }
    }
    if (const HRESULT hr = device.device().CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&s.fence)); FAILED(hr)) {
        return makeHResultError(hr, "preview fence");
    }
    if (const HRESULT hr = s.fence->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &s.handles.fence); FAILED(hr)) {
        return makeHResultError(hr, "preview fence shared handle");
    }
    s.handles.size = size;
    s.handles.generation = 1;
    return sink;
}

Result<void> PreviewSink::open(const OutputFormat&) {
    impl_->open = true;
    return {};
}

void PreviewSink::push(const gpu::GpuFrame& frame, const OutputFrameInfo& info) {
    Impl& s = *impl_;
    if (!s.open || !s.enabled || !frame.srv) return;
    auto& ctx = s.device->immediateContext();
    const std::uint32_t slot = s.next;
    s.next = (s.next + 1) % kPreviewSlotCount;
    s.converter->blit(ctx, frame.srv.Get(), frame.size, s.rtvs[slot].Get(), s.size, gpu::ScaleMode::Fit);
    const std::uint64_t value = ++s.fenceValue;
    ctx.Signal(s.fence.Get(), value);
    std::lock_guard lock(s.latestMutex);
    s.latest = PreviewSlot{slot, value, s.handles.generation, info};
}

void PreviewSink::close() noexcept { impl_->open = false; }

bool PreviewSink::connected() const noexcept { return impl_->open && impl_->enabled; }

void PreviewSink::setEnabled(bool enabled) noexcept { impl_->enabled = enabled; }

PreviewSurfaceHandles PreviewSink::surface() const noexcept { return impl_->handles; }

std::optional<PreviewSlot> PreviewSink::latest() const {
    std::lock_guard lock(impl_->latestMutex);
    return impl_->latest;
}

}  // namespace danji::output
