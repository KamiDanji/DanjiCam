// A camera that renders a moving NV12 test pattern on its own thread (tests, no-hardware runs).
#include "capture_logic.h"

#include <danji/capture/camera_source.h>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>

namespace danji::capture {
namespace {

// Owns the pixels of one synthetic frame.
struct OwnedFrame final : CameraFrame {
    std::vector<std::byte> pixels;
};

class SyntheticCameraSource final : public ICameraSource {
public:
    explicit SyntheticCameraSource(std::vector<CameraMode> modes) : modes_(std::move(modes)) {
        device_.friendlyName = L"Synthetic Camera";
        device_.symbolicLink = L"synthetic://camera";
    }
    ~SyntheticCameraSource() override { stop(); }

    SyntheticCameraSource(const SyntheticCameraSource&) = delete;
    SyntheticCameraSource& operator=(const SyntheticCameraSource&) = delete;

    const CameraDeviceInfo& device() const noexcept override { return device_; }
    std::vector<CameraMode> supportedModes() const override { return modes_; }

    Result<void> start(const CameraMode& mode, FrameCallback onFrame, StatusCallback onStatus) override {
        if (thread_.joinable()) return makeError(ErrorCode::InvalidArgument, "camera already started");
        const auto it = std::ranges::find_if(modes_, [&](const CameraMode& m) {
            return m.size == mode.size && std::abs(m.rate.fps() - mode.rate.fps()) < 0.01;
        });
        if (it == modes_.end()) return makeError(ErrorCode::Unsupported, "synthetic camera has no such mode");
        if (it->size.width % 2 != 0 || it->size.height % 2 != 0) return makeError(ErrorCode::InvalidArgument, "NV12 needs even sizes");
        current_ = *it;
        onFrame_ = std::move(onFrame);
        onStatus_ = std::move(onStatus);
        running_ = true;
        setStatus(CameraStatus::Starting);
        thread_ = std::thread([this] { run(); });
        return {};
    }

    Result<void> switchMode(const CameraMode& mode) override {
        FrameCallback  f = onFrame_;
        StatusCallback s = onStatus_;
        stop();
        return start(mode, std::move(f), std::move(s));
    }

    void stop() noexcept override {
        running_ = false;
        if (thread_.joinable()) thread_.join();
        onFrame_ = nullptr;
        onStatus_ = nullptr;
        status_.store(CameraStatus::Stopped);
        meter_.reset();
        current_.reset();
    }

    std::optional<ControlRange> controlRange(CameraControl c) const override {
        if (c == CameraControl::Brightness) return ControlRange{0, 255, 1, 128};
        if (c == CameraControl::PreferFrameRate) return ControlRange{0, 1, 1, 0};
        return std::nullopt;
    }
    Result<std::int32_t> control(CameraControl c) const override {
        if (c == CameraControl::Brightness) return brightness_.load();
        if (c == CameraControl::PreferFrameRate) return 0;
        return makeError(ErrorCode::Unsupported, "synthetic camera has no such control");
    }
    Result<void> setControl(CameraControl c, std::int32_t v) override {
        if (c == CameraControl::Brightness) {
            brightness_ = std::clamp(v, 0, 255);
            return {};
        }
        if (c == CameraControl::PreferFrameRate) return {};
        return makeError(ErrorCode::Unsupported, "synthetic camera has no such control");
    }

    CameraStatus status() const noexcept override { return status_.load(); }
    std::optional<CameraMode> currentMode() const override { return current_; }
    float deliveredFrameRate() const noexcept override { return meter_.fps(); }

private:
    void setStatus(CameraStatus s) {
        if (status_.exchange(s) != s && onStatus_) onStatus_(s, nullptr);
    }

    void run() {
        HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        const auto period = std::chrono::duration<double>(1.0 / current_->rate.fps());
        auto next = Clock::now();
        std::uint64_t n = 0;
        while (running_) {
            const Timestamp captureTime = Clock::now();
            onFrame_(render(n++, captureTime));
            meter_.record(captureTime);
            setStatus(CameraStatus::Running);
            next += std::chrono::duration_cast<Clock::duration>(period);
            const auto wait = next - Clock::now();
            if (wait.count() > 0 && timer != nullptr) {
                LARGE_INTEGER due;
                due.QuadPart = -std::chrono::duration_cast<std::chrono::duration<long long, std::ratio<1, 10'000'000>>>(wait).count();
                ::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
                ::WaitForSingleObject(timer, 1000);
            } else if (wait < -std::chrono::duration_cast<Clock::duration>(period * 2)) {
                next = Clock::now();
            }
        }
        if (timer != nullptr) ::CloseHandle(timer);
    }

    CameraFramePtr render(std::uint64_t n, Timestamp captureTime) const {
        const Size2D sz = current_->size;
        auto frame = std::make_shared<OwnedFrame>();
        frame->pixels.resize(static_cast<std::size_t>(sz.width) * sz.height * 3 / 2);
        auto* y = frame->pixels.data();
        auto* uv = y + static_cast<std::size_t>(sz.width) * sz.height;
        const auto base = static_cast<unsigned>(brightness_.load());
        for (std::uint32_t row = 0; row < sz.height; ++row) {
            for (std::uint32_t col = 0; col < sz.width; ++col) {
                y[row * sz.width + col] = static_cast<std::byte>((base / 2 + (col + n * 4) % 128 + row % 64) & 0xFF);
            }
        }
        for (std::uint32_t row = 0; row < sz.height / 2; ++row) {
            for (std::uint32_t col = 0; col < sz.width; col += 2) {
                uv[row * sz.width + col] = static_cast<std::byte>(96 + (row * 64 / (sz.height / 2)));
                uv[row * sz.width + col + 1] = static_cast<std::byte>(160 - (col * 64 / sz.width));
            }
        }
        frame->id = FrameId{n + 1};
        frame->captureTime = captureTime;
        frame->size = sz;
        frame->pitch = sz.width;
        frame->y = y;
        frame->uv = uv;
        return frame;
    }

    CameraDeviceInfo          device_;
    std::vector<CameraMode>   modes_;
    std::optional<CameraMode> current_;
    FrameCallback             onFrame_;
    StatusCallback            onStatus_;
    std::atomic<bool>         running_{false};
    std::atomic<CameraStatus> status_{CameraStatus::Stopped};
    std::atomic<std::int32_t> brightness_{128};
    detail::FrameRateMeter    meter_;
    std::thread               thread_;
};

}  // namespace

std::unique_ptr<ICameraSource> makeSyntheticCamera(std::vector<CameraMode> modes) {
    return std::make_unique<SyntheticCameraSource>(std::move(modes));
}

}  // namespace danji::capture
