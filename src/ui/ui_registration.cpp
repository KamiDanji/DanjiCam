// Danji Cam — Studio UI QML type registration implementation.
#include "ui_registration.h"
#include "synthetic_preview_item.h"

#include <QQmlEngine>

namespace danji::ui {

void registerQmlTypes() {
    qmlRegisterType<SyntheticPreviewItem>("DanjiCam.Studio", 1, 0, "SyntheticPreview");
}

}  // namespace danji::ui
