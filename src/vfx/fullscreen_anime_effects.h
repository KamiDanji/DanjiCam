// Danji Cam — Fullscreen-pass anime GPU effects (NeonAura, Speedlines, SoftBloom).
#pragma once

#include <danji/vfx/effect.h>

#include <wrl/client.h>

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace danji::vfx {

// Shared RAII D3D11 state for fullscreen-triangle post/overlay passes.
struct FullscreenPassState {
    Microsoft::WRL::ComPtr<ID3D11VertexShader>      vs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>       ps;
    Microsoft::WRL::ComPtr<ID3D11Buffer>            cb;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>      linearClamp;
    Microsoft::WRL::ComPtr<ID3D11BlendState>        blend;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   raster;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth;
    Size2D                                          outputSize{};
    float                                           elapsedSeconds = 0.f;
    bool                                            prepared       = false;

    Result<void> prepare(ID3D11Device5& device, Size2D size,
                         std::span<const std::uint8_t> vsBytecode,
                         std::span<const std::uint8_t> psBytecode, UINT cbByteWidth);
    void draw(const EffectRenderContext& ctx, const void* cbData, std::size_t cbSize,
              ID3D11ShaderResourceView* psSrv0) const;
    void release() noexcept;
};

class NeonAuraEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.neon_aura";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class SpeedlinesEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.speedlines";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class SoftBloomEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.soft_bloom";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class CustomSpriteEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.custom_sprite";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class AnimeBlushEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.anime_blush";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class AnimeRainEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.anime_rain";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class ChromaticGlitchEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.chromatic_glitch";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class MagicCircleEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.magic_circle";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class AnimeSweatdropEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.anime_sweatdrop";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class AnimeAngerVeinEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.anime_anger_vein";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class AnimeHaloEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.anime_halo";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class CatEarsEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.cat_ears";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

class CyberVisorEffect final : public IEffect {
public:
    static constexpr std::string_view kTypeId = "danji.cyber_visor";
    [[nodiscard]] static EffectDescriptor descriptor();

    [[nodiscard]] std::string_view       typeId() const noexcept override { return kTypeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override;

    Result<void> prepare(ID3D11Device5& device, Size2D outputSize) override;
    Result<void> resize(ID3D11Device5& device, Size2D outputSize) override;
    void         reset() noexcept override;
    void         render(const EffectRenderContext& ctx) override;
    void         release() noexcept override;

private:
    FullscreenPassState pass_;
};

}  // namespace danji::vfx
