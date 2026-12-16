// Danji Cam — the tracking engine (M2.4, FR-09, ARCHITECTURE §4.4).
//
// Two threads share one job at a time (M2 plan, decision 3):
//  - the output thread (submit) owns the immediate context. When the tracking
//    thread is waiting, it publishes the finished result (drawing its matte),
//    then preprocesses the planned crops of the newest Clean frame into the
//    models' input textures and signals the input fence;
//  - the tracking thread runs the models (each waits for that fence on the
//    provider's queue), decodes on the CPU, updates the tracker and plans the
//    next crops.
// With one job in flight, the matte of result N is drawn before the inputs of
// run N + 1 are signalled, which the double-buffered GPU outputs require.
#include "detection.h"
#include "inference_runtime.h"
#include "landmarks.h"
#include "matte.h"
#include "preprocess.h"
#include "smoothing.h"
#include "tracker.h"

#include <danji/core/latest_value.h>
#include <danji/core/log.h>
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>
#include <danji/tracking/tracking_engine.h>

#include <ShlObj.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace danji::tracking {
namespace {

using namespace detail;
using namespace std::chrono_literals;

std::filesystem::path exeDir() {
    wchar_t path[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(path).parent_path();
}

std::filesystem::path defaultCacheDir() {
    PWSTR local = nullptr;
    std::filesystem::path dir;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
        dir = std::filesystem::path(local) / L"DanjiCam" / L"trt-cache";
    }
    ::CoTaskMemFree(local);
    return dir;
}

struct StageModel {
    const char*   file;
    Normalization norm;
};

constexpr std::array<StageModel, kStageCount> kStageModels{{
    {"face_detector.onnx", kFaceDetector.norm},
    {"face_landmarks.onnx", kZeroToOne},
    {"pose_detector.onnx", kPoseDetector.norm},
    {"pose_landmarks.onnx", kZeroToOne},
    {"hand_detector.onnx", kPalmDetector.norm},
    {"hand_landmarks.onnx", kZeroToOne},
    {"hand_landmarks.onnx", kZeroToOne},
    {"selfie_multiclass.onnx", kMinusOneToOne},
}};

constexpr std::size_t index(Stage s) noexcept { return static_cast<std::size_t>(s); }

float seconds(Duration d) noexcept { return std::chrono::duration<float>(d).count(); }
float millis(Duration d) noexcept { return std::chrono::duration<float, std::milli>(d).count(); }

// One part's smoother, with the capture time of its last sample.
struct PartSmoother {
    LandmarkSmoother         filter;
    std::optional<Timestamp> last;

    void apply(std::span<Landmark> points, Timestamp t) {
        filter.apply(points, last ? seconds(t - *last) : 0.f);
        last = t;
    }
    void reset() noexcept {
        filter.reset();
        last.reset();
    }
};

class TrackingEngine final : public ITrackingEngine {
public:
    TrackingEngine(gpu::GpuDevice& device, const TrackingEngineOptions& options)
        : device_(&device), options_(options), config_(options.config), pool_(device.device(), 8) {
        if (options_.modelDir.empty()) options_.modelDir = exeDir() / "models";
        if (options_.trtCacheDir.empty()) options_.trtCacheDir = defaultCacheDir();
        plan_.reserve(kStageCount);
        status_.state = TrackingState::Loading;
    }

    Result<void> init() {
        auto pre = Preprocessor::create(device_->device());
        if (!pre) return std::unexpected(pre.error());
        pre_ = std::move(*pre);
        auto matte = MatteRenderer::create(device_->device());
        if (!matte) return std::unexpected(matte.error());
        matte_ = std::move(*matte);
        thread_ = std::thread([this] { run(); });
        return {};
    }

    ~TrackingEngine() override {
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
        }
        wake_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    void submit(gpu::GpuFramePtr frame) override {
        std::lock_guard lock(mutex_);
        if (phase_ != Phase::Waiting) return;  // loading, unavailable or busy: latest-wins
        auto& ctx = device_->immediateContext();
        publish(ctx);
        if (!frame || !frame->srv || frame->id == lastFrame_ || plan_.empty()) return;
        const Timestamp now = Clock::now();
        if (config_.targetRateHz > 0.f && lastDispatch_ &&
            now - *lastDispatch_ < std::chrono::duration<float>(0.9f / config_.targetRateHz)) {
            return;
        }
        for (const Crop& crop : plan_) {
            InferenceModel& model = *models_[index(crop.stage)];
            const Roi roi = crop.roi.value_or(wholeFrameCrop(crop.stage, frame->size));
            pre_->run(ctx, *frame->srv.Get(), frame->size, roi, kStageModels[index(crop.stage)].norm,
                      *model.inputUav(), model.inputSize());
        }
        job_ = {runtime_->signalInputs(ctx), frame->id, frame->captureTime, frame->size};
        lastFrame_ = frame->id;
        lastDispatch_ = now;
        phase_ = Phase::Running;
        wake_.notify_one();
    }

    std::shared_ptr<const TrackingResult> latest() const override { return latest_.load(); }

    void configure(const TrackingConfig& config) override {
        std::lock_guard lock(mutex_);
        config_ = config;
    }

    TrackingStatus status() const override {
        std::lock_guard lock(statusMutex_);
        return status_;
    }

private:
    enum class Phase : std::uint8_t { Loading, Waiting, Running, Stopped };

    struct Job {
        std::uint64_t fence = 0;
        FrameId       frame{};
        Timestamp     captureTime{};
        Size2D        size{};
    };

    // A finished run, waiting for the output thread to draw its matte and publish it.
    struct Finished {
        std::shared_ptr<TrackingResult> result;
        GpuTensorView                   logits;
    };

    // ---- output thread (under mutex_)

    void publish(ID3D11DeviceContext4& ctx) {
        if (!finished_.result) return;
        auto result = std::move(finished_.result);
        if (finished_.logits.srv != nullptr) {
            runtime_->waitForOutputs(ctx, finished_.logits.fence);
            auto target = pool_.acquire({kSegmenterInput, gpu::PixelFormat::R8}, result->sourceFrame,
                                        result->sourceCaptureTime);
            if (target) {
                matte_->render(ctx, *finished_.logits.srv, *(*target)->rtv.Get(), kSegmenterInput);
                result->segmentation = std::move(*target);
            } else {
                result->degraded = true;  // every matte is held by consumers
                if (!matteExhaustedLogged_) log::warn("tracking: no free matte texture: {}", target.error().message);
                matteExhaustedLogged_ = true;
            }
        }
        finished_ = {};
        const Timestamp now = Clock::now();
        const float     latency = millis(now - result->sourceCaptureTime);
        const bool      degraded = result->degraded;
        latest_.store(std::move(result));

        latencies_[publishedInWindow_ % latencies_.size()] = latency;
        ++publishedInWindow_;
        std::lock_guard lock(statusMutex_);
        if (now - rateWindowStart_ >= 1s) {
            status_.rateHz = static_cast<float>(publishedInWindow_) / seconds(now - rateWindowStart_);
            // p95 over the window (the last 64 results at most); no allocation.
            const std::size_t n = std::min<std::size_t>(publishedInWindow_, latencies_.size());
            if (n > 0) {
                std::array<float, 64> sorted = latencies_;
                const std::size_t     k = std::min(n - 1, static_cast<std::size_t>(0.95 * static_cast<double>(n)));
                std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(k),
                                 sorted.begin() + static_cast<std::ptrdiff_t>(n));
                status_.latencyP95Ms = sorted[k];
            }
            publishedInWindow_ = 0;
            rateWindowStart_ = now;
        }
        status_.latencyMs = latency;
        status_.degraded = degraded;
    }

    // ---- tracking thread

    void run() {
        ::SetThreadDescription(::GetCurrentThread(), L"Danji Tracking");
        const HRESULT com = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (auto loaded = load(); !loaded && loaded.error().code == ErrorCode::Cancelled) {
            log::info("tracking: stopped while loading");
            std::lock_guard lock(mutex_);
            phase_ = Phase::Stopped;
        } else if (!loaded) {
            log::error("tracking: unavailable: {}", loaded.error().message);
            {
                std::lock_guard lock(statusMutex_);
                status_.state = TrackingState::Unavailable;
                status_.lastError = loaded.error().message;
            }
            std::lock_guard lock(mutex_);
            phase_ = Phase::Stopped;
        } else {
            loop();
        }
        // Models and runtime are released by the destructor, after the join.
        if (SUCCEEDED(com)) ::CoUninitialize();
    }

    Result<void> load() {
        const Timestamp start = Clock::now();
        RuntimeOptions runtimeOptions{.trtCacheDir = options_.trtCacheDir};
        if (!options_.allowTensorRt) runtimeOptions.preference = {Provider::DirectML};
        auto runtime = InferenceRuntime::create(*device_, runtimeOptions);
        if (!runtime) return std::unexpected(runtime.error());
        runtime_ = std::move(*runtime);
        for (std::size_t i = 0; i < kStageCount; ++i) {
            ModelOptions opts;
            if (static_cast<Stage>(i) == Stage::Segmenter) opts.gpuOutputs = {0};
            auto model = InferenceModel::load(*runtime_, options_.modelDir / kStageModels[i].file, opts);
            if (!model) return std::unexpected(model.error());
            models_[i] = std::move(*model);
            if (stopRequested()) return makeError(ErrorCode::Cancelled, "stopped while loading");
        }
        auto blendshapes = InferenceModel::load(*runtime_, options_.modelDir / "face_blendshapes.onnx");
        if (!blendshapes) return std::unexpected(blendshapes.error());
        blendshapes_ = std::move(*blendshapes);
        faceAnchors_ = ssdAnchors(kFaceDetector);
        poseAnchors_ = ssdAnchors(kPoseDetector);
        palmAnchors_ = ssdAnchors(kPalmDetector);
        blendshapeIn_.resize(kBlendshapeInputPoints * 2);
        log::info("tracking: {} models ready on {} in {:.1f} s", kStageCount + 1, providerName(runtime_->provider()),
                  seconds(Clock::now() - start));
        {
            std::lock_guard lock(statusMutex_);
            status_.state = TrackingState::Running;
            status_.provider = providerName(runtime_->provider());
        }
        std::lock_guard lock(mutex_);
        tracker_.plan(config_, plan_);
        rateWindowStart_ = Clock::now();
        phase_ = Phase::Waiting;
        return {};
    }

    bool stopRequested() {
        std::lock_guard lock(mutex_);
        return stop_;
    }

    void loop() {
        std::unique_lock lock(mutex_);
        for (;;) {
            wake_.wait(lock, [&] { return stop_ || phase_ == Phase::Running; });
            if (stop_) break;
            const Job          job = job_;
            const TrackingConfig config = config_;
            lock.unlock();  // plan_ and the models are the tracking thread's while Running

            Finished finished = process(job, config);

            lock.lock();
            finished_ = std::move(finished);
            tracker_.plan(config_, plan_);
            phase_ = Phase::Waiting;
            if (options_.onRunFinished) {
                lock.unlock();
                options_.onRunFinished();
                lock.lock();
            }
        }
        phase_ = Phase::Stopped;
    }

    void noteError(Stage stage, const Error& error) {
        ++errors_;
        if (errors_ == 1 || errors_ % 300 == 0) {
            log::warn("tracking: {} failed ({} errors so far): {}", kStageModels[index(stage)].file, errors_,
                      error.message);
        }
        std::lock_guard lock(statusMutex_);
        status_.lastError = error.message;
    }

    Finished process(const Job& job, const TrackingConfig& config) {
        const Timestamp start = Clock::now();
        auto            result = std::make_shared<TrackingResult>();
        result->sourceFrame = job.frame;
        result->sourceCaptureTime = job.captureTime;
        result->sourceSize = job.size;
        if (job.size != lastSize_) {
            if (lastSize_.width != 0) tracker_.reset();
            lastSize_ = job.size;
        }
        Finished finished;
        Subject  subject;
        std::array<std::optional<Hand>, kMaxHands> hands;
        std::array<float, kMaxHands>               handPresence{};

        for (const Crop& crop : plan_) {
            InferenceModel& model = *models_[index(crop.stage)];
            if (auto ran = model.run(job.fence); !ran) {
                noteError(crop.stage, ran.error());
                tracker_.lost(crop.stage);
                result->degraded = true;
                continue;
            }
            const Roi roi = crop.roi.value_or(wholeFrameCrop(crop.stage, job.size));
            switch (crop.stage) {
                case Stage::FaceDetector:
                    decodeDetections(kFaceDetector, faceAnchors_, model.output(0), model.output(1), roi, scratch_,
                                     detections_);
                    tracker_.faceDetected(detections_);
                    break;
                case Stage::PoseDetector:
                    decodeDetections(kPoseDetector, poseAnchors_, model.output(0), model.output(1), roi, scratch_,
                                     detections_);
                    tracker_.poseDetected(detections_);
                    break;
                case Stage::PalmDetector:
                    decodeDetections(kPalmDetector, palmAnchors_, model.output(0), model.output(1), roi, scratch_,
                                     detections_);
                    tracker_.palmsDetected(detections_);
                    break;
                case Stage::FaceLandmarks: {
                    const float presence = sigmoid(model.output(1)[0]);  // a logit (M2.3a parity)
                    Face        face;
                    decodeFace(model.output(0), presence, roi, job.size, face);
                    tracker_.faceObserved(face, presence, job.size);
                    if (!tracker_.faceRoi()) break;
                    if (config.expressionsEnabled) {
                        blendshapeInput(face, job.size, blendshapeIn_);  // from the raw mesh, as MediaPipe
                        if (auto bs = blendshapes_->runHost(blendshapeIn_); bs) {
                            applyBlendshapes(blendshapes_->output(0), face);
                        } else {
                            noteError(Stage::FaceLandmarks, bs.error());
                            result->degraded = true;
                        }
                    }
                    faceSmoother_.apply(face.landmarks, job.captureTime);
                    estimateHeadPose(face, job.size);
                    subject.face = std::move(face);
                    break;
                }
                case Stage::PoseLandmarks: {
                    const float           presence = model.output(1)[0];  // a probability
                    BodyPose              pose;
                    std::array<Point2, 2> alignment{};
                    decodePose(model.output(0), model.output(3), roi, job.size, pose, alignment);
                    tracker_.poseObserved(alignment, presence,
                                          poseSmoother_.last ? seconds(job.captureTime - *poseSmoother_.last) : 0.f);
                    if (!tracker_.poseRoi()) break;
                    poseSmoother_.apply(pose.joints, job.captureTime);
                    subject.body = pose;
                    break;
                }
                case Stage::HandLandmarks0:
                case Stage::HandLandmarks1: {
                    const std::size_t slot = crop.stage == Stage::HandLandmarks0 ? 0 : 1;
                    const float       presence = model.output(1)[0];  // a probability
                    Hand              hand;
                    decodeHand(model.output(0), presence, model.output(2)[0], /*mirrored=*/false, roi, job.size,
                               hand);
                    tracker_.handObserved(slot, hand, presence, job.size);
                    if (!tracker_.handRoi(slot)) break;
                    handSmoothers_[slot].apply(hand.landmarks, job.captureTime);
                    hands[slot] = hand;
                    handPresence[slot] = presence;
                    break;
                }
                case Stage::Segmenter: finished.logits = model.gpuOutput(0); break;
                case Stage::Count: break;
            }
        }
        // Smoothers restart when their part is lost.
        if (!subject.face) faceSmoother_.reset();
        if (!subject.body) poseSmoother_.reset();
        for (std::size_t i = 0; i < kMaxHands; ++i) {
            if (!hands[i]) handSmoothers_[i].reset();
        }
        // One hand per side. If both crops report the same side, the crop that held
        // it last run keeps it (so the side does not flip between two hands);
        // otherwise the more certain one.
        std::array<int, 2> sideSlot{-1, -1};
        for (std::size_t i = 0; i < kMaxHands; ++i) {
            if (!hands[i]) continue;
            const auto        s = static_cast<std::size_t>(hands[i]->handedness);
            const std::size_t other = 1 - i;
            if (sideSlot[s] >= 0) {
                const bool otherHeldIt = sideSlot_[s] == static_cast<int>(other);
                const bool iHeldIt = sideSlot_[s] == static_cast<int>(i);
                if (otherHeldIt || (!iHeldIt && handPresence[other] >= handPresence[i])) continue;
            }
            sideSlot[s] = static_cast<int>(i);
        }
        for (std::size_t s = 0; s < 2; ++s) {
            if (sideSlot[s] < 0) continue;
            (s == static_cast<std::size_t>(Handedness::Left) ? subject.leftHand : subject.rightHand) =
                hands[static_cast<std::size_t>(sideSlot[s])];
        }
        sideSlot_ = sideSlot;
        if (subject.face || subject.body || subject.leftHand || subject.rightHand) result->subject = std::move(subject);

        result->completedTime = Clock::now();
        {
            std::lock_guard lock(statusMutex_);
            status_.inferenceMs = millis(result->completedTime - start);
        }
        finished.result = std::move(result);
        return finished;
    }

    gpu::GpuDevice*       device_;
    TrackingEngineOptions options_;
    std::unique_ptr<Preprocessor>  pre_;
    std::unique_ptr<MatteRenderer> matte_;
    gpu::TexturePool               pool_;  // mattes

    // Shared between the threads, under mutex_. While Running, plan_ belongs to
    // the tracking thread; while Waiting, to the output thread (read only).
    mutable std::mutex      mutex_;
    std::condition_variable wake_;
    Phase                   phase_ = Phase::Loading;
    bool                    stop_ = false;
    TrackingConfig          config_;
    std::vector<Crop>       plan_;
    Job                     job_;
    Finished                finished_;

    // Output thread.
    FrameId                  lastFrame_{};
    std::optional<Timestamp> lastDispatch_;
    std::uint64_t            publishedInWindow_ = 0;
    std::array<float, 64>    latencies_{};
    Timestamp                rateWindowStart_{};
    bool                     matteExhaustedLogged_ = false;

    // Tracking thread (the runtime and models are read by the output thread only
    // after loading, which the mutex orders).
    std::unique_ptr<InferenceRuntime>                          runtime_;
    std::array<std::unique_ptr<InferenceModel>, kStageCount>   models_;
    std::unique_ptr<InferenceModel>                            blendshapes_;
    std::vector<Point2>                                        faceAnchors_, poseAnchors_, palmAnchors_;
    std::vector<Detection>                                     scratch_, detections_;
    std::vector<float>                                         blendshapeIn_;
    Tracker                                                    tracker_;
    PartSmoother                                               faceSmoother_, poseSmoother_;
    std::array<PartSmoother, kMaxHands>                        handSmoothers_;
    Size2D                                                     lastSize_{};
    std::array<int, 2>                                         sideSlot_{-1, -1};  // crop slot per Handedness last run
    std::uint64_t                                              errors_ = 0;

    LatestValue<TrackingResult> latest_;
    mutable std::mutex          statusMutex_;
    TrackingStatus              status_;

    std::thread thread_;  // last: started by init(), joined first
};

}  // namespace

Result<std::unique_ptr<ITrackingEngine>> createTrackingEngine(gpu::GpuDevice& device,
                                                              const TrackingEngineOptions& options) {
    auto engine = std::make_unique<TrackingEngine>(device, options);
    if (auto r = engine->init(); !r) return std::unexpected(r.error());
    return engine;
}

}  // namespace danji::tracking
