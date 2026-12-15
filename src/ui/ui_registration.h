// Danji Cam — Studio UI QML type registration entry point (ADR-0008).
#pragma once

#include "studio_view_model.h"
#include "synthetic_engine_controller.h"

namespace danji::ui {

// Registers custom QQuickItem types (SyntheticPreview) into the DanjiCam.Studio QML module.
void registerQmlTypes();

}  // namespace danji::ui
