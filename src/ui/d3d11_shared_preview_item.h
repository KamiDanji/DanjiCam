// Danji Cam — QQuickRhiItem live preview consuming EngineController::previewSurface()
// shared D3D11 NT-handle textures + ID3D11Fence (P7, ARCHITECTURE §4.10, ADR-0008).
#pragma once

#include <QQuickRhiItem>
#include <QTimer>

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
    StudioViewModel* viewModel_ = nullptr;
    QTimer           standbyPollTimer_;
    bool             active_ = false;
};

}  // namespace danji::ui
