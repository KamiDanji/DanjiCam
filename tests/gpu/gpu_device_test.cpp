// GPU device tests on the WARP adapter (ADR-0013): run on hosted CI without a GPU.
#include <danji/gpu/gpu_device.h>

#include <gtest/gtest.h>

namespace danji::gpu {
namespace {

TEST(GpuDevice, CreatesWarpDeviceAtFeatureLevel11_1) {
    auto device = GpuDevice::create({.adapter = AdapterPreference::Warp, .debugLayer = false,
                                     .videoSupport = false});
    ASSERT_TRUE(device.has_value()) << device.error().message;
    EXPECT_EQ((*device)->featureLevel(), D3D_FEATURE_LEVEL_11_1);
    EXPECT_TRUE((*device)->adapter().software);
    EXPECT_FALSE((*device)->adapter().description.empty());
    EXPECT_EQ((*device)->removedReason(), S_OK);
}

TEST(GpuDevice, DebugLayerRequestNeverFailsCreation) {
    // Falls back when the Graphics Tools optional feature is not installed.
    auto device = GpuDevice::create({.adapter = AdapterPreference::Warp, .debugLayer = true,
                                     .videoSupport = false});
    ASSERT_TRUE(device.has_value()) << device.error().message;
}

TEST(GpuDevice, SupportsTheWorkingFormatAsRenderTarget) {
    auto device = GpuDevice::create({.adapter = AdapterPreference::Warp, .debugLayer = false,
                                     .videoSupport = false});
    ASSERT_TRUE(device.has_value()) << device.error().message;
    UINT support = 0;
    ASSERT_HRESULT_SUCCEEDED(
        (*device)->device().CheckFormatSupport(DXGI_FORMAT_R16G16B16A16_FLOAT, &support));
    EXPECT_NE(support & D3D11_FORMAT_SUPPORT_RENDER_TARGET, 0U);
    EXPECT_NE(support & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE, 0U);
}

}  // namespace
}  // namespace danji::gpu
