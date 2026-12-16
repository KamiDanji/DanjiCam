// Danji Cam — canonical, model-independent tracking data (FR-09).
// Contract header: see docs/api/tracking.md. Model-specific layouts are mapped
// to these types inside src/tracking adapters (ADR-0007).
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_frame.h>

#include <array>
#include <optional>
#include <vector>

namespace danji::tracking {

// Normalized image coordinates: x,y in [0,1] relative to the source frame,
// z relative depth (model-defined scale, smaller = closer), confidence in [0,1].
struct Landmark {
    float x = 0.f, y = 0.f, z = 0.f;
    float confidence = 0.f;
};

enum class BodyJoint : std::uint8_t {
    Nose, LeftEyeInner, LeftEye, LeftEyeOuter, RightEyeInner, RightEye, RightEyeOuter,
    LeftEar, RightEar, MouthLeft, MouthRight,
    LeftShoulder, RightShoulder, LeftElbow, RightElbow, LeftWrist, RightWrist,
    LeftPinky, RightPinky, LeftIndex, RightIndex, LeftThumb, RightThumb,
    LeftHip, RightHip, LeftKnee, RightKnee, LeftAnkle, RightAnkle,
    LeftHeel, RightHeel, LeftFootIndex, RightFootIndex,
    Count
};

static_assert(static_cast<int>(BodyJoint::Count) == 33);

struct BodyPose {
    std::array<Landmark, static_cast<std::size_t>(BodyJoint::Count)> joints{};
};

enum class Handedness : std::uint8_t { Left, Right };

// 21-point hand layout: wrist, then 4 joints per finger (thumb..pinky), tip last.
inline constexpr std::size_t kHandLandmarkCount = 21;
struct Hand {
    Handedness handedness = Handedness::Right;
    std::array<Landmark, kHandLandmarkCount> landmarks{};
};

// Canonical expression channels (ARKit-style naming; values in [0,1]).
// Models without a channel report std::nullopt for it.
enum class Expression : std::uint8_t {
    EyeBlinkLeft, EyeBlinkRight, EyeWideLeft, EyeWideRight, EyeSquintLeft, EyeSquintRight,
    BrowDownLeft, BrowDownRight, BrowInnerUp, BrowOuterUpLeft, BrowOuterUpRight,
    JawOpen, MouthSmileLeft, MouthSmileRight, MouthFrownLeft, MouthFrownRight,
    MouthPucker, MouthFunnel, CheekPuff, TongueOut,
    Count
};

struct Face {
    std::vector<Landmark> landmarks;  // dense mesh; count is model-dependent, documented per model
    std::array<std::optional<float>, static_cast<std::size_t>(Expression::Count)> expressions{};
    // Head orientation (radians, camera space).
    float yaw = 0.f, pitch = 0.f, roll = 0.f;
};

// The primary subject (Q-06: one fully tracked person proposed).
struct Subject {
    std::optional<BodyPose> body;
    std::optional<Face>     face;
    std::optional<Hand>     leftHand;
    std::optional<Hand>     rightHand;
};

struct TrackingResult {
    FrameId   sourceFrame{};
    Timestamp sourceCaptureTime{};   // capture time of the analysed frame
    Timestamp completedTime{};       // when inference finished (latency = completed - capture)
    Size2D    sourceSize{};          // the analysed frame, for aspect correction of normalized x and y
    std::optional<Subject> subject;
    // Soft person matte, R8/R16F, GPU-resident; may be lower resolution than the frame.
    gpu::GpuFramePtr segmentation;
    bool degraded = false;           // partial result due to error or governor throttling
};

}  // namespace danji::tracking
