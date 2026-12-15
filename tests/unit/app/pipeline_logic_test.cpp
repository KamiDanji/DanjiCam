// Pure pipeline helpers and the Subscription guarantee of CallbackList.
#include "callback_list.h"
#include "pipeline_logic.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

using namespace std::chrono_literals;

namespace danji::app::detail {
namespace {

using capture::CameraEncoding;
using capture::CameraMode;

CameraMode mode(std::uint32_t w, std::uint32_t h, std::uint32_t fps, std::uint32_t den = 1) {
    return {.size = {w, h}, .rate = {fps, den}, .encoding = CameraEncoding::NV12};
}

// Brio-like list, largest and fastest first.
const std::vector<CameraMode> kBrio = {
    mode(4096, 2160, 30), mode(3840, 2160, 30), mode(2560, 1440, 30), mode(1920, 1080, 60),
    mode(1920, 1080, 30), mode(1280, 720, 90),  mode(1280, 720, 60),  mode(640, 480, 30),
};

TEST(PickDefaultMode, PrefersTheOutputSizeAtTheOutputRate) {
    EXPECT_EQ(pickDefaultMode(kBrio, {}), mode(1920, 1080, 60));
}

TEST(PickDefaultMode, AcceptsNtscRates) {
    const std::vector modes{mode(1920, 1080, 30), mode(1920, 1080, 60000, 1001)};
    EXPECT_EQ(pickDefaultMode(modes, {}), mode(1920, 1080, 60000, 1001));
}

TEST(PickDefaultMode, FallsBackToTheOutputSizeAtAnyRate) {
    const std::vector modes{mode(3840, 2160, 30), mode(1920, 1080, 30), mode(1280, 720, 60)};
    EXPECT_EQ(pickDefaultMode(modes, {}), mode(1920, 1080, 30));
}

TEST(PickDefaultMode, OtherwiseTheFastestModeNoTallerThanTheOutput) {
    const std::vector modes{mode(3840, 2160, 30), mode(1280, 720, 30), mode(640, 480, 60)};
    EXPECT_EQ(pickDefaultMode(modes, {}), mode(640, 480, 60));
    const std::vector bigOnly{mode(3840, 2160, 30)};
    EXPECT_EQ(pickDefaultMode(bigOnly, {}), mode(3840, 2160, 30));
    EXPECT_FALSE(pickDefaultMode({}, {}).has_value());
}

TEST(FindMode, MatchesSizeAndRateIgnoringEncoding) {
    auto wanted = mode(1280, 720, 60);
    wanted.encoding = CameraEncoding::MJPEG;
    EXPECT_EQ(findMode(kBrio, wanted), mode(1280, 720, 60));
    EXPECT_FALSE(findMode(kBrio, mode(1280, 720, 15)).has_value());
}

TEST(ChooseMode, WantedModeWhenOfferedOtherwiseTheDefault) {
    // The Brio at USB 2 speed: no 1080p60 or 4K.
    const std::vector usb2{mode(1920, 1080, 30), mode(1280, 720, 30), mode(640, 480, 30)};
    const auto wanted = mode(3840, 2160, 30);
    EXPECT_EQ(chooseMode(usb2, wanted, {}), mode(1920, 1080, 30));
    EXPECT_EQ(chooseMode(kBrio, wanted, {}), wanted);  // back at full speed
    EXPECT_EQ(chooseMode(kBrio, std::nullopt, {}), mode(1920, 1080, 60));
}

TEST(SameDevice, IgnoresCase) {
    EXPECT_TRUE(sameDevice(L"\\\\?\\USB#VID_046D&PID_085E", L"\\\\?\\usb#vid_046d&pid_085e"));
    EXPECT_FALSE(sameDevice(L"\\\\?\\usb#vid_046d", L"\\\\?\\usb#vid_046e"));
    EXPECT_FALSE(sameDevice(L"abc", L"abcd"));
}

TEST(PickDefaultCamera, PrefersLogitech) {
    const capture::CameraDeviceInfo other{.symbolicLink = L"a", .friendlyName = L"Integrated", .usbVendorId = 0x1234};
    const capture::CameraDeviceInfo brio{.symbolicLink = L"b", .friendlyName = L"BRIO", .usbVendorId = 0x046D};
    EXPECT_EQ(pickDefaultCamera({other, brio})->symbolicLink, L"b");
    EXPECT_EQ(pickDefaultCamera({other})->symbolicLink, L"a");
    EXPECT_FALSE(pickDefaultCamera({}).has_value());
}

TEST(Hotkey, DefaultIsCtrlAlt0) {
    EXPECT_EQ(hotkeyDisplay(defaultEmergencyHotkey()), "Ctrl+Alt+0");
    EXPECT_EQ(hotkeyDisplay({.modifiers = 0x0004 | 0x0008, .virtualKey = 0x7B}), "Shift+Win+F12");
}

TEST(DroppedFrames, Saturates) {
    EXPECT_EQ(droppedFrames(10, 7), 3U);
    EXPECT_EQ(droppedFrames(7, 10), 0U);
}

TEST(Utf8, Converts) { EXPECT_EQ(utf8(L"Café"), "Caf\xc3\xa9"); }

TEST(CallbackList, InvokesUntilCancelled) {
    CallbackList<int> list;
    int sum = 0;
    auto sub = list.add([&](const int& v) { sum += v; });
    list.invoke(2);
    sub.reset();
    list.invoke(5);
    EXPECT_EQ(sum, 2);
    EXPECT_EQ(list.size(), 0U);
}

TEST(CallbackList, CancelFromInsideTheCallbackDoesNotDeadlock) {
    CallbackList<int> list;
    int calls = 0;
    Subscription sub;
    sub = list.add([&](const int&) {
        ++calls;
        sub.reset();
    });
    list.invoke(1);
    list.invoke(1);
    EXPECT_EQ(calls, 1);
}

TEST(CallbackList, CancelWaitsForARunningCallback) {
    CallbackList<int> list;
    std::atomic<bool> inside{false}, finished{false};
    auto sub = list.add([&](const int&) {
        inside = true;
        std::this_thread::sleep_for(50ms);
        finished = true;
    });
    std::thread publisher([&] { list.invoke(1); });
    while (!inside) std::this_thread::yield();
    sub.reset();
    EXPECT_TRUE(finished);  // reset() returned only after the callback finished
    publisher.join();
}

}  // namespace
}  // namespace danji::app::detail
