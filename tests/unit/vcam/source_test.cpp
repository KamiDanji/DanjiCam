// danjicam_vcam.dll (M4.2), loaded in-process and driven the way the Frame Server
// drives it: class factory -> activator -> media source -> stream -> samples. No
// registration needed. The app side is a real TransportWriter.
#include <danji/vcam/transport_writer.h>
#include <danji/vcam/virtual_camera_ids.h>

#include <gtest/gtest.h>
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace danji::vcam {
namespace {

namespace tp = transport;

class VcamSource : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
        ASSERT_TRUE(SUCCEEDED(::MFStartup(MF_VERSION)));
        module_ = ::LoadLibraryW(DANJI_VCAM_DLL);
        ASSERT_NE(module_, nullptr) << "cannot load " << DANJI_VCAM_DLL;
        using GetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
        auto get = reinterpret_cast<GetClassObject>(::GetProcAddress(module_, "DllGetClassObject"));
        ASSERT_NE(get, nullptr);
        CLSID clsid{};
        ASSERT_TRUE(SUCCEEDED(::CLSIDFromString(kSourceClsid, &clsid)));
        ComPtr<IClassFactory> factory;
        ASSERT_TRUE(SUCCEEDED(get(clsid, IID_PPV_ARGS(&factory))));
        ASSERT_TRUE(SUCCEEDED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&activate_))));
        // As the app sets them on the camera: its session, and (tests) the name suffix.
        static int n = 0;
        suffix_ = std::format(L".srctest.{}.{}", ::GetCurrentProcessId(), n++);
        DWORD session = 0;
        ::ProcessIdToSessionId(::GetCurrentProcessId(), &session);
        GUID key{};
        ::CLSIDFromString(kSessionAttribute, &key);
        activate_->SetUINT32(key, session);
        ::CLSIDFromString(kNameSuffixAttribute, &key);
        activate_->SetString(key, suffix_.c_str());
        ASSERT_TRUE(SUCCEEDED(activate_->ActivateObject(IID_PPV_ARGS(&source_))));
    }
    void TearDown() override {
        if (source_) source_->Shutdown();
        source_.Reset();
        stream_.Reset();
        if (activate_) activate_->ShutdownObject();
        activate_.Reset();
        ::MFShutdown();
        // The DLL stays loaded: MF work queues may still hold its code briefly.
        ::CoUninitialize();
    }

    // Selects media type `index` and starts the source; returns the stream.
    void start(DWORD index) {
        ComPtr<IMFPresentationDescriptor> pd;
        ASSERT_TRUE(SUCCEEDED(source_->CreatePresentationDescriptor(&pd)));
        BOOL                        selected = FALSE;
        ComPtr<IMFStreamDescriptor> sd;
        ASSERT_TRUE(SUCCEEDED(pd->GetStreamDescriptorByIndex(0, &selected, &sd)));
        ComPtr<IMFMediaTypeHandler> handler;
        ASSERT_TRUE(SUCCEEDED(sd->GetMediaTypeHandler(&handler)));
        ComPtr<IMFMediaType> type;
        ASSERT_TRUE(SUCCEEDED(handler->GetMediaTypeByIndex(index, &type)));
        ASSERT_TRUE(SUCCEEDED(handler->SetCurrentMediaType(type.Get())));
        PROPVARIANT position;
        ::PropVariantInit(&position);
        ASSERT_TRUE(SUCCEEDED(source_->Start(pd.Get(), nullptr, &position)));
        ComPtr<IMFMediaEvent> event;
        ASSERT_TRUE(SUCCEEDED(source_->GetEvent(0, &event)));
        MediaEventType eventType = MEUnknown;
        event->GetType(&eventType);
        ASSERT_TRUE(eventType == MENewStream || eventType == MEUpdatedStream);
        PROPVARIANT value;
        ::PropVariantInit(&value);
        ASSERT_TRUE(SUCCEEDED(event->GetValue(&value)));
        stream_.Reset();
        ASSERT_TRUE(SUCCEEDED(value.punkVal->QueryInterface(IID_PPV_ARGS(&stream_))));
        ::PropVariantClear(&value);
        ASSERT_TRUE(SUCCEEDED(source_->GetEvent(0, &event)));  // MESourceStarted
        event->GetType(&eventType);
        EXPECT_EQ(eventType, MESourceStarted);
        ASSERT_TRUE(SUCCEEDED(stream_->GetEvent(0, &event)));  // MEStreamStarted
    }

    // Requests one sample and returns its bytes.
    std::vector<std::uint8_t> sample() {
        std::vector<std::uint8_t> bytes;
        EXPECT_TRUE(SUCCEEDED(stream_->RequestSample(nullptr)));
        ComPtr<IMFMediaEvent> event;
        if (FAILED(stream_->GetEvent(0, &event))) return bytes;
        MediaEventType type = MEUnknown;
        event->GetType(&type);
        EXPECT_EQ(type, MEMediaSample);
        PROPVARIANT value;
        ::PropVariantInit(&value);
        event->GetValue(&value);
        ComPtr<IMFSample> s;
        value.punkVal->QueryInterface(IID_PPV_ARGS(&s));
        ::PropVariantClear(&value);
        ComPtr<IMFMediaBuffer> buffer;
        s->ConvertToContiguousBuffer(&buffer);
        BYTE* data = nullptr;
        DWORD length = 0;
        buffer->Lock(&data, nullptr, &length);
        bytes.assign(data, data + length);
        buffer->Unlock();
        return bytes;
    }

    HMODULE                  module_ = nullptr;
    std::wstring             suffix_;
    ComPtr<IMFActivate>      activate_;
    ComPtr<IMFMediaSource>   source_;
    ComPtr<IMFMediaStream>   stream_;
};

TEST_F(VcamSource, OffersTheQ08FormatsNv12First) {
    ComPtr<IMFPresentationDescriptor> pd;
    ASSERT_TRUE(SUCCEEDED(source_->CreatePresentationDescriptor(&pd)));
    BOOL                        selected = FALSE;
    ComPtr<IMFStreamDescriptor> sd;
    ASSERT_TRUE(SUCCEEDED(pd->GetStreamDescriptorByIndex(0, &selected, &sd)));
    ComPtr<IMFMediaTypeHandler> handler;
    ASSERT_TRUE(SUCCEEDED(sd->GetMediaTypeHandler(&handler)));
    DWORD count = 0;
    handler->GetMediaTypeCount(&count);
    EXPECT_EQ(count, 6U);
    ComPtr<IMFMediaType> first;
    handler->GetMediaTypeByIndex(0, &first);
    GUID   subtype{};
    UINT32 w = 0, h = 0, num = 0, den = 0;
    first->GetGUID(MF_MT_SUBTYPE, &subtype);
    ::MFGetAttributeSize(first.Get(), MF_MT_FRAME_SIZE, &w, &h);
    ::MFGetAttributeRatio(first.Get(), MF_MT_FRAME_RATE, &num, &den);
    EXPECT_EQ(subtype, MFVideoFormat_NV12);
    EXPECT_EQ(w, 1920U);
    EXPECT_EQ(h, 1080U);
    EXPECT_EQ(num / den, 60U);
    DWORD characteristics = 0;
    source_->GetCharacteristics(&characteristics);
    EXPECT_TRUE(characteristics & MFMEDIASOURCE_IS_LIVE);
}

TEST_F(VcamSource, ShowsTheOfflineFrameAtTheNegotiatedRateWithoutTheApp) {
    start(0);  // NV12 1080p60
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<std::uint8_t> frame;
    for (int i = 0; i < 6; ++i) frame = sample();
    const auto elapsed = std::chrono::steady_clock::now() - t0;
    EXPECT_GE(elapsed, std::chrono::milliseconds(70));  // ~5 periods of 16.7 ms
    ASSERT_EQ(frame.size(), 1920u * 1080 * 3 / 2);
    // A dark card with light text: mostly dark luma, some bright pixels.
    const auto bright = std::count_if(frame.begin(), frame.begin() + 1920 * 1080, [](std::uint8_t y) { return y > 150; });
    const auto dark = std::count_if(frame.begin(), frame.begin() + 1920 * 1080, [](std::uint8_t y) { return y < 40; });
    EXPECT_GT(bright, 1000);
    EXPECT_GT(dark, 1920 * 1080 * 8 / 10);
}

TEST_F(VcamSource, DeliversTheAppsFramesInTheNegotiatedFormat) {
    auto writer = TransportWriter::create({.nameSuffix = suffix_});
    ASSERT_TRUE(writer.has_value()) << writer.error().message;
    start(0);
    const ConsumerRequest req = (*writer)->request();
    ASSERT_TRUE(req.streaming);
    EXPECT_EQ(req.format, tp::PixelFormat::NV12);
    EXPECT_EQ(req.width, 1920U);
    EXPECT_EQ(req.fpsNumerator, 60U);

    auto publish = [&](std::uint8_t value) {
        auto span = (*writer)->beginFrame(req.format, req.width, req.height);
        ASSERT_FALSE(span.empty());
        std::fill(span.begin(), span.end(), std::byte{value});
        (*writer)->endFrame();
    };
    publish(77);
    auto frame = sample();
    ASSERT_EQ(frame.size(), 1920u * 1080 * 3 / 2);
    EXPECT_TRUE(std::all_of(frame.begin(), frame.end(), [](std::uint8_t b) { return b == 77; }));
    publish(78);
    frame = sample();
    EXPECT_EQ(frame.front(), 78);
    frame = sample();  // nothing new for 2 periods: the newest frame again
    EXPECT_EQ(frame.front(), 78);
    const ConsumerCounters c = (*writer)->counters();
    EXPECT_EQ(c.delivered, 2U);
    EXPECT_EQ(c.repeated, 1U);
    EXPECT_EQ(c.offline, 0U);
    EXPECT_TRUE((*writer)->consumerAlive());

    // The consumer switches to 720p RGB32: the app is told, and its old-format frames are not shown.
    start(5);
    const ConsumerRequest switched = (*writer)->request();
    EXPECT_EQ(switched.format, tp::PixelFormat::RGB32);
    EXPECT_EQ(switched.width, 1280U);
    EXPECT_NE(switched.generation, req.generation);
    publish(79);  // still 1080p NV12
    frame = sample();
    ASSERT_EQ(frame.size(), 1280u * 720 * 4);
    EXPECT_NE(frame[0], 79);  // offline card
    auto span = (*writer)->beginFrame(tp::PixelFormat::RGB32, 1280, 720);
    std::fill(span.begin(), span.end(), std::byte{80});
    (*writer)->endFrame();
    frame = sample();
    EXPECT_TRUE(std::all_of(frame.begin(), frame.end(), [](std::uint8_t b) { return b == 80; }));

    // The app exits: the offline card at once.
    writer->reset();
    frame = sample();
    EXPECT_NE(frame[0], 80);
}

TEST_F(VcamSource, StopsAndShutsDownCleanly) {
    start(2);  // NV12 720p30
    (void)sample();
    EXPECT_TRUE(SUCCEEDED(source_->Stop()));
    EXPECT_EQ(stream_->RequestSample(nullptr), MF_E_MEDIA_SOURCE_WRONGSTATE);
    EXPECT_EQ(source_->Pause(), MF_E_INVALID_STATE_TRANSITION);
    EXPECT_TRUE(SUCCEEDED(source_->Shutdown()));
    EXPECT_EQ(source_->Shutdown(), MF_E_SHUTDOWN);
    EXPECT_EQ(stream_->RequestSample(nullptr), MF_E_SHUTDOWN);
    source_.Reset();
}

}  // namespace
}  // namespace danji::vcam
