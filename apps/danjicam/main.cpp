// Danji Cam — application entry point and composition root (ADR-0008).
// Loads the Qt 6 Quick Studio UI (DanjiCam.Studio) on the Direct3D 11 RHI.
#include <danji/app/engine.h>
#include <danji/core/log.h>
#include <danji/gpu/gpu_device.h>

#include "ui_registration.h"

#include <QGuiApplication>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QStandardPaths>
#include <QString>
#include <QTimer>
#include <QVariantMap>

#include <filesystem>
#include <memory>

Q_IMPORT_QML_PLUGIN(DanjiCam_StudioPlugin)

namespace {

std::filesystem::path logFilePath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    std::filesystem::path path = dir.toStdWString();
    std::error_code ec;
    std::filesystem::create_directories(path / "logs", ec);
    return ec ? std::filesystem::path{} : path / "logs" / "danjicam.log";
}

#ifdef NDEBUG
constexpr bool kDebugBuild = false;
#else
constexpr bool kDebugBuild = true;
#endif

// The engine's GPU device: the high-performance adapter, WARP if there is none.
std::unique_ptr<danji::gpu::GpuDevice> createEngineDevice(QString& adapterName) {
    constexpr bool kDebugLayer = kDebugBuild;
    auto device = danji::gpu::GpuDevice::create(
        {.adapter = danji::gpu::AdapterPreference::HighPerformance, .debugLayer = kDebugLayer});
    if (!device) {
        danji::log::warn("No hardware GPU adapter ({}); trying WARP", device.error().message);
        device = danji::gpu::GpuDevice::create(
            {.adapter = danji::gpu::AdapterPreference::Warp, .debugLayer = kDebugLayer});
    }
    if (!device) {
        danji::log::error("Engine GPU device unavailable: {}", device.error().message);
        adapterName = QStringLiteral("unavailable");
        return nullptr;
    }
    const auto& adapter = (*device)->adapter();
    const QString name = QString::fromStdWString(adapter.description);
    danji::log::info("Engine GPU adapter: {} (vendor 0x{:04X}, {} MB dedicated{})",
                     name.toStdString(), adapter.vendorId,
                     adapter.dedicatedVideoMemory / (1024 * 1024),
                     adapter.software ? ", software" : "");
    adapterName = name;
    return std::move(*device);
}

bool hasArg(int argc, char* argv[], const char* name) {
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == QLatin1String(name)) return true;
    }
    return false;
}

// The real engine, or the UI's synthetic controller with --synthetic or when
// the engine cannot be built.
std::unique_ptr<danji::app::EngineController> createController(int argc, char* argv[], QString& adapterName) {
    auto device = createEngineDevice(adapterName);
    if (hasArg(argc, argv, "--synthetic")) {
        danji::log::info("--synthetic: using the synthetic engine controller");
        return std::make_unique<danji::ui::SyntheticEngineController>();
    }
    if (device) {
        danji::app::EngineOptions options;
        options.syntheticCamera = kDebugBuild || hasArg(argc, argv, "--test-camera");
        auto engine = danji::app::createEngine(std::move(device), options);
        if (engine) return std::move(*engine);
        danji::log::error("Engine failed to start: {}", engine.error().message);
    }
    danji::log::warn("Falling back to the synthetic engine controller");
    return std::make_unique<danji::ui::SyntheticEngineController>();
}

const char* graphicsApiName(QSGRendererInterface::GraphicsApi api) {
    switch (api) {
        case QSGRendererInterface::Direct3D11: return "Direct3D 11";
        case QSGRendererInterface::Direct3D12: return "Direct3D 12";
        case QSGRendererInterface::Vulkan: return "Vulkan";
        case QSGRendererInterface::OpenGL: return "OpenGL";
        case QSGRendererInterface::Software: return "Software";
        default: return "other";
    }
}

QString parseScreenshotArg(int argc, char* argv[]) {
    for (int i = 1; i + 1 < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == QStringLiteral("--screenshot")) {
            return QString::fromLocal8Bit(argv[i + 1]);
        }
    }
    return {};
}

// Builds the engine, the view model and the QML scene, and runs the event loop.
// Everything here, the engine included, is destroyed before main() shuts the log down.
int runStudio(int argc, char* argv[]) {
    QString adapterName;
    const auto controller = createController(argc, argv, adapterName);
    const QString screenshotPath = parseScreenshotArg(argc, argv);

    danji::ui::registerQmlTypes();
    danji::ui::StudioViewModel viewModel(*controller, QStringLiteral(DANJI_VERSION_STRING),
                                         adapterName);

    QQmlApplicationEngine engine;
    engine.setInitialProperties(QVariantMap{
        {QStringLiteral("viewModel"), QVariant::fromValue<QObject*>(&viewModel)},
    });
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, QCoreApplication::instance(),
        [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("DanjiCam.Studio", "StudioWindow");

    auto* window = qobject_cast<QQuickWindow*>(
        engine.rootObjects().isEmpty() ? nullptr : engine.rootObjects().constFirst());
    if (window == nullptr) {
        danji::log::critical("StudioWindow.qml did not create a window");
        return 1;
    }
    // Connect before show(): on Windows the scene graph can initialize
    // synchronously inside show(), so a later connection would miss it.
    QObject::connect(window, &QQuickWindow::sceneGraphInitialized, window, [window, &viewModel] {
        const auto api = window->rendererInterface()->graphicsApi();
        const char* apiName = graphicsApiName(api);
        viewModel.setRhiName(QString::fromUtf8(apiName));
        danji::log::info("Qt Quick RHI: {}", apiName);
        if (api != QSGRendererInterface::Direct3D11) {
            danji::log::error("Expected the Direct3D 11 RHI (ADR-0008)");
        }
    });
    window->show();

    if (!screenshotPath.isEmpty()) {
        int delayMs = 1100;
        for (int i = 1; i + 1 < argc; ++i) {
            if (QString::fromLocal8Bit(argv[i]) == QStringLiteral("--screenshot-delay")) {
                delayMs = QString::fromLocal8Bit(argv[i + 1]).toInt();
            }
        }
        QTimer::singleShot(delayMs, window, [window, screenshotPath] {
            const QImage img = window->grabWindow();
            if (!img.save(screenshotPath)) {
                danji::log::error("Failed to save screenshot to {}", screenshotPath.toStdString());
            } else {
                danji::log::info("Saved Studio UI screenshot to {}", screenshotPath.toStdString());
            }
            QCoreApplication::quit();
        });
    }

    return QGuiApplication::exec();
}

}  // namespace

int main(int argc, char* argv[]) {
    // ADR-0003 / ADR-0008: the UI renders through Qt's D3D11 RHI.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);

    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("DanjiCam"));
    QGuiApplication::setApplicationName(QStringLiteral("Danji Cam"));
    QGuiApplication::setApplicationVersion(QStringLiteral(DANJI_VERSION_STRING));

    danji::log::init({.level = danji::log::Level::Info, .file = logFilePath()});
    danji::log::info("Danji Cam {} starting", DANJI_VERSION_STRING);

    const int code = runStudio(argc, argv);
    danji::log::info("Danji Cam exiting with code {}", code);
    danji::log::shutdown();
    return code;
}
