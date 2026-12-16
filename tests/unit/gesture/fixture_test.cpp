// Gestures from recorded Brio clips (M2.7): every fixture in tests/fixtures/gestures
// is replayed through the recognizer, and its Begin events must be exactly the
// gestures the clip was recorded to show, in order. Fixtures hold hand landmarks
// only (tools/models/make_gesture_fixture.py).
#include <danji/gesture/gesture.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace danji::gesture {
namespace {

using json = nlohmann::json;

tracking::Hand hand(const json& points, tracking::Handedness side) {
    tracking::Hand h;
    h.handedness = side;
    for (std::size_t i = 0; i < h.landmarks.size() && i < points.size(); ++i) {
        h.landmarks[i] = {points[i][0].get<float>(), points[i][1].get<float>(), 0.f, 1.f};
    }
    return h;
}

std::vector<std::filesystem::path> fixtures() {
    std::vector<std::filesystem::path> files;
    const std::filesystem::path dir = DANJI_GESTURE_FIXTURES;
    if (std::filesystem::exists(dir)) {
        for (const auto& entry : std::filesystem::directory_iterator(dir)) {
            if (entry.path().extension() == ".jsonl") files.push_back(entry.path());
        }
    }
    return files;
}

TEST(GestureFixtures, RecordedClipsGiveTheirGestures) {
    const auto files = fixtures();
    if (files.empty()) GTEST_SKIP() << "no fixtures in " << DANJI_GESTURE_FIXTURES;
    for (const auto& file : files) {
        SCOPED_TRACE(file.filename().string());
        std::ifstream in(file);
        std::string   line;
        ASSERT_TRUE(std::getline(in, line));
        const json header = json::parse(line);
        std::vector<std::string> expected;
        for (const auto& e : header["expect"]) {
            expected.push_back(e["gesture"].get<std::string>() +
                               (e["hand"].is_string() ? ":" + e["hand"].get<std::string>() : std::string()));
        }
        GestureRecognizer        rec;
        std::vector<std::string> begun;
        while (std::getline(in, line)) {
            const json frame = json::parse(line);
            tracking::TrackingResult r;
            r.sourceSize = {header["width"].get<std::uint32_t>(), header["height"].get<std::uint32_t>()};
            r.sourceCaptureTime =
                Timestamp{} + std::chrono::duration_cast<Duration>(std::chrono::duration<double>(frame["t"].get<double>()));
            if (frame.contains("left") || frame.contains("right")) {
                r.subject.emplace();
                if (frame.contains("left")) r.subject->leftHand = hand(frame["left"], tracking::Handedness::Left);
                if (frame.contains("right")) r.subject->rightHand = hand(frame["right"], tracking::Handedness::Right);
            }
            for (const auto& ev : rec.update(r)) {
                if (ev.phase != GesturePhase::Begin) continue;
                const bool withHand = std::ranges::any_of(header["expect"], [&](const json& e) {
                    return e["gesture"] == ev.gesture.value && e["hand"].is_string();
                });
                begun.push_back(ev.gesture.value +
                                (withHand && ev.hand ? (*ev.hand == tracking::Handedness::Left ? ":left" : ":right")
                                                     : std::string()));
            }
        }
        EXPECT_EQ(begun, expected);
    }
}

}  // namespace
}  // namespace danji::gesture
