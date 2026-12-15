// Danji Cam — application entry point and composition root (M0.9).
// M0 scope: a Qt Quick window on the D3D11 RHI showing build and GPU info.
// No camera, no effects.
#include <danji/core/log.h>
#include <danji/gpu/gpu_device.h>

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QStandardPaths>
#include <QString>
#include <QVariantMap>

#include <filesystem>

namespace {

std::filesystem::path logFilePath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    std::filesystem::path path = dir.toStdWString();
    std::error_code ec;
    std::filesystem::create_directories(path / "logs", ec);
    return ec ? std::filesystem::path{} : path / "logs" / "danjicam.log";
}

QString describeEngineAdapter() {
#ifdef NDEBUG
    constexpr bool kDebugLayer = false;
#else
    constexpr bool kDebugLayer = true;
#endif
    auto device = danji::gpu::GpuDevice::create(
        {.adapter = danji::gpu::AdapterPreference::HighPerformance, .debugLayer = kDebugLayer});
    if (!device) {
        danji::log::warn("No hardware GPU adapter ({}); trying WARP", device.error().message);
        device = danji::gpu::GpuDevice::create(
            {.adapter = danji::gpu::AdapterPreference::Warp, .debugLayer = kDebugLayer});
    }
    if (!device) {
        danji::log::error("Engine GPU device unavailable: {}", device.error().message);
        return QStringLiteral("unavailable");
    }
    const auto& adapter = (*device)->adapter();
    const QString name = QString::fromStdWString(adapter.description);
    danji::log::info("Engine GPU adapter: {} (vendor 0x{:04X}, {} MB dedicated{})",
                     name.toStdString(), adapter.vendorId,
                     adapter.dedicatedVideoMemory / (1024 * 1024),
                     adapter.software ? ", software" : "");
    return name;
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

    const QString adapterName = describeEngineAdapter();

    QQmlApplicationEngine engine;
    engine.setInitialProperties(QVariantMap{
        {QStringLiteral("versionText"), QStringLiteral(DANJI_VERSION_STRING)},
        {QStringLiteral("buildText"), QStringLiteral(__DATE__ " " __TIME__)},
        {QStringLiteral("adapterText"), adapterName},
    });
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("DanjiCam", "Main");

    auto* window = qobject_cast<QQuickWindow*>(
        engine.rootObjects().isEmpty() ? nullptr : engine.rootObjects().constFirst());
    if (window == nullptr) {
        danji::log::critical("Main.qml did not create a window");
        danji::log::shutdown();
        return 1;
    }
    // Connect before show(): on Windows the scene graph can initialize
    // synchronously inside show(), so a later connection would miss it.
    QObject::connect(window, &QQuickWindow::sceneGraphInitialized, window, [window] {
        const auto api = window->rendererInterface()->graphicsApi();
        danji::log::info("Qt Quick RHI: {}", graphicsApiName(api));
        if (api != QSGRendererInterface::Direct3D11) {
            danji::log::error("Expected the Direct3D 11 RHI (ADR-0008)");
        }
    });
    window->show();

    const int code = QGuiApplication::exec();
    danji::log::info("Danji Cam exiting with code {}", code);
    danji::log::shutdown();
    return code;
}
