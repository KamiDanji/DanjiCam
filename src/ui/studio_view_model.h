// Danji Cam — Studio UI view model (Qt 6 Quick bridge, ADR-0008).
// Drives the engine exclusively through danji::app::EngineController + danji::Subscription.
#pragma once

#include <danji/app/engine_controller.h>
#include <danji/core/subscription.h>
#include <danji/tracking/tracking_types.h>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace danji::ui {

class StudioViewModel final : public QObject {
    Q_OBJECT

    Q_PROPERTY(QString versionText READ versionText CONSTANT)
    Q_PROPERTY(QString adapterName READ adapterName CONSTANT)
    Q_PROPERTY(QString rhiName READ rhiName WRITE setRhiName NOTIFY rhiNameChanged)

    Q_PROPERTY(QString activeNav READ activeNav WRITE setActiveNav NOTIFY activeNavChanged)
    Q_PROPERTY(bool theaterMode READ theaterMode WRITE setTheaterMode NOTIFY theaterModeChanged)

    Q_PROPERTY(bool cameraConnected READ cameraConnected NOTIFY statusChanged)
    Q_PROPERTY(QString cameraName READ cameraName NOTIFY statusChanged)
    Q_PROPERTY(QString cameraModeText READ cameraModeText NOTIFY statusChanged)
    Q_PROPERTY(QString cameraStatusText READ cameraStatusText NOTIFY statusChanged)
    Q_PROPERTY(QString cameraStatusLevel READ cameraStatusLevel NOTIFY statusChanged)
    Q_PROPERTY(double captureFps READ captureFps NOTIFY telemetryChanged)
    Q_PROPERTY(quint64 droppedFrames READ droppedFrames NOTIFY telemetryChanged)

    Q_PROPERTY(bool virtualCameraConnected READ virtualCameraConnected NOTIFY statusChanged)
    Q_PROPERTY(QString virtualCameraStatusText READ virtualCameraStatusText NOTIFY statusChanged)
    Q_PROPERTY(QString virtualCameraStateLevel READ virtualCameraStateLevel NOTIFY statusChanged)
    Q_PROPERTY(QString virtualCameraFormat READ virtualCameraFormat NOTIFY statusChanged)
    Q_PROPERTY(QString virtualCameraHint READ virtualCameraHint NOTIFY statusChanged)

    // Output source & fault state (EM-01..04, ARCHITECTURE §7.2 & §7.4).
    Q_PROPERTY(bool cleanOutput READ cleanOutput NOTIFY statusChanged)
    Q_PROPERTY(QString requestedSourceText READ requestedSourceText NOTIFY statusChanged)
    Q_PROPERTY(QString effectiveSourceText READ effectiveSourceText NOTIFY statusChanged)
    Q_PROPERTY(QString outputFaultState READ outputFaultState NOTIFY statusChanged)
    Q_PROPERTY(QString lastFaultText READ lastFaultText NOTIFY statusChanged)

    // Emergency hotkey status (EM-03, ADR-0011).
    Q_PROPERTY(bool emergencyHotkeySupported READ emergencyHotkeySupported NOTIFY statusChanged)
    Q_PROPERTY(bool emergencyHotkeyRegistered READ emergencyHotkeyRegistered NOTIFY statusChanged)
    Q_PROPERTY(bool emergencyHotkeyConflict READ emergencyHotkeyConflict NOTIFY statusChanged)
    Q_PROPERTY(QString emergencyHotkeyDisplay READ emergencyHotkeyDisplay NOTIFY statusChanged)

    // Frame-rate-preserving exposure control (P1 R-03b, CameraControl::PreferFrameRate).
    Q_PROPERTY(bool preferFrameRateSupported READ preferFrameRateSupported NOTIFY statusChanged)
    Q_PROPERTY(bool preferFrameRate READ preferFrameRate NOTIFY statusChanged)

    // Tracking status & telemetry (FR-09, M2.4).
    Q_PROPERTY(QString trackingStateText READ trackingStateText NOTIFY statusChanged)
    Q_PROPERTY(QString trackingStateLevel READ trackingStateLevel NOTIFY statusChanged)
    Q_PROPERTY(QString trackingProvider READ trackingProvider NOTIFY statusChanged)
    Q_PROPERTY(bool trackingDegraded READ trackingDegraded NOTIFY statusChanged)
    Q_PROPERTY(QString trackingLastError READ trackingLastError NOTIFY statusChanged)
    Q_PROPERTY(double trackingRateHz READ trackingRateHz NOTIFY telemetryChanged)
    Q_PROPERTY(double trackingLatencyMs READ trackingLatencyMs NOTIFY telemetryChanged)
    Q_PROPERTY(double trackingLatencyP95Ms READ trackingLatencyP95Ms NOTIFY telemetryChanged)
    Q_PROPERTY(double trackingInferenceMs READ trackingInferenceMs NOTIFY telemetryChanged)

    // Disappearance state (FR-12, independent of OutputSource).
    Q_PROPERTY(bool disappeared READ disappeared NOTIFY statusChanged)
    Q_PROPERTY(QString presenceStateText READ presenceStateText NOTIFY statusChanged)
    Q_PROPERTY(bool hasBackgroundPlate READ hasBackgroundPlate NOTIFY statusChanged)
    Q_PROPERTY(int plateCountdownSeconds READ plateCountdownSeconds NOTIFY plateCountdownChanged)

    Q_PROPERTY(double outputFps READ outputFps NOTIFY telemetryChanged)
    Q_PROPERTY(double gpuFrameMs READ gpuFrameMs NOTIFY telemetryChanged)
    Q_PROPERTY(QString governorLevel READ governorLevel NOTIFY telemetryChanged)

    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY libraryFilterChanged)
    Q_PROPERTY(QString selectedCategory READ selectedCategory WRITE setSelectedCategory NOTIFY libraryFilterChanged)
    Q_PROPERTY(QStringList categories READ categories CONSTANT)
    Q_PROPERTY(QVariantList filteredEffects READ filteredEffects NOTIFY libraryFilterChanged)

    Q_PROPERTY(QVariantList layers READ layers NOTIFY layerStackChanged)
    Q_PROPERTY(QString selectedLayerId READ selectedLayerId WRITE setSelectedLayerId NOTIFY selectedLayerChanged)
    Q_PROPERTY(QVariantMap selectedLayerInfo READ selectedLayerInfo NOTIFY selectedLayerChanged)
    Q_PROPERTY(QVariantList selectedLayerParams READ selectedLayerParams NOTIFY selectedLayerChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QString undoLabel READ undoLabel NOTIFY historyChanged)
    Q_PROPERTY(QString redoLabel READ redoLabel NOTIFY historyChanged)

    // Presets, Custom Assets (FR-13), and Camera/Hotkey Settings (FR-06, FR-07, EM-03).
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QString presetStatusMessage READ presetStatusMessage NOTIFY presetsChanged)
    Q_PROPERTY(QVariantList importedAssets READ importedAssets NOTIFY assetsChanged)
    Q_PROPERTY(QString assetImportError READ assetImportError NOTIFY assetsChanged)
    Q_PROPERTY(QVariantList availableCameras READ availableCameras NOTIFY statusChanged)
    Q_PROPERTY(QVariantList availableCameraModes READ availableCameraModes NOTIFY statusChanged)
    Q_PROPERTY(QVariantList cameraControls READ cameraControls NOTIFY statusChanged)

    // Gesture Mappings (FR-10, FR-12; excludes Emergency Clean per ADR-0010).
    Q_PROPERTY(QVariantList availableGestures READ availableGestures CONSTANT)
    Q_PROPERTY(QVariantList gestureMappings READ gestureMappings NOTIFY gestureMappingsChanged)

    // Tracking debug overlay (M2.6, FR-09/FR-10).
    Q_PROPERTY(bool showTrackingOverlay READ showTrackingOverlay WRITE setShowTrackingOverlay NOTIFY trackingOverlayChanged)
    Q_PROPERTY(QVariantMap trackingOverlay READ trackingOverlay NOTIFY trackingOverlayChanged)
    Q_PROPERTY(QString lastGestureLabel READ lastGestureLabel NOTIFY lastGestureChanged)

public:
    StudioViewModel(app::EngineController& controller, QString versionText, QString adapterName,
                    QObject* parent = nullptr, std::filesystem::path presetStorePath = {});
    ~StudioViewModel() override;

    [[nodiscard]] QString versionText() const { return versionText_; }
    [[nodiscard]] QString adapterName() const { return adapterName_; }
    [[nodiscard]] QString rhiName() const { return rhiName_; }
    void                  setRhiName(const QString& name);

    [[nodiscard]] QString activeNav() const { return activeNav_; }
    void                  setActiveNav(const QString& nav);
    [[nodiscard]] bool    theaterMode() const { return theaterMode_; }
    void                  setTheaterMode(bool enabled);

    [[nodiscard]] bool    cameraConnected() const;
    [[nodiscard]] QString cameraName() const { return cameraName_; }
    [[nodiscard]] QString cameraModeText() const;
    [[nodiscard]] QString cameraStatusText() const;
    [[nodiscard]] QString cameraStatusLevel() const;
    [[nodiscard]] double  captureFps() const { return static_cast<double>(status_.captureFps); }
    [[nodiscard]] quint64 droppedFrames() const { return status_.droppedFrames; }

    [[nodiscard]] bool    virtualCameraConnected() const { return status_.virtualCameraConnected; }
    [[nodiscard]] QString virtualCameraStatusText() const;
    [[nodiscard]] QString virtualCameraStateLevel() const;
    [[nodiscard]] QString virtualCameraFormat() const { return QString::fromStdString(status_.virtualCameraFormat); }
    [[nodiscard]] QString virtualCameraHint() const;

    [[nodiscard]] bool    cleanOutput() const { return status_.effectiveSource == output::OutputSource::Clean; }
    [[nodiscard]] QString requestedSourceText() const;
    [[nodiscard]] QString effectiveSourceText() const;
    [[nodiscard]] QString outputFaultState() const;
    [[nodiscard]] QString lastFaultText() const { return QString::fromStdString(status_.lastFault); }

    [[nodiscard]] bool    emergencyHotkeySupported() const { return status_.emergencyHotkey.virtualKey != 0; }
    [[nodiscard]] bool    emergencyHotkeyRegistered() const { return status_.emergencyHotkeyRegistered; }
    [[nodiscard]] bool    emergencyHotkeyConflict() const {
        return status_.emergencyHotkey.virtualKey != 0 && !status_.emergencyHotkeyRegistered;
    }
    [[nodiscard]] QString emergencyHotkeyDisplay() const;
    [[nodiscard]] bool    preferFrameRateSupported() const;
    [[nodiscard]] bool    preferFrameRate() const;

    [[nodiscard]] QString trackingStateText() const;
    [[nodiscard]] QString trackingStateLevel() const;
    [[nodiscard]] QString trackingProvider() const { return QString::fromStdString(status_.tracking.provider); }
    [[nodiscard]] bool    trackingDegraded() const { return status_.tracking.degraded; }
    [[nodiscard]] QString trackingLastError() const { return QString::fromStdString(status_.tracking.lastError); }
    [[nodiscard]] double  trackingRateHz() const { return static_cast<double>(status_.tracking.rateHz); }
    [[nodiscard]] double  trackingLatencyMs() const { return static_cast<double>(status_.tracking.latencyMs); }
    [[nodiscard]] double  trackingLatencyP95Ms() const { return static_cast<double>(status_.tracking.latencyP95Ms); }
    [[nodiscard]] double  trackingInferenceMs() const { return static_cast<double>(status_.tracking.inferenceMs); }

    [[nodiscard]] bool    disappeared() const { return status_.presence == compositor::PresenceState::Disappeared; }
    [[nodiscard]] QString presenceStateText() const;
    [[nodiscard]] bool    hasBackgroundPlate() const { return status_.hasBackgroundPlate; }
    [[nodiscard]] int     plateCountdownSeconds() const { return plateCountdownSeconds_; }

    [[nodiscard]] double  outputFps() const { return static_cast<double>(status_.outputFps); }
    [[nodiscard]] double  gpuFrameMs() const { return static_cast<double>(status_.gpuFrameMs); }
    [[nodiscard]] QString governorLevel() const;

    [[nodiscard]] QString      searchQuery() const { return searchQuery_; }
    void                       setSearchQuery(const QString& q);
    [[nodiscard]] QString      selectedCategory() const { return selectedCategory_; }
    void                       setSelectedCategory(const QString& cat);
    [[nodiscard]] QStringList  categories() const { return categories_; }
    [[nodiscard]] QVariantList filteredEffects() const;

    [[nodiscard]] QVariantList layers() const;
    [[nodiscard]] QString      selectedLayerId() const { return selectedLayerId_; }
    void                       setSelectedLayerId(const QString& id);
    [[nodiscard]] QVariantMap  selectedLayerInfo() const;
    [[nodiscard]] QVariantList selectedLayerParams() const;
    [[nodiscard]] bool         canUndo() const { return !undoStack_.empty(); }
    [[nodiscard]] bool         canRedo() const { return !redoStack_.empty(); }
    [[nodiscard]] QString      undoLabel() const;
    [[nodiscard]] QString      redoLabel() const;

    [[nodiscard]] QVariantList presets() const;
    [[nodiscard]] QString      presetStatusMessage() const { return presetStatusMessage_; }
    [[nodiscard]] QVariantList importedAssets() const;
    [[nodiscard]] QString      assetImportError() const { return assetImportError_; }
    [[nodiscard]] QVariantList availableCameras() const;
    [[nodiscard]] QVariantList availableCameraModes() const;
    [[nodiscard]] QVariantList cameraControls() const;
    [[nodiscard]] QVariantList availableGestures() const;
    [[nodiscard]] QVariantList gestureMappings() const;
    [[nodiscard]] bool         showTrackingOverlay() const { return showTrackingOverlay_; }
    void                       setShowTrackingOverlay(bool show);
    [[nodiscard]] QVariantMap  trackingOverlay() const { return trackingOverlay_; }
    [[nodiscard]] QString      lastGestureLabel() const { return lastGestureLabel_; }

    // C++ access for preview items & M2.6 tracking debug snapshot ingestion.
    [[nodiscard]] app::EngineController& engineController() const noexcept { return controller_; }
    [[nodiscard]] const vfx::LayerStack& currentLayerStack() const noexcept { return layerStack_; }
    void                                 updateTelemetry(double fps, double frameMs);
    void                                 pollLatestTracking();
    void applyTrackingSnapshot(const tracking::TrackingResult& result,
                               const QString& backend = QStringLiteral("GPU"),
                               double latencyMs = 0.0,
                               const QString& gestureLabel = {});

    // QML-invokable studio actions (forwarded to EngineController).
    Q_INVOKABLE void toggleCleanOutput();
    Q_INVOKABLE void resumeProcessedOutput();
    Q_INVOKABLE void toggleDisappear();
    Q_INVOKABLE void startBackgroundPlateCountdown(int seconds = 3);
    Q_INVOKABLE void cancelBackgroundPlateCountdown();
    Q_INVOKABLE void captureBackgroundPlate();
    Q_INVOKABLE void clearBackgroundPlate();
    Q_INVOKABLE void setPreviewEnabled(bool enabled);
    Q_INVOKABLE void addLayer(const QString& effectTypeId);
    Q_INVOKABLE void duplicateLayer(const QString& layerId);
    Q_INVOKABLE void resetLayerParams(const QString& layerId);
    Q_INVOKABLE void removeLayer(const QString& layerId);
    Q_INVOKABLE void toggleLayerEnabled(const QString& layerId);
    Q_INVOKABLE void moveLayer(const QString& layerId, int delta);
    Q_INVOKABLE void setLayerOpacity(const QString& layerId, double opacity);
    Q_INVOKABLE void setLayerBlendMode(const QString& layerId, const QString& blendMode);
    Q_INVOKABLE void setLayerAnchor(const QString& layerId, const QString& anchorKind);
    Q_INVOKABLE void setLayerParam(const QString& layerId, const QString& paramId, const QVariant& value);
    Q_INVOKABLE void triggerEffect(const QString& layerId);
    Q_INVOKABLE void triggerAllBursts();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();

    // Presets, Assets, and Camera/Hotkey Settings actions.
    Q_INVOKABLE void applyPreset(const QString& presetId);
    Q_INVOKABLE void saveCurrentAsPreset(const QString& name);
    Q_INVOKABLE void deletePreset(const QString& presetId);
    Q_INVOKABLE bool exportPresetToPath(const QString& presetId, const QString& filePath);
    Q_INVOKABLE bool importPresetFromPath(const QString& filePath);
    Q_INVOKABLE bool importAssetFromPath(const QString& filePath);
    Q_INVOKABLE void removeAsset(const QString& assetId);
    Q_INVOKABLE void selectCamera(const QString& symbolicLink);
    Q_INVOKABLE void refreshCameras();
    Q_INVOKABLE void selectCameraMode(int modeIndex);
    Q_INVOKABLE void setCameraControl(const QString& controlName, int value);
    Q_INVOKABLE void setPreferFrameRate(bool enabled);
    Q_INVOKABLE void setEmergencyHotkeyPreset(const QString& displayText, int modifiers, int virtualKey);

    Q_INVOKABLE bool addGestureMapping(const QString& gestureId, const QString& phase,
                                       const QString& actionType, const QString& targetId,
                                       double minConfidence, int cooldownMs);
    Q_INVOKABLE void removeGestureMapping(int index);
    Q_INVOKABLE void updateGestureMappingConfidence(int index, double minConfidence);
    Q_INVOKABLE void updateGestureMappingCooldown(int index, int cooldownMs);

signals:
    void rhiNameChanged();
    void activeNavChanged();
    void theaterModeChanged();
    void statusChanged();
    void telemetryChanged();
    void libraryFilterChanged();
    void layerStackChanged();
    void selectedLayerChanged();
    void historyChanged();
    void presetsChanged();
    void assetsChanged();
    void gestureMappingsChanged();
    void trackingOverlayChanged();
    void lastGestureChanged();
    void plateCountdownChanged();
    void burstTriggered(const QString& layerId);

private:
    struct PresetEntry {
        QString         id;
        QString         name;
        QString         description;
        bool            builtin = false;
        vfx::LayerStack stack;
    };
    struct AssetEntry {
        QString id;
        QString name;
        QString format;
        QString dimensions;
        QString filePath;
        QString previewUrl;
        int     sizeKb  = 0;
        bool    builtin = false;
    };

    struct HistoryEntry {
        vfx::LayerStack stack;
        QString         selectedLayerId;
        QString         label;
    };

    void                          seedPresetsAndAssets();
    void                          loadPersistedPresets();
    void                          persistUserPresets();
    void                          loadPersistedGesturesAndAssets();
    void                          persistGestureMappings();
    void                          persistUserAssets();
    vfx::Layer                    makeDefaultLayer(std::string_view typeId);
    void                          applyStatus(const app::EngineStatus& status);
    void                          applyLayerStack(const vfx::LayerStack& stack);
    void                          handleGestureEvent(const gesture::GestureEvent& event);
    void                          clearLastGestureLabel();
    const vfx::EffectDescriptor*  findDescriptor(std::string_view typeId) const noexcept;
    const vfx::Layer*             findLayer(const QString& layerId) const;
    void                          commitLayerStack(vfx::LayerStack nextStack,
                                                   const QString&  historyLabel = {},
                                                   const QString&  coalesceKey  = {});

    app::EngineController& controller_;
    Subscription           statusSub_;
    Subscription           layerStackSub_;
    Subscription           gestureEventSub_;

    QString versionText_;
    QString adapterName_;
    QString rhiName_    = QStringLiteral("Direct3D 11");
    QString activeNav_  = QStringLiteral("studio");
    bool    theaterMode_ = false;
    QString cameraName_ = QStringLiteral("No Camera");

    app::EngineStatus                 status_{};
    std::vector<vfx::EffectDescriptor> availableEffects_;
    QStringList                       categories_;
    QString                           searchQuery_;
    QString                           selectedCategory_ = QStringLiteral("All");

    vfx::LayerStack          layerStack_;
    QString                  selectedLayerId_;
    std::vector<HistoryEntry> undoStack_;
    std::vector<HistoryEntry> redoStack_;
    QString                   lastEditKey_;
    std::chrono::steady_clock::time_point lastEditTime_{};
    std::uint64_t            nextLayerNum_  = 100;
    std::uint64_t            nextPresetNum_ = 1;
    std::uint64_t            nextAssetNum_  = 1;
    std::filesystem::path    presetStorePath_;
    std::filesystem::path    gestureStorePath_;
    std::filesystem::path    assetStorePath_;
    QString                  presetStatusMessage_;
    std::vector<PresetEntry>                presets_;
    std::vector<AssetEntry>                 assets_;
    QString                                 assetImportError_;
    std::vector<gesture::GestureDescriptor> availableGestures_;
    std::vector<gesture::GestureMapping>    gestureMappings_;
    bool                                    showTrackingOverlay_ = false;
    QVariantMap                             trackingOverlay_;
    QTimer                                  trackingPollTimer_;
    QTimer                                  gestureClearTimer_;
    QTimer                                  plateCountdownTimer_;
    int                                     plateCountdownSeconds_ = 0;
    Timestamp                               lastTelemetryEmitTime_{};
    std::shared_ptr<const tracking::TrackingResult> lastTrackingPtr_;
    QString                                 lastGestureLabel_;
    std::string                             activeGestureId_;
    std::optional<tracking::Handedness>     activeGestureHand_;
    Timestamp                               lastGestureBeginTime_{};
    bool                                    gestureLabelDirty_ = false;
};

}  // namespace danji::ui
