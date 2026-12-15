// Danji Cam — Studio UI QML type registration implementation.
#include "ui_registration.h"
#include "d3d11_shared_preview_item.h"
#include "synthetic_preview_item.h"

#include <QQmlEngine>

namespace danji::ui {

void registerQmlTypes() {
    qmlRegisterType<SyntheticPreviewItem>("DanjiCam.Studio", 1, 0, "SyntheticPreview");
    qmlRegisterType<D3D11SharedPreviewItem>("DanjiCam.Studio", 1, 0, "D3D11SharedPreview");
}

}  // namespace danji::ui
