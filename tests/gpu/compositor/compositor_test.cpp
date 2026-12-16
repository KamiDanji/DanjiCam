// Compositor on WARP (M3.1): blending, opacity, layer order, skipped layers,
// triggers, and the camera frame passed through when nothing is drawn.
#include <danji/compositor/compositor.h>

#include <danji/gpu/texture_pool.h>

#include <gtest/gtest.h>

#include <DirectXPackedVector.h>

#include <array>
#include <memory>

using Microsoft::WRL::ComPtr;

namespace danji::compositor {
namespace {

constexpr Size2D kSize{64, 36};
using Color = std::array<float, 4>;

// Clears its layer to a fixed premultiplied color and records what it saw.
struct Seen {
    int           renders = 0;
    std::uint64_t triggerGeneration = 0;
    bool          hadSceneBelow = false;
    int           prepares = 0;
};

class SolidEffect final : public vfx::IEffect {
public:
    SolidEffect(Color color, std::shared_ptr<Seen> seen) : color_(color), seen_(std::move(seen)) {}
    std::string_view typeId() const noexcept override { return "test.solid"; }
    std::vector<vfx::ParamSpec> parameters() const override { return {}; }
    Result<void> prepare(ID3D11Device5&, Size2D) override {
        ++seen_->prepares;
        return {};
    }
    void render(const vfx::EffectRenderContext& ctx) override {
        ctx.context->ClearRenderTargetView(ctx.target, color_.data());
        ++seen_->renders;
        seen_->triggerGeneration = ctx.triggerGeneration;
        seen_->hadSceneBelow = ctx.sceneBelow != nullptr;
    }
    void release() noexcept override {}

private:
    Color                 color_;
    std::shared_ptr<Seen> seen_;
};

class CompositorTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto created = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp, .debugLayer = false,
                                               .videoSupport = false});
        ASSERT_TRUE(created.has_value()) << created.error().message;
        device_ = std::move(*created);
        add("test.red", {0.5f, 0.f, 0.f, 0.5f}, red_);
        add("test.blue", {0.f, 0.f, 0.5f, 0.5f}, blue_);
        auto c = createCompositor(*device_, registry_, {.outputSize = kSize});
        ASSERT_TRUE(c.has_value()) << c.error().message;
        compositor_ = std::move(*c);
        ASSERT_HRESULT_SUCCEEDED(device_->device().CreateDeferredContext3(0, &deferred_));
        pool_ = std::make_unique<gpu::TexturePool>(device_->device(), 3);
        auto cam = pool_->acquire({kSize, gpu::PixelFormat::RGBA16F}, FrameId{7}, Clock::now());
        ASSERT_TRUE(cam.has_value());
        const float grey[4] = {0.2f, 0.2f, 0.2f, 1.f};
        device_->immediateContext().ClearRenderTargetView((*cam)->rtv.Get(), grey);
        camera_ = std::move(*cam);
    }

    void add(const char* type, Color color, std::shared_ptr<Seen>& seen) {
        seen = std::make_shared<Seen>();
        ASSERT_TRUE(registry_
                        .registerEffect({.typeId = type, .displayName = type},
                                        [color, seen] { return std::make_unique<SolidEffect>(color, seen); })
                        .has_value());
    }

    static vfx::Layer layer(std::string id, std::string type, vfx::BlendMode blend = vfx::BlendMode::Normal,
                            float opacity = 1.f) {
        vfx::Layer l;
        l.id = std::move(id);
        l.effectType = std::move(type);
        l.blend = blend;
        l.opacity = opacity;
        return l;
    }

    // Prepares the stack (as the control thread does), composes one frame and
    // runs its commands as the output thread does.
    gpu::GpuFramePtr compose(const vfx::LayerStack& stack, bool prepare = true) {
        if (prepare) compositor_->prepareLayers(stack);
        auto snapshot = std::make_shared<const vfx::LayerStack>(stack);
        CompositorInput in;
        in.camera = camera_;
        in.layers = snapshot;
        in.outputTime = Clock::now();
        in.context = deferred_.Get();
        auto out = compositor_->compose(in);
        EXPECT_TRUE(out.has_value()) << out.error().message;
        ComPtr<ID3D11CommandList> commands;
        EXPECT_HRESULT_SUCCEEDED(deferred_->FinishCommandList(FALSE, &commands));
        device_->immediateContext().ExecuteCommandList(commands.Get(), FALSE);
        return out ? *out : nullptr;
    }

    Color pixel(const gpu::GpuFrame& frame) { return pixelAt(frame, kSize.width / 2); }
    Color pixelAt(const gpu::GpuFrame& frame, std::uint32_t x) {
        D3D11_TEXTURE2D_DESC desc{};
        frame.texture->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> staging;
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateTexture2D(&desc, nullptr, &staging));
        auto& ctx = device_->immediateContext();
        ctx.CopyResource(staging.Get(), frame.texture.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        EXPECT_HRESULT_SUCCEEDED(ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m));
        const auto* h = static_cast<const DirectX::PackedVector::HALF*>(m.pData) + (kSize.height / 2) * (m.RowPitch / 2) + x * 4;
        Color c{};
        for (int i = 0; i < 4; ++i) c[i] = DirectX::PackedVector::XMConvertHalfToFloat(h[i]);
        ctx.Unmap(staging.Get(), 0);
        return c;
    }

    static void expectColor(const Color& c, float r, float g, float b) {
        EXPECT_NEAR(c[0], r, 0.005f);
        EXPECT_NEAR(c[1], g, 0.005f);
        EXPECT_NEAR(c[2], b, 0.005f);
        EXPECT_NEAR(c[3], 1.f, 0.005f);
    }

    std::unique_ptr<gpu::GpuDevice>   device_;
    vfx::EffectRegistry               registry_;
    std::shared_ptr<Seen>             red_, blue_;
    std::unique_ptr<Compositor>       compositor_;
    ComPtr<ID3D11DeviceContext3>      deferred_;
    std::unique_ptr<gpu::TexturePool> pool_;
    gpu::GpuFramePtr                  camera_;
};

TEST_F(CompositorTest, WithoutLayersTheCameraFrameIsPassedThrough) {
    EXPECT_EQ(compose({}), camera_);
    vfx::LayerStack disabled{{layer("a", "test.red")}};
    disabled.layers[0].enabled = false;
    EXPECT_EQ(compose(disabled), camera_);
    EXPECT_EQ(red_->renders, 0);
}

TEST_F(CompositorTest, NormalBlendIsSourceOverPremultiplied) {
    auto out = compose({{layer("a", "test.red")}});
    ASSERT_NE(out, nullptr);
    EXPECT_NE(out, camera_);
    EXPECT_EQ(out->id, camera_->id);
    expectColor(pixel(*out), 0.2f * 0.5f + 0.5f, 0.1f, 0.1f);
    EXPECT_TRUE(red_->hadSceneBelow);
}

TEST_F(CompositorTest, AddBlendAndOpacity) {
    expectColor(pixel(*compose({{layer("a", "test.red", vfx::BlendMode::Add)}})), 0.7f, 0.2f, 0.2f);
    // Opacity scales the premultiplied layer: (0.25, 0, 0, 0.25) over grey.
    expectColor(pixel(*compose({{layer("a", "test.red", vfx::BlendMode::Normal, 0.5f)}})), 0.4f, 0.15f, 0.15f);
}

TEST_F(CompositorTest, LayersBlendBottomToTop) {
    auto out = compose({{layer("a", "test.red"), layer("b", "test.blue")}});
    ASSERT_NE(out, nullptr);
    expectColor(pixel(*out), 0.3f, 0.05f, 0.55f);  // red over grey, then blue over that
    auto three = compose({{layer("a", "test.red"), layer("b", "test.blue"), layer("c", "test.red")}});
    expectColor(pixel(*three), 0.65f, 0.025f, 0.275f);
}

TEST_F(CompositorTest, UnpreparedAndUnknownLayersAreSkipped) {
    EXPECT_EQ(compose({{layer("a", "test.red")}}, /*prepare=*/false), camera_);
    EXPECT_EQ(red_->prepares, 0);
    EXPECT_EQ(compose({{layer("x", "test.missing")}}), camera_);
    // Prepared later: adopted on the next snapshot that differs.
    auto out = compose({{layer("a", "test.red"), layer("x", "test.missing")}});
    EXPECT_NE(out, camera_);
    EXPECT_EQ(red_->renders, 1);
}

TEST_F(CompositorTest, TriggersReachTheLayersEffect) {
    vfx::LayerStack stack{{layer("a", "test.red")}};
    compositor_->prepareLayers(stack);
    auto snapshot = std::make_shared<const vfx::LayerStack>(stack);
    auto run = [&] {
        CompositorInput in{camera_, nullptr, snapshot, Clock::now(), deferred_.Get(), nullptr};
        ASSERT_TRUE(compositor_->compose(in).has_value());
        ComPtr<ID3D11CommandList> commands;
        ASSERT_HRESULT_SUCCEEDED(deferred_->FinishCommandList(FALSE, &commands));
    };
    run();
    EXPECT_EQ(red_->triggerGeneration, 0U);
    compositor_->trigger("a");
    compositor_->trigger("nobody");  // ignored
    run();
    EXPECT_EQ(red_->triggerGeneration, 1U);
    run();
    EXPECT_EQ(red_->triggerGeneration, 1U);
}

TEST_F(CompositorTest, EffectsKeepTheirInstanceAcrossSnapshots) {
    compose({{layer("a", "test.red")}});
    auto edited = layer("a", "test.red", vfx::BlendMode::Add);
    compose({{edited}});
    EXPECT_EQ(red_->renders, 2);
    EXPECT_EQ(red_->prepares, 1);  // the same instance: an edit does not recreate the effect
}

}  // namespace
}  // namespace danji::compositor

namespace danji::compositor {
namespace {

// Every built-in effect (Antigravity's library) composes through the compositor
// on WARP, in one stack, for a few frames with triggers, without errors.
TEST(CompositorBuiltinsTest, EveryBuiltinEffectComposes) {
    auto device = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp, .debugLayer = false,
                                          .videoSupport = false});
    ASSERT_TRUE(device.has_value());
    vfx::EffectRegistry registry;
    vfx::registerBuiltinEffects(registry);
    constexpr Size2D size{320, 180};
    auto compositor = createCompositor(**device, registry, {.outputSize = size});
    ASSERT_TRUE(compositor.has_value()) << compositor.error().message;
    vfx::LayerStack stack;
    for (const auto& d : registry.descriptors()) {
        vfx::Layer l;
        l.id = d.typeId;
        l.effectType = d.typeId;
        l.blend = d.defaultBlend;
        l.anchor = d.defaultAnchor;
        for (const auto& p : d.parameters) l.params[p.id] = p.defaultValue;
        stack.layers.push_back(std::move(l));
    }
    ASSERT_FALSE(stack.layers.empty());
    (*compositor)->prepareLayers(stack);
    auto snapshot = std::make_shared<const vfx::LayerStack>(stack);

    gpu::TexturePool pool((*device)->device(), 1);
    auto cam = pool.acquire({size, gpu::PixelFormat::RGBA16F}, FrameId{1}, Clock::now());
    ASSERT_TRUE(cam.has_value());
    const float grey[4] = {0.2f, 0.2f, 0.2f, 1.f};
    (*device)->immediateContext().ClearRenderTargetView((*cam)->rtv.Get(), grey);
    gpu::GpuFramePtr camera = std::move(*cam);
    ComPtr<ID3D11DeviceContext3> deferred;
    ASSERT_HRESULT_SUCCEEDED((*device)->device().CreateDeferredContext3(0, &deferred));
    auto t = Clock::now();
    for (int i = 0; i < 4; ++i) {
        if (i == 1) {
            for (const auto& l : stack.layers) (*compositor)->trigger(l.id);
        }
        t += std::chrono::milliseconds(16);
        auto out = (*compositor)->compose({camera, nullptr, snapshot, t, deferred.Get(), nullptr});
        ASSERT_TRUE(out.has_value()) << out.error().message;
        EXPECT_NE(*out, camera) << "no built-in effect was drawn";
        ComPtr<ID3D11CommandList> commands;
        ASSERT_HRESULT_SUCCEEDED(deferred->FinishCommandList(FALSE, &commands));
        (*device)->immediateContext().ExecuteCommandList(commands.Get(), FALSE);
    }
}

}  // namespace
}  // namespace danji::compositor

namespace danji::compositor {
namespace {

// Disappearance (M3.4): a plate taken from a grey "empty room", then a bright
// "user" camera frame; the base dissolves from the camera to the plate.
class DisappearanceTest : public CompositorTest {
protected:
    void SetUp() override {
        CompositorTest::SetUp();
        auto c = createCompositor(*device_, registry_, {.outputSize = kSize, .transition = std::chrono::milliseconds(100)});
        ASSERT_TRUE(c.has_value());
        compositor_ = std::move(*c);
        auto live = pool_->acquire({kSize, gpu::PixelFormat::RGBA16F}, FrameId{8}, Clock::now());
        ASSERT_TRUE(live.has_value());
        const float bright[4] = {0.8f, 0.8f, 0.8f, 1.f};
        device_->immediateContext().ClearRenderTargetView((*live)->rtv.Get(), bright);
        user_ = std::move(*live);
    }

    // One compose at `t` with `camera`, executed; returns the frame.
    gpu::GpuFramePtr at(std::chrono::milliseconds t, const gpu::GpuFramePtr& camera,
                        std::shared_ptr<const tracking::TrackingResult> tracking = nullptr) {
        CompositorInput in{camera, std::move(tracking), std::make_shared<const vfx::LayerStack>(), start_ + t,
                           deferred_.Get(), nullptr};
        auto out = compositor_->compose(in);
        EXPECT_TRUE(out.has_value());
        ComPtr<ID3D11CommandList> commands;
        EXPECT_HRESULT_SUCCEEDED(deferred_->FinishCommandList(FALSE, &commands));
        device_->immediateContext().ExecuteCommandList(commands.Get(), FALSE);
        return out ? *out : nullptr;
    }

    void capturePlate() {
        compositor_->captureBackgroundPlate();
        at(std::chrono::milliseconds(0), camera_);  // the grey room
        ASSERT_TRUE(compositor_->hasBackgroundPlate());
    }

    // A 256x256 matte: the person on the left half.
    std::shared_ptr<const tracking::TrackingResult> leftHalfMatte() {
        std::vector<std::uint8_t> texels(256 * 256);
        for (int y = 0; y < 256; ++y) {
            for (int x = 0; x < 256; ++x) texels[y * 256 + x] = x < 128 ? 255 : 0;
        }
        D3D11_TEXTURE2D_DESC d{256, 256, 1, 1, DXGI_FORMAT_R8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE,
                               D3D11_BIND_SHADER_RESOURCE, 0, 0};
        const D3D11_SUBRESOURCE_DATA init{texels.data(), 256, 0};
        auto frame = std::make_shared<gpu::GpuFrame>();
        frame->size = {256, 256};
        frame->format = gpu::PixelFormat::R8;
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateTexture2D(&d, &init, &frame->texture));
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateShaderResourceView(frame->texture.Get(), nullptr, &frame->srv));
        auto result = std::make_shared<tracking::TrackingResult>();
        result->segmentation = std::move(frame);
        return result;
    }

    Timestamp        start_ = Clock::now();
    gpu::GpuFramePtr user_;
};

TEST_F(DisappearanceTest, WithoutAPlateDisappearIsIgnored) {
    compositor_->requestDisappear();
    EXPECT_EQ(at(std::chrono::milliseconds(0), user_), user_);
    EXPECT_EQ(compositor_->presence(), PresenceState::Visible);
    EXPECT_FALSE(compositor_->hasBackgroundPlate());
}

TEST_F(DisappearanceTest, ARequestFromBeforeThePlateIsNotReplayed) {
    compositor_->requestDisappear();  // no plate: dropped
    capturePlate();
    at(std::chrono::milliseconds(200), user_);
    EXPECT_EQ(compositor_->presence(), PresenceState::Visible);
}

TEST_F(DisappearanceTest, DissolvesToThePlateAndBack) {
    capturePlate();
    EXPECT_EQ(at(std::chrono::milliseconds(16), user_), user_);  // a plate alone changes nothing
    compositor_->requestDisappear();
    auto half = at(std::chrono::milliseconds(66), user_);  // 50 ms of a 100 ms dissolve
    EXPECT_EQ(compositor_->presence(), PresenceState::Disappearing);
    expectColor(pixel(*half), 0.5f, 0.5f, 0.5f);
    auto gone = at(std::chrono::milliseconds(166), user_);
    EXPECT_EQ(compositor_->presence(), PresenceState::Disappeared);
    expectColor(pixel(*gone), 0.2f, 0.2f, 0.2f);  // no matte: the whole frame is the room
    // Persistent: it stays gone until a reappear request.
    expectColor(pixel(*at(std::chrono::milliseconds(1000), user_)), 0.2f, 0.2f, 0.2f);
    EXPECT_EQ(compositor_->presence(), PresenceState::Disappeared);
    compositor_->requestReappear();
    at(std::chrono::milliseconds(1050), user_);
    EXPECT_EQ(compositor_->presence(), PresenceState::Reappearing);
    EXPECT_EQ(at(std::chrono::milliseconds(1150), user_), user_);
    EXPECT_EQ(compositor_->presence(), PresenceState::Visible);
}

TEST_F(DisappearanceTest, OnlyThePersonIsReplacedWhereTheMatteSaysSo) {
    capturePlate();
    compositor_->requestDisappear();
    auto matte = leftHalfMatte();
    at(std::chrono::milliseconds(16), user_, matte);
    auto gone = at(std::chrono::milliseconds(200), user_, matte);
    ASSERT_EQ(compositor_->presence(), PresenceState::Disappeared);
    const Color left = pixelAt(*gone, 4);
    const Color right = pixelAt(*gone, kSize.width - 4);
    EXPECT_NEAR(left[0], 0.2f, 0.01f);   // the person: the room shows through
    EXPECT_NEAR(right[0], 0.8f, 0.01f);  // the background: the live camera
}

TEST_F(DisappearanceTest, ClearingThePlateBringsTheUserBackAtOnce) {
    capturePlate();
    compositor_->requestDisappear();
    at(std::chrono::milliseconds(200), user_);
    ASSERT_EQ(compositor_->presence(), PresenceState::Disappeared);
    compositor_->clearBackgroundPlate();
    EXPECT_EQ(at(std::chrono::milliseconds(216), user_), user_);
    EXPECT_EQ(compositor_->presence(), PresenceState::Visible);
    EXPECT_FALSE(compositor_->hasBackgroundPlate());
}

TEST_F(DisappearanceTest, LayersDrawOnTopOfTheFill) {
    capturePlate();
    compositor_->requestDisappear();
    vfx::LayerStack stack{{layer("a", "test.red")}};
    compositor_->prepareLayers(stack);
    CompositorInput in{user_, nullptr, std::make_shared<const vfx::LayerStack>(stack), start_ + std::chrono::milliseconds(300),
                       deferred_.Get(), nullptr};
    auto out = compositor_->compose(in);
    ASSERT_TRUE(out.has_value());
    ComPtr<ID3D11CommandList> commands;
    ASSERT_HRESULT_SUCCEEDED(deferred_->FinishCommandList(FALSE, &commands));
    device_->immediateContext().ExecuteCommandList(commands.Get(), FALSE);
    expectColor(pixel(**out), 0.2f * 0.5f + 0.5f, 0.1f, 0.1f);  // red over the room, not over the user
}

}  // namespace
}  // namespace danji::compositor
