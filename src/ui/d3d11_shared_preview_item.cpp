// Danji Cam — QQuickRhiItem shared D3D11 preview renderer implementation (P7, M1).
#include "d3d11_shared_preview_item.h"

#include "shared_texture_consumer.h"
#include "studio_view_model.h"

#include <QMetaObject>
#include <QQuickWindow>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>

#include <d3d11_4.h>
#include <wrl/client.h>

namespace danji::ui {
namespace {

class D3D11SharedPreviewRenderer final : public QQuickRhiItemRenderer {
public:
    ~D3D11SharedPreviewRenderer() override { consumer_.release(); }

protected:
    void initialize(QRhiCommandBuffer* /*cb*/) override {
        uiDevice5_.Reset();
        uiContext4_.Reset();
        consumer_.release();
        lastFenceValue_ = 0;

        QRhi* r = rhi();
        if (r == nullptr || r->backend() != QRhi::D3D11) {
            return;
        }

        const auto* handles = static_cast<const QRhiD3D11NativeHandles*>(r->nativeHandles());
        if (handles == nullptr || handles->dev == nullptr || handles->context == nullptr) {
            return;
        }

        auto* baseDev = static_cast<ID3D11Device*>(handles->dev);
        auto* baseCtx = static_cast<ID3D11DeviceContext*>(handles->context);
        (void)baseDev->QueryInterface(IID_PPV_ARGS(&uiDevice5_));
        (void)baseCtx->QueryInterface(IID_PPV_ARGS(&uiContext4_));
    }

    void synchronize(QQuickRhiItem* item) override {
        auto* preview = static_cast<D3D11SharedPreviewItem*>(item);
        item_         = preview;
        controller_   = preview->engineController();
        itemVisible_  = preview->isVisible();
    }

    void render(QRhiCommandBuffer* /*cb*/) override {
        if (!itemVisible_ || controller_ == nullptr || !uiDevice5_ || !uiContext4_) {
            reportActive(false);
            return;
        }

        const auto latest = controller_->latestPreviewFrame();
        if (!latest.has_value()) {
            lastFenceValue_ = 0;
            reportActive(false);
            return;
        }

        // Open (or reopen on generation change) the engine's shared NT handles.
        if (!consumer_.isOpen() || consumer_.generation() != latest->generation) {
            lastFenceValue_ = 0;
            auto surface    = controller_->previewSurface();
            if (!surface.has_value()) {
                consumer_.release();
                reportActive(false);
                return;
            }
            if (!consumer_.openSurface(*uiDevice5_.Get(), *surface).has_value()) {
                reportActive(false);
                return;
            }
        }

        QRhiTexture* dstRhiTex = colorTexture();
        if (dstRhiTex == nullptr) {
            reportActive(false);
            return;
        }

        auto* dstD3d =
            reinterpret_cast<ID3D11Texture2D*>(static_cast<quintptr>(dstRhiTex->nativeTexture().object));
        if (dstD3d == nullptr) {
            reportActive(false);
            return;
        }

        D3D11_TEXTURE2D_DESC dstDesc{};
        dstD3d->GetDesc(&dstDesc);
        if (dstDesc.Width == consumer_.surfaceSize().width &&
            dstDesc.Height == consumer_.surfaceSize().height) {
            bool ok = true;
            if (latest->fenceValue != lastFenceValue_) {
                ok = consumer_.copyFrame(*uiContext4_.Get(), *latest, *dstD3d);
                if (ok) {
                    lastFenceValue_ = latest->fenceValue;
                }
            }
            reportActive(ok);
        } else {
            // Request exact color buffer size match on GUI thread for zero-shader CopyResource.
            // Keep active_ latched across resize/mode-switch transitions so SyntheticPreview
            // does not flash on screen for 1-2 frames while the new buffer allocates.
            if (item_ != nullptr) {
                const Size2D sz = consumer_.surfaceSize();
                QMetaObject::invokeMethod(
                    item_,
                    [item = item_, sz] {
                        item->setFixedColorBufferWidth(static_cast<int>(sz.width));
                        item->setFixedColorBufferHeight(static_cast<int>(sz.height));
                        item->update();
                    },
                    Qt::QueuedConnection);
            }
        }
    }

private:
    void reportActive(bool active) {
        if (lastActive_ == active || item_ == nullptr) return;
        lastActive_ = active;
        QMetaObject::invokeMethod(
            item_, [item = item_, active] { item->setActiveState(active); }, Qt::QueuedConnection);
    }

    D3D11SharedPreviewItem*                      item_       = nullptr;
    app::EngineController*                       controller_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D11Device5>        uiDevice5_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext4> uiContext4_;
    SharedTextureConsumer                        consumer_;
    std::uint64_t                                lastFenceValue_ = 0;
    bool                                         lastActive_     = false;
    bool                                         itemVisible_    = true;
};

}  // namespace

D3D11SharedPreviewItem::D3D11SharedPreviewItem(QQuickItem* parent) : QQuickRhiItem(parent) {
    setColorBufferFormat(TextureFormat::RGBA8);
    setAlphaBlending(false);

    // Drive updates strictly when a NEW engine frame arrives (fence/generation changed)
    // instead of spinning update() every vsync, avoiding VRR/G-Sync flicker and wasted presents.
    pollTimer_.setInterval(16);
    connect(&pollTimer_, &QTimer::timeout, this, &D3D11SharedPreviewItem::onPollTick);

    // Pause preview swapchain presents briefly while the user drags the window rapidly.
    moveDebounceTimer_.setSingleShot(true);
    moveDebounceTimer_.setInterval(120);
    connect(&moveDebounceTimer_, &QTimer::timeout, this, [this] {
        windowMoving_ = false;
        syncPolling();
        onPollTick();
    });

    syncPolling();
}

void D3D11SharedPreviewItem::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickRhiItem::itemChange(change, value);
    if (change == ItemSceneChange) {
        attachWindowMoveHooks();
    }
    if (change == ItemVisibleHasChanged || change == ItemSceneChange) {
        syncPolling();
        if (isVisible() && window() != nullptr && !windowMoving_) {
            onPollTick();
        }
    }
}

void D3D11SharedPreviewItem::attachWindowMoveHooks() {
    QQuickWindow* win = window();
    if (hookedWindow_ == win) return;
    if (hookedWindow_ != nullptr) {
        disconnect(hookedWindow_, nullptr, this, nullptr);
    }
    hookedWindow_ = win;
    if (hookedWindow_ != nullptr) {
        connect(hookedWindow_, &QQuickWindow::xChanged, this, &D3D11SharedPreviewItem::onWindowMoved);
        connect(hookedWindow_, &QQuickWindow::yChanged, this, &D3D11SharedPreviewItem::onWindowMoved);
    }
}

void D3D11SharedPreviewItem::onWindowMoved() {
    windowMoving_ = true;
    if (pollTimer_.isActive()) {
        pollTimer_.stop();
    }
    moveDebounceTimer_.start();
}

void D3D11SharedPreviewItem::syncPolling() {
    const bool shouldPoll = isVisible() && window() != nullptr && viewModel_ != nullptr && !windowMoving_;
    if (shouldPoll) {
        const int targetInterval = active_ ? 16 : 100;
        if (pollTimer_.interval() != targetInterval) {
            pollTimer_.setInterval(targetInterval);
        }
        if (!pollTimer_.isActive()) {
            pollTimer_.start();
        }
    } else if (pollTimer_.isActive()) {
        pollTimer_.stop();
    }
}

void D3D11SharedPreviewItem::onPollTick() {
    if (!isVisible() || window() == nullptr || viewModel_ == nullptr || windowMoving_) {
        return;
    }
    auto* ctrl = engineController();
    if (ctrl == nullptr) return;

    const auto latest = ctrl->latestPreviewFrame();
    if (!latest.has_value()) {
        if (active_) {
            lastScheduledFence_ = 0;
            lastScheduledGen_   = 0;
            setActiveState(false);
        }
        return;
    }

    if (latest->fenceValue != lastScheduledFence_ || latest->generation != lastScheduledGen_) {
        lastScheduledFence_ = latest->fenceValue;
        lastScheduledGen_   = latest->generation;
        update();
    }
}

QObject* D3D11SharedPreviewItem::viewModel() const {
    return viewModel_;
}

void D3D11SharedPreviewItem::setViewModel(QObject* vm) {
    auto* typed = qobject_cast<StudioViewModel*>(vm);
    if (viewModel_ == typed) return;
    if (viewModel_ != nullptr) {
        disconnect(viewModel_, nullptr, this, nullptr);
    }
    viewModel_ = typed;
    if (viewModel_ != nullptr) {
        connect(viewModel_, &StudioViewModel::statusChanged, this, [this] {
            if (isVisible() && window() != nullptr && !windowMoving_) {
                onPollTick();
            }
        });
    }
    syncPolling();
    emit viewModelChanged();
    onPollTick();
}

app::EngineController* D3D11SharedPreviewItem::engineController() const noexcept {
    return viewModel_ != nullptr ? &viewModel_->engineController() : nullptr;
}

void D3D11SharedPreviewItem::setActiveState(bool active) {
    if (active_ == active) return;
    active_ = active;
    syncPolling();
    emit activeChanged();
}

QQuickRhiItemRenderer* D3D11SharedPreviewItem::createRenderer() {
    return new D3D11SharedPreviewRenderer();
}

}  // namespace danji::ui
