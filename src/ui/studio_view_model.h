// Danji Cam — Studio UI view model (Qt 6 Quick bridge, ADR-0008).
// Bridges danji::vfx (EffectRegistry, LayerStack) and EngineController state to QML.
#pragma once

#include <danji/compositor/compositor.h>
#include <danji/output/output.h>
#include <danji/vfx/effect.h>
#include <danji/vfx/registry.h>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <cstdint>

namespace danji::ui {

class StudioViewModel final : public QObject {
    Q_OBJECT

    Q_PROPERTY(QString versionText READ versionText CONSTANT)
    Q_PROPERTY(QString adapterName READ adapterName CONSTANT)
    Q_PROPERTY(QString rhiName READ rhiName WRITE setRhiName NOTIFY rhiNameChanged)

    Q_PROPERTY(QString activeNav READ activeNav WRITE setActiveNav NOTIFY activeNavChanged)

    Q_PROPERTY(bool cameraConnected READ cameraConnected NOTIFY statusChanged)
    Q_PROPERTY(QString cameraName READ cameraName NOTIFY statusChanged)
    Q_PROPERTY(QString cameraModeText READ cameraModeText NOTIFY statusChanged)

    Q_PROPERTY(bool virtualCameraConnected READ virtualCameraConnected NOTIFY statusChanged)
    Q_PROPERTY(QString virtualCameraStatusText READ virtualCameraStatusText NOTIFY statusChanged)

    // Emergency clean-camera output switch (ARCHITECTURE §7.2: independent of presence).
    Q_PROPERTY(bool cleanOutput READ cleanOutput NOTIFY statusChanged)
    Q_PROPERTY(QString effectiveSourceText READ effectiveSourceText NOTIFY statusChanged)
    Q_PROPERTY(bool disappeared READ disappeared NOTIFY statusChanged)
    Q_PROPERTY(QString presenceStateText READ presenceStateText NOTIFY statusChanged)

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

public:
    StudioViewModel(QString versionText, QString adapterName, QObject* parent = nullptr);

    [[nodiscard]] QString versionText() const { return versionText_; }
    [[nodiscard]] QString adapterName() const { return adapterName_; }
    [[nodiscard]] QString rhiName() const { return rhiName_; }
    void                  setRhiName(const QString& name);

    [[nodiscard]] QString activeNav() const { return activeNav_; }
    void                  setActiveNav(const QString& nav);

    [[nodiscard]] bool    cameraConnected() const { return true; }
    [[nodiscard]] QString cameraName() const { return QStringLiteral("Synthetic Brio 4K"); }
    [[nodiscard]] QString cameraModeText() const { return QStringLiteral("1080p60 · Synthetic"); }

    [[nodiscard]] bool    virtualCameraConnected() const { return virtualCameraConnected_; }
    [[nodiscard]] QString virtualCameraStatusText() const;

    [[nodiscard]] bool    cleanOutput() const { return effectiveSource_ == output::OutputSource::Clean; }
    [[nodiscard]] QString effectiveSourceText() const;
    [[nodiscard]] bool    disappeared() const { return presence_ == compositor::PresenceState::Disappeared; }
    [[nodiscard]] QString presenceStateText() const;

    [[nodiscard]] double  outputFps() const { return outputFps_; }
    [[nodiscard]] double  gpuFrameMs() const { return gpuFrameMs_; }
    [[nodiscard]] QString governorLevel() const { return governorLevel_; }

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

    // C++ access for SyntheticPreviewItem (and future EngineController wiring).
    [[nodiscard]] const vfx::LayerStack& currentLayerStack() const noexcept { return layerStack_; }
    [[nodiscard]] std::uint64_t          triggerGeneration() const noexcept { return triggerGeneration_; }
    void                                 updateTelemetry(double fps, double frameMs);

    // QML-invokable studio actions.
    Q_INVOKABLE void toggleCleanOutput();
    Q_INVOKABLE void toggleDisappear();
    Q_INVOKABLE void toggleVirtualCamera();
    Q_INVOKABLE void addLayer(const QString& effectTypeId);
    Q_INVOKABLE void removeLayer(const QString& layerId);
    Q_INVOKABLE void toggleLayerEnabled(const QString& layerId);
    Q_INVOKABLE void moveLayer(const QString& layerId, int delta);
    Q_INVOKABLE void setLayerOpacity(const QString& layerId, double opacity);
    Q_INVOKABLE void setLayerBlendMode(const QString& layerId, const QString& blendMode);
    Q_INVOKABLE void setLayerAnchor(const QString& layerId, const QString& anchorKind);
    Q_INVOKABLE void setLayerParam(const QString& layerId, const QString& paramId, const QVariant& value);
    Q_INVOKABLE void triggerEffect(const QString& layerId);
    Q_INVOKABLE void triggerAllBursts();

signals:
    void rhiNameChanged();
    void activeNavChanged();
    void statusChanged();
    void telemetryChanged();
    void libraryFilterChanged();
    void layerStackChanged();
    void selectedLayerChanged();
    void burstTriggered(const QString& layerId);

private:
    vfx::Layer*       findLayer(const QString& layerId);
    const vfx::Layer* findLayer(const QString& layerId) const;
    void              seedDefaultLayers();

    QString versionText_;
    QString adapterName_;
    QString rhiName_   = QStringLiteral("Direct3D 11");
    QString activeNav_ = QStringLiteral("studio");

    bool                      virtualCameraConnected_ = true;
    output::OutputSource      requestedSource_        = output::OutputSource::Processed;
    output::OutputSource      effectiveSource_        = output::OutputSource::Processed;
    compositor::PresenceState presence_               = compositor::PresenceState::Visible;

    double  outputFps_     = 60.0;
    double  gpuFrameMs_    = 1.8;
    QString governorLevel_ = QStringLiteral("High");

    vfx::EffectRegistry registry_;
    QStringList         categories_;
    QString             searchQuery_;
    QString             selectedCategory_ = QStringLiteral("All");

    vfx::LayerStack layerStack_;
    QString         selectedLayerId_;
    std::uint64_t   nextLayerNum_      = 1;
    std::uint64_t   triggerGeneration_ = 0;
};

}  // namespace danji::ui
