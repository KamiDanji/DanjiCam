// Danji Cam — Live preview QQuickItem rendering synthetic camera frames & VFX
// through Qt Quick's Direct3D 11 RHI scene graph (ADR-0008).
#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QQuickItem>
#include <QTimer>

#include <cstdint>
#include <vector>

namespace danji::ui {

class StudioViewModel;

class SyntheticPreviewItem : public QQuickItem {
    Q_OBJECT

    Q_PROPERTY(QObject* viewModel READ viewModel WRITE setViewModel NOTIFY viewModelChanged)

public:
    explicit SyntheticPreviewItem(QQuickItem* parent = nullptr);

    [[nodiscard]] QObject* viewModel() const;
    void                   setViewModel(QObject* vm);

signals:
    void viewModelChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* data) override;
    void     itemChange(ItemChange change, const ItemChangeData& value) override;

private:
    void syncTimerState();
    struct PreviewHeart {
        float x = 0.5f;
        float y = 0.6f;
        float vx = 0.f;
        float vy = -0.2f;
        float age = 0.f;
        float life = 0.f;
        float size = 18.f;
        float phase = 0.f;
        float colorMix = 0.f;
    };

    void onTick();
    void renderSyntheticFrame();
    void spawnBurst(int count);

    StudioViewModel*          viewModel_ = nullptr;
    QTimer                    tickTimer_;
    QElapsedTimer             clock_;
    QElapsedTimer             fpsTimer_;
    QImage                    frameBuffer_;
    std::vector<PreviewHeart> hearts_;
    std::uint64_t             frameIndex_    = 0;
    int                       framesInWindow_ = 0;
    double                    elapsedSec_    = 0.0;
    bool                      frameDirty_    = true;
};

}  // namespace danji::ui
