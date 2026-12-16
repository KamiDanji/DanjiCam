// danjicam_vcam.dll: the Media Foundation media source of the "Danji Cam"
// virtual camera (ADR-0005, ARCHITECTURE §4.9). The Frame Server (LocalService,
// session 0) CoCreates the Activator; the source has one stream that copies the
// app's frames from the transport, or shows the offline frame when the app is
// not running. It never renders per request (P4 finding 3) and paces itself to
// the app's frames (finding 4). Built from the P3/P4 prototype.
//
// Built with the static C runtime and without danji_core: it must load in a
// system service on machines without the VC++ redistributable.
#pragma once

// IKsControl comes from devicetopology.h (MIDL, HRESULT-returning): mfidl.h
// pulls in Audioclient.h, which suppresses ks.h's own declaration.
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <devicetopology.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include "../transport_reader.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace danji::vcam::source {

using Microsoft::WRL::ChainInterfaces;
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

// Live COM object count, for DllCanUnloadNow.
extern std::atomic<long> g_objects;
struct ObjectCounter {
    ObjectCounter() noexcept { ++g_objects; }
    ~ObjectCounter() { --g_objects; }
    ObjectCounter(const ObjectCounter&) = delete;
    ObjectCounter& operator=(const ObjectCounter&) = delete;
};

// Application event log, source "DanjiCam" (readable unelevated with Get-WinEvent;
// the Frame Server host cannot write files the user created, P4 finding 5).
void log(const wchar_t* format, ...);

// The media types offered, in preference order (Q-08). NV12 first.
struct MediaFormat {
    GUID                   subtype{};
    transport::PixelFormat pixelFormat = transport::PixelFormat::None;
    UINT32                 width = 0, height = 0, fpsNumerator = 0, fpsDenominator = 1;
};
[[nodiscard]] const std::vector<MediaFormat>& offeredFormats();
// Reads a media type set by the consumer; false if it is not one we offer.
bool formatFromType(IMFMediaType* type, MediaFormat* out);

// "Danji Cam is not running", drawn once per format at stream start.
class OfflineFrame {
public:
    void prepare(const MediaFormat& format);
    void copyTo(const FrameDestination& dst) const noexcept;

private:
    std::vector<std::byte> pixels_;  // tightly packed in the format
    UINT32                 rowBytes_ = 0, rows_ = 0;
};

class FramePacer {
public:
    FramePacer() noexcept;
    ~FramePacer();
    FramePacer(const FramePacer&) = delete;
    FramePacer& operator=(const FramePacer&) = delete;
    void waitUntil(LONGLONG deadline) const;  // MFGetSystemTime units (100 ns)

private:
    HANDLE timer_ = nullptr;
};

class MediaSource;

class MediaStream final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                          ChainInterfaces<IMFMediaStream2, IMFMediaStream, IMFMediaEventGenerator>, IKsControl> {
public:
    HRESULT RuntimeClassInitialize(MediaSource* source, IMFStreamDescriptor* descriptor, DWORD session,
                                   std::wstring nameSuffix);

    // Called by the source with its lock held.
    HRESULT start(IMFMediaType* type);
    HRESULT stop();
    void    shutdown();

    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override;
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extendedType, HRESULT status,
                            const PROPVARIANT* eventValue) override;
    STDMETHODIMP GetMediaSource(IMFMediaSource** source) override;
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** descriptor) override;
    STDMETHODIMP RequestSample(IUnknown* token) override;
    STDMETHODIMP SetStreamState(MF_STREAM_STATE state) override;
    STDMETHODIMP GetStreamState(MF_STREAM_STATE* state) override;
    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) override;
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) override;
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) override;

private:
    ObjectCounter               counter_;
    std::mutex                  mutex_;
    ComPtr<IMFMediaSource>      source_;  // released on shutdown to break the cycle
    ComPtr<IMFStreamDescriptor> descriptor_;
    ComPtr<IMFMediaEventQueue>  queue_;
    MF_STREAM_STATE             state_ = MF_STREAM_STATE_STOPPED;
    MediaFormat                 format_{};
    OfflineFrame                offline_;
    FramePacer                  pacer_;
    TransportReader             reader_;
    DWORD                       session_ = 0;
    std::wstring                nameSuffix_;
    bool                        wasLive_ = false;
    bool                        countSkips_ = false;  // false across format switches
    std::uint64_t               lastSeq_ = 0;         // last app frame delivered
    LONGLONG                    lastDeliveryTime_ = 0;
    std::uint64_t               samples_ = 0;
    bool                        shutdown_ = false;
};

class MediaSource final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                          ChainInterfaces<IMFMediaSourceEx, IMFMediaSource, IMFMediaEventGenerator>, IMFGetService,
                          IKsControl> {
public:
    HRESULT RuntimeClassInitialize(IMFAttributes* activatorAttributes);

    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override;
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extendedType, HRESULT status,
                            const PROPVARIANT* eventValue) override;
    STDMETHODIMP GetCharacteristics(DWORD* characteristics) override;
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** descriptor) override;
    STDMETHODIMP Start(IMFPresentationDescriptor* descriptor, const GUID* timeFormat,
                       const PROPVARIANT* startPosition) override;
    STDMETHODIMP Stop() override;
    STDMETHODIMP Pause() override;
    STDMETHODIMP Shutdown() override;
    STDMETHODIMP GetSourceAttributes(IMFAttributes** attributes) override;
    STDMETHODIMP GetStreamAttributes(DWORD streamId, IMFAttributes** attributes) override;
    STDMETHODIMP SetD3DManager(IUnknown* manager) override;
    STDMETHODIMP GetService(REFGUID service, REFIID riid, LPVOID* object) override;
    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) override;
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) override;
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) override;

private:
    ObjectCounter                     counter_;
    std::mutex                        mutex_;
    ComPtr<IMFAttributes>             attributes_;
    ComPtr<IMFAttributes>             streamAttributes_;
    ComPtr<IMFMediaEventQueue>        queue_;
    ComPtr<IMFPresentationDescriptor> descriptor_;
    ComPtr<MediaStream>               stream_;
    bool                              streamAnnounced_ = false;
    bool                              shutdown_ = false;
};

// The object the Frame Server CoCreates. IMFAttributes forward to an inner store.
class Activator final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFActivate> {
public:
    HRESULT RuntimeClassInitialize();

    STDMETHODIMP ActivateObject(REFIID riid, void** object) override;
    STDMETHODIMP ShutdownObject() override;
    STDMETHODIMP DetachObject() override;

    STDMETHODIMP GetItem(REFGUID key, PROPVARIANT* v) override { return a_->GetItem(key, v); }
    STDMETHODIMP GetItemType(REFGUID key, MF_ATTRIBUTE_TYPE* type) override { return a_->GetItemType(key, type); }
    STDMETHODIMP CompareItem(REFGUID key, REFPROPVARIANT v, BOOL* result) override { return a_->CompareItem(key, v, result); }
    STDMETHODIMP Compare(IMFAttributes* theirs, MF_ATTRIBUTES_MATCH_TYPE type, BOOL* result) override { return a_->Compare(theirs, type, result); }
    STDMETHODIMP GetUINT32(REFGUID key, UINT32* v) override { return a_->GetUINT32(key, v); }
    STDMETHODIMP GetUINT64(REFGUID key, UINT64* v) override { return a_->GetUINT64(key, v); }
    STDMETHODIMP GetDouble(REFGUID key, double* v) override { return a_->GetDouble(key, v); }
    STDMETHODIMP GetGUID(REFGUID key, GUID* v) override { return a_->GetGUID(key, v); }
    STDMETHODIMP GetStringLength(REFGUID key, UINT32* length) override { return a_->GetStringLength(key, length); }
    STDMETHODIMP GetString(REFGUID key, LPWSTR v, UINT32 size, UINT32* length) override { return a_->GetString(key, v, size, length); }
    STDMETHODIMP GetAllocatedString(REFGUID key, LPWSTR* v, UINT32* length) override { return a_->GetAllocatedString(key, v, length); }
    STDMETHODIMP GetBlobSize(REFGUID key, UINT32* size) override { return a_->GetBlobSize(key, size); }
    STDMETHODIMP GetBlob(REFGUID key, UINT8* buffer, UINT32 size, UINT32* blobSize) override { return a_->GetBlob(key, buffer, size, blobSize); }
    STDMETHODIMP GetAllocatedBlob(REFGUID key, UINT8** buffer, UINT32* size) override { return a_->GetAllocatedBlob(key, buffer, size); }
    STDMETHODIMP GetUnknown(REFGUID key, REFIID riid, LPVOID* object) override { return a_->GetUnknown(key, riid, object); }
    STDMETHODIMP SetItem(REFGUID key, REFPROPVARIANT v) override { return a_->SetItem(key, v); }
    STDMETHODIMP DeleteItem(REFGUID key) override { return a_->DeleteItem(key); }
    STDMETHODIMP DeleteAllItems() override { return a_->DeleteAllItems(); }
    STDMETHODIMP SetUINT32(REFGUID key, UINT32 v) override { return a_->SetUINT32(key, v); }
    STDMETHODIMP SetUINT64(REFGUID key, UINT64 v) override { return a_->SetUINT64(key, v); }
    STDMETHODIMP SetDouble(REFGUID key, double v) override { return a_->SetDouble(key, v); }
    STDMETHODIMP SetGUID(REFGUID key, REFGUID v) override { return a_->SetGUID(key, v); }
    STDMETHODIMP SetString(REFGUID key, LPCWSTR v) override { return a_->SetString(key, v); }
    STDMETHODIMP SetBlob(REFGUID key, const UINT8* buffer, UINT32 size) override { return a_->SetBlob(key, buffer, size); }
    STDMETHODIMP SetUnknown(REFGUID key, IUnknown* v) override { return a_->SetUnknown(key, v); }
    STDMETHODIMP LockStore() override { return a_->LockStore(); }
    STDMETHODIMP UnlockStore() override { return a_->UnlockStore(); }
    STDMETHODIMP GetCount(UINT32* count) override { return a_->GetCount(count); }
    STDMETHODIMP GetItemByIndex(UINT32 index, GUID* key, PROPVARIANT* v) override { return a_->GetItemByIndex(index, key, v); }
    STDMETHODIMP CopyAllItems(IMFAttributes* destination) override { return a_->CopyAllItems(destination); }

private:
    ObjectCounter         counter_;
    std::mutex            mutex_;
    ComPtr<IMFAttributes> a_;
    ComPtr<MediaSource>   source_;
};

}  // namespace danji::vcam::source
