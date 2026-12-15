// Danji Cam — Studio UI view model implementation (EngineController + Subscription bridge).
#include "studio_view_model.h"

#include <QColor>
#include <QMetaObject>
#include <QThread>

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

QString paramWidgetType(const vfx::ParamSpec& spec) {
    if (std::holds_alternative<bool>(spec.defaultValue)) return QStringLiteral("bool");
    if (spec.hint == vfx::ParamHint::Color) return QStringLiteral("color");
    if (spec.hint == vfx::ParamHint::Enum) return QStringLiteral("enum");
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
                                 QString adapterName, QObject* parent)
    : QObject(parent),
      controller_(controller),
      versionText_(std::move(versionText)),
      adapterName_(std::move(adapterName)) {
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
    status_     = controller_.status();
    layerStack_ = controller_.layerStack();
    if (!layerStack_.layers.empty()) {
        selectedLayerId_ = QString::fromStdString(layerStack_.layers.back().id);
    }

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
}

StudioViewModel::~StudioViewModel() {
    // Cancel engine subscriptions first so no callback runs during QObject teardown.
    statusSub_.reset();
    layerStackSub_.reset();
}

void StudioViewModel::applyStatus(const app::EngineStatus& status) {
    status_ = status;
    emit statusChanged();
    emit telemetryChanged();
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

QString StudioViewModel::virtualCameraStatusText() const {
    return status_.virtualCameraConnected ? QStringLiteral("Live · 1080p60 NV12")
                                          : QStringLiteral("Standby");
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
        row[QStringLiteral("value")] = paramValueToVariant(currentVal, spec.hint);
        out.append(row);
    }
    return out;
}

void StudioViewModel::updateTelemetry(double fps, double frameMs) {
    status_.outputFps  = static_cast<float>(fps);
    status_.gpuFrameMs = static_cast<float>(frameMs);
    emit telemetryChanged();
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

void StudioViewModel::captureBackgroundPlate() {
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
    commitLayerStack(std::move(next));
}

void StudioViewModel::removeLayer(const QString& layerId) {
    vfx::LayerStack next = layerStack_;
    const std::string target = layerId.toStdString();
    const auto it = std::ranges::find_if(
        next.layers, [&target](const vfx::Layer& l) { return l.id == target; });
    if (it == next.layers.end()) return;
    next.layers.erase(it);
    commitLayerStack(std::move(next));
}

void StudioViewModel::toggleLayerEnabled(const QString& layerId) {
    vfx::LayerStack next = layerStack_;
    const std::string target = layerId.toStdString();
    for (auto& layer : next.layers) {
        if (layer.id == target) {
            layer.enabled = !layer.enabled;
            commitLayerStack(std::move(next));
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
                commitLayerStack(std::move(next));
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
            commitLayerStack(std::move(next));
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
            commitLayerStack(std::move(next));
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
            commitLayerStack(std::move(next));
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

        commitLayerStack(std::move(next));
        return;
    }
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

void StudioViewModel::commitLayerStack(vfx::LayerStack nextStack) {
    // Engine is the source of truth; onLayerStackChanged updates our local snapshot.
    controller_.setLayerStack(std::move(nextStack));
}

}  // namespace danji::ui
