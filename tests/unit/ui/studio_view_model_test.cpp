// Unit tests for StudioViewModel <-> EngineController + Subscription contract (ADR-0008).
#include "preset_store.h"
#include "studio_view_model.h"
#include "synthetic_engine_controller.h"

#include <QImage>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace danji::ui {
namespace {

struct ScopedTempPath {
    std::filesystem::path path;
    explicit ScopedTempPath(const std::string& name)
        : path(std::filesystem::temp_directory_path() / name) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    ~ScopedTempPath() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

TEST(StudioViewModelTest, LoadsInitialEngineSnapshotsAndCatalog) {
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"));

    EXPECT_TRUE(vm.cameraConnected());
    EXPECT_FALSE(vm.filteredEffects().isEmpty());
    EXPECT_EQ(vm.layers().size(), 2);
    EXPECT_FALSE(vm.cleanOutput());
    EXPECT_EQ(vm.effectiveSourceText(), QStringLiteral("PROCESSED"));
    EXPECT_EQ(vm.outputFaultState(), QStringLiteral("None"));
    EXPECT_TRUE(vm.emergencyHotkeyRegistered());
    EXPECT_EQ(vm.emergencyHotkeyDisplay(), QStringLiteral("Ctrl+Alt+0"));
}

TEST(StudioViewModelTest, CleanToggleIsIndependentOfDisappearanceState) {
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"));

    vm.toggleDisappear();
    EXPECT_TRUE(vm.disappeared());
    EXPECT_FALSE(vm.cleanOutput());

    // Emergency Clean toggle must not alter PresenceState (EM-04).
    vm.toggleCleanOutput();
    EXPECT_TRUE(vm.cleanOutput());
    EXPECT_EQ(vm.effectiveSourceText(), QStringLiteral("CLEAN"));
    EXPECT_TRUE(vm.disappeared());

    vm.toggleCleanOutput();
    EXPECT_FALSE(vm.cleanOutput());
    EXPECT_TRUE(vm.disappeared());
}

TEST(StudioViewModelTest, OutputFaultLatchedClearsOnResumeProcessed) {
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"));

    controller.simulateOutputFault(app::OutputFault::Latched, "Compositor timeout");
    EXPECT_TRUE(vm.cleanOutput());
    EXPECT_EQ(vm.effectiveSourceText(), QStringLiteral("CLEAN"));
    EXPECT_EQ(vm.requestedSourceText(), QStringLiteral("PROCESSED"));
    EXPECT_EQ(vm.outputFaultState(), QStringLiteral("Latched"));
    EXPECT_EQ(vm.lastFaultText(), QStringLiteral("Compositor timeout"));

    vm.resumeProcessedOutput();
    EXPECT_FALSE(vm.cleanOutput());
    EXPECT_EQ(vm.outputFaultState(), QStringLiteral("None"));
    EXPECT_TRUE(vm.lastFaultText().isEmpty());
}

TEST(StudioViewModelTest, LayerEditsRoundTripThroughEngineController) {
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"));

    const auto initialCount = vm.layers().size();
    vm.addLayer(QStringLiteral("danji.sakura_petals"));
    EXPECT_EQ(vm.layers().size(), initialCount + 1);
    EXPECT_EQ(controller.layerStack().layers.size(), static_cast<std::size_t>(initialCount + 1));

    const QString addedId = vm.selectedLayerId();
    vm.setLayerOpacity(addedId, 0.5);
    EXPECT_NEAR(controller.layerStack().layers.back().opacity, 0.5f, 1e-4f);

    vm.triggerEffect(addedId);
    EXPECT_EQ(controller.triggerCount(), 1U);

    vm.removeLayer(addedId);
    EXPECT_EQ(vm.layers().size(), initialCount);
}

TEST(StudioViewModelTest, SubscriptionsCancelSafelyOnViewModelDestruction) {
    SyntheticEngineController controller;
    {
        StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"));
        vm.setPreviewEnabled(false);
        EXPECT_FALSE(controller.previewEnabled());
        vm.captureBackgroundPlate();
        EXPECT_TRUE(vm.hasBackgroundPlate());
    }
    // Engine mutations after StudioViewModel destruction must not touch dead subscribers.
    controller.setOutputSource(output::OutputSource::Clean);
    controller.clearBackgroundPlate();
    controller.setLayerStack(vfx::LayerStack{});
    EXPECT_EQ(controller.status().effectiveSource, output::OutputSource::Clean);
}

TEST(StudioViewModelTest, PresetsApplySaveAndDeleteUserPresets) {
    ScopedTempPath store("danjicam_test_presets_basic.json");
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                       store.path);

    ASSERT_GE(vm.presets().size(), 4);
    vm.applyPreset(QStringLiteral("builtin.sakura_breeze"));
    EXPECT_EQ(vm.layers().size(), 3);

    const auto countBefore = vm.presets().size();
    vm.saveCurrentAsPreset(QStringLiteral("My Stream Look"));
    ASSERT_EQ(vm.presets().size(), countBefore + 1);

    const QString userId = vm.presets().last().toMap().value(QStringLiteral("id")).toString();
    vm.deletePreset(userId);
    EXPECT_EQ(vm.presets().size(), countBefore);

    // Built-in presets cannot be deleted.
    vm.deletePreset(QStringLiteral("builtin.romantic_hearts"));
    EXPECT_EQ(vm.presets().size(), countBefore);
}

TEST(StudioViewModelTest, AssetImporterValidatesFormatAndExistence) {
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"));

    EXPECT_FALSE(vm.importAssetFromPath(QStringLiteral("")));
    EXPECT_FALSE(vm.assetImportError().isEmpty());

    EXPECT_FALSE(vm.importAssetFromPath(QStringLiteral("C:/nonexistent/file.png")));
    EXPECT_FALSE(vm.assetImportError().isEmpty());
}

TEST(StudioViewModelTest, CameraModesControlsAndHotkeyRebindForwardToEngine) {
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"));

    ASSERT_GE(vm.availableCameraModes().size(), 2);
    vm.selectCameraMode(1);  // 3840x2160 @ 30 fps
    ASSERT_TRUE(controller.status().cameraMode.has_value());
    EXPECT_EQ(controller.status().cameraMode->size.width, 3840U);

    vm.setCameraControl(QStringLiteral("ExposureAuto"), 0);
    auto expAuto = controller.cameraControl(capture::CameraControl::ExposureAuto);
    ASSERT_TRUE(expAuto.has_value());
    EXPECT_EQ(*expAuto, 0);

    vm.setEmergencyHotkeyPreset(QStringLiteral("Ctrl+Alt+9"), 3, 57);
    EXPECT_EQ(vm.emergencyHotkeyDisplay(), QStringLiteral("Ctrl+Alt+9"));
    EXPECT_EQ(controller.status().emergencyHotkey.virtualKey, 57U);
}

TEST(StudioViewModelTest, GestureMappingsAddUpdateRemoveAndRejectDisallowedActions) {
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"));

    // M2.5 built-in catalog exposes 9 gestures with accurate supportsHold metadata.
    ASSERT_EQ(vm.availableGestures().size(), 9);
    bool foundWave = false;
    for (const auto& entry : vm.availableGestures()) {
        const auto m = entry.toMap();
        if (m.value(QStringLiteral("id")).toString() == QStringLiteral("builtin.wave")) {
            foundWave = true;
            EXPECT_FALSE(m.value(QStringLiteral("supportsHold")).toBool());
        }
    }
    EXPECT_TRUE(foundWave);

    const auto initialCount = vm.gestureMappings().size();
    ASSERT_GE(initialCount, 3);

    // Emergency Clean-Camera must never be mappable to gestures (ADR-0010, Q-05).
    EXPECT_FALSE(vm.addGestureMapping(QStringLiteral("builtin.fist"), QStringLiteral("Begin"),
                                      QStringLiteral("EmergencyClean"), QString(), 0.8, 500));
    EXPECT_EQ(vm.gestureMappings().size(), initialCount);

    // Valid mapping forwards to EngineController::setGestureMappings.
    EXPECT_TRUE(vm.addGestureMapping(QStringLiteral("builtin.peace"), QStringLiteral("Begin"),
                                     QStringLiteral("SwitchPreset"),
                                     QStringLiteral("builtin.sakura_breeze"), 0.85, 750));
    ASSERT_EQ(vm.gestureMappings().size(), initialCount + 1);
    EXPECT_EQ(controller.gestureMappings().size(), static_cast<std::size_t>(initialCount + 1));

    const int lastIdx = static_cast<int>(vm.gestureMappings().size()) - 1;
    vm.updateGestureMappingConfidence(lastIdx, 0.90);
    vm.updateGestureMappingCooldown(lastIdx, 1200);
    EXPECT_NEAR(controller.gestureMappings().back().minConfidence, 0.90f, 1e-4f);
    EXPECT_EQ(controller.gestureMappings().back().cooldown, std::chrono::milliseconds(1200));

    vm.removeGestureMapping(lastIdx);
    EXPECT_EQ(vm.gestureMappings().size(), initialCount);
}

TEST(StudioViewModelTest, M1CameraStatusTelemetryAndPreferFrameRateToggle) {
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"));

    EXPECT_EQ(vm.cameraStatusText(), QStringLiteral("Running"));
    EXPECT_EQ(vm.cameraStatusLevel(), QStringLiteral("ok"));
    EXPECT_NEAR(vm.captureFps(), 60.0, 0.1);
    EXPECT_EQ(vm.droppedFrames(), 0U);
    EXPECT_TRUE(vm.emergencyHotkeySupported());
    EXPECT_FALSE(vm.emergencyHotkeyConflict());

    // Issue #30: Prefer Frame Rate binds to CameraControl::PreferFrameRate (0/1).
    EXPECT_TRUE(vm.preferFrameRateSupported());
    EXPECT_TRUE(vm.preferFrameRate());
    vm.setPreferFrameRate(false);
    EXPECT_FALSE(vm.preferFrameRate());
    auto pfr = controller.cameraControl(capture::CameraControl::PreferFrameRate);
    ASSERT_TRUE(pfr.has_value());
    EXPECT_EQ(*pfr, 0);

    vm.setPreferFrameRate(true);
    EXPECT_TRUE(vm.preferFrameRate());
}

TEST(StudioViewModelTest, UndoRedoLayerEditsAndSliderCoalescing) {
    ScopedTempPath store("danjicam_test_undo_redo.json");
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                       store.path);

    EXPECT_FALSE(vm.canUndo());
    EXPECT_FALSE(vm.canRedo());
    const auto initialCount = vm.layers().size();

    // Add a layer -> undo -> redo.
    vm.addLayer(QStringLiteral("danji.sakura_petals"));
    ASSERT_EQ(vm.layers().size(), initialCount + 1);
    EXPECT_TRUE(vm.canUndo());
    EXPECT_EQ(vm.undoLabel(), QStringLiteral("Add Layer"));

    const QString addedId = vm.selectedLayerId();
    vm.undo();
    EXPECT_EQ(vm.layers().size(), initialCount);
    EXPECT_FALSE(vm.canUndo());
    EXPECT_TRUE(vm.canRedo());
    EXPECT_EQ(vm.redoLabel(), QStringLiteral("Add Layer"));

    vm.redo();
    ASSERT_EQ(vm.layers().size(), initialCount + 1);
    EXPECT_EQ(vm.selectedLayerId(), addedId);
    EXPECT_FALSE(vm.canRedo());

    // Rapid slider drags on opacity coalesce into a single undo entry.
    vm.setLayerOpacity(addedId, 0.80);
    vm.setLayerOpacity(addedId, 0.55);
    vm.setLayerOpacity(addedId, 0.30);
    EXPECT_NEAR(vm.selectedLayerInfo().value(QStringLiteral("opacity")).toDouble(), 0.30, 1e-4);

    vm.undo();
    EXPECT_NEAR(vm.selectedLayerInfo().value(QStringLiteral("opacity")).toDouble(), 1.0, 1e-4);
    EXPECT_TRUE(vm.canRedo());

    // Making a new edit after undo clears the redo stack.
    vm.setLayerBlendMode(addedId, QStringLiteral("Screen"));
    EXPECT_FALSE(vm.canRedo());
    EXPECT_EQ(vm.undoLabel(), QStringLiteral("Blend Mode"));
}

TEST(StudioViewModelTest, UserPresetsPersistAcrossReloadAndImportExportJson) {
    ScopedTempPath store("danjicam_test_presets_persist.json");
    ScopedTempPath exported("danjicam_test_preset_export.json");
    ScopedTempPath malformed("danjicam_test_preset_bad.json");

    {
        SyntheticEngineController controller;
        StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                           store.path);
        vm.applyPreset(QStringLiteral("builtin.power_up"));
        const QString topId = vm.selectedLayerId();
        vm.setLayerOpacity(topId, 0.65);
        vm.saveCurrentAsPreset(QStringLiteral("Night Stream"));
        ASSERT_TRUE(std::filesystem::exists(store.path));

        const QString savedId = vm.presets().last().toMap().value(QStringLiteral("id")).toString();
        EXPECT_TRUE(vm.exportPresetToPath(savedId, QString::fromStdWString(exported.path.wstring())));
        ASSERT_TRUE(std::filesystem::exists(exported.path));
    }

    // Reload in a fresh StudioViewModel and verify persisted user preset survived restart.
    {
        SyntheticEngineController controller;
        StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                           store.path);
        const auto list = vm.presets();
        ASSERT_GE(list.size(), 5);
        const auto last = list.last().toMap();
        EXPECT_EQ(last.value(QStringLiteral("name")).toString(), QStringLiteral("Night Stream"));
        EXPECT_FALSE(last.value(QStringLiteral("builtin")).toBool());
        EXPECT_EQ(last.value(QStringLiteral("layerCount")).toInt(), 2);

        vm.applyPreset(last.value(QStringLiteral("id")).toString());
        EXPECT_NEAR(vm.selectedLayerInfo().value(QStringLiteral("opacity")).toDouble(), 0.65, 1e-3);

        // Import the exported standalone JSON into the store.
        const auto beforeImport = vm.presets().size();
        EXPECT_TRUE(vm.importPresetFromPath(QString::fromStdWString(exported.path.wstring())));
        EXPECT_EQ(vm.presets().size(), beforeImport + 1);
    }

    // Malformed JSON fails gracefully without crashing.
    {
        std::ofstream ofs(malformed.path);
        ofs << "{ not valid json";
    }
    const auto badLoad = loadPresetsFromFile(malformed.path);
    EXPECT_FALSE(badLoad.has_value());
}

TEST(StudioViewModelTest, TrackingDebugOverlayIngestsTrackingResultSnapshot) {
    ScopedTempPath store("danjicam_test_tracking_overlay.json");
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                       store.path);

    EXPECT_FALSE(vm.showTrackingOverlay());
    vm.setShowTrackingOverlay(true);
    EXPECT_TRUE(vm.showTrackingOverlay());

    tracking::TrackingResult tr{};
    tracking::Subject        sub{};
    tracking::Face           face{};
    face.landmarks.push_back(tracking::Landmark{.x = 0.35f, .y = 0.30f, .z = 0.f, .confidence = 0.95f});
    face.landmarks.push_back(tracking::Landmark{.x = 0.65f, .y = 0.50f, .z = 0.f, .confidence = 0.95f});
    face.roll = 0.1745329f;  // ~10 deg
    face.expressions[static_cast<std::size_t>(tracking::Expression::MouthSmileLeft)]  = 0.8f;
    face.expressions[static_cast<std::size_t>(tracking::Expression::MouthSmileRight)] = 0.6f;
    face.expressions[static_cast<std::size_t>(tracking::Expression::JawOpen)]         = 0.4f;
    sub.face  = std::move(face);

    tracking::Hand rHand{};
    rHand.handedness = tracking::Handedness::Right;
    for (auto& lm : rHand.landmarks) {
        lm = tracking::Landmark{.x = 0.72f, .y = 0.60f, .z = 0.f, .confidence = 0.90f};
    }
    sub.rightHand = rHand;
    tr.subject    = std::move(sub);

    vm.applyTrackingSnapshot(tr, QStringLiteral("TensorRT-RTX"), 4.2, QStringLiteral("Peace"));
    const QVariantMap snap = vm.trackingOverlay();
    EXPECT_TRUE(snap.value(QStringLiteral("active")).toBool());
    EXPECT_EQ(snap.value(QStringLiteral("backend")).toString(), QStringLiteral("TensorRT-RTX"));
    EXPECT_NEAR(snap.value(QStringLiteral("latencyMs")).toDouble(), 4.2, 1e-3);
    EXPECT_EQ(snap.value(QStringLiteral("lastGesture")).toString(), QStringLiteral("Peace"));

    const QVariantMap faceOut = snap.value(QStringLiteral("face")).toMap();
    EXPECT_TRUE(faceOut.value(QStringLiteral("tracked")).toBool());
    EXPECT_NEAR(faceOut.value(QStringLiteral("x")).toDouble(), 0.50, 1e-3);
    EXPECT_NEAR(faceOut.value(QStringLiteral("rollDeg")).toDouble(), 10.0, 0.2);
    const QVariantMap exprOut = faceOut.value(QStringLiteral("expressions")).toMap();
    EXPECT_NEAR(exprOut.value(QStringLiteral("smile")).toDouble(), 0.70, 1e-3);
    EXPECT_NEAR(exprOut.value(QStringLiteral("jaw")).toDouble(), 0.40, 1e-3);

    const QVariantMap rHandOut = snap.value(QStringLiteral("rightHand")).toMap();
    EXPECT_TRUE(rHandOut.value(QStringLiteral("tracked")).toBool());
    EXPECT_EQ(rHandOut.value(QStringLiteral("points")).toList().size(), 21);
}

TEST(StudioViewModelTest, DuplicateResetLayerAndTheaterMode) {
    ScopedTempPath store("danjicam_test_dup_reset_theater.json");
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                       store.path);

    EXPECT_FALSE(vm.theaterMode());
    vm.setTheaterMode(true);
    EXPECT_TRUE(vm.theaterMode());

    const auto    initialCount = vm.layers().size();
    const QString origId       = vm.selectedLayerId();
    ASSERT_FALSE(origId.isEmpty());

    vm.setLayerOpacity(origId, 0.35);
    vm.setLayerBlendMode(origId, QStringLiteral("Multiply"));

    // Duplicate preserves opacity & blend mode with a new ID and is undoable.
    vm.duplicateLayer(origId);
    ASSERT_EQ(vm.layers().size(), initialCount + 1);
    const QString dupId = vm.selectedLayerId();
    EXPECT_NE(dupId, origId);
    EXPECT_NEAR(vm.selectedLayerInfo().value(QStringLiteral("opacity")).toDouble(), 0.35, 1e-4);
    EXPECT_EQ(vm.selectedLayerInfo().value(QStringLiteral("blendMode")).toString(),
              QStringLiteral("Multiply"));

    // Reset restores opacity to 1.0 and effect defaults, and is undoable.
    vm.resetLayerParams(dupId);
    EXPECT_NEAR(vm.selectedLayerInfo().value(QStringLiteral("opacity")).toDouble(), 1.0, 1e-4);
    EXPECT_EQ(vm.undoLabel(), QStringLiteral("Reset Layer"));

    vm.undo();
    EXPECT_NEAR(vm.selectedLayerInfo().value(QStringLiteral("opacity")).toDouble(), 0.35, 1e-4);
    vm.undo();
    EXPECT_EQ(vm.layers().size(), initialCount);
}

TEST(StudioViewModelTest, SurfacesM2TrackingStatusAndTelemetry) {
    ScopedTempPath store("danjicam_test_m2_tracking_status.json");
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                       store.path);

    EXPECT_EQ(vm.trackingStateText(), QStringLiteral("Off"));
    EXPECT_EQ(vm.trackingStateLevel(), QStringLiteral("idle"));

    tracking::TrackingStatus loading{};
    loading.state = tracking::TrackingState::Loading;
    controller.simulateTrackingStatus(loading);
    EXPECT_EQ(vm.trackingStateText(), QStringLiteral("Loading Models..."));
    EXPECT_EQ(vm.trackingStateLevel(), QStringLiteral("warn"));

    tracking::TrackingStatus running{};
    running.state       = tracking::TrackingState::Running;
    running.provider    = "TensorRT-RTX";
    running.rateHz       = 30.0f;
    running.latencyMs    = 18.5f;
    running.latencyP95Ms = 38.3f;
    running.inferenceMs  = 4.1f;
    controller.simulateTrackingStatus(running);
    EXPECT_EQ(vm.trackingStateText(), QStringLiteral("Running"));
    EXPECT_EQ(vm.trackingStateLevel(), QStringLiteral("ok"));
    EXPECT_EQ(vm.trackingProvider(), QStringLiteral("TensorRT-RTX"));
    EXPECT_NEAR(vm.trackingRateHz(), 30.0, 1e-2);
    EXPECT_NEAR(vm.trackingLatencyMs(), 18.5, 1e-2);
    EXPECT_NEAR(vm.trackingLatencyP95Ms(), 38.3, 1e-2);
    EXPECT_NEAR(vm.trackingInferenceMs(), 4.1, 1e-2);
    EXPECT_FALSE(vm.trackingDegraded());

    running.degraded = true;
    controller.simulateTrackingStatus(running);
    EXPECT_EQ(vm.trackingStateLevel(), QStringLiteral("warn"));
    EXPECT_TRUE(vm.trackingDegraded());

    tracking::TrackingStatus unavail{};
    unavail.state     = tracking::TrackingState::Unavailable;
    unavail.lastError = "No GPU inference provider";
    controller.simulateTrackingStatus(unavail);
    EXPECT_EQ(vm.trackingStateText(), QStringLiteral("Unavailable"));
    EXPECT_EQ(vm.trackingStateLevel(), QStringLiteral("error"));
    EXPECT_EQ(vm.trackingLastError(), QStringLiteral("No GPU inference provider"));
}

TEST(StudioViewModelTest, M26LiveTrackingPollAndGestureEvents) {
    ScopedTempPath store("danjicam_test_m26_live_tracking.json");
    SyntheticEngineController controller;
    {
        StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                           store.path);

        // With latestTracking() == nullptr, enabling the overlay stays inactive (active == false).
        vm.setShowTrackingOverlay(true);
        EXPECT_FALSE(vm.trackingOverlay().value(QStringLiteral("active")).toBool());

        // Publish tracking status + a live TrackingResult and poll.
        tracking::TrackingStatus st{};
        st.state     = tracking::TrackingState::Running;
        st.provider  = "TensorRT-RTX";
        st.latencyMs = 14.5f;
        controller.simulateTrackingStatus(st);

        auto res = std::make_shared<tracking::TrackingResult>();
        res->sourceSize = Size2D{1920, 1080};
        tracking::Subject sub{};
        tracking::Face    face{};
        face.landmarks.push_back(tracking::Landmark{.x = 0.4f, .y = 0.4f, .z = 0.f, .confidence = 0.95f});
        face.landmarks.push_back(tracking::Landmark{.x = 0.6f, .y = 0.6f, .z = 0.f, .confidence = 0.95f});
        sub.face     = std::move(face);
        res->subject = std::move(sub);
        controller.simulateTrackingResult(res);

        vm.pollLatestTracking();
        EXPECT_TRUE(vm.trackingOverlay().value(QStringLiteral("active")).toBool());
        EXPECT_EQ(vm.trackingOverlay().value(QStringLiteral("backend")).toString(),
                  QStringLiteral("TensorRT-RTX"));
        EXPECT_NEAR(vm.trackingOverlay().value(QStringLiteral("latencyMs")).toDouble(), 14.5, 1e-2);

        // Gesture Begin event populates formatted label ("Thumbs up (right)").
        gesture::GestureEvent ev{};
        ev.gesture    = {"builtin.thumbs_up"};
        ev.phase      = gesture::GesturePhase::Begin;
        ev.confidence = 0.92f;
        ev.hand       = tracking::Handedness::Right;
        controller.simulateGestureEvent(ev);
        EXPECT_EQ(vm.lastGestureLabel(), QStringLiteral("Thumbs up (right)"));
        EXPECT_EQ(vm.trackingOverlay().value(QStringLiteral("lastGesture")).toString(),
                  QStringLiteral("Thumbs up (right)"));

        // Clearing tracking result returns overlay to inactive.
        controller.simulateTrackingResult(nullptr);
        vm.pollLatestTracking();
        EXPECT_FALSE(vm.trackingOverlay().value(QStringLiteral("active")).toBool());
    }

    // Firing a gesture event after StudioViewModel destruction must not crash (Subscription cancelled).
    gesture::GestureEvent afterEv{};
    afterEv.gesture = {"builtin.wave"};
    afterEv.phase   = gesture::GesturePhase::Begin;
    controller.simulateGestureEvent(afterEv);
}

TEST(StudioViewModelTest, GestureMappingsAndCustomAssetsPersistAcrossReload) {
    ScopedTempPath store("danjicam_test_persist_ga.json");
    ScopedTempPath gestureStore("danjicam_test_persist_ga_gestures.json");
    ScopedTempPath assetStore("danjicam_test_persist_ga_assets.json");
    ScopedTempPath samplePng("danjicam_test_sticker.png");

    // Create a tiny valid 8x8 PNG for asset import persistence test.
    QImage img(8, 8, QImage::Format_RGBA8888);
    img.fill(Qt::magenta);
    ASSERT_TRUE(img.save(QString::fromStdWString(samplePng.path.wstring()), "PNG"));

    {
        SyntheticEngineController controller;
        StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                           store.path);
        ASSERT_TRUE(vm.addGestureMapping(QStringLiteral("builtin.wave"), QStringLiteral("Begin"),
                                         QStringLiteral("SwitchPreset"),
                                         QStringLiteral("builtin.power_up"), 0.88, 900));
        ASSERT_TRUE(vm.importAssetFromPath(QString::fromStdWString(samplePng.path.wstring())));
        ASSERT_TRUE(std::filesystem::exists(gestureStore.path));
        ASSERT_TRUE(std::filesystem::exists(assetStore.path));
    }

    // Reload into a fresh StudioViewModel and verify persisted gesture mapping & asset survived.
    {
        SyntheticEngineController controller;
        StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                           store.path);
        const auto maps = vm.gestureMappings();
        ASSERT_GE(maps.size(), 4);
        const auto lastMap = maps.last().toMap();
        EXPECT_EQ(lastMap.value(QStringLiteral("gestureId")).toString(), QStringLiteral("builtin.wave"));
        EXPECT_EQ(lastMap.value(QStringLiteral("cooldownMs")).toInt(), 900);

        const auto assets = vm.importedAssets();
        ASSERT_GE(assets.size(), 3);
        const auto lastAsset = assets.last().toMap();
        EXPECT_EQ(lastAsset.value(QStringLiteral("name")).toString(),
                  QStringLiteral("danjicam_test_sticker.png"));
        EXPECT_FALSE(lastAsset.value(QStringLiteral("previewUrl")).toString().isEmpty());
    }
}

TEST(StudioViewModelTest, SurfacesM4VirtualCameraStatesAndHints) {
    ScopedTempPath store("danjicam_test_m4_vcam_states.json");
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                       store.path);

    // Default synthetic state is Streaming at 1080p60.
    EXPECT_TRUE(vm.virtualCameraConnected());
    EXPECT_EQ(vm.virtualCameraStateLevel(), QStringLiteral("ok"));
    EXPECT_TRUE(vm.virtualCameraStatusText().contains(QStringLiteral("1920x1080")));

    controller.simulateVirtualCameraState(app::VirtualCameraState::NotInstalled);
    EXPECT_FALSE(vm.virtualCameraConnected());
    EXPECT_EQ(vm.virtualCameraStatusText(), QStringLiteral("Not Installed"));
    EXPECT_EQ(vm.virtualCameraStateLevel(), QStringLiteral("warn"));
    EXPECT_TRUE(vm.virtualCameraHint().contains(QStringLiteral("register.ps1")));

    controller.simulateVirtualCameraState(app::VirtualCameraState::Idle);
    EXPECT_FALSE(vm.virtualCameraConnected());
    EXPECT_EQ(vm.virtualCameraStatusText(), QStringLiteral("Ready"));
    EXPECT_EQ(vm.virtualCameraStateLevel(), QStringLiteral("idle"));

    controller.simulateVirtualCameraState(app::VirtualCameraState::Busy);
    EXPECT_EQ(vm.virtualCameraStateLevel(), QStringLiteral("warn"));
    EXPECT_TRUE(vm.virtualCameraStatusText().contains(QStringLiteral("Another")));

    controller.simulateVirtualCameraState(app::VirtualCameraState::Error, {}, "MFCreateVirtualCamera failed");
    EXPECT_EQ(vm.virtualCameraStatusText(), QStringLiteral("Error"));
    EXPECT_EQ(vm.virtualCameraStateLevel(), QStringLiteral("error"));
    EXPECT_EQ(vm.virtualCameraHint(), QStringLiteral("MFCreateVirtualCamera failed"));

    controller.simulateVirtualCameraState(app::VirtualCameraState::Off);
    EXPECT_EQ(vm.virtualCameraStatusText(), QStringLiteral("Off"));
    EXPECT_EQ(vm.virtualCameraStateLevel(), QStringLiteral("idle"));
}

TEST(StudioViewModelTest, PlateCountdownStartsCancelsAndCaptures) {
    ScopedTempPath store("danjicam_test_plate_countdown.json");
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"), nullptr,
                       store.path);

    EXPECT_EQ(vm.plateCountdownSeconds(), 0);
    EXPECT_FALSE(vm.hasBackgroundPlate());

    vm.startBackgroundPlateCountdown(3);
    EXPECT_EQ(vm.plateCountdownSeconds(), 3);

    vm.cancelBackgroundPlateCountdown();
    EXPECT_EQ(vm.plateCountdownSeconds(), 0);
    EXPECT_FALSE(vm.hasBackgroundPlate());

    vm.startBackgroundPlateCountdown(3);
    vm.captureBackgroundPlate();
    EXPECT_EQ(vm.plateCountdownSeconds(), 0);
    EXPECT_TRUE(vm.hasBackgroundPlate());
}

}  // namespace
}  // namespace danji::ui
