// Danji Cam — GPU Heart Particle Effect (FR-11, ADR-0003).
#pragma once

#include <danji/vfx/effect.h>

#include <wrl/client.h>

#include <cstdint>
#include <string_view>
#include <vector>

namespace danji::vfx {

// Anime-inspired GPU particle system rendering glowing SDF hearts into an
// RGBA16F premultiplied-alpha render target. Zero CPU readbacks; zero GPU
// resource allocations during render().
class HeartParticleEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.heart_particles";
    static constexpr std::uint32_t    kMaxParticlesHigh   = 512;
    static constexpr std::uint32_t    kMaxParticlesMedium = 192;
    static constexpr std::uint32_t    kMaxParticlesLow    = 64;

    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       computeShader_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        vertexShader_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         pixelShader_;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              simParamsCb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              particleBuffer_;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> particleUav_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  particleSrv_;
    Microsoft::WRL::ComPtr<ID3D11BlendState>          blendState_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>     rasterState_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>   depthState_;

    Size2D        outputSize_{};
    float         elapsedSeconds_        = 0.f;
    std::uint64_t lastTriggerGeneration_ = 0;
    bool          needsReset_            = true;
    bool          prepared_              = false;
};

}  // namespace danji::vfx
