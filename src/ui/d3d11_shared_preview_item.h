// Danji Cam — QQuickRhiItem live preview consuming EngineController::previewSurface()
// shared D3D11 NT-handle textures + ID3D11Fence (P7, ARCHITECTURE §4.10, ADR-0008).
#pragma once

#include <QQuickRhiItem>
#include <QTimer>

#include <cstdint>

class QQuickWindow;

namespace danji::app {
class EngineController;
}

namespace danji::ui {

class StudioViewModel;

class D3D11SharedPreviewItem : public QQuickRhiItem {
    Q_OBJECT

    Q_PROPERTY(QObject* viewModel READ viewModel WRITE setViewModel NOTIFY viewModelChanged)
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged)

public:
    explicit D3D11SharedPreviewItem(QQuickItem* parent = nullptr);

    [[nodiscard]] QObject*               viewModel() const;
    void                                 setViewModel(QObject* vm);
    [[nodiscard]] app::EngineController* engineController() const noexcept;
    [[nodiscard]] bool                   isActive() const noexcept { return active_; }

    void setActiveState(bool active);

signals:
    void viewModelChanged();
    void activeChanged();

protected:
    QQuickRhiItemRenderer* createRenderer() override;
    void                   itemChange(ItemChange change, const ItemChangeData& value) override;

private:
    void syncPolling();
    void attachWindowMoveHooks();
    void onPollTick();
    void onWindowMoved();

    StudioViewModel* viewModel_ = nullptr;
    QQuickWindow*    hookedWindow_ = nullptr;
    QTimer           pollTimer_;
    QTimer           moveDebounceTimer_;
    std::uint64_t    lastScheduledFence_ = 0;
    std::uint64_t    lastScheduledGen_   = 0;
    bool             windowMoving_       = false;
    bool             active_             = false;
};

}  // namespace danji::ui
