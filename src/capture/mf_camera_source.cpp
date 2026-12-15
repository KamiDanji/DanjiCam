// Media Foundation camera capture (ADR-0004): async source reader on the
// camera's Frame Server NV12 types, frames delivered in system memory without a copy.
#include "capture_logic.h"

#include <danji/capture/camera_source.h>
#include <danji/core/log.h>

#include <windows.h>

#include <devicetopology.h>  // IKsControl. mfidl pulls in Audioclient, whose _IKsControl_ guard hides ks.h's.
#include <ks.h>
#include <ksmedia.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <strmif.h>          // IAMCameraControl, IAMVideoProcAmp
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <format>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>

using Microsoft::WRL::ComPtr;

namespace danji::capture {
namespace {

constexpr DWORD kStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr ULONG kAutoExposurePriority = 19;  // KSPROPERTY_CAMERACONTROL_AUTO_EXPOSURE_PRIORITY
// MFSampleExtension_DeviceReferenceSystemTime (mfcaptureengine.h): the frame's
// exposure time in QPC 100 ns units, set by Frame Server.
constexpr GUID kDeviceReferenceSystemTime = {0x6523775a, 0xba2d, 0x405f, {0xb2, 0xc5, 0x01, 0xff, 0x88, 0xe2, 0xe8, 0xf6}};

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

// MFStartup is reference-counted by Media Foundation itself.
class MfRuntime {
public:
    MfRuntime() : hr_(::MFStartup(MF_VERSION, MFSTARTUP_LITE)) {}
    ~MfRuntime() {
        if (SUCCEEDED(hr_)) ::MFShutdown();
    }
    MfRuntime(const MfRuntime&) = delete;
    MfRuntime& operator=(const MfRuntime&) = delete;
    [[nodiscard]] HRESULT result() const noexcept { return hr_; }

private:
    HRESULT hr_;
};

CameraEncoding encodingOf(const GUID& subtype) noexcept {
    if (subtype == MFVideoFormat_NV12) return CameraEncoding::NV12;
    if (subtype == MFVideoFormat_YUY2) return CameraEncoding::YUY2;
    if (subtype == MFVideoFormat_MJPG) return CameraEncoding::MJPEG;
    return CameraEncoding::Other;
}

// Frame Server shares a camera between apps only in the mode already streaming;
// asking for another fails to start the device's stream (seen with OBS holding the Brio).
bool isBusy(HRESULT hr) noexcept {
    return hr == MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED || hr == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) ||
           hr == MF_E_HW_MFT_FAILED_START_STREAMING;
}

std::unexpected<Error> openError(HRESULT hr, const char* what) {
    if (hr == E_ACCESSDENIED) {
        return makeError(ErrorCode::Platform,
                         std::format("{}: camera access is blocked (Windows Settings > Privacy & security > Camera)", what),
                         hr);
    }
    if (hr == MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED || hr == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED) ||
        hr == HRESULT_FROM_WIN32(ERROR_DEVICE_REMOVED) || hr == MF_E_NO_CAPTURE_DEVICES_AVAILABLE) {
        return makeError(ErrorCode::DeviceRemoved, std::format("{}: the camera is not connected", what), hr);
    }
    if (isBusy(hr)) {
        return makeError(ErrorCode::DeviceBusy,
                         std::format("{}: the camera would not start streaming (another app may hold it in a different mode; replugging it can help)", what), hr);
    }
    return makeHResultError(hr, what);
}

CameraStatus statusFor(HRESULT hr) noexcept {
    if (isBusy(hr)) return CameraStatus::Busy;
    if (hr == MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED || hr == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED) ||
        hr == HRESULT_FROM_WIN32(ERROR_DEVICE_REMOVED) || hr == MF_E_SHUTDOWN) {
        return CameraStatus::Lost;
    }
    return CameraStatus::Error;
}

// A CameraFrame that keeps its Media Foundation buffer locked while alive.
struct LockedFrame final : CameraFrame {
    ComPtr<IMF2DBuffer2> buffer2d;
    ComPtr<IMFMediaBuffer> buffer;
    LockedFrame() = default;
    LockedFrame(const LockedFrame&) = delete;
    LockedFrame& operator=(const LockedFrame&) = delete;
    ~LockedFrame() {
        if (buffer2d) buffer2d->Unlock2D();
        else if (buffer) buffer->Unlock();
    }
};

// State shared between the source object and the reader callback.
struct StreamState {
    std::mutex              mutex;
    std::condition_variable flushed;
    bool                    flushDone = false;
    bool                    stopping = true;
    FrameCallback           onFrame;
    StatusCallback          onStatus;
    std::atomic<CameraStatus> status{CameraStatus::Stopped};
    std::atomic<std::uint64_t> nextId{1};
    Size2D                  size{};
    gpu::YuvMatrix          matrix = gpu::YuvMatrix::BT709;
    bool                    fullRange = false;
    std::uint32_t           defaultPitch = 0;
    detail::FrameRateMeter  meter;
    ComPtr<IMFSourceReader> reader;  // set while streaming; read by the callback to re-arm
    bool                    loggedClock = false;
    // PreferFrameRate's auto exposure: every 4th frame's mean luma, -1 when consumed.
    std::atomic<bool>       measureLuma{false};
    std::atomic<float>      luma{-1.f};
    std::uint32_t           lumaCounter = 0;

    void setStatus(CameraStatus s, const Error* error) {
        if (status.exchange(s) != s && onStatus) onStatus(s, error);
    }
};

class ReaderCallback final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IMFSourceReaderCallback> {
public:
    explicit ReaderCallback(std::shared_ptr<StreamState> state) : state_(std::move(state)) {}

    STDMETHODIMP OnReadSample(HRESULT hr, DWORD /*stream*/, DWORD flags, LONGLONG timestamp,
                              IMFSample* sample) override {
        StreamState& s = *state_;
        ComPtr<IMFSourceReader> reader;
        {
            std::lock_guard lock(s.mutex);
            if (s.stopping) return S_OK;
            reader = s.reader;
        }
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR) != 0 || (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
            const HRESULT cause = FAILED(hr) ? hr : MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED;
            const CameraStatus next = statusFor(cause);
            const Error error = openError(cause, "camera stream stopped").error();
            log::warn("capture: stream stopped (hr=0x{:08X}, flags=0x{:X})", static_cast<unsigned>(cause), flags);
            s.setStatus(next, &error);
            return S_OK;  // not re-armed; the pipeline reopens on device arrival
        }
        if (sample != nullptr) deliver(s, sample, timestamp);
        if (reader) {
            if (const HRESULT r = reader->ReadSample(kStream, 0, nullptr, nullptr, nullptr, nullptr); FAILED(r)) {
                const Error error = openError(r, "ReadSample").error();
                s.setStatus(statusFor(r), &error);
            }
        }
        return S_OK;
    }
    STDMETHODIMP OnFlush(DWORD) override {
        {
            std::lock_guard lock(state_->mutex);
            state_->flushDone = true;
        }
        state_->flushed.notify_all();
        return S_OK;
    }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }

private:
    static void deliver(StreamState& s, IMFSample* sample, LONGLONG sampleTime) {
        const Timestamp arrival = Clock::now();
        auto frame = std::make_shared<LockedFrame>();
        DWORD bufferCount = 0;
        sample->GetBufferCount(&bufferCount);
        HRESULT hr = bufferCount == 1 ? sample->GetBufferByIndex(0, &frame->buffer)
                                      : sample->ConvertToContiguousBuffer(&frame->buffer);
        if (FAILED(hr)) return;
        BYTE* data = nullptr;
        LONG  pitch = 0;
        DWORD length = 0;
        if (SUCCEEDED(frame->buffer.As(&frame->buffer2d))) {
            BYTE* start = nullptr;
            if (FAILED(frame->buffer2d->Lock2DSize(MF2DBuffer_LockFlags_Read, &data, &pitch, &start, &length))) {
                frame->buffer2d.Reset();
                return;
            }
        } else {
            DWORD maxLength = 0;
            if (FAILED(frame->buffer->Lock(&data, &maxLength, &length))) {
                frame->buffer.Reset();
                return;
            }
            pitch = static_cast<LONG>(s.defaultPitch);
        }
        const auto rows = static_cast<std::size_t>(s.size.height);
        if (pitch <= 0 || static_cast<std::size_t>(pitch) * rows * 3 / 2 > length) return;  // unexpected layout

        // Capture time, best source first: the device reference time, then the
        // sample time when it is on the MF system clock (QPC), then arrival.
        UINT64 qpc = 0;
        const char* source = "arrival time";
        Timestamp captureTime = arrival;
        if (SUCCEEDED(sample->GetUINT64(kDeviceReferenceSystemTime, &qpc)) && qpc != 0) {
            captureTime = detail::fromMfTime(static_cast<long long>(qpc));
            source = "device reference time";
        } else if (const auto t = detail::fromMfTime(sampleTime);
                   t <= arrival && arrival - t < std::chrono::milliseconds{500}) {
            captureTime = t;
            source = "sample time";
        }
        if (!s.loggedClock) {
            s.loggedClock = true;
            log::info("capture: first frame {}x{} pitch {}, capture-to-arrival {:.2f} ms ({}; sample time {} vs system {})",
                      s.size.width, s.size.height, pitch,
                      std::chrono::duration<double, std::milli>(arrival - captureTime).count(), source, sampleTime,
                      ::MFGetSystemTime());
        }

        frame->id = FrameId{s.nextId.fetch_add(1, std::memory_order_relaxed)};
        frame->captureTime = captureTime;
        frame->size = s.size;
        frame->pitch = static_cast<std::uint32_t>(pitch);
        frame->y = reinterpret_cast<const std::byte*>(data);
        frame->uv = frame->y + static_cast<std::size_t>(pitch) * rows;
        frame->matrix = s.matrix;
        frame->fullRange = s.fullRange;
        s.meter.record(arrival);
        if (s.measureLuma.load(std::memory_order_relaxed) && (++s.lumaCounter & 3U) == 0) {
            s.luma.store(detail::meanLuma(frame->y, frame->pitch, s.size), std::memory_order_relaxed);
        }
        s.setStatus(CameraStatus::Running, nullptr);
        if (s.onFrame) s.onFrame(std::move(frame));
    }

    std::shared_ptr<StreamState> state_;
};

struct ControlTarget {
    bool  procAmp = false;  // IAMVideoProcAmp, otherwise IAMCameraControl
    long  property = 0;
    bool  autoFlag = false; // the control is the auto/manual flag of `property`
};

std::optional<ControlTarget> targetFor(CameraControl c) noexcept {
    switch (c) {
        case CameraControl::Exposure: return ControlTarget{false, CameraControl_Exposure, false};
        case CameraControl::ExposureAuto: return ControlTarget{false, CameraControl_Exposure, true};
        case CameraControl::Focus: return ControlTarget{false, CameraControl_Focus, false};
        case CameraControl::FocusAuto: return ControlTarget{false, CameraControl_Focus, true};
        case CameraControl::Zoom: return ControlTarget{false, CameraControl_Zoom, false};
        case CameraControl::Pan: return ControlTarget{false, CameraControl_Pan, false};
        case CameraControl::Tilt: return ControlTarget{false, CameraControl_Tilt, false};
        case CameraControl::WhiteBalance: return ControlTarget{true, VideoProcAmp_WhiteBalance, false};
        case CameraControl::WhiteBalanceAuto: return ControlTarget{true, VideoProcAmp_WhiteBalance, true};
        case CameraControl::Brightness: return ControlTarget{true, VideoProcAmp_Brightness, false};
        case CameraControl::Contrast: return ControlTarget{true, VideoProcAmp_Contrast, false};
        case CameraControl::Gain: return ControlTarget{true, VideoProcAmp_Gain, false};
        case CameraControl::PowerLineFrequency: return ControlTarget{true, 13 /*KSPROPERTY_VIDEOPROCAMP_POWERLINE_FREQUENCY*/, false};
        case CameraControl::PreferFrameRate: return std::nullopt;  // handled by the source
    }
    return std::nullopt;
}

class MfCameraSource final : public ICameraSource {
public:
    MfCameraSource(CameraDeviceInfo device, ComPtr<IMFMediaSource> source, ComPtr<IMFMediaTypeHandler> handler,
                   std::vector<ComPtr<IMFMediaType>> nativeTypes, std::vector<detail::NativeType> native)
        : device_(std::move(device)), source_(std::move(source)), handler_(std::move(handler)),
          nativeTypes_(std::move(nativeTypes)), native_(std::move(native)), modes_(detail::collapseModes(native_)),
          state_(std::make_shared<StreamState>()) {
        source_.As(&cameraControl_);
        source_.As(&procAmp_);
        source_.As(&ks_);
    }

    ~MfCameraSource() override {
        stop();
        stopAutoExposure();
        if (preferFrameRate_) restoreExposure();
        source_->Shutdown();
    }

    MfCameraSource(const MfCameraSource&) = delete;
    MfCameraSource& operator=(const MfCameraSource&) = delete;

    const CameraDeviceInfo& device() const noexcept override { return device_; }
    std::vector<CameraMode> supportedModes() const override { return modes_; }

    Result<void> start(const CameraMode& mode, FrameCallback onFrame, StatusCallback onStatus) override {
        if (state_->status.load() == CameraStatus::Starting || state_->status.load() == CameraStatus::Running) {
            return makeError(ErrorCode::InvalidArgument, "camera already started");
        }
        const auto index = detail::pickNativeType(native_, mode);
        if (!index) {
            return makeError(ErrorCode::Unsupported, std::format("the camera has no {}x{} @ {:.2f} fps mode",
                                                                 mode.size.width, mode.size.height, mode.rate.fps()));
        }
        const detail::NativeType& chosen = native_[*index];
        if (const HRESULT hr = handler_->SetCurrentMediaType(nativeTypes_[*index].Get()); FAILED(hr)) {
            return openError(hr, "select camera mode");
        }

        ComPtr<IMFAttributes> attrs;
        ::MFCreateAttributes(&attrs, 3);
        auto callback = Microsoft::WRL::Make<ReaderCallback>(state_);
        attrs->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, callback.Get());
        attrs->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN, TRUE);  // keep source_ for the next start
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);            // YUY2 -> NV12 if no NV12 type
        ComPtr<IMFSourceReader> reader;
        if (const HRESULT hr = ::MFCreateSourceReaderFromMediaSource(source_.Get(), attrs.Get(), &reader); FAILED(hr)) {
            return openError(hr, "create source reader");
        }
        ComPtr<IMFMediaType> out;
        ::MFCreateMediaType(&out);
        out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        ::MFSetAttributeSize(out.Get(), MF_MT_FRAME_SIZE, chosen.size.width, chosen.size.height);
        ::MFSetAttributeRatio(out.Get(), MF_MT_FRAME_RATE, chosen.rate.numerator, chosen.rate.denominator);
        if (const HRESULT hr = reader->SetCurrentMediaType(kStream, nullptr, out.Get()); FAILED(hr)) {
            return openError(hr, "set NV12 output");
        }
        // Colour encoding of the NV12 we receive. MF's convention when a type does
        // not say: BT.601 below 720 lines, BT.709 from 720, limited range.
        gpu::YuvMatrix matrix = chosen.size.height >= 720 ? gpu::YuvMatrix::BT709 : gpu::YuvMatrix::BT601;
        bool fullRange = false;
        const char* colourSource = "default";
        if (ComPtr<IMFMediaType> actual; SUCCEEDED(reader->GetCurrentMediaType(kStream, &actual))) {
            UINT32 value = 0;
            if (SUCCEEDED(actual->GetUINT32(MF_MT_YUV_MATRIX, &value))) {
                if (value == MFVideoTransferMatrix_BT601) matrix = gpu::YuvMatrix::BT601;
                if (value == MFVideoTransferMatrix_BT709) matrix = gpu::YuvMatrix::BT709;
                colourSource = "media type";
            }
            if (SUCCEEDED(actual->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &value))) {
                fullRange = value == MFNominalRange_0_255;
            }
        }

        {
            std::lock_guard lock(state_->mutex);
            state_->stopping = false;
            state_->flushDone = false;
            state_->onFrame = std::move(onFrame);
            state_->onStatus = std::move(onStatus);
            state_->size = chosen.size;
            state_->matrix = matrix;
            state_->fullRange = fullRange;
            state_->defaultPitch = chosen.size.width;
            state_->reader = reader;
            state_->loggedClock = false;
        }
        state_->meter.reset();
        current_ = CameraMode{chosen.size, chosen.rate, chosen.encoding};
        if (preferFrameRate_) applyFrameRateExposure();
        state_->setStatus(CameraStatus::Starting, nullptr);
        if (const HRESULT hr = reader->ReadSample(kStream, 0, nullptr, nullptr, nullptr, nullptr); FAILED(hr)) {
            stop();
            return openError(hr, "start streaming");
        }
        log::info("capture: started {} at {}x{} @ {:.2f} fps ({}; {} {} range, {})", narrow(device_.friendlyName),
                  chosen.size.width, chosen.size.height, chosen.rate.fps(),
                  chosen.encoding == CameraEncoding::NV12 ? "NV12" : chosen.encoding == CameraEncoding::YUY2 ? "YUY2" : "MJPEG",
                  matrix == gpu::YuvMatrix::BT709 ? "BT.709" : "BT.601", fullRange ? "full" : "limited", colourSource);
        return {};
    }

    Result<void> switchMode(const CameraMode& mode) override {
        FrameCallback  onFrame;
        StatusCallback onStatus;
        {
            std::lock_guard lock(state_->mutex);
            onFrame = state_->onFrame;
            onStatus = state_->onStatus;
        }
        stop();
        return start(mode, std::move(onFrame), std::move(onStatus));
    }

    void stop() noexcept override {
        ComPtr<IMFSourceReader> reader;
        {
            std::lock_guard lock(state_->mutex);
            if (state_->stopping && !state_->reader) return;
            state_->stopping = true;
            state_->flushDone = false;
            reader = std::move(state_->reader);
        }
        if (reader) {
            // Cancel the pending read and wait until the reader has let go of the callback.
            if (SUCCEEDED(reader->Flush(kStream))) {
                std::unique_lock lock(state_->mutex);
                state_->flushed.wait_for(lock, std::chrono::seconds{2}, [&] { return state_->flushDone; });
            }
            reader.Reset();
        }
        {
            std::lock_guard lock(state_->mutex);
            state_->onFrame = nullptr;
            state_->onStatus = nullptr;
        }
        state_->status.store(CameraStatus::Stopped);
        state_->meter.reset();
        current_.reset();
    }

    std::optional<ControlRange> controlRange(CameraControl c) const override {
        if (c == CameraControl::PreferFrameRate) return ControlRange{0, 1, 1, 0};
        const auto t = targetFor(c);
        if (!t) return std::nullopt;
        long min = 0, max = 0, step = 0, def = 0, caps = 0;
        const HRESULT hr = t->procAmp ? (procAmp_ ? procAmp_->GetRange(t->property, &min, &max, &step, &def, &caps) : E_NOINTERFACE)
                                      : (cameraControl_ ? cameraControl_->GetRange(t->property, &min, &max, &step, &def, &caps) : E_NOINTERFACE);
        if (FAILED(hr)) return std::nullopt;
        if (t->autoFlag) {
            const long autoBit = t->procAmp ? VideoProcAmp_Flags_Auto : CameraControl_Flags_Auto;
            if ((caps & autoBit) == 0) return std::nullopt;
            return ControlRange{0, 1, 1, 1};
        }
        return ControlRange{min, max, step == 0 ? 1 : step, def};
    }

    Result<std::int32_t> control(CameraControl c) const override {
        if (c == CameraControl::PreferFrameRate) return preferFrameRate_ ? 1 : 0;
        const auto t = targetFor(c);
        if (!t) return makeError(ErrorCode::Unsupported, "unknown camera control");
        long value = 0, flags = 0;
        if (const HRESULT hr = get(*t, value, flags); FAILED(hr)) return makeHResultError(hr, "read camera control");
        if (t->autoFlag) return (flags & (t->procAmp ? VideoProcAmp_Flags_Auto : CameraControl_Flags_Auto)) != 0 ? 1 : 0;
        return static_cast<std::int32_t>(value);
    }

    Result<void> setControl(CameraControl c, std::int32_t v) override {
        if (c == CameraControl::PreferFrameRate) {
            const bool on = v != 0;
            if (on == preferFrameRate_) return {};
            if (on) {
                saveExposure();
                preferFrameRate_ = true;
                applyFrameRateExposure();
            } else {
                restoreExposure();
                preferFrameRate_ = false;
            }
            return {};
        }
        const auto t = targetFor(c);
        if (!t) return makeError(ErrorCode::Unsupported, "unknown camera control");
        long value = 0, flags = 0;
        if (const HRESULT hr = get(*t, value, flags); FAILED(hr)) return makeHResultError(hr, "read camera control");
        const long autoBit = t->procAmp ? VideoProcAmp_Flags_Auto : CameraControl_Flags_Auto;
        const long manualBit = t->procAmp ? VideoProcAmp_Flags_Manual : CameraControl_Flags_Manual;
        const long newFlags = t->autoFlag ? (v != 0 ? autoBit : manualBit) : manualBit;
        const long newValue = t->autoFlag ? value : v;
        if (const HRESULT hr = set(*t, newValue, newFlags); FAILED(hr)) return makeHResultError(hr, "set camera control");
        return {};
    }

    CameraStatus status() const noexcept override { return state_->status.load(); }
    std::optional<CameraMode> currentMode() const override { return current_; }
    float deliveredFrameRate() const noexcept override { return state_->meter.fps(); }

private:
    HRESULT get(const ControlTarget& t, long& value, long& flags) const {
        if (t.procAmp) return procAmp_ ? procAmp_->Get(t.property, &value, &flags) : E_NOINTERFACE;
        return cameraControl_ ? cameraControl_->Get(t.property, &value, &flags) : E_NOINTERFACE;
    }
    HRESULT set(const ControlTarget& t, long value, long flags) {
        if (t.procAmp) return procAmp_ ? procAmp_->Set(t.property, value, flags) : E_NOINTERFACE;
        return cameraControl_ ? cameraControl_->Set(t.property, value, flags) : E_NOINTERFACE;
    }

    bool exposurePriority(LONG* value, LONG setTo) {
        if (!ks_) return false;
        KSPROPERTY_CAMERACONTROL_S prop{};
        prop.Property.Set = PROPSETID_VIDCAP_CAMERACONTROL;
        prop.Property.Id = kAutoExposurePriority;
        ULONG returned = 0;
        if (setTo >= 0) {
            prop.Property.Flags = KSPROPERTY_TYPE_SET;
            prop.Value = setTo;
            prop.Flags = KSPROPERTY_CAMERACONTROL_FLAGS_MANUAL;
            ks_->KsProperty(&prop.Property, sizeof(prop), &prop, sizeof(prop), &returned);
        }
        prop.Property.Flags = KSPROPERTY_TYPE_GET;
        if (FAILED(ks_->KsProperty(&prop.Property, sizeof(prop), &prop, sizeof(prop), &returned))) return false;
        if (value != nullptr) *value = prop.Value;
        return true;
    }

    void saveExposure() {
        saved_ = SavedExposure{};
        if (cameraControl_ && SUCCEEDED(cameraControl_->Get(CameraControl_Exposure, &saved_.value, &saved_.flags))) {
            saved_.valid = true;
        }
        saved_.hasPriority = exposurePriority(&saved_.priority, -1);
        if (procAmp_ && SUCCEEDED(procAmp_->Get(VideoProcAmp_Gain, &saved_.gain, &saved_.gainFlags))) {
            saved_.gainValid = true;
        }
    }

    void applyFrameRateExposure() {
        if (!current_ || !cameraControl_) return;
        long min = 0, max = 0, step = 0, def = 0, caps = 0;
        int target = detail::frameRateExposure(current_->rate);
        if (SUCCEEDED(cameraControl_->GetRange(CameraControl_Exposure, &min, &max, &step, &def, &caps))) {
            target = std::clamp(target, static_cast<int>(min), static_cast<int>(max));
        }
        exposurePriority(nullptr, 0);
        const HRESULT hr = cameraControl_->Set(CameraControl_Exposure, target, CameraControl_Flags_Manual);
        log::info("capture: prefer frame rate: exposure 2^{} s for {:.2f} fps ({})", target, current_->rate.fps(),
                  SUCCEEDED(hr) ? "ok" : "failed");
        if (FAILED(hr)) return;

        // Manual exposure stops the camera's own gain control (an all-black
        // image in a dim room), so brightness is kept here: gain, then exposure
        // below the cap.
        detail::ExposureLimits limits{.exposureMin = std::min<long>(min, target), .exposureMax = target};
        long gain = 0, gainFlags = 0, gmin = 0, gmax = 0, gstep = 0, gdef = 0, gcaps = 0;
        if (procAmp_ && SUCCEEDED(procAmp_->GetRange(VideoProcAmp_Gain, &gmin, &gmax, &gstep, &gdef, &gcaps)) &&
            SUCCEEDED(procAmp_->Get(VideoProcAmp_Gain, &gain, &gainFlags))) {
            limits.gainMin = gmin;
            limits.gainMax = gmax;
        }
        startAutoExposure({.exposure = target, .gain = gain}, limits);
    }

    void startAutoExposure(detail::ExposureSetting start, detail::ExposureLimits limits) {
        stopAutoExposure();
        state_->luma.store(-1.f);
        state_->measureLuma = true;
        exposureThread_ = std::jthread([this, setting = start, limits](std::stop_token stop) mutable {
            bool settle = false;  // skip one reading after a change: frames in flight predate it
            while (!stop.stop_requested()) {
                {
                    std::unique_lock lock(exposureMutex_);
                    exposureCv_.wait_for(lock, stop, std::chrono::milliseconds{150}, [] { return false; });
                }
                const float luma = state_->luma.exchange(-1.f);
                if (stop.stop_requested() || luma < 0.f) continue;
                if (settle) {
                    settle = false;
                    continue;
                }
                const auto next = detail::autoExposureStep(setting, limits, luma);
                if (!next) continue;
                if (next->exposure != setting.exposure) {
                    cameraControl_->Set(CameraControl_Exposure, next->exposure, CameraControl_Flags_Manual);
                }
                if (next->gain != setting.gain && procAmp_) {
                    procAmp_->Set(VideoProcAmp_Gain, next->gain, VideoProcAmp_Flags_Manual);
                }
                log::debug("capture: auto exposure: luma {:.0f} -> exposure 2^{} s, gain {}", luma, next->exposure,
                           next->gain);
                setting = *next;
                settle  = true;
            }
        });
    }

    void stopAutoExposure() noexcept {
        state_->measureLuma = false;
        if (exposureThread_.joinable()) {
            exposureThread_.request_stop();
            exposureThread_.join();
        }
    }

    void restoreExposure() {
        stopAutoExposure();
        if (saved_.hasPriority) exposurePriority(nullptr, saved_.priority);
        if (saved_.valid && cameraControl_) cameraControl_->Set(CameraControl_Exposure, saved_.value, saved_.flags);
        if (saved_.gainValid && procAmp_) procAmp_->Set(VideoProcAmp_Gain, saved_.gain, saved_.gainFlags);
        log::info("capture: exposure settings restored");
    }

    struct SavedExposure {
        bool valid = false;
        long value = 0;
        long flags = CameraControl_Flags_Auto;
        bool hasPriority = false;
        LONG priority = 1;
        bool gainValid = false;
        long gain = 0;
        long gainFlags = VideoProcAmp_Flags_Manual;
    };

    MfRuntime                         runtime_;
    CameraDeviceInfo                  device_;
    ComPtr<IMFMediaSource>            source_;
    ComPtr<IMFMediaTypeHandler>       handler_;
    std::vector<ComPtr<IMFMediaType>> nativeTypes_;
    std::vector<detail::NativeType>   native_;
    std::vector<CameraMode>           modes_;
    ComPtr<IAMCameraControl>          cameraControl_;
    ComPtr<IAMVideoProcAmp>           procAmp_;
    ComPtr<IKsControl>                ks_;
    std::shared_ptr<StreamState>      state_;
    std::optional<CameraMode>         current_;
    bool                              preferFrameRate_ = false;
    std::mutex                        exposureMutex_;
    std::condition_variable_any       exposureCv_;
    SavedExposure                     saved_;
    std::jthread                      exposureThread_;  // last member: stopped before the others go
};

std::wstring allocatedString(IMFActivate* a, const GUID& key) {
    wchar_t* text = nullptr;
    UINT32   length = 0;
    if (FAILED(a->GetAllocatedString(key, &text, &length))) return {};
    std::wstring s(text, length);
    ::CoTaskMemFree(text);
    return s;
}

}  // namespace

Result<std::vector<CameraDeviceInfo>> enumerateCameras() {
    MfRuntime runtime;
    if (FAILED(runtime.result())) return makeHResultError(runtime.result(), "MFStartup");
    ComPtr<IMFAttributes> attrs;
    ::MFCreateAttributes(&attrs, 1);
    attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devices = nullptr;
    UINT32        count = 0;
    if (const HRESULT hr = ::MFEnumDeviceSources(attrs.Get(), &devices, &count); FAILED(hr)) {
        return makeHResultError(hr, "MFEnumDeviceSources");
    }
    std::vector<CameraDeviceInfo> result;
    for (UINT32 i = 0; i < count; ++i) {
        CameraDeviceInfo info;
        info.friendlyName = allocatedString(devices[i], MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME);
        info.symbolicLink = allocatedString(devices[i], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK);
        devices[i]->Release();
        // Never capture our own virtual camera: that would feed the output back into itself.
        if (info.friendlyName.starts_with(L"Danji Cam")) continue;
        const auto ids = detail::parseUsbIds(info.symbolicLink);
        info.usbVendorId = ids.vendor;
        info.usbProductId = ids.product;
        result.push_back(std::move(info));
    }
    ::CoTaskMemFree(devices);
    return result;
}

Result<std::unique_ptr<ICameraSource>> openCamera(const CameraDeviceInfo& device) {
    MfRuntime runtime;  // keeps MF alive while opening; the source holds its own reference
    if (FAILED(runtime.result())) return makeHResultError(runtime.result(), "MFStartup");
    ComPtr<IMFAttributes> attrs;
    ::MFCreateAttributes(&attrs, 2);
    attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    attrs->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, device.symbolicLink.c_str());
    ComPtr<IMFMediaSource> source;
    if (const HRESULT hr = ::MFCreateDeviceSource(attrs.Get(), &source); FAILED(hr)) {
        return openError(hr, "open camera");
    }

    ComPtr<IMFPresentationDescriptor> pd;
    if (const HRESULT hr = source->CreatePresentationDescriptor(&pd); FAILED(hr)) {
        source->Shutdown();
        return openError(hr, "camera presentation descriptor");
    }
    DWORD streams = 0;
    pd->GetStreamDescriptorCount(&streams);
    ComPtr<IMFMediaTypeHandler> handler;
    for (DWORD i = 0; i < streams && !handler; ++i) {
        BOOL selected = FALSE;
        ComPtr<IMFStreamDescriptor> sd;
        if (FAILED(pd->GetStreamDescriptorByIndex(i, &selected, &sd))) continue;
        ComPtr<IMFMediaTypeHandler> h;
        GUID major{};
        if (SUCCEEDED(sd->GetMediaTypeHandler(&h)) && SUCCEEDED(h->GetMajorType(&major)) && major == MFMediaType_Video) {
            handler = h;
        }
    }
    if (!handler) {
        source->Shutdown();
        return makeError(ErrorCode::Unsupported, "the camera has no video stream");
    }

    DWORD typeCount = 0;
    handler->GetMediaTypeCount(&typeCount);
    std::vector<ComPtr<IMFMediaType>> types;
    std::vector<detail::NativeType>   native;
    for (DWORD i = 0; i < typeCount; ++i) {
        ComPtr<IMFMediaType> type;
        if (FAILED(handler->GetMediaTypeByIndex(i, &type))) continue;
        GUID   subtype{};
        UINT32 w = 0, h = 0, num = 0, den = 0;
        type->GetGUID(MF_MT_SUBTYPE, &subtype);
        ::MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h);
        ::MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &num, &den);
        native.push_back({{w, h}, {num, den}, encodingOf(subtype)});
        types.push_back(std::move(type));
    }
    if (detail::collapseModes(native).empty()) {
        source->Shutdown();
        return makeError(ErrorCode::Unsupported, "the camera offers no NV12, YUY2 or MJPEG mode");
    }
    log::info("capture: opened {} ({} native types)", narrow(device.friendlyName), native.size());
    return std::make_unique<MfCameraSource>(device, std::move(source), std::move(handler), std::move(types),
                                            std::move(native));
}

}  // namespace danji::capture
