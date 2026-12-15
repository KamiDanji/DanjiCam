// The M1 chain on real hardware: camera -> capture -> output thread (GPU) -> preview.
// Label "hardware": skips when no camera is connected or it is busy. Writes
// danji_preview.bmp (the preview as the UI would show it) into the working directory.
#include <danji/capture/camera_source.h>
#include <danji/output/output_engine.h>
#include <danji/output/preview_sink.h>

#include <gtest/gtest.h>

#include <windows.h>

#include <objbase.h>

#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace std::chrono_literals;

namespace danji {
namespace {

void writeBmp(const char* path, const std::uint8_t* rgba, std::uint32_t pitch, std::uint32_t w, std::uint32_t h) {
    std::vector<std::uint8_t> bgr(static_cast<std::size_t>(w) * h * 3);
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint8_t* s = rgba + static_cast<std::size_t>(h - 1 - y) * pitch + x * 4;  // bottom-up
            std::uint8_t* d = bgr.data() + (static_cast<std::size_t>(y) * w + x) * 3;
            d[0] = s[2];
            d[1] = s[1];
            d[2] = s[0];
        }
    }
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih);
    ih.biWidth = static_cast<LONG>(w);
    ih.biHeight = static_cast<LONG>(h);
    ih.biPlanes = 1;
    ih.biBitCount = 24;
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + static_cast<DWORD>(bgr.size());
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") != 0 || f == nullptr) return;
    std::fwrite(&fh, sizeof(fh), 1, f);
    std::fwrite(&ih, sizeof(ih), 1, f);
    std::fwrite(bgr.data(), 1, bgr.size(), f);
    std::fclose(f);
}

TEST(CameraToPreviewTest, BrioReachesThePreviewAt60Hz) {
    ASSERT_TRUE(SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
    auto cameras = capture::enumerateCameras();
    ASSERT_TRUE(cameras.has_value());
    if (cameras->empty()) GTEST_SKIP() << "no camera connected";
    capture::CameraDeviceInfo info = cameras->front();
    for (const auto& c : *cameras) {
        if (c.isLogitech()) info = c;
    }
    auto camera = capture::openCamera(info);
    ASSERT_TRUE(camera.has_value()) << camera.error().message;
    capture::CameraMode mode = (*camera)->supportedModes().front();
    for (const auto& m : (*camera)->supportedModes()) {
        if (m.size == Size2D{1920, 1080} && std::abs(m.rate.fps() - 60.0) < 0.1) mode = m;
    }

    auto device = gpu::GpuDevice::create({});
    ASSERT_TRUE(device.has_value()) << device.error().message;
    output::OutputRouter router;
    output::OutputEngineOptions options;  // 1080p60
    auto engine = output::OutputEngine::create(**device, router, options);
    ASSERT_TRUE(engine.has_value()) << engine.error().message;
    auto preview = output::PreviewSink::create(**device, options.format.size);
    ASSERT_TRUE(preview.has_value()) << preview.error().message;
    (*engine)->addSink(**preview);
    ASSERT_TRUE((*engine)->start().has_value());

    auto& engineRef = **engine;
    ASSERT_TRUE((*camera)->start(mode, [&engineRef](capture::CameraFramePtr f) { engineRef.submitCameraFrame(std::move(f)); },
                                 [](capture::CameraStatus, const Error*) {}).has_value());
    std::this_thread::sleep_for(1500ms);
    if ((*camera)->status() == capture::CameraStatus::Busy) {
        (*camera)->stop();
        (*engine)->stop();
        ::CoUninitialize();
        GTEST_SKIP() << "camera would not start streaming (busy in another app)";
    }
    // Auto exposure in a dim room drops the Brio to 15 fps (P1); lock it to the frame rate.
    ASSERT_TRUE((*camera)->setControl(capture::CameraControl::PreferFrameRate, 1).has_value());
    std::this_thread::sleep_for(1500ms);
    const auto before = (*engine)->stats();
    std::this_thread::sleep_for(3s);
    const auto after = (*engine)->stats();
    const float cameraFps = (*camera)->deliveredFrameRate();
    if (const auto gainRange = (*camera)->controlRange(capture::CameraControl::Gain)) {
        std::printf("prefer frame rate: exposure 2^%d s, gain %d of %d..%d\n",
                    (*camera)->control(capture::CameraControl::Exposure).value_or(0),
                    (*camera)->control(capture::CameraControl::Gain).value_or(-1), gainRange->min, gainRange->max);
    }

    // Read the newest preview slot through its shared handle, as the UI does.
    const auto surface = (*preview)->surface();
    const auto latest = (*preview)->latest();
    ASSERT_TRUE(latest.has_value());
    auto& dev = (*device)->device();
    ComPtr<ID3D11Texture2D> slot;
    ASSERT_HRESULT_SUCCEEDED(dev.OpenSharedResource1(surface.textures[latest->slot], IID_PPV_ARGS(&slot)));
    (*camera)->stop();
    (*engine)->stop();  // the output thread no longer uses the immediate context
    D3D11_TEXTURE2D_DESC desc{};
    slot->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    ASSERT_HRESULT_SUCCEEDED(dev.CreateTexture2D(&desc, nullptr, &staging));
    auto& ctx = (*device)->immediateContext();
    ctx.CopyResource(staging.Get(), slot.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    ASSERT_HRESULT_SUCCEEDED(ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m));
    writeBmp("danji_preview.bmp", static_cast<const std::uint8_t*>(m.pData), m.RowPitch, desc.Width, desc.Height);
    ctx.Unmap(staging.Get(), 0);

    const double seconds = 3.0;
    const double outputFps = static_cast<double>(after.sequence - before.sequence) / seconds;
    const double uploadFps = static_cast<double>(after.cameraFrames - before.cameraFrames) / seconds;
    std::printf("camera %ux%u @ %.2f: delivered %.1f fps, uploaded %.1f fps; output %.1f fps, late ticks %llu\n",
                mode.size.width, mode.size.height, mode.rate.fps(), cameraFps, uploadFps, outputFps,
                static_cast<unsigned long long>(after.lateTicks - before.lateTicks));
    EXPECT_NEAR(outputFps, 60.0, 1.5);
    EXPECT_TRUE(after.cameraAvailable);
    EXPECT_GT(cameraFps, 55.0F);
    EXPECT_GT(uploadFps, 55.0);
    ::CoUninitialize();
}

}  // namespace
}  // namespace danji
