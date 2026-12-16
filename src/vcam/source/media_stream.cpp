#include "source.h"

#include <algorithm>

namespace danji::vcam::source {

namespace tp = transport;

HRESULT MediaStream::RuntimeClassInitialize(MediaSource* source, IMFStreamDescriptor* descriptor, DWORD session,
                                            std::wstring nameSuffix) {
    source_ = source;
    descriptor_ = descriptor;
    session_ = session;
    nameSuffix_ = std::move(nameSuffix);
    return ::MFCreateEventQueue(&queue_);
}

HRESULT MediaStream::start(IMFMediaType* type) {
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    MediaFormat format;
    if (!formatFromType(type, &format)) return MF_E_INVALIDMEDIATYPE;
    if (format.subtype != format_.subtype || format.width != format_.width || format.height != format_.height) {
        offline_.prepare(format);
    }
    format_ = format;
    countSkips_ = false;
    lastDeliveryTime_ = ::MFGetSystemTime();
    state_ = MF_STREAM_STATE_RUNNING;
    if (reader_.connect(session_, nameSuffix_)) {
        reader_.announce({format_.pixelFormat, format_.width, format_.height, format_.fpsNumerator,
                          format_.fpsDenominator},
                         true, tp::nowUs());
    }
    log(L"stream started: %s %ux%u at %u/%u fps (app session %lu, %s)",
        format_.pixelFormat == tp::PixelFormat::NV12 ? L"NV12" : L"RGB32", format_.width, format_.height,
        format_.fpsNumerator, format_.fpsDenominator, session_, reader_.connected() ? L"app found" : L"app not running");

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
    reader_.announce({format_.pixelFormat, format_.width, format_.height, format_.fpsNumerator, format_.fpsDenominator},
                     false, tp::nowUs());
    log(L"stream stopped after %llu samples", samples_);
    return queue_->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
}

void MediaStream::shutdown() {
    std::lock_guard lock(mutex_);
    if (shutdown_) return;
    shutdown_ = true;
    queue_->Shutdown();
    source_.Reset();
    descriptor_.Reset();
    reader_.reset();
}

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

// Live: deliver when the app publishes (its clock paces the stream); after 2 periods
// without a frame, repeat the newest. App gone: the offline frame at the negotiated
// rate. Waits happen outside the lock.
STDMETHODIMP MediaStream::RequestSample(IUnknown* token) {
    LONGLONG      period = 0;
    std::uint64_t lastSeq = 0;
    LONGLONG      lastDelivery = 0;
    {
        std::lock_guard lock(mutex_);
        if (shutdown_) return MF_E_SHUTDOWN;
        if (state_ != MF_STREAM_STATE_RUNNING) return MF_E_MEDIA_SOURCE_WRONGSTATE;
        period = 10'000'000LL * format_.fpsDenominator / format_.fpsNumerator;
        if (!reader_.connected() && reader_.connect(session_, nameSuffix_)) wasLive_ = false;
        lastSeq = lastSeq_;
        lastDelivery = lastDeliveryTime_;
    }
    const bool live = reader_.producerAlive(tp::nowUs());
    if (live) {
        (void)reader_.waitForFrame(lastSeq, static_cast<std::uint32_t>(2 * period / 10'000));
    } else {
        pacer_.waitUntil(lastDelivery + period);
    }

    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    if (state_ != MF_STREAM_STATE_RUNNING) return MF_E_MEDIA_SOURCE_WRONGSTATE;
    const FrameFormat wanted{format_.pixelFormat, format_.width, format_.height, format_.fpsNumerator,
                             format_.fpsDenominator};
    if (live != wasLive_) {
        log(L"app %s", live ? L"connected: live frames" : L"gone: offline frame");
        if (live) reader_.announce(wanted, true, tp::nowUs());  // a (re)started app needs the format
        wasLive_ = live;
    }

    ComPtr<IMFMediaBuffer> buffer;
    HRESULT hr = ::MFCreate2DMediaBuffer(format_.width, format_.height, format_.subtype.Data1, FALSE, &buffer);
    ComPtr<IMF2DBuffer2> buffer2d;
    if (SUCCEEDED(hr)) hr = buffer.As(&buffer2d);
    BYTE* scanline0 = nullptr;
    LONG  pitch = 0;
    BYTE* start = nullptr;
    DWORD length = 0;
    if (SUCCEEDED(hr)) hr = buffer2d->Lock2DSize(MF2DBuffer_LockFlags_Write, &scanline0, &pitch, &start, &length);
    if (SUCCEEDED(hr)) {
        const FrameDestination dst{reinterpret_cast<std::byte*>(scanline0), pitch, reinterpret_cast<std::byte*>(start),
                                   length};
        TransportReader::Frame frame;
        const std::uint64_t    now = tp::nowUs();
        const auto result = live ? reader_.readLatest(wanted, dst, now, &frame) : TransportReader::ReadResult::Unavailable;
        if (result == TransportReader::ReadResult::Ok) {
            if (frame.seq > lastSeq_) {
                if (lastSeq_ != 0 && countSkips_ && frame.seq > lastSeq_ + 1) reader_.countSkipped(frame.seq - lastSeq_ - 1);
                countSkips_ = true;
                lastSeq_ = frame.seq;
                reader_.countDelivered(now >= frame.publishUs ? now - frame.publishUs : 0);
            } else {
                reader_.countRepeated();
            }
        } else {
            if (result == TransportReader::ReadResult::Mismatch) {
                lastSeq_ = std::max(lastSeq_, frame.seq);  // the app is switching format
                countSkips_ = false;
            }
            offline_.copyTo(dst);
            reader_.countOffline();
        }
        buffer2d->Unlock2D();
        hr = buffer->SetCurrentLength(length);
    }

    lastDeliveryTime_ = ::MFGetSystemTime();
    ComPtr<IMFSample> sample;
    if (SUCCEEDED(hr)) hr = ::MFCreateSample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer.Get());
    if (SUCCEEDED(hr)) hr = sample->SetSampleTime(lastDeliveryTime_);
    if (SUCCEEDED(hr)) hr = sample->SetSampleDuration(period);
    if (SUCCEEDED(hr) && token != nullptr) hr = sample->SetUnknown(MFSampleExtension_Token, token);
    if (SUCCEEDED(hr)) hr = queue_->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
    if (FAILED(hr)) log(L"RequestSample failed at sample %llu: 0x%08X", samples_, hr);
    ++samples_;
    return hr;
}

STDMETHODIMP MediaStream::SetStreamState(MF_STREAM_STATE state) {
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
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

STDMETHODIMP MediaStream::KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
STDMETHODIMP MediaStream::KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
STDMETHODIMP MediaStream::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

}  // namespace danji::vcam::source
