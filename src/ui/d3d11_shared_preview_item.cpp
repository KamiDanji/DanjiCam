// Danji Cam — QQuickRhiItem shared D3D11 preview renderer implementation (P7).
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
    }

    void render(QRhiCommandBuffer* /*cb*/) override {
        if (controller_ == nullptr || !uiDevice5_ || !uiContext4_) {
            reportActive(false);
            return;
        }

        const auto latest = controller_->latestPreviewFrame();
        if (!latest.has_value()) {
            reportActive(false);
            return;
        }

        // Open (or reopen on generation change) the engine's shared NT handles.
        if (!consumer_.isOpen() || consumer_.generation() != latest->generation) {
            auto surface = controller_->previewSurface();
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
            const bool ok = consumer_.copyFrame(*uiContext4_.Get(), *latest, *dstD3d);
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

        // Schedule next frame poll on Qt's vsync cadence.
        update();
    }

private:
    void reportActive(bool active) {
        if (lastActive_ == active || item_ == nullptr) return;
        lastActive_ = active;
        QMetaObject::invokeMethod(
            item_, [item = item_, active] { item->setActiveState(active); }, Qt::QueuedConnection);
    }

    D3D11SharedPreviewItem*                       item_       = nullptr;
    app::EngineController*                        controller_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D11Device5>         uiDevice5_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext4>  uiContext4_;
    SharedTextureConsumer                         consumer_;
    bool                                          lastActive_ = false;
};

}  // namespace

D3D11SharedPreviewItem::D3D11SharedPreviewItem(QQuickItem* parent) : QQuickRhiItem(parent) {
    setColorBufferFormat(TextureFormat::RGBA8);
    setAlphaBlending(false);
}

QObject* D3D11SharedPreviewItem::viewModel() const {
    return viewModel_;
}

void D3D11SharedPreviewItem::setViewModel(QObject* vm) {
    auto* typed = qobject_cast<StudioViewModel*>(vm);
    if (viewModel_ == typed) return;
    viewModel_ = typed;
    emit viewModelChanged();
    update();
}

app::EngineController* D3D11SharedPreviewItem::engineController() const noexcept {
    return viewModel_ != nullptr ? &viewModel_->engineController() : nullptr;
}

void D3D11SharedPreviewItem::setActiveState(bool active) {
    if (active_ == active) return;
    active_ = active;
    emit activeChanged();
}

QQuickRhiItemRenderer* D3D11SharedPreviewItem::createRenderer() {
    return new D3D11SharedPreviewRenderer();
}

}  // namespace danji::ui
