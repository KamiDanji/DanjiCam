#include "proto_shared.h"
#include "source/vcam_source.h"

#include <algorithm>

namespace p4 {

FramePacer::FramePacer() noexcept
    : timer_(::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                      TIMER_ALL_ACCESS)) {}

FramePacer::~FramePacer() {
    if (timer_ != nullptr) ::CloseHandle(timer_);
}

void FramePacer::waitUntil(LONGLONG deadline) const {
    const LONGLONG wait = deadline - ::MFGetSystemTime();
    if (wait <= 0) return;
    if (timer_ == nullptr) {
        ::Sleep(static_cast<DWORD>(wait / 10'000));
        return;
    }
    LARGE_INTEGER due;
    due.QuadPart = -wait;  // relative, 100 ns units
    if (::SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) {
        ::WaitForSingleObject(timer_, 1000);
    }
}

HRESULT MediaStream::RuntimeClassInitialize(MediaSource* source, IMFStreamDescriptor* descriptor,
                                            DWORD producerSession) {
    source_ = source;
    descriptor_ = descriptor;
    producerSession_ = producerSession;
    return ::MFCreateEventQueue(&queue_);
}

HRESULT MediaStream::start(IMFMediaType* type) {
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    type->GetGUID(MF_MT_SUBTYPE, &format_.subtype);
    ::MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &format_.width, &format_.height);
    ::MFGetAttributeRatio(type, MF_MT_FRAME_RATE, &format_.rateNumerator, &format_.rateDenominator);
    offlinePattern_.configure(format_);
    lastDeliveryTime_ = ::MFGetSystemTime();
    state_ = MF_STREAM_STATE_RUNNING;
    if (reader_.connect(producerSession_)) reader_.announce(format_, true);
    log(L"stream", L"start %s %ux%u @ %u/%u", format_.subtype == MFVideoFormat_NV12 ? L"NV12" : L"RGB32",
        format_.width, format_.height, format_.rateNumerator, format_.rateDenominator);

    PROPVARIANT now;
    ::PropVariantInit(&now);
    now.vt = VT_I8;
    now.hVal.QuadPart = ::MFGetSystemTime();
    return queue_->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, &now);
}

HRESULT MediaStream::stop() {
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    state_ = MF_STREAM_STATE_STOPPED;
    reader_.announce(format_, false);
    log(L"stream", L"stop after %llu samples", frameNumber_);
    return queue_->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
}

void MediaStream::shutdown() {
    std::lock_guard lock(mutex_);
    if (shutdown_) return;
    shutdown_ = true;
    queue_->Shutdown();
    source_.Reset();
    descriptor_.Reset();
}

// ---- IMFMediaEventGenerator ----
STDMETHODIMP MediaStream::GetEvent(DWORD flags, IMFMediaEvent** event) {
    ComPtr<IMFMediaEventQueue> queue;
    {
        std::lock_guard lock(mutex_);
        if (shutdown_) return MF_E_SHUTDOWN;
        queue = queue_;
    }
    return queue->GetEvent(flags, event);
}
STDMETHODIMP MediaStream::BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) {
    std::lock_guard lock(mutex_);
    return shutdown_ ? MF_E_SHUTDOWN : queue_->BeginGetEvent(callback, state);
}
STDMETHODIMP MediaStream::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) {
    std::lock_guard lock(mutex_);
    return shutdown_ ? MF_E_SHUTDOWN : queue_->EndGetEvent(result, event);
}
STDMETHODIMP MediaStream::QueueEvent(MediaEventType type, REFGUID extendedType, HRESULT status,
                                     const PROPVARIANT* eventValue) {
    std::lock_guard lock(mutex_);
    return shutdown_ ? MF_E_SHUTDOWN : queue_->QueueEventParamVar(type, extendedType, status, eventValue);
}

// ---- IMFMediaStream ----
STDMETHODIMP MediaStream::GetMediaSource(IMFMediaSource** source) {
    if (source == nullptr) return E_POINTER;
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    return source_.CopyTo(source);
}

STDMETHODIMP MediaStream::GetStreamDescriptor(IMFStreamDescriptor** descriptor) {
    if (descriptor == nullptr) return E_POINTER;
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    return descriptor_.CopyTo(descriptor);
}

STDMETHODIMP MediaStream::RequestSample(IUnknown* token) {
    namespace tp = danji::vcam::transport;
    LONGLONG period = 0;
    std::uint64_t lastSeq = 0;
    LONGLONG lastDelivery = 0;
    {
        std::lock_guard lock(mutex_);
        if (shutdown_) return MF_E_SHUTDOWN;
        if (state_ != MF_STREAM_STATE_RUNNING) return MF_E_MEDIA_SOURCE_WRONGSTATE;
        period = 10'000'000LL * format_.rateDenominator / format_.rateNumerator;
        if (!reader_.connected() && reader_.connect(producerSession_)) reader_.announce(format_, true);
        lastSeq = lastSeq_;
        lastDelivery = lastDeliveryTime_;
    }

    // Live: deliver when the producer publishes (its clock drives delivery);
    // after 2 periods without a frame, repeat the newest one. Offline: pace
    // the offline frame at the negotiated rate. Waits happen outside the lock.
    const bool live = reader_.producerAlive();
    bool fresh = false;
    if (live) {
        fresh = reader_.waitForFrame(lastSeq, static_cast<DWORD>(2 * period / 10'000));
    } else {
        pacer_.waitUntil(lastDelivery + period);
    }

    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    if (state_ != MF_STREAM_STATE_RUNNING) return MF_E_MEDIA_SOURCE_WRONGSTATE;
    if (live != wasLive_) {
        log(L"stream", L"producer %s", live ? L"live" : L"offline");
        if (live) reader_.announce(format_, true);  // a (re)started producer needs the format
        wasLive_ = live;
    }

    const bool nv12 = format_.subtype == MFVideoFormat_NV12;
    ComPtr<IMFMediaBuffer> buffer;
    HRESULT hr = ::MFCreate2DMediaBuffer(format_.width, format_.height,
                                         nv12 ? MFVideoFormat_NV12.Data1 : MFVideoFormat_RGB32.Data1,
                                         FALSE, &buffer);
    ComPtr<IMF2DBuffer2> buffer2d;
    if (SUCCEEDED(hr)) hr = buffer.As(&buffer2d);
    BYTE* scanline0 = nullptr;
    LONG pitch = 0;
    BYTE* start = nullptr;
    DWORD length = 0;
    if (SUCCEEDED(hr)) hr = buffer2d->Lock2DSize(MF2DBuffer_LockFlags_Write, &scanline0, &pitch, &start, &length);
    if (SUCCEEDED(hr)) {
        TransportReader::Frame frame;
        tp::ConsumerStatus* status = reader_.consumer();
        const auto result = live ? reader_.readLatest(format_, scanline0, pitch, &frame)
                                 : TransportReader::ReadResult::Unavailable;
        if (result == TransportReader::ReadResult::Mismatch) {
            lastSeq_ = std::max(lastSeq_, frame.seq);  // seen: wait for the next frame, not a skip
            countSkips_ = false;
        }
        if (result == TransportReader::ReadResult::Ok) {
            if (frame.seq > lastSeq_) {
                if (lastSeq_ != 0 && countSkips_ && status) {
                    status->framesSkipped.fetch_add(frame.seq - lastSeq_ - 1, std::memory_order_relaxed);
                }
                countSkips_ = true;
                if (status) status->framesDelivered.fetch_add(1, std::memory_order_relaxed);
                lastSeq_ = frame.seq;
            } else if (status) {
                status->framesRepeated.fetch_add(1, std::memory_order_relaxed);
            }
            const std::uint64_t now = nowUs();
            if (status && now >= frame.publishUs) {
                const std::uint64_t latency = now - frame.publishUs;
                status->latencySumUs.fetch_add(latency, std::memory_order_relaxed);
                std::uint64_t max = status->latencyMaxUs.load(std::memory_order_relaxed);
                while (latency > max && !status->latencyMaxUs.compare_exchange_weak(max, latency)) {}
            }
        } else {
            offlinePattern_.renderOffline(scanline0, pitch);
            if (status) status->framesOffline.fetch_add(1, std::memory_order_relaxed);
        }
        if (status) status->heartbeatUs.store(nowUs(), std::memory_order_relaxed);
        buffer2d->Unlock2D();
        hr = buffer->SetCurrentLength(length);
    }
    (void)fresh;

    lastDeliveryTime_ = ::MFGetSystemTime();
    ComPtr<IMFSample> sample;
    if (SUCCEEDED(hr)) hr = ::MFCreateSample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer.Get());
    if (SUCCEEDED(hr)) hr = sample->SetSampleTime(lastDeliveryTime_);
    if (SUCCEEDED(hr)) hr = sample->SetSampleDuration(period);
    if (SUCCEEDED(hr) && token != nullptr) hr = sample->SetUnknown(MFSampleExtension_Token, token);
    if (SUCCEEDED(hr)) hr = queue_->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());

    if (FAILED(hr)) {
        log(L"stream", L"RequestSample failed at sample %llu hr=0x%08X", frameNumber_, hr);
    }
    ++frameNumber_;
    return hr;
}

// ---- IMFMediaStream2 ----
STDMETHODIMP MediaStream::SetStreamState(MF_STREAM_STATE state) {
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    log(L"stream", L"SetStreamState(%d)", static_cast<int>(state));
    state_ = state;
    return S_OK;
}
STDMETHODIMP MediaStream::GetStreamState(MF_STREAM_STATE* state) {
    if (state == nullptr) return E_POINTER;
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    *state = state_;
    return S_OK;
}

// ---- IKsControl ----
STDMETHODIMP MediaStream::KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
STDMETHODIMP MediaStream::KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
STDMETHODIMP MediaStream::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

}  // namespace p4
