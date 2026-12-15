// Danji Cam — QQuickRhiItem shared D3D11 preview renderer implementation (P7, M1).
#include "d3d11_shared_preview_item.h"

#include "shared_texture_consumer.h"
#include "studio_view_model.h"

#include <QMetaObject>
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
            if (item_ != nullptr) {
                const Size2D sz = consumer_.surfaceSize();
                QMetaObject::invokeMethod(
                    item_,
                    [item = item_, sz] {
                        item->setFixedColorBufferWidth(static_cast<int>(sz.width));
                        item->setFixedColorBufferHeight(static_cast<int>(sz.height));
                    },
                    Qt::QueuedConnection);
            }
            reportActive(false);
        }

        // Keep polling at Qt's vsync cadence while receiving live frames.
        update();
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

    // Lightweight standby probe (100 ms) so the preview lights up immediately once
    // M1's PreviewSink publishes its first frame or recovers after camera replug.
    standbyPollTimer_.setInterval(100);
    connect(&standbyPollTimer_, &QTimer::timeout, this, [this] {
        if (!active_ && isVisible() && window() != nullptr && viewModel_ != nullptr) {
            update();
        }
    });
    syncPolling();
}

void D3D11SharedPreviewItem::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickRhiItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged || change == ItemSceneChange) {
        syncPolling();
        if (isVisible() && window() != nullptr) {
            update();
        }
    }
}

void D3D11SharedPreviewItem::syncPolling() {
    const bool shouldPoll = !active_ && isVisible() && window() != nullptr;
    if (shouldPoll && !standbyPollTimer_.isActive()) {
        standbyPollTimer_.start();
    } else if (!shouldPoll && standbyPollTimer_.isActive()) {
        standbyPollTimer_.stop();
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
        connect(viewModel_, &StudioViewModel::statusChanged, this, [this] { update(); });
    }
    emit viewModelChanged();
    update();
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
