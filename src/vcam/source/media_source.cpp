#include "source.h"

#include <danji/vcam/virtual_camera_ids.h>

#include <ksmedia.h>

#include <cwctype>

namespace danji::vcam::source {
namespace {

HRESULT createMediaType(const MediaFormat& f, IMFMediaType** out) {
    ComPtr<IMFMediaType> type;
    HRESULT hr = ::MFCreateMediaType(&type);
    if (FAILED(hr)) return hr;
    const bool   nv12 = f.pixelFormat == transport::PixelFormat::NV12;
    const UINT32 stride = nv12 ? f.width : f.width * 4;
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, f.subtype);
    ::MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, f.width, f.height);
    ::MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, f.fpsNumerator, f.fpsDenominator);
    ::MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    type->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE);
    type->SetUINT32(MF_MT_DEFAULT_STRIDE, stride);  // positive: top-down
    type->SetUINT32(MF_MT_SAMPLE_SIZE, transport::frameBytes(f.pixelFormat, f.width, f.height));
    if (nv12) {
        // What the app renders (BT.709, limited range).
        type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
        type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
        type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    }
    *out = type.Detach();
    return S_OK;
}

HRESULT setDeviceStreamAttributes(IMFAttributes* attributes) {
    attributes->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE);
    attributes->SetUINT32(MF_DEVICESTREAM_STREAM_ID, 0);
    attributes->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1);
    return attributes->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color);
}

// The app's session (camera attribute); the console session if it is missing.
DWORD producerSession(IMFAttributes* attributes) {
    GUID   key{};
    UINT32 session = 0;
    if (SUCCEEDED(::CLSIDFromString(kSessionAttribute, &key)) && SUCCEEDED(attributes->GetUINT32(key, &session))) {
        return session;
    }
    return ::WTSGetActiveConsoleSessionId();
}

// Tests only: a suffix for the object names, validated (it ends up in an object path).
std::wstring nameSuffix(IMFAttributes* attributes) {
    GUID    key{};
    wchar_t value[40] = {};
    UINT32  length = 0;
    if (FAILED(::CLSIDFromString(kNameSuffixAttribute, &key)) ||
        FAILED(attributes->GetString(key, value, static_cast<UINT32>(std::size(value)), &length)) || length > 32) {
        return {};
    }
    for (UINT32 i = 0; i < length; ++i) {
        if (!std::iswalnum(value[i]) && value[i] != L'.' && value[i] != L'_') return {};
    }
    return std::wstring(value, length);
}

}  // namespace

HRESULT MediaSource::RuntimeClassInitialize(IMFAttributes* activatorAttributes) {
    HRESULT hr = ::MFCreateAttributes(&attributes_, 8);
    if (SUCCEEDED(hr) && activatorAttributes != nullptr) hr = activatorAttributes->CopyAllItems(attributes_.Get());
    if (SUCCEEDED(hr)) hr = ::MFCreateEventQueue(&queue_);
    if (SUCCEEDED(hr)) hr = ::MFCreateAttributes(&streamAttributes_, 4);
    if (SUCCEEDED(hr)) hr = setDeviceStreamAttributes(streamAttributes_.Get());

    const auto&                       formats = offeredFormats();
    std::vector<ComPtr<IMFMediaType>> types(formats.size());
    std::vector<IMFMediaType*>        raw;
    for (std::size_t i = 0; SUCCEEDED(hr) && i < formats.size(); ++i) {
        hr = createMediaType(formats[i], &types[i]);
        raw.push_back(types[i].Get());
    }
    ComPtr<IMFStreamDescriptor> streamDescriptor;
    if (SUCCEEDED(hr)) hr = ::MFCreateStreamDescriptor(0, static_cast<DWORD>(raw.size()), raw.data(), &streamDescriptor);
    if (SUCCEEDED(hr)) hr = setDeviceStreamAttributes(streamDescriptor.Get());
    ComPtr<IMFMediaTypeHandler> handler;
    if (SUCCEEDED(hr)) hr = streamDescriptor->GetMediaTypeHandler(&handler);
    if (SUCCEEDED(hr)) hr = handler->SetCurrentMediaType(raw[0]);
    IMFStreamDescriptor* descriptors[] = {streamDescriptor.Get()};
    if (SUCCEEDED(hr)) hr = ::MFCreatePresentationDescriptor(1, descriptors, &descriptor_);
    if (SUCCEEDED(hr)) hr = descriptor_->SelectStream(0);
    if (SUCCEEDED(hr)) {
        const DWORD session = producerSession(attributes_.Get());
        hr = Microsoft::WRL::MakeAndInitialize<MediaStream>(&stream_, this, streamDescriptor.Get(), session,
                                                            nameSuffix(attributes_.Get()));
    }
    if (FAILED(hr)) log(L"media source initialization failed: 0x%08X", hr);
    return hr;
}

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

    BOOL                        selected = FALSE;
    ComPtr<IMFStreamDescriptor> streamDescriptor;
    HRESULT                     hr = descriptor->GetStreamDescriptorByIndex(0, &selected, &streamDescriptor);
    ComPtr<IMFMediaTypeHandler> handler;
    ComPtr<IMFMediaType>        type;
    if (SUCCEEDED(hr)) hr = streamDescriptor->GetMediaTypeHandler(&handler);
    if (SUCCEEDED(hr)) hr = handler->GetCurrentMediaType(&type);
    if (FAILED(hr)) return hr;

    if (selected) {
        PROPVARIANT streamValue;
        ::PropVariantInit(&streamValue);
        streamValue.vt = VT_UNKNOWN;
        streamValue.punkVal = static_cast<IMFMediaStream*>(stream_.Get());
        hr = stream_->start(type.Get());  // validates the type first
        if (SUCCEEDED(hr)) {
            hr = queue_->QueueEventParamVar(streamAnnounced_ ? MEUpdatedStream : MENewStream, GUID_NULL, S_OK,
                                            &streamValue);
            streamAnnounced_ = true;
        }
    }
    PROPVARIANT now;
    ::PropVariantInit(&now);
    now.vt = VT_I8;
    now.hVal.QuadPart = ::MFGetSystemTime();
    if (SUCCEEDED(hr)) hr = queue_->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &now);
    return hr;
}

STDMETHODIMP MediaSource::Stop() {
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    HRESULT hr = stream_->stop();
    if (SUCCEEDED(hr)) hr = queue_->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr);
    return hr;
}

STDMETHODIMP MediaSource::Pause() { return MF_E_INVALID_STATE_TRANSITION; }  // live source

STDMETHODIMP MediaSource::Shutdown() {
    std::lock_guard lock(mutex_);
    if (shutdown_) return MF_E_SHUTDOWN;
    shutdown_ = true;
    if (stream_) {
        stream_->shutdown();
        stream_.Reset();
    }
    queue_->Shutdown();
    return S_OK;
}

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

// CPU samples only: a shared-texture path is deferred (P3: Frame Server never offered a device).
STDMETHODIMP MediaSource::SetD3DManager(IUnknown*) { return S_OK; }

STDMETHODIMP MediaSource::GetService(REFGUID, REFIID, LPVOID* object) {
    if (object != nullptr) *object = nullptr;
    return MF_E_UNSUPPORTED_SERVICE;
}

STDMETHODIMP MediaSource::KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
STDMETHODIMP MediaSource::KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
STDMETHODIMP MediaSource::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) {
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

}  // namespace danji::vcam::source
