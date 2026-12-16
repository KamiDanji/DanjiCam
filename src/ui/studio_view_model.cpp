// Danji Cam — Studio UI view model implementation (EngineController + Subscription bridge).
#include "studio_view_model.h"
#include "preset_store.h"

#include <QColor>
#include <QFileInfo>
#include <QImageReader>
#include <QMetaObject>
#include <QThread>
#include <QUrl>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace danji::ui {
namespace {

QString blendModeToString(vfx::BlendMode mode) {
    switch (mode) {
        case vfx::BlendMode::Normal: return QStringLiteral("Normal");
        case vfx::BlendMode::Add: return QStringLiteral("Add");
        case vfx::BlendMode::Screen: return QStringLiteral("Screen");
        case vfx::BlendMode::Multiply: return QStringLiteral("Multiply");
        case vfx::BlendMode::Overlay: return QStringLiteral("Overlay");
    }
    return QStringLiteral("Normal");
}

vfx::BlendMode stringToBlendMode(const QString& s) {
    if (s == QStringLiteral("Add")) return vfx::BlendMode::Add;
    if (s == QStringLiteral("Screen")) return vfx::BlendMode::Screen;
    if (s == QStringLiteral("Multiply")) return vfx::BlendMode::Multiply;
    if (s == QStringLiteral("Overlay")) return vfx::BlendMode::Overlay;
    return vfx::BlendMode::Normal;
}

QString anchorKindToString(vfx::AnchorKind kind) {
    switch (kind) {
        case vfx::AnchorKind::Screen: return QStringLiteral("Screen");
        case vfx::AnchorKind::BodyJoint: return QStringLiteral("BodyJoint");
        case vfx::AnchorKind::Face: return QStringLiteral("Face");
        case vfx::AnchorKind::LeftHand: return QStringLiteral("LeftHand");
        case vfx::AnchorKind::RightHand: return QStringLiteral("RightHand");
        case vfx::AnchorKind::Silhouette: return QStringLiteral("Silhouette");
    }
    return QStringLiteral("Screen");
}

vfx::AnchorKind stringToAnchorKind(const QString& s) {
    if (s == QStringLiteral("Face")) return vfx::AnchorKind::Face;
    if (s == QStringLiteral("LeftHand")) return vfx::AnchorKind::LeftHand;
    if (s == QStringLiteral("RightHand")) return vfx::AnchorKind::RightHand;
    if (s == QStringLiteral("BodyJoint")) return vfx::AnchorKind::BodyJoint;
    if (s == QStringLiteral("Silhouette")) return vfx::AnchorKind::Silhouette;
    return vfx::AnchorKind::Screen;
}

QString colorArrayToHex(const std::array<float, 4>& rgba) {
    const int r = std::clamp(static_cast<int>(std::lround(rgba[0] * 255.f)), 0, 255);
    const int g = std::clamp(static_cast<int>(std::lround(rgba[1] * 255.f)), 0, 255);
    const int b = std::clamp(static_cast<int>(std::lround(rgba[2] * 255.f)), 0, 255);
    return QColor(r, g, b).name(QColor::HexRgb);
}

QVariant paramValueToVariant(const vfx::ParamValue& val, vfx::ParamHint hint) {
    if (const auto* b = std::get_if<bool>(&val)) return *b;
    if (const auto* i = std::get_if<std::int32_t>(&val)) return *i;
    if (const auto* f = std::get_if<float>(&val)) return static_cast<double>(*f);
    if (const auto* c = std::get_if<std::array<float, 4>>(&val)) {
        if (hint == vfx::ParamHint::Color) return colorArrayToHex(*c);
        return QVariantList{(*c)[0], (*c)[1], (*c)[2], (*c)[3]};
    }
    if (const auto* s = std::get_if<std::string>(&val)) return QString::fromStdString(*s);
    return {};
}

QString normalizeLocalPath(const QString& input) {
    const QString trimmed = input.trimmed();
    if (trimmed.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)) {
        const QUrl url(trimmed);
        if (url.isLocalFile()) {
            return url.toLocalFile();
        }
    }
    return trimmed;
}

QString paramWidgetType(const vfx::ParamSpec& spec) {
    if (std::holds_alternative<bool>(spec.defaultValue)) return QStringLiteral("bool");
    if (spec.hint == vfx::ParamHint::Color) return QStringLiteral("color");
    if (spec.hint == vfx::ParamHint::Enum) return QStringLiteral("enum");
    if (spec.hint == vfx::ParamHint::AssetImage) return QStringLiteral("asset");
    if (spec.hint == vfx::ParamHint::Integer ||
        std::holds_alternative<std::int32_t>(spec.defaultValue)) {
        return QStringLiteral("int");
    }
    return QStringLiteral("float");
}

QString outputSourceToString(output::OutputSource src) {
    return src == output::OutputSource::Clean ? QStringLiteral("CLEAN") : QStringLiteral("PROCESSED");
}

}  // namespace

StudioViewModel::StudioViewModel(app::EngineController& controller, QString versionText,
                                 QString adapterName, QObject* parent,
                                 std::filesystem::path presetStorePath)
    : QObject(parent),
      controller_(controller),
      versionText_(std::move(versionText)),
      adapterName_(std::move(adapterName)),
      presetStorePath_(presetStorePath.empty() ? defaultPresetStorePath()
                                               : std::move(presetStorePath)) {
    availableEffects_ = controller_.availableEffects();
    categories_.append(QStringLiteral("All"));
    std::set<std::string> seen;
    for (const auto& desc : availableEffects_) {
        if (!desc.category.empty() && seen.insert(desc.category).second) {
            categories_.append(QString::fromStdString(desc.category));
        }
    }

    const auto cams = controller_.cameras();
    if (!cams.empty()) {
        cameraName_ = QString::fromStdWString(cams.front().friendlyName);
    }

    // Load initial engine snapshots before subscribing.
    status_            = controller_.status();
    layerStack_        = controller_.layerStack();
    availableGestures_ = controller_.availableGestures();
    gestureMappings_   = controller_.gestureMappings();
    if (!layerStack_.layers.empty()) {
        selectedLayerId_ = QString::fromStdString(layerStack_.layers.back().id);
    }
    seedPresetsAndAssets();
    {
        const auto parentDir = presetStorePath_.parent_path();
        const auto stem      = presetStorePath_.stem().string();
        if (stem == "presets") {
            gestureStorePath_ = parentDir / "gesture_mappings.json";
            assetStorePath_   = parentDir / "assets.json";
        } else {
            gestureStorePath_ = parentDir / (stem + "_gestures.json");
            assetStorePath_   = parentDir / (stem + "_assets.json");
        }
    }
    loadPersistedPresets();
    loadPersistedGesturesAndAssets();

    // Subscribe to engine callbacks; marshal cross-thread notifications onto the GUI thread.
    statusSub_ = controller_.onStatusChanged([this](const app::EngineStatus& snap) {
        if (QThread::currentThread() == this->thread()) {
            applyStatus(snap);
        } else {
            QMetaObject::invokeMethod(
                this, [this, snap] { applyStatus(snap); }, Qt::QueuedConnection);
        }
    });

    layerStackSub_ = controller_.onLayerStackChanged([this](const vfx::LayerStack& snap) {
        if (QThread::currentThread() == this->thread()) {
            applyLayerStack(snap);
        } else {
            QMetaObject::invokeMethod(
                this, [this, snap] { applyLayerStack(snap); }, Qt::QueuedConnection);
        }
    });

    gestureEventSub_ = controller_.onGestureEvent([this](const gesture::GestureEvent& ev) {
        if (QThread::currentThread() == this->thread()) {
            handleGestureEvent(ev);
        } else {
            QMetaObject::invokeMethod(
                this, [this, ev] { handleGestureEvent(ev); }, Qt::QueuedConnection);
        }
    });

    trackingPollTimer_.setInterval(33);  // ~30 Hz, active only while showTrackingOverlay_ is true
    connect(&trackingPollTimer_, &QTimer::timeout, this, &StudioViewModel::pollLatestTracking);

    gestureClearTimer_.setSingleShot(true);
    gestureClearTimer_.setInterval(1800);
    connect(&gestureClearTimer_, &QTimer::timeout, this, &StudioViewModel::clearLastGestureLabel);

    plateCountdownTimer_.setInterval(1000);
    connect(&plateCountdownTimer_, &QTimer::timeout, this, [this] {
        if (plateCountdownSeconds_ <= 1) {
            plateCountdownTimer_.stop();
            plateCountdownSeconds_ = 0;
            emit plateCountdownChanged();
            captureBackgroundPlate();
        } else {
            --plateCountdownSeconds_;
            emit plateCountdownChanged();
        }
    });
}

StudioViewModel::~StudioViewModel() {
    // Cancel engine subscriptions first so no callback runs during QObject teardown.
    trackingPollTimer_.stop();
    gestureClearTimer_.stop();
    plateCountdownTimer_.stop();
    gestureEventSub_.reset();
    statusSub_.reset();
    layerStackSub_.reset();
}

void StudioViewModel::applyStatus(const app::EngineStatus& status) {
    const bool stateChanged =
        status_.camera != status.camera ||
        status_.cameraMode != status.cameraMode ||
        status_.requestedSource != status.requestedSource ||
        status_.effectiveSource != status.effectiveSource ||
        status_.outputFault != status.outputFault ||
        status_.lastFault != status.lastFault ||
        status_.virtualCameraConnected != status.virtualCameraConnected ||
        status_.virtualCamera != status.virtualCamera ||
        status_.virtualCameraFormat != status.virtualCameraFormat ||
        status_.lastVirtualCameraError != status.lastVirtualCameraError ||
        status_.emergencyHotkey != status.emergencyHotkey ||
        status_.emergencyHotkeyRegistered != status.emergencyHotkeyRegistered ||
        status_.emergencyHotkeyDisplay != status.emergencyHotkeyDisplay ||
        status_.tracking.state != status.tracking.state ||
        status_.tracking.provider != status.tracking.provider ||
        status_.tracking.degraded != status.tracking.degraded ||
        status_.tracking.lastError != status.tracking.lastError ||
        status_.presence != status.presence ||
        status_.hasBackgroundPlate != status.hasBackgroundPlate;

    status_ = status;
    if (stateChanged) {
        emit statusChanged();
    }
    const auto now = Clock::now();
    if (stateChanged || lastTelemetryEmitTime_ == Timestamp{} ||
        (now - lastTelemetryEmitTime_) >= std::chrono::milliseconds(250)) {
        lastTelemetryEmitTime_ = now;
        emit telemetryChanged();
    }
}

void StudioViewModel::applyLayerStack(const vfx::LayerStack& stack) {
    layerStack_ = stack;
    if (findLayer(selectedLayerId_) == nullptr) {
        selectedLayerId_ = layerStack_.layers.empty()
                               ? QString()
                               : QString::fromStdString(layerStack_.layers.back().id);
    }
    emit layerStackChanged();
    emit selectedLayerChanged();
}

void StudioViewModel::setRhiName(const QString& name) {
    if (rhiName_ == name) return;
    rhiName_ = name;
    emit rhiNameChanged();
}

void StudioViewModel::setActiveNav(const QString& nav) {
    if (activeNav_ == nav) return;
    activeNav_ = nav;
    emit activeNavChanged();
}

void StudioViewModel::setTheaterMode(bool enabled) {
    if (theaterMode_ == enabled) return;
    theaterMode_ = enabled;
    emit theaterModeChanged();
}

bool StudioViewModel::cameraConnected() const {
    return status_.camera == capture::CameraStatus::Running ||
           status_.camera == capture::CameraStatus::Starting;
}

QString StudioViewModel::cameraModeText() const {
    if (!status_.cameraMode.has_value()) {
        return QStringLiteral("Idle");
    }
    const auto& m = *status_.cameraMode;
    return QStringLiteral("%1x%2 @ %3 fps")
        .arg(m.size.width)
        .arg(m.size.height)
        .arg(std::lround(m.rate.fps()));
}

QString StudioViewModel::cameraStatusText() const {
    switch (status_.camera) {
        case capture::CameraStatus::Stopped: return QStringLiteral("Stopped");
        case capture::CameraStatus::Starting: return QStringLiteral("Starting");
        case capture::CameraStatus::Running: return QStringLiteral("Running");
        case capture::CameraStatus::Lost: return QStringLiteral("Lost (Unplugged)");
        case capture::CameraStatus::Busy: return QStringLiteral("Busy");
        case capture::CameraStatus::Error: return QStringLiteral("Error");
    }
    return QStringLiteral("Stopped");
}

QString StudioViewModel::cameraStatusLevel() const {
    switch (status_.camera) {
        case capture::CameraStatus::Running: return QStringLiteral("ok");
        case capture::CameraStatus::Starting:
        case capture::CameraStatus::Lost:
        case capture::CameraStatus::Busy: return QStringLiteral("warn");
        case capture::CameraStatus::Error: return QStringLiteral("error");
        case capture::CameraStatus::Stopped:
        default: return QStringLiteral("idle");
    }
}

QString StudioViewModel::virtualCameraStatusText() const {
    switch (status_.virtualCamera) {
        case app::VirtualCameraState::Streaming:
            if (!status_.virtualCameraFormat.empty()) {
                return QStringLiteral("Live (%1)")
                    .arg(QString::fromStdString(status_.virtualCameraFormat));
            }
            return QStringLiteral("Live in Another App");
        case app::VirtualCameraState::Idle:
            return QStringLiteral("Ready");
        case app::VirtualCameraState::NotInstalled:
            return QStringLiteral("Not Installed");
        case app::VirtualCameraState::Busy:
            return QStringLiteral("Used by Another Danji Cam");
        case app::VirtualCameraState::Error:
            return QStringLiteral("Error");
        case app::VirtualCameraState::Off:
        default:
            return status_.virtualCameraConnected ? QStringLiteral("Live") : QStringLiteral("Off");
    }
}

QString StudioViewModel::virtualCameraStateLevel() const {
    switch (status_.virtualCamera) {
        case app::VirtualCameraState::Streaming: return QStringLiteral("ok");
        case app::VirtualCameraState::NotInstalled:
        case app::VirtualCameraState::Busy: return QStringLiteral("warn");
        case app::VirtualCameraState::Error: return QStringLiteral("error");
        case app::VirtualCameraState::Idle:
        case app::VirtualCameraState::Off:
        default: return status_.virtualCameraConnected ? QStringLiteral("ok") : QStringLiteral("idle");
    }
}

QString StudioViewModel::virtualCameraHint() const {
    switch (status_.virtualCamera) {
        case app::VirtualCameraState::NotInstalled:
            return QStringLiteral(
                "Run tools/vcam/register.ps1 as Administrator (or the installer) to register Danji Cam.");
        case app::VirtualCameraState::Busy:
            return QStringLiteral("Another Danji Cam instance is already feeding the virtual camera.");
        case app::VirtualCameraState::Error:
            return status_.lastVirtualCameraError.empty()
                       ? QStringLiteral("Virtual camera encountered an error.")
                       : QString::fromStdString(status_.lastVirtualCameraError);
        case app::VirtualCameraState::Idle:
            return QStringLiteral("Select \"Danji Cam\" in Discord, OBS, or Zoom to start streaming.");
        case app::VirtualCameraState::Streaming:
        case app::VirtualCameraState::Off:
        default:
            return {};
    }
}

QString StudioViewModel::requestedSourceText() const {
    return outputSourceToString(status_.requestedSource);
}

QString StudioViewModel::effectiveSourceText() const {
    return outputSourceToString(status_.effectiveSource);
}

QString StudioViewModel::outputFaultState() const {
    switch (status_.outputFault) {
        case app::OutputFault::None: return QStringLiteral("None");
        case app::OutputFault::Degraded: return QStringLiteral("Degraded");
        case app::OutputFault::Latched: return QStringLiteral("Latched");
    }
    return QStringLiteral("None");
}

QString StudioViewModel::emergencyHotkeyDisplay() const {
    return status_.emergencyHotkeyDisplay.empty()
               ? QStringLiteral("Ctrl+Alt+0")
               : QString::fromStdString(status_.emergencyHotkeyDisplay);
}

bool StudioViewModel::preferFrameRateSupported() const {
    return controller_.cameraControlRange(capture::CameraControl::PreferFrameRate).has_value();
}

bool StudioViewModel::preferFrameRate() const {
    const auto val = controller_.cameraControl(capture::CameraControl::PreferFrameRate);
    return val.has_value() && *val != 0;
}

QString StudioViewModel::trackingStateText() const {
    switch (status_.tracking.state) {
        case tracking::TrackingState::Off: return QStringLiteral("Off");
        case tracking::TrackingState::Loading: return QStringLiteral("Loading Models...");
        case tracking::TrackingState::Running: return QStringLiteral("Running");
        case tracking::TrackingState::Unavailable: return QStringLiteral("Unavailable");
    }
    return QStringLiteral("Off");
}

QString StudioViewModel::trackingStateLevel() const {
    switch (status_.tracking.state) {
        case tracking::TrackingState::Running:
            return status_.tracking.degraded ? QStringLiteral("warn") : QStringLiteral("ok");
        case tracking::TrackingState::Loading:
            return QStringLiteral("warn");
        case tracking::TrackingState::Unavailable:
            return QStringLiteral("error");
        case tracking::TrackingState::Off:
        default:
            return QStringLiteral("idle");
    }
}

QString StudioViewModel::presenceStateText() const {
    switch (status_.presence) {
        case compositor::PresenceState::Visible: return QStringLiteral("Visible");
        case compositor::PresenceState::Disappearing: return QStringLiteral("Disappearing");
        case compositor::PresenceState::Disappeared: return QStringLiteral("Disappeared");
        case compositor::PresenceState::Reappearing: return QStringLiteral("Reappearing");
    }
    return QStringLiteral("Visible");
}

QString StudioViewModel::governorLevel() const {
    return status_.governorLevel.empty() ? QStringLiteral("High")
                                         : QString::fromStdString(status_.governorLevel);
}

void StudioViewModel::setSearchQuery(const QString& q) {
    if (searchQuery_ == q) return;
    searchQuery_ = q;
    emit libraryFilterChanged();
}

void StudioViewModel::setSelectedCategory(const QString& cat) {
    if (selectedCategory_ == cat) return;
    selectedCategory_ = cat;
    emit libraryFilterChanged();
}

QVariantList StudioViewModel::filteredEffects() const {
    QVariantList result;
    const QString query = searchQuery_.trimmed().toLower();
    for (const auto& desc : availableEffects_) {
        const QString cat  = QString::fromStdString(desc.category);
        const QString name = QString::fromStdString(desc.displayName);
        const QString info = QString::fromStdString(desc.description);

        if (selectedCategory_ != QStringLiteral("All") && cat != selectedCategory_) continue;
        if (!query.isEmpty() && !name.toLower().contains(query) &&
            !info.toLower().contains(query) && !cat.toLower().contains(query)) {
            continue;
        }

        QVariantMap item;
        item[QStringLiteral("typeId")]          = QString::fromStdString(desc.typeId);
        item[QStringLiteral("displayName")]     = name;
        item[QStringLiteral("category")]        = cat;
        item[QStringLiteral("description")]     = info;
        item[QStringLiteral("supportsTrigger")] = desc.supportsTrigger;
        item[QStringLiteral("defaultBlend")]    = blendModeToString(desc.defaultBlend);
        item[QStringLiteral("defaultAnchor")]   = anchorKindToString(desc.defaultAnchor.kind);
        result.append(item);
    }
    return result;
}

QVariantList StudioViewModel::layers() const {
    QVariantList result;
    for (auto it = layerStack_.layers.rbegin(); it != layerStack_.layers.rend(); ++it) {
        const auto& layer = *it;
        const auto* desc  = findDescriptor(layer.effectType);

        QVariantMap item;
        item[QStringLiteral("id")]              = QString::fromStdString(layer.id);
        item[QStringLiteral("effectType")]      = QString::fromStdString(layer.effectType);
        item[QStringLiteral("displayName")]     = desc ? QString::fromStdString(desc->displayName)
                                                       : QString::fromStdString(layer.effectType);
        item[QStringLiteral("category")]        = desc ? QString::fromStdString(desc->category)
                                                       : QStringLiteral("Custom");
        item[QStringLiteral("enabled")]         = layer.enabled;
        item[QStringLiteral("opacity")]         = static_cast<double>(layer.opacity);
        item[QStringLiteral("blendMode")]       = blendModeToString(layer.blend);
        item[QStringLiteral("anchor")]          = anchorKindToString(layer.anchor.kind);
        item[QStringLiteral("supportsTrigger")] = desc ? desc->supportsTrigger : false;
        result.append(item);
    }
    return result;
}

void StudioViewModel::setSelectedLayerId(const QString& id) {
    if (selectedLayerId_ == id) return;
    selectedLayerId_ = id;
    emit selectedLayerChanged();
}

QVariantMap StudioViewModel::selectedLayerInfo() const {
    const auto* layer = findLayer(selectedLayerId_);
    if (layer == nullptr) return {};
    const auto* desc = findDescriptor(layer->effectType);

    QVariantMap info;
    info[QStringLiteral("id")]              = QString::fromStdString(layer->id);
    info[QStringLiteral("displayName")]     = desc ? QString::fromStdString(desc->displayName)
                                                   : QString::fromStdString(layer->effectType);
    info[QStringLiteral("enabled")]         = layer->enabled;
    info[QStringLiteral("opacity")]         = static_cast<double>(layer->opacity);
    info[QStringLiteral("blendMode")]       = blendModeToString(layer->blend);
    info[QStringLiteral("anchor")]          = anchorKindToString(layer->anchor.kind);
    info[QStringLiteral("supportsTrigger")] = desc ? desc->supportsTrigger : false;
    return info;
}

QVariantList StudioViewModel::selectedLayerParams() const {
    QVariantList out;
    const auto* layer = findLayer(selectedLayerId_);
    if (layer == nullptr) return out;
    const auto* desc = findDescriptor(layer->effectType);
    if (desc == nullptr) return out;

    for (const auto& spec : desc->parameters) {
        QVariantMap row;
        row[QStringLiteral("id")]          = QString::fromStdString(spec.id);
        row[QStringLiteral("displayName")] = QString::fromStdString(spec.displayName);
        row[QStringLiteral("group")]       = QString::fromStdString(spec.group);
        row[QStringLiteral("widgetType")]  = paramWidgetType(spec);
        row[QStringLiteral("min")]         = static_cast<double>(spec.min);
        row[QStringLiteral("max")]         = static_cast<double>(spec.max);
        row[QStringLiteral("step")]        = static_cast<double>(spec.step);

        QStringList options;
        for (const auto& opt : spec.enumOptions) {
            options.append(QString::fromStdString(opt));
        }
        row[QStringLiteral("enumOptions")] = options;

        const auto it = layer->params.find(spec.id);
        const vfx::ParamValue& currentVal = (it != layer->params.end()) ? it->second : spec.defaultValue;
        row[QStringLiteral("value")]        = paramValueToVariant(currentVal, spec.hint);
        row[QStringLiteral("defaultValue")] = paramValueToVariant(spec.defaultValue, spec.hint);
        out.append(row);
    }
    return out;
}

void StudioViewModel::updateTelemetry(double fps, double frameMs) {
    status_.outputFps  = static_cast<float>(fps);
    status_.gpuFrameMs = static_cast<float>(frameMs);
    emit telemetryChanged();
}

void StudioViewModel::setShowTrackingOverlay(bool show) {
    if (showTrackingOverlay_ == show) return;
    showTrackingOverlay_ = show;
    if (showTrackingOverlay_) {
        pollLatestTracking();
        trackingPollTimer_.start();
    } else {
        trackingPollTimer_.stop();
        lastTrackingPtr_.reset();
    }
    emit trackingOverlayChanged();
}

void StudioViewModel::pollLatestTracking() {
    if (!showTrackingOverlay_) return;

    auto latest = controller_.latestTracking();
    if (latest == nullptr) {
        const bool wasActive = trackingOverlay_.value(QStringLiteral("active")).toBool();
        if (lastTrackingPtr_ != nullptr || wasActive) {
            lastTrackingPtr_.reset();
            QVariantMap inactive;
            inactive[QStringLiteral("active")]      = false;
            inactive[QStringLiteral("degraded")]    = status_.tracking.degraded;
            inactive[QStringLiteral("lastGesture")] = lastGestureLabel_;
            trackingOverlay_ = std::move(inactive);
            emit trackingOverlayChanged();
        }
        return;
    }

    if (latest.get() == lastTrackingPtr_.get() && !gestureLabelDirty_) {
        return;
    }

    lastTrackingPtr_   = std::move(latest);
    gestureLabelDirty_ = false;
    const QString provider = status_.tracking.provider.empty()
                                 ? QStringLiteral("GPU")
                                 : QString::fromStdString(status_.tracking.provider);
    applyTrackingSnapshot(*lastTrackingPtr_, provider,
                          static_cast<double>(status_.tracking.latencyMs), lastGestureLabel_);
}

void StudioViewModel::handleGestureEvent(const gesture::GestureEvent& event) {
    QString display = QString::fromStdString(event.gesture.value);
    for (const auto& g : availableGestures_) {
        if (g.id.value == event.gesture.value) {
            display = QString::fromStdString(g.displayName);
            break;
        }
    }
    if (event.hand.has_value()) {
        display += (*event.hand == tracking::Handedness::Left) ? QStringLiteral(" (left)")
                                                               : QStringLiteral(" (right)");
    }

    if (event.phase == gesture::GesturePhase::Begin) {
        activeGestureId_      = event.gesture.value;
        activeGestureHand_    = event.hand;
        lastGestureBeginTime_ = Clock::now();
        lastGestureLabel_     = display;
        gestureLabelDirty_    = true;
        gestureClearTimer_.start();
        emit lastGestureChanged();
        if (showTrackingOverlay_) {
            trackingOverlay_[QStringLiteral("lastGesture")] = lastGestureLabel_;
            emit trackingOverlayChanged();
        }
    } else if (event.phase == gesture::GesturePhase::End) {
        if (event.gesture.value == activeGestureId_ && event.hand == activeGestureHand_) {
            // Instant gestures (wave, swipe) emit Begin + End in the same update; keep their
            // toast visible via gestureClearTimer_ instead of clearing in 0 ms.
            if (Clock::now() - lastGestureBeginTime_ >= std::chrono::milliseconds(350)) {
                clearLastGestureLabel();
            }
        }
    }
}

void StudioViewModel::clearLastGestureLabel() {
    gestureClearTimer_.stop();
    if (lastGestureLabel_.isEmpty()) return;
    lastGestureLabel_.clear();
    activeGestureId_.clear();
    activeGestureHand_.reset();
    gestureLabelDirty_ = true;
    emit lastGestureChanged();
    if (showTrackingOverlay_) {
        trackingOverlay_[QStringLiteral("lastGesture")] = QString();
        emit trackingOverlayChanged();
    }
}

void StudioViewModel::applyTrackingSnapshot(const tracking::TrackingResult& result,
                                            const QString& backend, double latencyMs,
                                            const QString& gestureLabel) {
    QVariantMap snap;
    snap[QStringLiteral("active")]      = true;
    snap[QStringLiteral("degraded")]    = result.degraded;
    snap[QStringLiteral("backend")]     = backend;
    snap[QStringLiteral("latencyMs")]   = latencyMs;
    snap[QStringLiteral("lastGesture")] = gestureLabel;

    auto packPoint = [](const tracking::Landmark& lm) {
        QVariantMap p;
        p[QStringLiteral("x")] = static_cast<double>(std::clamp(lm.x, 0.f, 1.f));
        p[QStringLiteral("y")] = static_cast<double>(std::clamp(lm.y, 0.f, 1.f));
        p[QStringLiteral("c")] = static_cast<double>(lm.confidence);
        return p;
    };

    QVariantMap faceMap;
    faceMap[QStringLiteral("tracked")] = false;
    QVariantMap leftHandMap;
    leftHandMap[QStringLiteral("tracked")] = false;
    QVariantMap rightHandMap;
    rightHandMap[QStringLiteral("tracked")] = false;
    QVariantMap bodyMap;
    bodyMap[QStringLiteral("tracked")] = false;

    if (result.subject.has_value()) {
        const auto& sub = *result.subject;
        if (sub.face && !sub.face->landmarks.empty()) {
            float minX = 1.f, maxX = 0.f, minY = 1.f, maxY = 0.f;
            std::size_t validCount = 0;
            for (const auto& lm : sub.face->landmarks) {
                if (lm.confidence <= 0.2f) continue;
                const float cx = std::clamp(lm.x, 0.f, 1.f);
                const float cy = std::clamp(lm.y, 0.f, 1.f);
                minX = std::min(minX, cx);
                maxX = std::max(maxX, cx);
                minY = std::min(minY, cy);
                maxY = std::max(maxY, cy);
                ++validCount;
            }
            if (validCount > 0) {
                faceMap[QStringLiteral("tracked")] = true;
                faceMap[QStringLiteral("x")]       = static_cast<double>(0.5f * (minX + maxX));
                faceMap[QStringLiteral("y")]       = static_cast<double>(0.5f * (minY + maxY));
                faceMap[QStringLiteral("width")]   = static_cast<double>(std::max(0.12f, maxX - minX));
                faceMap[QStringLiteral("height")]  = static_cast<double>(std::max(0.16f, maxY - minY));
                faceMap[QStringLiteral("rollDeg")] =
                    static_cast<double>(sub.face->roll * 57.2957795f);

                auto exprVal = [&sub](tracking::Expression e) -> double {
                    const auto& opt = sub.face->expressions[static_cast<std::size_t>(e)];
                    return opt.has_value() ? static_cast<double>(std::clamp(*opt, 0.f, 1.f)) : 0.0;
                };
                QVariantMap exprMap;
                exprMap[QStringLiteral("smile")] =
                    0.5 * (exprVal(tracking::Expression::MouthSmileLeft) +
                           exprVal(tracking::Expression::MouthSmileRight));
                exprMap[QStringLiteral("jaw")] = exprVal(tracking::Expression::JawOpen);
                exprMap[QStringLiteral("brow")] =
                    0.5 * (exprVal(tracking::Expression::BrowDownLeft) +
                           exprVal(tracking::Expression::BrowDownRight));
                exprMap[QStringLiteral("blink")] =
                    0.5 * (exprVal(tracking::Expression::EyeBlinkLeft) +
                           exprVal(tracking::Expression::EyeBlinkRight));
                faceMap[QStringLiteral("expressions")] = std::move(exprMap);
            }
        }
        if (sub.leftHand) {
            QVariantList pts;
            pts.reserve(static_cast<qsizetype>(tracking::kHandLandmarkCount));
            for (const auto& lm : sub.leftHand->landmarks) pts.append(packPoint(lm));
            leftHandMap[QStringLiteral("tracked")] = true;
            leftHandMap[QStringLiteral("points")]  = std::move(pts);
        }
        if (sub.rightHand) {
            QVariantList pts;
            pts.reserve(static_cast<qsizetype>(tracking::kHandLandmarkCount));
            for (const auto& lm : sub.rightHand->landmarks) pts.append(packPoint(lm));
            rightHandMap[QStringLiteral("tracked")] = true;
            rightHandMap[QStringLiteral("points")]  = std::move(pts);
        }
        if (sub.body) {
            QVariantList pts;
            pts.reserve(static_cast<qsizetype>(tracking::BodyJoint::Count));
            for (const auto& lm : sub.body->joints) pts.append(packPoint(lm));
            bodyMap[QStringLiteral("tracked")] = true;
            bodyMap[QStringLiteral("points")]  = std::move(pts);
        }
    }

    snap[QStringLiteral("face")]      = std::move(faceMap);
    snap[QStringLiteral("leftHand")]  = std::move(leftHandMap);
    snap[QStringLiteral("rightHand")] = std::move(rightHandMap);
    snap[QStringLiteral("body")]      = std::move(bodyMap);

    trackingOverlay_ = std::move(snap);
    emit trackingOverlayChanged();
}

void StudioViewModel::toggleCleanOutput() {
    const auto next = (status_.requestedSource == output::OutputSource::Clean)
                          ? output::OutputSource::Processed
                          : output::OutputSource::Clean;
    controller_.setOutputSource(next);
}

void StudioViewModel::resumeProcessedOutput() {
    controller_.setOutputSource(output::OutputSource::Processed);
}

void StudioViewModel::toggleDisappear() {
    if (status_.presence == compositor::PresenceState::Disappeared) {
        controller_.requestReappear();
    } else {
        controller_.requestDisappear();
    }
}

void StudioViewModel::startBackgroundPlateCountdown(int seconds) {
    const int clamped = std::clamp(seconds, 1, 10);
    plateCountdownSeconds_ = clamped;
    plateCountdownTimer_.start();
    emit plateCountdownChanged();
}

void StudioViewModel::cancelBackgroundPlateCountdown() {
    if (plateCountdownSeconds_ == 0 && !plateCountdownTimer_.isActive()) return;
    plateCountdownTimer_.stop();
    plateCountdownSeconds_ = 0;
    emit plateCountdownChanged();
}

void StudioViewModel::captureBackgroundPlate() {
    cancelBackgroundPlateCountdown();
    (void)controller_.captureBackgroundPlate();
}

void StudioViewModel::clearBackgroundPlate() {
    controller_.clearBackgroundPlate();
}

void StudioViewModel::setPreviewEnabled(bool enabled) {
    controller_.setPreviewEnabled(enabled);
}

void StudioViewModel::addLayer(const QString& effectTypeId) {
    const auto* desc = findDescriptor(effectTypeId.toStdString());
    if (desc == nullptr) return;

    vfx::LayerStack next = layerStack_;
    vfx::Layer layer;
    layer.id         = "layer_" + std::to_string(nextLayerNum_++);
    layer.effectType = desc->typeId;
    layer.enabled    = true;
    layer.opacity    = 1.f;
    layer.blend      = desc->defaultBlend;
    layer.anchor     = desc->defaultAnchor;
    for (const auto& spec : desc->parameters) {
        layer.params.emplace(spec.id, spec.defaultValue);
    }

    selectedLayerId_ = QString::fromStdString(layer.id);
    next.layers.push_back(std::move(layer));
    commitLayerStack(std::move(next), QStringLiteral("Add Layer"));
}

void StudioViewModel::duplicateLayer(const QString& layerId) {
    vfx::LayerStack   next   = layerStack_;
    const std::string target = layerId.toStdString();
    const auto it = std::ranges::find_if(
        next.layers, [&target](const vfx::Layer& l) { return l.id == target; });
    if (it == next.layers.end()) return;

    vfx::Layer copy = *it;
    copy.id         = "layer_" + std::to_string(nextLayerNum_++);
    selectedLayerId_ = QString::fromStdString(copy.id);
    next.layers.insert(std::next(it), std::move(copy));
    commitLayerStack(std::move(next), QStringLiteral("Duplicate Layer"));
}

void StudioViewModel::resetLayerParams(const QString& layerId) {
    vfx::LayerStack   next   = layerStack_;
    const std::string target = layerId.toStdString();
    for (auto& layer : next.layers) {
        if (layer.id != target) continue;
        const auto* desc = findDescriptor(layer.effectType);
        if (desc == nullptr) return;

        layer.opacity = 1.f;
        layer.blend   = desc->defaultBlend;
        layer.anchor  = desc->defaultAnchor;
        layer.params.clear();
        for (const auto& spec : desc->parameters) {
            layer.params.emplace(spec.id, spec.defaultValue);
        }
        commitLayerStack(std::move(next), QStringLiteral("Reset Layer"));
        return;
    }
}

void StudioViewModel::removeLayer(const QString& layerId) {
    vfx::LayerStack next = layerStack_;
    const std::string target = layerId.toStdString();
    const auto it = std::ranges::find_if(
        next.layers, [&target](const vfx::Layer& l) { return l.id == target; });
    if (it == next.layers.end()) return;
    next.layers.erase(it);
    commitLayerStack(std::move(next), QStringLiteral("Remove Layer"));
}

void StudioViewModel::toggleLayerEnabled(const QString& layerId) {
    vfx::LayerStack next = layerStack_;
    const std::string target = layerId.toStdString();
    for (auto& layer : next.layers) {
        if (layer.id == target) {
            layer.enabled = !layer.enabled;
            commitLayerStack(std::move(next), QStringLiteral("Toggle Layer"));
            return;
        }
    }
}

void StudioViewModel::moveLayer(const QString& layerId, int delta) {
    vfx::LayerStack next = layerStack_;
    const std::string target = layerId.toStdString();
    for (std::size_t i = 0; i < next.layers.size(); ++i) {
        if (next.layers[i].id == target) {
            const int dst = static_cast<int>(i) - delta;
            if (dst >= 0 && dst < static_cast<int>(next.layers.size())) {
                std::swap(next.layers[i], next.layers[static_cast<std::size_t>(dst)]);
                commitLayerStack(std::move(next), QStringLiteral("Reorder Layer"));
            }
            return;
        }
    }
}

void StudioViewModel::setLayerOpacity(const QString& layerId, double opacity) {
    vfx::LayerStack next = layerStack_;
    const std::string target = layerId.toStdString();
    for (auto& layer : next.layers) {
        if (layer.id == target) {
            layer.opacity = std::clamp(static_cast<float>(opacity), 0.f, 1.f);
            commitLayerStack(std::move(next), QStringLiteral("Opacity"),
                             QStringLiteral("opacity:") + layerId);
            return;
        }
    }
}

void StudioViewModel::setLayerBlendMode(const QString& layerId, const QString& blendMode) {
    vfx::LayerStack next = layerStack_;
    const std::string target = layerId.toStdString();
    for (auto& layer : next.layers) {
        if (layer.id == target) {
            layer.blend = stringToBlendMode(blendMode);
            commitLayerStack(std::move(next), QStringLiteral("Blend Mode"));
            return;
        }
    }
}

void StudioViewModel::setLayerAnchor(const QString& layerId, const QString& anchorKind) {
    vfx::LayerStack next = layerStack_;
    const std::string target = layerId.toStdString();
    for (auto& layer : next.layers) {
        if (layer.id == target) {
            layer.anchor.kind = stringToAnchorKind(anchorKind);
            commitLayerStack(std::move(next), QStringLiteral("Anchor"));
            return;
        }
    }
}

void StudioViewModel::setLayerParam(const QString& layerId, const QString& paramId,
                                    const QVariant& value) {
    vfx::LayerStack next = layerStack_;
    const std::string target = layerId.toStdString();
    for (auto& layer : next.layers) {
        if (layer.id != target) continue;
        const auto* desc = findDescriptor(layer.effectType);
        if (desc == nullptr) return;

        const std::string key = paramId.toStdString();
        const auto specIt = std::ranges::find_if(
            desc->parameters, [&key](const vfx::ParamSpec& s) { return s.id == key; });
        if (specIt == desc->parameters.end()) return;

        if (std::holds_alternative<bool>(specIt->defaultValue)) {
            layer.params[key] = value.toBool();
        } else if (specIt->hint == vfx::ParamHint::Color) {
            const QColor c(value.toString());
            if (c.isValid()) {
                layer.params[key] = std::array<float, 4>{
                    static_cast<float>(c.redF()), static_cast<float>(c.greenF()),
                    static_cast<float>(c.blueF()), 1.f};
            }
        } else if (specIt->hint == vfx::ParamHint::Enum ||
                   std::holds_alternative<std::string>(specIt->defaultValue)) {
            layer.params[key] = value.toString().toStdString();
        } else if (specIt->hint == vfx::ParamHint::Integer ||
                   std::holds_alternative<std::int32_t>(specIt->defaultValue)) {
            layer.params[key] = static_cast<std::int32_t>(std::lround(value.toDouble()));
        } else {
            layer.params[key] = static_cast<float>(value.toDouble());
        }

        commitLayerStack(std::move(next), QStringLiteral("Parameter"),
                         QStringLiteral("param:") + layerId + QStringLiteral(":") + paramId);
        return;
    }
}

QString StudioViewModel::undoLabel() const {
    return undoStack_.empty() ? QString() : undoStack_.back().label;
}

QString StudioViewModel::redoLabel() const {
    return redoStack_.empty() ? QString() : redoStack_.back().label;
}

void StudioViewModel::undo() {
    if (undoStack_.empty()) return;
    HistoryEntry prev = std::move(undoStack_.back());
    undoStack_.pop_back();

    redoStack_.push_back(HistoryEntry{
        .stack           = layerStack_,
        .selectedLayerId = selectedLayerId_,
        .label           = prev.label,
    });
    lastEditKey_.clear();
    selectedLayerId_ = prev.selectedLayerId;
    emit historyChanged();
    controller_.setLayerStack(std::move(prev.stack));
}

void StudioViewModel::redo() {
    if (redoStack_.empty()) return;
    HistoryEntry next = std::move(redoStack_.back());
    redoStack_.pop_back();

    undoStack_.push_back(HistoryEntry{
        .stack           = layerStack_,
        .selectedLayerId = selectedLayerId_,
        .label           = next.label,
    });
    lastEditKey_.clear();
    selectedLayerId_ = next.selectedLayerId;
    emit historyChanged();
    controller_.setLayerStack(std::move(next.stack));
}

void StudioViewModel::triggerEffect(const QString& layerId) {
    controller_.triggerEffect(layerId.toStdString());
    emit burstTriggered(layerId);
}

void StudioViewModel::triggerAllBursts() {
    for (const auto& layer : layerStack_.layers) {
        if (layer.enabled) {
            controller_.triggerEffect(layer.id);
        }
    }
    emit burstTriggered(QString());
}

const vfx::EffectDescriptor* StudioViewModel::findDescriptor(std::string_view typeId) const noexcept {
    for (const auto& desc : availableEffects_) {
        if (desc.typeId == typeId) return &desc;
    }
    return nullptr;
}

const vfx::Layer* StudioViewModel::findLayer(const QString& layerId) const {
    const std::string target = layerId.toStdString();
    for (const auto& layer : layerStack_.layers) {
        if (layer.id == target) return &layer;
    }
    return nullptr;
}

void StudioViewModel::commitLayerStack(vfx::LayerStack nextStack, const QString& historyLabel,
                                       const QString& coalesceKey) {
    constexpr std::size_t kMaxHistoryDepth = 64;
    const auto            now              = std::chrono::steady_clock::now();
    const bool            coalesce =
        !coalesceKey.isEmpty() && !undoStack_.empty() && lastEditKey_ == coalesceKey &&
        (now - lastEditTime_) <= std::chrono::milliseconds(400);

    if (!coalesce) {
        if (undoStack_.size() >= kMaxHistoryDepth) {
            undoStack_.erase(undoStack_.begin());
        }
        undoStack_.push_back(HistoryEntry{
            .stack           = layerStack_,
            .selectedLayerId = selectedLayerId_,
            .label           = historyLabel.isEmpty() ? QStringLiteral("Edit") : historyLabel,
        });
    }
    lastEditKey_  = coalesceKey;
    lastEditTime_ = now;
    redoStack_.clear();
    emit historyChanged();

    // Engine is the source of truth; onLayerStackChanged updates our local snapshot.
    controller_.setLayerStack(std::move(nextStack));
}

vfx::Layer StudioViewModel::makeDefaultLayer(std::string_view typeId) {
    vfx::Layer layer;
    layer.id         = "layer_" + std::to_string(nextLayerNum_++);
    layer.effectType = std::string(typeId);
    layer.enabled    = true;
    layer.opacity    = 1.f;
    if (const auto* desc = findDescriptor(typeId)) {
        layer.blend  = desc->defaultBlend;
        layer.anchor = desc->defaultAnchor;
        for (const auto& spec : desc->parameters) {
            layer.params.emplace(spec.id, spec.defaultValue);
        }
    }
    return layer;
}

void StudioViewModel::seedPresetsAndAssets() {
    auto buildStack = [this](std::initializer_list<std::string_view> types) {
        vfx::LayerStack st;
        for (auto t : types) {
            st.layers.push_back(makeDefaultLayer(t));
        }
        return st;
    };

    presets_.push_back(PresetEntry{
        .id          = QStringLiteral("builtin.romantic_hearts"),
        .name        = QStringLiteral("Romantic Hearts"),
        .description = QStringLiteral("Dreamy bloom layered with glowing anime heart particles."),
        .builtin     = true,
        .stack       = buildStack({"danji.soft_bloom", "danji.heart_particles"}),
    });
    presets_.push_back(PresetEntry{
        .id          = QStringLiteral("builtin.sakura_breeze"),
        .name        = QStringLiteral("Sakura Breeze"),
        .description = QStringLiteral("Drifting cherry blossom petals with warm bloom and starlight sparkles."),
        .builtin     = true,
        .stack       = buildStack({"danji.soft_bloom", "danji.sakura_petals", "danji.starlight_sparkle"}),
    });
    presets_.push_back(PresetEntry{
        .id          = QStringLiteral("builtin.power_up"),
        .name        = QStringLiteral("Anime Power-Up"),
        .description = QStringLiteral("Silhouette energy aura paired with dynamic manga speedlines."),
        .builtin     = true,
        .stack       = buildStack({"danji.neon_aura", "danji.speedlines"}),
    });
    presets_.push_back(PresetEntry{
        .id          = QStringLiteral("builtin.kawaii_neko"),
        .name        = QStringLiteral("Kawaii Neko"),
        .description = QStringLiteral("Head-tracked anime cat ears, rosy cheek blush, and soft bloom."),
        .builtin     = true,
        .stack       = buildStack({"danji.soft_bloom", "danji.anime_blush", "danji.cat_ears"}),
    });
    presets_.push_back(PresetEntry{
        .id          = QStringLiteral("builtin.cyber_anime"),
        .name        = QStringLiteral("Cyber Anime"),
        .description = QStringLiteral("Holographic eye visor with neon silhouette aura and chromatic glitch."),
        .builtin     = true,
        .stack       = buildStack({"danji.neon_aura", "danji.cyber_visor", "danji.chromatic_glitch"}),
    });
    presets_.push_back(PresetEntry{
        .id          = QStringLiteral("builtin.arcane_mage"),
        .name        = QStringLiteral("Arcane Mage"),
        .description = QStringLiteral("Floating celestial halo, palm-anchored magic circle, and starlight sparkles."),
        .builtin     = true,
        .stack       = buildStack({"danji.anime_halo", "danji.magic_circle", "danji.starlight_sparkle"}),
    });
    presets_.push_back(PresetEntry{
        .id          = QStringLiteral("builtin.clean_studio"),
        .name        = QStringLiteral("Clean Studio"),
        .description = QStringLiteral("Empty layer stack for natural camera output."),
        .builtin     = true,
        .stack       = vfx::LayerStack{},
    });

    assets_.push_back(AssetEntry{
        .id         = QStringLiteral("builtin.heart_sdf"),
        .name       = QStringLiteral("Anime Heart (Procedural SDF)"),
        .format     = QStringLiteral("HLSL"),
        .dimensions = QStringLiteral("Resolution Independent"),
        .sizeKb     = 4,
        .builtin    = true,
    });
    assets_.push_back(AssetEntry{
        .id         = QStringLiteral("builtin.sakura_sdf"),
        .name       = QStringLiteral("Sakura Petal (Procedural SDF)"),
        .format     = QStringLiteral("HLSL"),
        .dimensions = QStringLiteral("Resolution Independent"),
        .sizeKb     = 4,
        .builtin    = true,
    });
}

QVariantList StudioViewModel::presets() const {
    QVariantList out;
    for (const auto& p : presets_) {
        QVariantMap row;
        row[QStringLiteral("id")]          = p.id;
        row[QStringLiteral("name")]        = p.name;
        row[QStringLiteral("description")] = p.description;
        row[QStringLiteral("builtin")]     = p.builtin;
        row[QStringLiteral("layerCount")]  = static_cast<int>(p.stack.layers.size());
        out.append(row);
    }
    return out;
}

QVariantList StudioViewModel::importedAssets() const {
    QVariantList out;
    for (const auto& a : assets_) {
        QVariantMap row;
        row[QStringLiteral("id")]         = a.id;
        row[QStringLiteral("name")]       = a.name;
        row[QStringLiteral("format")]     = a.format;
        row[QStringLiteral("dimensions")] = a.dimensions;
        row[QStringLiteral("previewUrl")] = a.previewUrl;
        row[QStringLiteral("sizeKb")]     = a.sizeKb;
        row[QStringLiteral("builtin")]    = a.builtin;
        out.append(row);
    }
    return out;
}

QVariantList StudioViewModel::availableCameras() const {
    QVariantList out;
    for (const auto& cam : controller_.cameras()) {
        QVariantMap row;
        row[QStringLiteral("symbolicLink")] = QString::fromStdWString(cam.symbolicLink);
        row[QStringLiteral("friendlyName")] = QString::fromStdWString(cam.friendlyName);
        row[QStringLiteral("isLogitech")]   = cam.isLogitech();
        out.append(row);
    }
    return out;
}

QVariantList StudioViewModel::availableCameraModes() const {
    QVariantList out;
    const auto modes = controller_.cameraModes();
    for (std::size_t i = 0; i < modes.size(); ++i) {
        const auto& m = modes[i];
        QVariantMap row;
        row[QStringLiteral("index")] = static_cast<int>(i);
        row[QStringLiteral("label")] = QStringLiteral("%1x%2 @ %3 fps")
                                           .arg(m.size.width)
                                           .arg(m.size.height)
                                           .arg(std::lround(m.rate.fps()));
        row[QStringLiteral("selected")] = status_.cameraMode.has_value() && (*status_.cameraMode == m);
        out.append(row);
    }
    return out;
}

QVariantList StudioViewModel::cameraControls() const {
    struct ControlDef {
        capture::CameraControl id;
        const char*            key;
        const char*            label;
        bool                   isToggle;
    };
    static constexpr ControlDef kDefs[] = {
        {capture::CameraControl::ExposureAuto, "ExposureAuto", "Auto Exposure", true},
        {capture::CameraControl::Exposure, "Exposure", "Exposure", false},
        {capture::CameraControl::WhiteBalanceAuto, "WhiteBalanceAuto", "Auto White Balance", true},
        {capture::CameraControl::WhiteBalance, "WhiteBalance", "White Balance (K)", false},
        {capture::CameraControl::Brightness, "Brightness", "Brightness", false},
        {capture::CameraControl::Contrast, "Contrast", "Contrast", false},
    };

    QVariantList out;
    for (const auto& def : kDefs) {
        const auto range = controller_.cameraControlRange(def.id);
        if (!range) continue;
        const auto val = controller_.cameraControl(def.id);
        QVariantMap row;
        row[QStringLiteral("key")]      = QString::fromLatin1(def.key);
        row[QStringLiteral("label")]    = QString::fromLatin1(def.label);
        row[QStringLiteral("isToggle")] = def.isToggle;
        row[QStringLiteral("min")]      = range->min;
        row[QStringLiteral("max")]      = range->max;
        row[QStringLiteral("step")]     = range->step;
        row[QStringLiteral("value")]    = val ? *val : range->defaultValue;
        out.append(row);
    }
    return out;
}

void StudioViewModel::loadPersistedPresets() {
    const auto loaded = loadPresetsFromFile(presetStorePath_);
    if (!loaded.has_value()) {
        presetStatusMessage_ =
            QStringLiteral("Could not load saved presets: %1")
                .arg(QString::fromStdString(loaded.error().message));
        return;
    }

    for (const auto& sp : *loaded) {
        QString id = QString::fromStdString(sp.id);
        if (id.isEmpty()) {
            id = QStringLiteral("user.preset_%1").arg(nextPresetNum_++);
        } else if (id.startsWith(QStringLiteral("user.preset_"))) {
            bool ok = false;
            const auto num = id.mid(12).toULongLong(&ok);
            if (ok && num >= nextPresetNum_) {
                nextPresetNum_ = num + 1;
            }
        }
        presets_.push_back(PresetEntry{
            .id          = id,
            .name        = QString::fromStdString(sp.name),
            .description = sp.description.empty()
                               ? QStringLiteral("Custom saved stack (%1 layers).")
                                     .arg(sp.stack.layers.size())
                               : QString::fromStdString(sp.description),
            .builtin     = false,
            .stack       = sp.stack,
        });
    }
}

void StudioViewModel::persistUserPresets() {
    std::vector<StoredPreset> userPresets;
    for (const auto& p : presets_) {
        if (p.builtin) continue;
        userPresets.push_back(StoredPreset{
            .id          = p.id.toStdString(),
            .name        = p.name.toStdString(),
            .description = p.description.toStdString(),
            .stack       = p.stack,
        });
    }
    const auto res = savePresetsToFile(presetStorePath_, userPresets);
    if (!res.has_value()) {
        presetStatusMessage_ =
            QStringLiteral("Failed to save presets: %1")
                .arg(QString::fromStdString(res.error().message));
    } else {
        presetStatusMessage_.clear();
    }
}

void StudioViewModel::loadPersistedGesturesAndAssets() {
    if (const auto loadedGestures = loadGestureMappingsFromFile(gestureStorePath_);
        loadedGestures.has_value() && loadedGestures->has_value()) {
        gestureMappings_ = std::move(**loadedGestures);
        controller_.setGestureMappings(gestureMappings_);
    }

    if (const auto loadedAssets = loadAssetsFromFile(assetStorePath_); loadedAssets.has_value()) {
        for (const auto& sa : *loadedAssets) {
            const QFileInfo fi(QString::fromStdString(sa.filePath));
            if (!fi.exists() || !fi.isFile()) continue;

            QString id = QString::fromStdString(sa.id);
            if (id.isEmpty()) {
                id = QStringLiteral("user.asset_%1").arg(nextAssetNum_++);
            } else if (id.startsWith(QStringLiteral("user.asset_"))) {
                bool       ok  = false;
                const auto num = id.mid(11).toULongLong(&ok);
                if (ok && num >= nextAssetNum_) {
                    nextAssetNum_ = num + 1;
                }
            }
            const QString ext = fi.suffix().toLower();
            assets_.push_back(AssetEntry{
                .id         = id,
                .name       = sa.name.empty() ? fi.fileName() : QString::fromStdString(sa.name),
                .format     = sa.format.empty() ? ext.toUpper() : QString::fromStdString(sa.format),
                .dimensions = QString::fromStdString(sa.dimensions),
                .filePath   = fi.absoluteFilePath(),
                .previewUrl = (ext != QStringLiteral("dds"))
                                  ? QUrl::fromLocalFile(fi.absoluteFilePath()).toString()
                                  : QString(),
                .sizeKb     = sa.sizeKb > 0 ? sa.sizeKb
                                            : std::max(1, static_cast<int>((fi.size() + 1023) / 1024)),
                .builtin    = false,
            });
        }
    }
}

void StudioViewModel::persistGestureMappings() {
    (void)saveGestureMappingsToFile(gestureStorePath_, gestureMappings_);
}

void StudioViewModel::persistUserAssets() {
    std::vector<StoredAsset> out;
    for (const auto& a : assets_) {
        if (a.builtin) continue;
        out.push_back(StoredAsset{
            .id         = a.id.toStdString(),
            .name       = a.name.toStdString(),
            .format     = a.format.toStdString(),
            .dimensions = a.dimensions.toStdString(),
            .filePath   = a.filePath.toStdString(),
            .sizeKb     = a.sizeKb,
        });
    }
    (void)saveAssetsToFile(assetStorePath_, out);
}

void StudioViewModel::applyPreset(const QString& presetId) {
    for (const auto& p : presets_) {
        if (p.id == presetId) {
            // Re-assign fresh layer IDs so effects initialize cleanly.
            vfx::LayerStack copy = p.stack;
            for (auto& layer : copy.layers) {
                layer.id = "layer_" + std::to_string(nextLayerNum_++);
            }
            commitLayerStack(std::move(copy), QStringLiteral("Apply Preset"));
            return;
        }
    }
}

void StudioViewModel::saveCurrentAsPreset(const QString& name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) return;

    presets_.push_back(PresetEntry{
        .id          = QStringLiteral("user.preset_%1").arg(nextPresetNum_++),
        .name        = trimmed,
        .description = QStringLiteral("Custom saved stack (%1 layers).").arg(layerStack_.layers.size()),
        .builtin     = false,
        .stack       = layerStack_,
    });
    persistUserPresets();
    emit presetsChanged();
}

void StudioViewModel::deletePreset(const QString& presetId) {
    const auto it = std::ranges::find_if(
        presets_, [&presetId](const PresetEntry& p) { return p.id == presetId && !p.builtin; });
    if (it == presets_.end()) return;
    presets_.erase(it);
    persistUserPresets();
    emit presetsChanged();
}

bool StudioViewModel::exportPresetToPath(const QString& presetId, const QString& filePath) {
    const QString trimmedPath = normalizeLocalPath(filePath);
    if (trimmedPath.isEmpty()) {
        presetStatusMessage_ = QStringLiteral("Enter a destination .json file path to export.");
        emit presetsChanged();
        return false;
    }

    const auto it = std::ranges::find_if(
        presets_, [&presetId](const PresetEntry& p) { return p.id == presetId; });
    if (it == presets_.end()) {
        presetStatusMessage_ = QStringLiteral("Preset not found.");
        emit presetsChanged();
        return false;
    }

    const StoredPreset sp{
        .id          = it->id.toStdString(),
        .name        = it->name.toStdString(),
        .description = it->description.toStdString(),
        .stack       = it->stack,
    };
    const auto res = exportPresetToFile(std::filesystem::path(trimmedPath.toStdWString()), sp);
    if (!res.has_value()) {
        presetStatusMessage_ =
            QStringLiteral("Export failed: %1").arg(QString::fromStdString(res.error().message));
        emit presetsChanged();
        return false;
    }

    presetStatusMessage_ = QStringLiteral("Exported '%1'.").arg(it->name);
    emit presetsChanged();
    return true;
}

bool StudioViewModel::importPresetFromPath(const QString& filePath) {
    const QString trimmedPath = normalizeLocalPath(filePath);
    if (trimmedPath.isEmpty()) {
        presetStatusMessage_ = QStringLiteral("Enter a preset .json file path to import.");
        emit presetsChanged();
        return false;
    }

    const auto res = importPresetFromFile(std::filesystem::path(trimmedPath.toStdWString()));
    if (!res.has_value()) {
        presetStatusMessage_ =
            QStringLiteral("Import failed: %1").arg(QString::fromStdString(res.error().message));
        emit presetsChanged();
        return false;
    }

    const auto& sp = *res;
    presets_.push_back(PresetEntry{
        .id          = QStringLiteral("user.preset_%1").arg(nextPresetNum_++),
        .name        = QString::fromStdString(sp.name),
        .description = sp.description.empty()
                           ? QStringLiteral("Imported preset (%1 layers).").arg(sp.stack.layers.size())
                           : QString::fromStdString(sp.description),
        .builtin     = false,
        .stack       = sp.stack,
    });
    persistUserPresets();
    if (presetStatusMessage_.isEmpty()) {
        presetStatusMessage_ =
            QStringLiteral("Imported '%1'.").arg(QString::fromStdString(sp.name));
    }
    emit presetsChanged();
    return true;
}

bool StudioViewModel::importAssetFromPath(const QString& filePath) {
    assetImportError_.clear();
    const QString cleaned = normalizeLocalPath(filePath);
    if (cleaned.isEmpty()) {
        assetImportError_ = QStringLiteral("Enter a local image file path (PNG, JPG, WebP, or DDS).");
        emit assetsChanged();
        return false;
    }

    const QFileInfo fi(cleaned);
    if (!fi.exists() || !fi.isFile()) {
        assetImportError_ = QStringLiteral("File not found: %1").arg(cleaned);
        emit assetsChanged();
        return false;
    }

    const QString ext = fi.suffix().toLower();
    static const QStringList kAllowedExts = {
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
        QStringLiteral("webp"), QStringLiteral("dds")};
    if (!kAllowedExts.contains(ext)) {
        assetImportError_ =
            QStringLiteral("Unsupported format '.%1'. Allowed: PNG, JPG, WebP, DDS.").arg(ext);
        emit assetsChanged();
        return false;
    }

    constexpr qint64 kMaxBytes = 16LL * 1024LL * 1024LL;
    if (fi.size() <= 0 || fi.size() > kMaxBytes) {
        assetImportError_ = QStringLiteral("Asset must be between 1 B and 16 MB.");
        emit assetsChanged();
        return false;
    }

    QString dims = QStringLiteral("GPU Texture");
    if (ext != QStringLiteral("dds")) {
        QImageReader reader(cleaned);
        const QSize sz = reader.size();
        if (!sz.isValid() || sz.width() <= 0 || sz.height() <= 0 ||
            sz.width() > 4096 || sz.height() > 4096) {
            assetImportError_ = QStringLiteral("Image dimensions must be valid and <= 4096x4096.");
            emit assetsChanged();
            return false;
        }
        dims = QStringLiteral("%1x%2").arg(sz.width()).arg(sz.height());
    }

    assets_.push_back(AssetEntry{
        .id         = QStringLiteral("user.asset_%1").arg(nextAssetNum_++),
        .name       = fi.fileName(),
        .format     = ext.toUpper(),
        .dimensions = dims,
        .filePath   = fi.absoluteFilePath(),
        .previewUrl = (ext != QStringLiteral("dds"))
                          ? QUrl::fromLocalFile(fi.absoluteFilePath()).toString()
                          : QString(),
        .sizeKb     = std::max(1, static_cast<int>((fi.size() + 1023) / 1024)),
        .builtin    = false,
    });
    persistUserAssets();
    emit assetsChanged();
    return true;
}

void StudioViewModel::removeAsset(const QString& assetId) {
    const auto it = std::ranges::find_if(
        assets_, [&assetId](const AssetEntry& a) { return a.id == assetId && !a.builtin; });
    if (it == assets_.end()) return;
    assets_.erase(it);
    persistUserAssets();
    emit assetsChanged();
}

void StudioViewModel::selectCamera(const QString& symbolicLink) {
    const std::wstring target = symbolicLink.toStdWString();
    if (controller_.selectCamera(target).has_value()) {
        for (const auto& cam : controller_.cameras()) {
            if (cam.symbolicLink == target) {
                cameraName_ = QString::fromStdWString(cam.friendlyName);
                break;
            }
        }
    }
    emit statusChanged();
}

void StudioViewModel::refreshCameras() {
    const auto cams = controller_.cameras();
    if (!cams.empty() && cameraName_ == QStringLiteral("No Camera")) {
        cameraName_ = QString::fromStdWString(cams.front().friendlyName);
    }
    emit statusChanged();
}

void StudioViewModel::selectCameraMode(int modeIndex) {
    const auto modes = controller_.cameraModes();
    if (modeIndex < 0 || static_cast<std::size_t>(modeIndex) >= modes.size()) return;
    (void)controller_.setCameraMode(modes[static_cast<std::size_t>(modeIndex)]);
}

void StudioViewModel::setCameraControl(const QString& controlName, int value) {
    capture::CameraControl ctrl = capture::CameraControl::Brightness;
    if (controlName == QStringLiteral("PreferFrameRate")) ctrl = capture::CameraControl::PreferFrameRate;
    else if (controlName == QStringLiteral("ExposureAuto")) ctrl = capture::CameraControl::ExposureAuto;
    else if (controlName == QStringLiteral("Exposure")) ctrl = capture::CameraControl::Exposure;
    else if (controlName == QStringLiteral("WhiteBalanceAuto")) ctrl = capture::CameraControl::WhiteBalanceAuto;
    else if (controlName == QStringLiteral("WhiteBalance")) ctrl = capture::CameraControl::WhiteBalance;
    else if (controlName == QStringLiteral("Brightness")) ctrl = capture::CameraControl::Brightness;
    else if (controlName == QStringLiteral("Contrast")) ctrl = capture::CameraControl::Contrast;
    else return;

    (void)controller_.setCameraControl(ctrl, value);
    emit statusChanged();
}

void StudioViewModel::setPreferFrameRate(bool enabled) {
    // Issue #30 / P1 (R-03b): delegate to CameraControl::PreferFrameRate (0/1) so the
    // capture source manages gain in dim light and restores settings cleanly on close.
    (void)controller_.setCameraControl(capture::CameraControl::PreferFrameRate, enabled ? 1 : 0);
    emit statusChanged();
}

void StudioViewModel::setEmergencyHotkeyPreset(const QString& displayText, int modifiers,
                                               int virtualKey) {
    app::HotkeyBinding binding{
        .modifiers  = static_cast<std::uint32_t>(modifiers),
        .virtualKey = static_cast<std::uint32_t>(virtualKey),
    };
    if (controller_.setEmergencyHotkey(binding).has_value()) {
        status_.emergencyHotkeyDisplay = displayText.toStdString();
        emit statusChanged();
    }
}

QVariantList StudioViewModel::availableGestures() const {
    QVariantList out;
    for (const auto& g : availableGestures_) {
        QVariantMap row;
        row[QStringLiteral("id")]          = QString::fromStdString(g.id.value);
        row[QStringLiteral("displayName")]  = QString::fromStdString(g.displayName);
        row[QStringLiteral("description")]  = QString::fromStdString(g.description);
        row[QStringLiteral("supportsHold")] = g.supportsHold;
        out.append(row);
    }
    return out;
}

QVariantList StudioViewModel::gestureMappings() const {
    auto phaseToString = [](gesture::GesturePhase ph) {
        switch (ph) {
            case gesture::GesturePhase::Begin: return QStringLiteral("Begin");
            case gesture::GesturePhase::Hold: return QStringLiteral("Hold");
            case gesture::GesturePhase::End: return QStringLiteral("End");
        }
        return QStringLiteral("Begin");
    };

    auto gestureDisplayName = [this](const std::string& id) {
        for (const auto& g : availableGestures_) {
            if (g.id.value == id) return QString::fromStdString(g.displayName);
        }
        return QString::fromStdString(id);
    };

    QVariantList out;
    for (std::size_t i = 0; i < gestureMappings_.size(); ++i) {
        const auto& m = gestureMappings_[i];
        QVariantMap row;
        row[QStringLiteral("index")]         = static_cast<int>(i);
        row[QStringLiteral("gestureId")]     = QString::fromStdString(m.gesture.value);
        row[QStringLiteral("gestureName")]   = gestureDisplayName(m.gesture.value);
        row[QStringLiteral("phase")]         = phaseToString(m.phase);
        row[QStringLiteral("minConfidence")] = static_cast<double>(m.minConfidence);
        row[QStringLiteral("cooldownMs")] =
            static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(m.cooldown).count());

        if (const auto* trig = std::get_if<gesture::TriggerEffect>(&m.action)) {
            row[QStringLiteral("actionType")]    = QStringLiteral("TriggerEffect");
            row[QStringLiteral("actionSummary")] = QStringLiteral("Trigger Effect (%1)").arg(QString::fromStdString(trig->layerId));
        } else if (const auto* tog = std::get_if<gesture::ToggleLayer>(&m.action)) {
            row[QStringLiteral("actionType")]    = QStringLiteral("ToggleLayer");
            row[QStringLiteral("actionSummary")] = QStringLiteral("Toggle Layer (%1)").arg(QString::fromStdString(tog->layerId));
        } else if (std::holds_alternative<gesture::Disappear>(m.action)) {
            row[QStringLiteral("actionType")]    = QStringLiteral("Disappear");
            row[QStringLiteral("actionSummary")] = QStringLiteral("Disappear (Persistent)");
        } else if (std::holds_alternative<gesture::Reappear>(m.action)) {
            row[QStringLiteral("actionType")]    = QStringLiteral("Reappear");
            row[QStringLiteral("actionSummary")] = QStringLiteral("Reappear");
        } else if (const auto* sw = std::get_if<gesture::SwitchPreset>(&m.action)) {
            row[QStringLiteral("actionType")]    = QStringLiteral("SwitchPreset");
            row[QStringLiteral("actionSummary")] = QStringLiteral("Switch Preset (%1)").arg(QString::fromStdString(sw->presetId));
        } else {
            row[QStringLiteral("actionType")]    = QStringLiteral("SetLayerParam");
            row[QStringLiteral("actionSummary")] = QStringLiteral("Set Layer Param");
        }
        out.append(row);
    }
    return out;
}

bool StudioViewModel::addGestureMapping(const QString& gestureId, const QString& phase,
                                        const QString& actionType, const QString& targetId,
                                        double minConfidence, int cooldownMs) {
    if (gestureId.trimmed().isEmpty()) return false;

    gesture::GesturePhase ph = gesture::GesturePhase::Begin;
    if (phase == QStringLiteral("Hold")) ph = gesture::GesturePhase::Hold;
    else if (phase == QStringLiteral("End")) ph = gesture::GesturePhase::End;

    gesture::Action action;
    if (actionType == QStringLiteral("TriggerEffect")) {
        action = gesture::TriggerEffect{.layerId = targetId.toStdString()};
    } else if (actionType == QStringLiteral("ToggleLayer")) {
        action = gesture::ToggleLayer{.layerId = targetId.toStdString()};
    } else if (actionType == QStringLiteral("Disappear")) {
        action = gesture::Disappear{};
    } else if (actionType == QStringLiteral("Reappear")) {
        action = gesture::Reappear{};
    } else if (actionType == QStringLiteral("SwitchPreset")) {
        action = gesture::SwitchPreset{.presetId = targetId.toStdString()};
    } else {
        // Explicitly rejects unsupported or disallowed actions (e.g., Emergency Clean per ADR-0010).
        return false;
    }

    gestureMappings_.push_back(gesture::GestureMapping{
        .gesture       = {gestureId.toStdString()},
        .phase         = ph,
        .minConfidence = std::clamp(static_cast<float>(minConfidence), 0.1f, 1.f),
        .cooldown      = std::chrono::milliseconds(std::clamp(cooldownMs, 0, 10000)),
        .action        = std::move(action),
    });
    controller_.setGestureMappings(gestureMappings_);
    persistGestureMappings();
    emit gestureMappingsChanged();
    return true;
}

void StudioViewModel::removeGestureMapping(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= gestureMappings_.size()) return;
    gestureMappings_.erase(gestureMappings_.begin() + index);
    controller_.setGestureMappings(gestureMappings_);
    persistGestureMappings();
    emit gestureMappingsChanged();
}

void StudioViewModel::updateGestureMappingConfidence(int index, double minConfidence) {
    if (index < 0 || static_cast<std::size_t>(index) >= gestureMappings_.size()) return;
    gestureMappings_[static_cast<std::size_t>(index)].minConfidence =
        std::clamp(static_cast<float>(minConfidence), 0.1f, 1.f);
    controller_.setGestureMappings(gestureMappings_);
    persistGestureMappings();
    emit gestureMappingsChanged();
}

void StudioViewModel::updateGestureMappingCooldown(int index, int cooldownMs) {
    if (index < 0 || static_cast<std::size_t>(index) >= gestureMappings_.size()) return;
    gestureMappings_[static_cast<std::size_t>(index)].cooldown =
        std::chrono::milliseconds(std::clamp(cooldownMs, 0, 10000));
    controller_.setGestureMappings(gestureMappings_);
    persistGestureMappings();
    emit gestureMappingsChanged();
}

}  // namespace danji::ui
