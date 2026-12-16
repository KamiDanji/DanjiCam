// The compositor (M3.1, ARCHITECTURE §4.7, §5): camera -> layers bottom to top ->
// the Processed frame, recorded into the compose thread's deferred context.
// One effect instance per layer id. Effects are prepared by prepareLayers() off the
// compose thread and adopted by compose(); nothing is created per frame.
// Disappearance arrives in M3.4.
#include <danji/compositor/compositor.h>

#include <danji/core/log.h>
#include <danji/gpu/texture_pool.h>

#include "blend_PSBlend.h"
#include "blend_VSFullscreen.h"

#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace danji::compositor {
namespace {

using Microsoft::WRL::ComPtr;

constexpr std::size_t kFramePool = 6;  // Processed frames: composing, pending, emitted, held by sinks
constexpr Duration    kMaxDelta = std::chrono::milliseconds(100);

struct BlendConstants {
    float         opacity = 1.f;
    std::uint32_t mode = 0;
    float         pad[2] = {};
};

struct LayerState {
    std::string                  id;
    std::string                  effectType;
    std::unique_ptr<vfx::IEffect> effect;     // null: unknown type or prepare failed (logged once)
    std::uint64_t                triggerGeneration = 0;
    std::optional<Timestamp>     triggeredAt;
};

class CompositorImpl final : public Compositor {
public:
    CompositorImpl(gpu::GpuDevice& device, const vfx::EffectRegistry& registry, const CompositorOptions& options)
        : device_(device), registry_(registry), size_(options.outputSize), pool_(device.device(), kFramePool) {}

    ~CompositorImpl() override {
        for (auto& l : layers_) {
            if (l.effect) l.effect->release();
        }
        for (auto& l : ready_) {
            if (l.effect) l.effect->release();
        }
    }

    void prepareLayers(const vfx::LayerStack& stack) override {
        std::vector<LayerState> dropped;
        {
            std::lock_guard lock(effectsMutex_);
            // Prepared but not adopted, and not in the new stack: no longer needed.
            std::erase_if(ready_, [&](LayerState& s) {
                const bool wanted = std::ranges::any_of(stack.layers, [&](const vfx::Layer& l) { return matches(s, l); });
                if (!wanted) dropped.push_back(std::move(s));
                return !wanted;
            });
        }
        for (auto& d : dropped) d.effect->release();
        for (const vfx::Layer& layer : stack.layers) {
            {
                std::lock_guard lock(effectsMutex_);
                const auto has = [&](const LayerState& s) { return matches(s, layer); };
                if (std::ranges::any_of(live_, [&](const auto& k) { return k.first == layer.id && k.second == layer.effectType; }) ||
                    std::ranges::any_of(ready_, has)) {
                    continue;
                }
            }
            LayerState state{layer.id, layer.effectType, registry_.create(layer.effectType), 0, std::nullopt};
            if (!state.effect) {
                log::warn("compositor: layer '{}': unknown effect '{}'", layer.id, layer.effectType);
                continue;
            }
            if (auto r = state.effect->prepare(device_.device(), size_); !r) {
                log::error("compositor: layer '{}' ({}) failed to prepare: {}", layer.id, layer.effectType, r.error().message);
                continue;
            }
            log::info("compositor: layer '{}' ({}) ready", layer.id, layer.effectType);
            std::lock_guard lock(effectsMutex_);
            ready_.push_back(std::move(state));
        }
    }

    Result<void> init() {
        ID3D11Device5& dev = device_.device();
        auto check = [](HRESULT hr, const char* what) -> Result<void> {
            if (FAILED(hr)) return makeHResultError(hr, what);
            return {};
        };
        if (auto r = check(dev.CreateVertexShader(kVSFullscreen, sizeof(kVSFullscreen), nullptr, &vs_), "compositor VS"); !r) return r;
        if (auto r = check(dev.CreatePixelShader(kPSBlend, sizeof(kPSBlend), nullptr, &ps_), "compositor PS"); !r) return r;
        const D3D11_BUFFER_DESC cb{sizeof(BlendConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER,
                                   D3D11_CPU_ACCESS_WRITE, 0, 0};
        if (auto r = check(dev.CreateBuffer(&cb, nullptr, &constants_), "compositor constants"); !r) return r;
        for (auto* t : {&scratch_, &layer_}) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = size_.width;
            d.Height = size_.height;
            d.MipLevels = d.ArraySize = 1;
            d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.SampleDesc.Count = 1;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            if (auto r = check(dev.CreateTexture2D(&d, nullptr, &t->texture), "compositor texture"); !r) return r;
            if (auto r = check(dev.CreateShaderResourceView(t->texture.Get(), nullptr, &t->srv), "compositor SRV"); !r) return r;
            if (auto r = check(dev.CreateRenderTargetView(t->texture.Get(), nullptr, &t->rtv), "compositor RTV"); !r) return r;
        }
        return {};
    }

    Result<gpu::GpuFramePtr> compose(const CompositorInput& in) override {
        if (!in.camera || in.context == nullptr) return makeError(ErrorCode::InvalidArgument, "compose needs a camera frame and a context");
        if (in.camera->size != size_ || !in.camera->srv) {
            return makeError(ErrorCode::InvalidArgument, "camera frame is not at the output size");
        }
        if (in.layers != layersSeen_) {
            reconcile(in.layers);
            layersSeen_ = in.layers;
        }
        applyTriggers(in.outputTime);
        const Duration delta =
            lastTime_ == Timestamp{} ? Duration::zero() : std::clamp(in.outputTime - lastTime_, Duration::zero(), kMaxDelta);
        lastTime_ = in.outputTime;
        ++frameIndex_;

        // Enabled layers with a working effect, in order (indexes into the snapshot and layers_).
        std::size_t active = 0;
        if (in.layers) {
            for (std::size_t i = 0; i < in.layers->layers.size(); ++i) {
                if (isActive(in.layers->layers[i], i)) ++active;
            }
        }
        if (active == 0) return in.camera;  // nothing to draw: Processed is the camera frame

        auto out = pool_.acquire({size_, gpu::PixelFormat::RGBA16F}, in.camera->id, in.camera->captureTime);
        if (!out) return std::unexpected(out.error());
        ID3D11DeviceContext3& ctx = *in.context;
        // Ping-pong so that the last blend lands in the pooled frame.
        Target outTarget{(*out)->texture, (*out)->srv, (*out)->rtv};
        Target* cur = (active % 2 == 0) ? &outTarget : &scratch_;
        Target* other = (cur == &outTarget) ? &scratch_ : &outTarget;
        ctx.CopyResource(cur->texture.Get(), in.camera->texture.Get());

        ID3D11ShaderResourceView* matte =
            (in.tracking && in.tracking->segmentation) ? in.tracking->segmentation->srv.Get() : nullptr;
        for (std::size_t i = 0; i < in.layers->layers.size(); ++i) {
            const vfx::Layer& layer = in.layers->layers[i];
            if (!isActive(layer, i)) continue;
            LayerState& state = layers_[i];
            static constexpr float kClear[4] = {0, 0, 0, 0};
            ctx.ClearRenderTargetView(layer_.rtv.Get(), kClear);
            vfx::EffectRenderContext rc;
            rc.context = &ctx;
            rc.camera = in.camera.get();
            rc.cameraSrv = in.camera->srv.Get();
            rc.sceneBelow = cur->srv.Get();
            rc.target = layer_.rtv.Get();
            rc.targetSize = size_;
            rc.tracking = in.tracking.get();
            rc.segmentationSrv = matte;
            rc.assets = in.assets;
            rc.outputTime = in.outputTime;
            rc.deltaTime = delta;
            rc.frameIndex = frameIndex_;
            rc.triggerGeneration = state.triggerGeneration;
            if (state.triggeredAt) rc.timeSinceTrigger = in.outputTime - *state.triggeredAt;
            rc.anchor = layer.anchor;
            rc.params = &layer.params;
            unbind(ctx);
            ctx.OMSetRenderTargets(1, layer_.rtv.GetAddressOf(), nullptr);
            state.effect->render(rc);
            blend(ctx, *cur, layer_, *other, std::clamp(layer.opacity, 0.f, 1.f), layer.blend);
            std::swap(cur, other);
        }
        unbind(ctx);
        return gpu::GpuFramePtr(std::move(*out));
    }

    void trigger(std::string_view layerId) override {
        std::lock_guard lock(triggerMutex_);
        pendingTriggers_.emplace_back(layerId);
    }

    void requestDisappear() noexcept override {}
    void requestReappear() noexcept override {}
    [[nodiscard]] PresenceState presence() const noexcept override { return PresenceState::Visible; }
    Result<void> captureBackgroundPlate(const gpu::GpuFramePtr&) override {
        return makeError(ErrorCode::Unsupported, "disappearance arrives in M3.4");
    }
    void clearBackgroundPlate() override {}

private:
    struct Target {
        ComPtr<ID3D11Texture2D>          texture;
        ComPtr<ID3D11ShaderResourceView> srv;
        ComPtr<ID3D11RenderTargetView>   rtv;
    };

    [[nodiscard]] bool isActive(const vfx::Layer& layer, std::size_t i) const {
        return layer.enabled && layer.opacity > 0.f && i < layers_.size() && layers_[i].effect;
    }

    static bool matches(const LayerState& s, const vfx::Layer& l) {
        return s.effect && s.id == l.id && s.effectType == l.effectType;
    }

    // Matches effect instances to the new snapshot: kept when the layer id and type
    // match (particles keep their state), else adopted from prepareLayers(); a
    // layer with neither is skipped. Runs only when the snapshot changes.
    void reconcile(const std::shared_ptr<const vfx::LayerStack>& stack) {
        std::vector<LayerState> next;
        std::lock_guard lock(effectsMutex_);
        if (stack) next.reserve(stack->layers.size());
        for (const vfx::Layer& layer : stack ? stack->layers : std::vector<vfx::Layer>{}) {
            const auto has = [&](const LayerState& s) { return matches(s, layer); };
            if (auto it = std::ranges::find_if(layers_, has); it != layers_.end()) {
                next.push_back(std::move(*it));
            } else if (auto r = std::ranges::find_if(ready_, has); r != ready_.end()) {
                next.push_back(std::move(*r));
                ready_.erase(r);
            } else {
                next.push_back(LayerState{layer.id, layer.effectType, nullptr, 0, std::nullopt});
            }
        }
        for (auto& old : layers_) {
            if (old.effect) old.effect->release();
        }
        layers_ = std::move(next);
        live_.clear();
        for (const auto& s : layers_) {
            if (s.effect) live_.emplace_back(s.id, s.effectType);
        }
    }

    void applyTriggers(Timestamp now) {
        std::lock_guard lock(triggerMutex_);
        for (const std::string& id : pendingTriggers_) {
            auto it = std::ranges::find(layers_, id, &LayerState::id);
            if (it == layers_.end()) {
                log::warn("compositor: trigger for unknown layer '{}'", id);
                continue;
            }
            ++it->triggerGeneration;
            it->triggeredAt = now;
            if (it->effect) it->effect->reset();
        }
        pendingTriggers_.clear();
    }

    void blend(ID3D11DeviceContext3& ctx, const Target& below, const Target& layer, const Target& dst, float opacity,
               vfx::BlendMode mode) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx.Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            *static_cast<BlendConstants*>(m.pData) = {opacity, static_cast<std::uint32_t>(mode), {}};
            ctx.Unmap(constants_.Get(), 0);
        }
        unbind(ctx);
        const D3D11_VIEWPORT vp{0, 0, static_cast<float>(size_.width), static_cast<float>(size_.height), 0, 1};
        ctx.RSSetViewports(1, &vp);
        ctx.RSSetState(nullptr);
        ctx.OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        ctx.OMSetDepthStencilState(nullptr, 0);
        ctx.OMSetRenderTargets(1, dst.rtv.GetAddressOf(), nullptr);
        ctx.IASetInputLayout(nullptr);
        ctx.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx.VSSetShader(vs_.Get(), nullptr, 0);
        ctx.GSSetShader(nullptr, nullptr, 0);
        ctx.HSSetShader(nullptr, nullptr, 0);
        ctx.DSSetShader(nullptr, nullptr, 0);
        ctx.PSSetShader(ps_.Get(), nullptr, 0);
        ID3D11ShaderResourceView* srvs[] = {below.srv.Get(), layer.srv.Get()};
        ctx.PSSetShaderResources(0, 2, srvs);
        ctx.PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
        ctx.Draw(3, 0);
    }

    // Unbinds render targets and pixel/compute resources so a texture can switch
    // between being read and written without hazards.
    static void unbind(ID3D11DeviceContext3& ctx) {
        ID3D11ShaderResourceView* none[8] = {};
        ctx.PSSetShaderResources(0, 8, none);
        ctx.VSSetShaderResources(0, 8, none);
        ctx.CSSetShaderResources(0, 8, none);
        ID3D11UnorderedAccessView* noUav[8] = {};
        ctx.CSSetUnorderedAccessViews(0, 8, noUav, nullptr);
        ctx.OMSetRenderTargets(0, nullptr, nullptr);
    }

    gpu::GpuDevice&                        device_;
    const vfx::EffectRegistry&             registry_;
    Size2D                                 size_;
    gpu::TexturePool                       pool_;
    ComPtr<ID3D11VertexShader>             vs_;
    ComPtr<ID3D11PixelShader>              ps_;
    ComPtr<ID3D11Buffer>                   constants_;
    Target                                 scratch_, layer_;
    std::vector<LayerState>                layers_;  // compose thread; parallel to layersSeen_->layers
    std::mutex                             effectsMutex_;
    std::vector<LayerState>                ready_;   // prepared, not yet adopted
    std::vector<std::pair<std::string, std::string>> live_;  // (id, type) of layers_ with an effect
    std::shared_ptr<const vfx::LayerStack> layersSeen_;
    Timestamp                              lastTime_{};
    std::uint64_t                          frameIndex_ = 0;
    std::mutex                             triggerMutex_;
    std::vector<std::string>               pendingTriggers_;
};

}  // namespace

Result<std::unique_ptr<Compositor>> createCompositor(gpu::GpuDevice& device, const vfx::EffectRegistry& registry,
                                                     const CompositorOptions& options) {
    if (options.outputSize.width == 0 || options.outputSize.height == 0) {
        return makeError(ErrorCode::InvalidArgument, "compositor needs an output size");
    }
    auto c = std::make_unique<CompositorImpl>(device, registry, options);
    if (auto r = c->init(); !r) return std::unexpected(r.error());
    return std::unique_ptr<Compositor>(std::move(c));
}

}  // namespace danji::compositor
