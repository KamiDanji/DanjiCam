#include "proto_shared.h"
#include "source/vcam_source.h"

#include <ksmedia.h>
#include <dxgi.h>

#include <array>
#include <vector>

namespace p4 {
namespace {

const std::array kFormats{
    // Q-08: 1080p60, 1080p30, 720p30; NV12 first (preferred), RGB32 for compatibility.
    FrameFormat{MFVideoFormat_NV12, 1920, 1080, 60, 1},
    FrameFormat{MFVideoFormat_NV12, 1920, 1080, 30, 1},
    FrameFormat{MFVideoFormat_NV12, 1280, 720, 30, 1},
    FrameFormat{MFVideoFormat_RGB32, 1920, 1080, 60, 1},
    FrameFormat{MFVideoFormat_RGB32, 1920, 1080, 30, 1},
    FrameFormat{MFVideoFormat_RGB32, 1280, 720, 30, 1},
};

HRESULT createMediaType(const FrameFormat& f, IMFMediaType** out) {
    ComPtr<IMFMediaType> type;
    HRESULT hr = ::MFCreateMediaType(&type);
    if (FAILED(hr)) {
        return hr;
    }
    const bool nv12 = f.subtype == MFVideoFormat_NV12;
    const UINT32 stride = nv12 ? f.width : f.width * 4;
    const UINT32 size = nv12 ? f.width * f.height * 3 / 2 : f.width * f.height * 4;
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, f.subtype);
    ::MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, f.width, f.height);
    ::MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, f.rateNumerator, f.rateDenominator);
    ::MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    type->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE);
    type->SetUINT32(MF_MT_DEFAULT_STRIDE, stride);  // positive: top-down
    type->SetUINT32(MF_MT_SAMPLE_SIZE, size);
    *out = type.Detach();
    return S_OK;
}

HRESULT setDeviceStreamAttributes(IMFAttributes* attributes) {
    attributes->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE);
    attributes->SetUINT32(MF_DEVICESTREAM_STREAM_ID, 0);
    attributes->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1);
    return attributes->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES,
                                 MFFrameSourceTypes_Color);
}

}  // namespace

HRESULT MediaSource::RuntimeClassInitialize(IMFAttributes* activatorAttributes) {
    HRESULT hr = ::MFCreateAttributes(&attributes_, 8);
    if (SUCCEEDED(hr) && activatorAttributes != nullptr) {
        hr = activatorAttributes->CopyAllItems(attributes_.Get());
    }
    if (SUCCEEDED(hr)) hr = ::MFCreateEventQueue(&queue_);
    if (SUCCEEDED(hr)) hr = ::MFCreateAttributes(&streamAttributes_, 4);
    if (SUCCEEDED(hr)) hr = setDeviceStreamAttributes(streamAttributes_.Get());

    std::vector<ComPtr<IMFMediaType>> types(kFormats.size());
    std::vector<IMFMediaType*> raw;
    for (std::size_t i = 0; SUCCEEDED(hr) && i < kFormats.size(); ++i) {
        hr = createMediaType(kFormats[i], &types[i]);
        raw.push_back(types[i].Get());
    }

    ComPtr<IMFStreamDescriptor> streamDescriptor;
    if (SUCCEEDED(hr)) {
        hr = ::MFCreateStreamDescriptor(0, static_cast<DWORD>(raw.size()), raw.data(), &streamDescriptor);
    }
    if (SUCCEEDED(hr)) hr = setDeviceStreamAttributes(streamDescriptor.Get());
    ComPtr<IMFMediaTypeHandler> handler;
    if (SUCCEEDED(hr)) hr = streamDescriptor->GetMediaTypeHandler(&handler);
    if (SUCCEEDED(hr)) hr = handler->SetCurrentMediaType(raw[0]);

    IMFStreamDescriptor* descriptors[] = {streamDescriptor.Get()};
    if (SUCCEEDED(hr)) hr = ::MFCreatePresentationDescriptor(1, descriptors, &descriptor_);
    if (SUCCEEDED(hr)) hr = descriptor_->SelectStream(0);
    if (SUCCEEDED(hr)) {
        UINT32 count = 0;
        attributes_->GetCount(&count);
        UINT32 session = 0;
        const bool fromAttribute = SUCCEEDED(attributes_->GetUINT32(kProducerSessionAttribute, &session));
        if (!fromAttribute) session = ::WTSGetActiveConsoleSessionId();
        log(L"source", L"activator attributes=%u; producer session %lu (%s)", count, session,
            fromAttribute ? L"from camera attribute" : L"console session fallback");
        hr = Microsoft::WRL::MakeAndInitialize<MediaStream>(&stream_, this, streamDescriptor.Get(), session);
    }
    log(L"source", L"initialized hr=0x%08X (%zu media types)", hr, kFormats.size());
    return hr;
}

// ---- IMFMediaEventGenerator ----
STDMETHODIMP MediaSource::GetEvent(DWORD flags, IMFMediaEvent** event) {
    ComPtr<IMFMediaEventQueue> queue;
    {
        std::lock_guard lock(mutex_);
        if (shutdown_) return MF_E_SHUTDOWN;
        queue = queue_;
    }
    return queue->GetEvent(flags, event);  // may block: never under our lock
}
STDMETHODIMP MediaSource::BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) {
    std::lock_guard lock(mutex_);
    return shutdown_ ? MF_E_SHUTDOWN : queue_->BeginGetEvent(callback, state);
}
STDMETHODIMP MediaSource::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) {
    std::lock_guard lock(mutex_);
    return shutdown_ ? MF_E_SHUTDOWN : queue_->EndGetEvent(result, event);
}
STDMETHODIMP MediaSource::QueueEvent(MediaEventType type, REFGUID extendedType, HRESULT status,
                                     const PROPVARIANT* eventValue) {
    std::lock_guard lock(mutex_);
    return shutdown_ ? MF_E_SHUTDOWN : queue_->QueueEventParamVar(type, extendedType, status, eventValue);
}

// ---- IMFMediaSource ----
STDMETHODIMP MediaSource::GetCharacteristics(DWORD* characteristics) {
    if (characteristics == nullptr) return E_POINTER;
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    *characteristics = MFMEDIASOURCE_IS_LIVE;
    return S_OK;
}

STDMETHODIMP MediaSource::CreatePresentationDescriptor(IMFPresentationDescriptor** descriptor) {
    if (descriptor == nullptr) return E_POINTER;
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    return descriptor_->Clone(descriptor);
}

STDMETHODIMP MediaSource::Start(IMFPresentationDescriptor* descriptor, const GUID* timeFormat,
                                const PROPVARIANT* startPosition) {
    if (descriptor == nullptr || startPosition == nullptr) return E_INVALIDARG;
    if (timeFormat != nullptr && *timeFormat != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;

    BOOL selected = FALSE;
    ComPtr<IMFStreamDescriptor> streamDescriptor;
    HRESULT hr = descriptor->GetStreamDescriptorByIndex(0, &selected, &streamDescriptor);
    ComPtr<IMFMediaTypeHandler> handler;
    ComPtr<IMFMediaType> type;
    if (SUCCEEDED(hr)) hr = streamDescriptor->GetMediaTypeHandler(&handler);
    if (SUCCEEDED(hr)) hr = handler->GetCurrentMediaType(&type);
    if (FAILED(hr)) {
        log(L"source", L"Start: cannot read the selected media type hr=0x%08X", hr);
        return hr;
    }

    if (selected) {
        PROPVARIANT streamValue;
        ::PropVariantInit(&streamValue);
        streamValue.vt = VT_UNKNOWN;
        streamValue.punkVal = static_cast<IMFMediaStream*>(stream_.Get());
        hr = queue_->QueueEventParamVar(streamAnnounced_ ? MEUpdatedStream : MENewStream, GUID_NULL,
                                        S_OK, &streamValue);
        streamAnnounced_ = true;
        if (SUCCEEDED(hr)) hr = stream_->start(type.Get());
    }

    PROPVARIANT now;
    ::PropVariantInit(&now);
    now.vt = VT_I8;
    now.hVal.QuadPart = ::MFGetSystemTime();
    if (SUCCEEDED(hr)) hr = queue_->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &now);
    started_ = SUCCEEDED(hr);
    log(L"source", L"Start: selected=%d hr=0x%08X", selected, hr);
    return hr;
}

STDMETHODIMP MediaSource::Stop() {
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    HRESULT hr = stream_->stop();
    if (SUCCEEDED(hr)) hr = queue_->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr);
    started_ = false;
    log(L"source", L"Stop hr=0x%08X", hr);
    return hr;
}

STDMETHODIMP MediaSource::Pause() {
    return MF_E_INVALID_STATE_TRANSITION;  // live source: no pause
}

STDMETHODIMP MediaSource::Shutdown() {
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    shutdown_ = true;
    if (stream_) {
        stream_->shutdown();
        stream_.Reset();
    }
    queue_->Shutdown();
    log(L"source", L"Shutdown");
    return S_OK;
}

// ---- IMFMediaSourceEx ----
STDMETHODIMP MediaSource::GetSourceAttributes(IMFAttributes** attributes) {
    if (attributes == nullptr) return E_POINTER;
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    return attributes_.CopyTo(attributes);
}

STDMETHODIMP MediaSource::GetStreamAttributes(DWORD streamId, IMFAttributes** attributes) {
    if (attributes == nullptr) return E_POINTER;
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    if (streamId != 0) return MF_E_INVALIDSTREAMNUMBER;
    return streamAttributes_.CopyTo(attributes);
}

STDMETHODIMP MediaSource::SetD3DManager(IUnknown* manager) {
    // P3 experiment: does Frame Server hand us a D3D11 device (only offered
    // when MF_SA_D3D11_AWARE is set)? The prototype still delivers CPU samples.
    ComPtr<IMFDXGIDeviceManager> dxgi;
    if (manager != nullptr && SUCCEEDED(manager->QueryInterface(IID_PPV_ARGS(&dxgi)))) {
        HANDLE device = nullptr;
        if (SUCCEEDED(dxgi->OpenDeviceHandle(&device))) {
            ComPtr<IDXGIDevice> dxgiDevice;
            ComPtr<IDXGIAdapter> adapter;
            DXGI_ADAPTER_DESC desc{};
            if (SUCCEEDED(dxgi->GetVideoService(device, IID_PPV_ARGS(&dxgiDevice))) &&
                SUCCEEDED(dxgiDevice->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&desc))) {
                log(L"source", L"SetD3DManager: IMFDXGIDeviceManager on \"%s\" (LUID %08lX:%08lX)", desc.Description,
                    desc.AdapterLuid.HighPart, desc.AdapterLuid.LowPart);
            } else {
                log(L"source", L"SetD3DManager: IMFDXGIDeviceManager (adapter query failed)");
            }
            dxgi->CloseDeviceHandle(device);
        }
    } else {
        log(L"source", L"SetD3DManager(%p): not an IMFDXGIDeviceManager", static_cast<void*>(manager));
    }
    return S_OK;
}

// ---- IMFGetService ----
STDMETHODIMP MediaSource::GetService(REFGUID, REFIID, LPVOID* object) {
    if (object != nullptr) *object = nullptr;
    return MF_E_UNSUPPORTED_SERVICE;
}

// ---- IKsControl: no custom properties ----
STDMETHODIMP MediaSource::KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
STDMETHODIMP MediaSource::KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
STDMETHODIMP MediaSource::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

}  // namespace p4
