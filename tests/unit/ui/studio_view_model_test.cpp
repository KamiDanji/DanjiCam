// Unit tests for StudioViewModel <-> EngineController + Subscription contract (ADR-0008).
#include "studio_view_model.h"
#include "synthetic_engine_controller.h"

#include <gtest/gtest.h>

namespace danji::ui {
namespace {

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
    SyntheticEngineController controller;
    StudioViewModel vm(controller, QStringLiteral("0.0.1"), QStringLiteral("Test GPU"));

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

    ASSERT_GE(vm.availableGestures().size(), 4);
    const auto initialCount = vm.gestureMappings().size();
    ASSERT_GE(initialCount, 3);

    // Emergency Clean-Camera must never be mappable to gestures (ADR-0010, Q-05).
    EXPECT_FALSE(vm.addGestureMapping(QStringLiteral("builtin.snap_motion"), QStringLiteral("Begin"),
                                      QStringLiteral("EmergencyClean"), QString(), 0.8, 500));
    EXPECT_EQ(vm.gestureMappings().size(), initialCount);

    // Valid mapping forwards to EngineController::setGestureMappings.
    EXPECT_TRUE(vm.addGestureMapping(QStringLiteral("builtin.peace_sign"), QStringLiteral("Begin"),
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

}  // namespace
}  // namespace danji::ui
