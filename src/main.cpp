#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QFontDatabase>
#include <QUuid>
#include "studio.hpp"
#include "lab_upgrade.hpp"
#include "light_calibration.hpp"
#include "../tests/studio_verify.hpp"
#include "../tests/light_session_verify.hpp"
#include <QIcon>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>

#include <string>

#include "obs_log.hpp"
#include "native_open_panel.hpp"
#include "rgb_light_controller.hpp"
#include "trichrome_image_provider.hpp"
#include "child_window_chrome.hpp"
#ifdef Q_OS_WIN
#include "studio_title_bar_win.hpp"
#endif

namespace {
// Apply the alpha mask before upload: the software scene graph has no shader effects.
class DeviceLogoProvider final : public QQuickImageProvider {
public:
    DeviceLogoProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}

    QImage requestImage(const QString&, QSize* size, const QSize& requested) override {
        const int side = requested.width() > 0 ? requested.width() : 66;
        const QImage original(":/qt/qml/SoftLoafTrichrome/resources/CuteNewDesignLogo.jpg");
        if (original.isNull()) return {};
        QImage result(side, side, QImage::Format_ARGB32_Premultiplied);
        result.fill(Qt::transparent);
        const qreal radius = side * 15.0 / 66.0;
        QPainterPath mask;
        mask.addRoundedRect(QRectF(0, 0, side, side), radius, radius);
        QPainter painter(&result);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setClipPath(mask);
        painter.drawImage(0, 0, original.scaled(result.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        painter.end();
        if (size) *size = result.size();
        return result;
    }
};
}

int main(int argc, char* argv[]) {
#ifdef Q_OS_WIN
    // The observed first-export crash is in dxgi.dll (0xc0000005).
    // Keep UI display independent of Direct3D; RAW/DNG processing remains CPU.
    const bool software_ui = qEnvironmentVariable("TRICHROME_UI_BACKEND") != "rhi";
    if (software_ui) QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    if (qEnvironmentVariableIsEmpty("OMP_STACKSIZE")) qputenv("OMP_STACKSIZE", "16M");
#endif
    QApplication app(argc, argv);
#ifdef Q_OS_WIN
    // Offscreen tests may not enumerate Windows fonts automatically.
    const auto yahei = QStringLiteral("Microsoft YaHei UI");
    if (!QFontDatabase::hasFamily(yahei)) {
        const auto path = QStandardPaths::locate(QStandardPaths::FontsLocation, QStringLiteral("msyh.ttc"));
        if (!path.isEmpty()) QFontDatabase::addApplicationFont(path);
    }
    if (QFontDatabase::hasFamily(yahei)) app.setFont(QFont(yahei, 9));
#endif
    app.setApplicationName("Trichrome Lab");
    app.setApplicationVersion(QStringLiteral(SOFTLOAF_TRICHROME_APP_VERSION));
    app.setApplicationDisplayName(app.applicationName() + " " + app.applicationVersion());
    app.setOrganizationName("Trichrome Lab");
#ifdef Q_OS_WIN
    // The Windows taskbar renders the window icon at 24/32 px. Use the
    // tighter crop so the artwork remains legible at those small sizes.
    app.setWindowIcon(QIcon(
        QStringLiteral(":/qt/qml/SoftLoafTrichrome/resources/TrichromeLabIconWindows.png")));
#else
    app.setWindowIcon(QIcon(
        QStringLiteral(":/qt/qml/SoftLoafTrichrome/resources/TrichromeLabIconRounded.png")));
#endif
    QQuickStyle::setStyle("Basic");

    using namespace softloaf::trichrome::desktop;
    SetNativeApplicationIcon();
    const bool system_uses_chinese =
        QLocale::system().language() == QLocale::Chinese;
    ObsLog("app.startup", {{"event", "begin"},
                           {"system_locale", QLocale::system().name().toStdString()},
                           {"ui_language", system_uses_chinese ? "zh" : "en"}});

    const auto args = app.arguments();
    const bool verify = args.value(1) == "--studio-verify";
    QString statePath;
    if (verify) {
        const QStringList modes{
            "ui", "layout", "compact", "optics", "chartview", "mac", "white", "mix", "tri", "uncal", "hot", "resume", "fff",
            "titlebar", "filmnav", "flat", "flattri", "flatmix", "flatbatch", "rejectwhite", "rejectflat", "rejectmix",
            "synthetic-roll", "synthetic-geometry", "synthetic-titlebar", "synthetic-filmnav", "synthetic-profiles", "synthetic-alerts",
            "synthetic-flat", "synthetic-flattri", "synthetic-flatmix", "synthetic-flatbatch", "synthetic-selectedbatch",
            "synthetic-rejectwhite", "synthetic-rejectflat", "synthetic-rejectmix",
            "lightguide", "lightcoach", "light", "lighttri", "lightsim", "lightfine",
            "synthetic-white", "synthetic-mix", "synthetic-tri", "synthetic-hot", "synthetic-tether",
            "synthetic-resume", "synthetic-layout", "synthetic-compact", "synthetic-chartview"
        };
        if (args.size() != 5 || args[2].isEmpty() || !modes.contains(args[3])) {
            qCritical("Usage: --studio-verify <output> <mode> <input>");
            return 2;
        }
        // Native macOS preferences are not redirected by Qt test mode alone.
        // Isolate controller preferences before constructing the USB controller.
        QStandardPaths::setTestModeEnabled(true);
        statePath = QDir(args[2]).absoluteFilePath("run-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        if (!QDir().mkpath(statePath)) {
            qCritical("Cannot create verification state directory");
            return 2;
        }
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, statePath);
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, statePath);
        qputenv("TRICHROME_TEST_STATE", statePath.toUtf8());
    } else {
        statePath = labDataDirectory();
        importLabPreferences();
    }
    app.setProperty("studioStatePath", statePath);

    RgbLightController rgb_light_controller;
    if (verify) rgb_light_controller.shutdown();
    QObject::connect(&app, &QCoreApplication::aboutToQuit,
                     &rgb_light_controller,
                     [&rgb_light_controller]() { rgb_light_controller.shutdown(); });

    auto *studioImages=new TrichromeImageProvider();
    Studio studio(studioImages,statePath);
    auto *meterImages=new TrichromeImageProvider();
    LightCalibration lightCal(meterImages,statePath);
    QQmlApplicationEngine engine;
    engine.addImageProvider("lightmeter",meterImages);
    engine.rootContext()->setContextProperty("lightCal",&lightCal);
    engine.addImageProvider("studio",studioImages);
    engine.rootContext()->setContextProperty("studio",&studio);
    engine.rootContext()->setContextProperty("rgbLightController",
                                             &rgb_light_controller);
    engine.rootContext()->setContextProperty("systemUsesChinese",
                                             system_uses_chinese);
    engine.addImageProvider("device-logo", new DeviceLogoProvider());
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     &app, []() { QCoreApplication::exit(-1); },
                     Qt::QueuedConnection);
    ObsLog("app.startup", {{"event", "qml_load_start"}});
    QObject::connect(&engine, &QQmlApplicationEngine::warnings,
                     &app, [](const QList<QQmlError>& warnings) {
        for (const QQmlError& warning : warnings)
            ObsLog("qml.warning", {{"message", warning.toString().toStdString()}});
    });
    engine.loadFromModule("SoftLoafTrichrome", "StudioWindow");
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    InstallStudioTitleBar(qobject_cast<QWindow*>(engine.rootObjects().value(0)));
#endif
#ifdef Q_OS_WIN
    InstallChildWindowChrome();
#endif
    ObsLog("app.startup", {{"event", "qml_load_return"},
                           {"root_count", std::to_string(engine.rootObjects().size())}});

    if(verify&&!engine.rootObjects().isEmpty()){
        auto *win=qobject_cast<QQuickWindow*>(engine.rootObjects().front());
        if(args[3]=="lightguide"||args[3]=="lightcoach"||args[3]=="light"||args[3]=="lighttri"||args[3]=="lightsim"||args[3]=="lightfine")verifyLightSession(lightCal,win,args[2],args[4],args[3]);
        else checkStudio(studio,win,args[2],args[3],args[4]);
    }
    const int exit_code = app.exec();
    ObsLog("app.startup", {{"event", "app_exec_return"},
                           {"exit_code", std::to_string(exit_code)}});
    return exit_code;
}
