#include "source.h"

namespace danji::vcam::source {

HRESULT Activator::RuntimeClassInitialize() { return ::MFCreateAttributes(&a_, 4); }

STDMETHODIMP Activator::ActivateObject(REFIID riid, void** object) {
    if (object == nullptr) return E_POINTER;
    *object = nullptr;
    std::lock_guard lock(mutex_);
    if (!source_) {
        const HRESULT hr = Microsoft::WRL::MakeAndInitialize<MediaSource>(&source_, a_.Get());
        if (FAILED(hr)) {
            log(L"creating the media source failed: 0x%08X", hr);
            return hr;
        }
    }
    return source_.CopyTo(riid, object);
}

STDMETHODIMP Activator::ShutdownObject() {
    std::lock_guard lock(mutex_);
    if (source_) {
        source_->Shutdown();
        source_.Reset();
    }
    return S_OK;
}

STDMETHODIMP Activator::DetachObject() {
    std::lock_guard lock(mutex_);
    source_.Reset();
    return S_OK;
}

}  // namespace danji::vcam::source
