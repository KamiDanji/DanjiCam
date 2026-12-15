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

}  // namespace
}  // namespace danji::ui
