// P4 prototype (throwaway): COM objects of the virtual camera media source.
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

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace p4 {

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

class MediaSource;

// ---- Test pattern ---------------------------------------------------------
struct FrameFormat {
    GUID     subtype{};  // MFVideoFormat_NV12 or MFVideoFormat_RGB32
    UINT32   width = 0;
    UINT32   height = 0;
    UINT32   rateNumerator = 0;
    UINT32   rateDenominator = 1;
};

// Colour bars, a white bar moving 8 px per frame, and the frame number as 32
// black/white 16x16 blocks in the top-left corner (bit 31 first) so consumers
// can count drops. The static background is drawn once per format.
class TestPattern {
public:
    void configure(const FrameFormat& format);
    void render(std::uint64_t frameNumber, BYTE* scanline0, LONG pitch) const;

private:
    FrameFormat       format_{};
    UINT32            rowBytes_ = 0;
    UINT32            rows_ = 0;
    std::vector<BYTE> background_;
};

// High-resolution waitable timer used to pace delivery to the frame rate.
class FramePacer {
public:
    FramePacer() noexcept;
    ~FramePacer();
    FramePacer(const FramePacer&) = delete;
    FramePacer& operator=(const FramePacer&) = delete;
    // Blocks until `deadline` (MFGetSystemTime units, 100 ns).
    void waitUntil(LONGLONG deadline) const;

private:
    HANDLE timer_ = nullptr;
};

// ---- Stream -----------------------------------------------------------------
class MediaStream final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                          ChainInterfaces<IMFMediaStream2, IMFMediaStream, IMFMediaEventGenerator>,
                          IKsControl> {
public:
    HRESULT RuntimeClassInitialize(MediaSource* source, IMFStreamDescriptor* descriptor);

    // Source-side control (called with the source lock held).
    HRESULT start(IMFMediaType* type);
    HRESULT stop();
    void shutdown();

    // IMFMediaEventGenerator
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override;
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extendedType, HRESULT status,
                            const PROPVARIANT* eventValue) override;
    // IMFMediaStream
    STDMETHODIMP GetMediaSource(IMFMediaSource** source) override;
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** descriptor) override;
    STDMETHODIMP RequestSample(IUnknown* token) override;
    // IMFMediaStream2
    STDMETHODIMP SetStreamState(MF_STREAM_STATE state) override;
    STDMETHODIMP GetStreamState(MF_STREAM_STATE* state) override;
    // IKsControl
    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) override;
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) override;
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) override;

private:
    ObjectCounter                 counter_;
    std::mutex                    mutex_;
    ComPtr<IMFMediaSource>        source_;  // released on shutdown to break the cycle
    ComPtr<IMFStreamDescriptor>   descriptor_;
    ComPtr<IMFMediaEventQueue>    queue_;
    MF_STREAM_STATE               state_ = MF_STREAM_STATE_STOPPED;
    FrameFormat                   format_{};
    TestPattern                   pattern_;
    FramePacer                    pacer_;
    LONGLONG                      startTime_ = 0;       // MFGetSystemTime at start / resync
    std::uint64_t                 startFrame_ = 0;      // frame number at startTime_
    std::uint64_t                 nextScheduled_ = 0;   // next frame number to hand out
    std::uint64_t                 frameNumber_ = 0;     // frames delivered
    std::uint64_t                 resyncs_ = 0;
    bool                          shutdown_ = false;
};

// ---- Source -----------------------------------------------------------------
class MediaSource final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                          ChainInterfaces<IMFMediaSourceEx, IMFMediaSource, IMFMediaEventGenerator>,
                          IMFGetService, IKsControl> {
public:
    HRESULT RuntimeClassInitialize(IMFAttributes* activatorAttributes);

    // IMFMediaEventGenerator
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override;
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extendedType, HRESULT status,
                            const PROPVARIANT* eventValue) override;
    // IMFMediaSource
    STDMETHODIMP GetCharacteristics(DWORD* characteristics) override;
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** descriptor) override;
    STDMETHODIMP Start(IMFPresentationDescriptor* descriptor, const GUID* timeFormat,
                       const PROPVARIANT* startPosition) override;
    STDMETHODIMP Stop() override;
    STDMETHODIMP Pause() override;
    STDMETHODIMP Shutdown() override;
    // IMFMediaSourceEx
    STDMETHODIMP GetSourceAttributes(IMFAttributes** attributes) override;
    STDMETHODIMP GetStreamAttributes(DWORD streamId, IMFAttributes** attributes) override;
    STDMETHODIMP SetD3DManager(IUnknown* manager) override;
    // IMFGetService
    STDMETHODIMP GetService(REFGUID service, REFIID riid, LPVOID* object) override;
    // IKsControl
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
    bool                              started_ = false;
    bool                              streamAnnounced_ = false;
    bool                              shutdown_ = false;
};

// ---- Activator (the object Frame Server CoCreates) ---------------------------
class Activator final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFActivate> {
public:
    HRESULT RuntimeClassInitialize();

    // IMFActivate
    STDMETHODIMP ActivateObject(REFIID riid, void** object) override;
    STDMETHODIMP ShutdownObject() override;
    STDMETHODIMP DetachObject() override;

    // IMFAttributes: forwarded to an inner attribute store.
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

}  // namespace p4
