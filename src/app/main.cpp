/*
 * main.cpp - RadioSSH: a remote shell over AX.25 packet radio, Dire Wolf
 * inside.
 *
 * One Qt Quick interface for the desktop and the phone.  The start-up order
 * comes from AX25Chat and AX25Chess, where each step was learned on a real
 * phone: Dire Wolf's data files written where it looks for them, the USB
 * PTT backend installed before the modem can start, the microphone
 * permission asked before the modem starts, the notification permission
 * after.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "AndroidNotify.h"
#include "AndroidPtt.h"
#include "AndroidUi.h"
#include "AppController.h"
#include "ModemRuntime.h"
#include "SshWorker.h"
#include "TerminalView.h"

#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QtQml>
#include <memory>

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#include <QPermissions>
#endif

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    // No organisation name: the settings live in ~/.config/RadioSSH.
    app.setApplicationName(QStringLiteral("RadioSSH"));
    app.setApplicationVersion(QStringLiteral(RADIOSSH_VERSION));
    app.setWindowIcon(QIcon(QStringLiteral(":/radiossh.png")));
    app.setDesktopFileName(QStringLiteral("radiossh"));
    QQuickStyle::setStyle(QStringLiteral("Material"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Remote shell over AX.25 packet radio"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({QStringLiteral("modem-conf"), QStringLiteral("Use this direwolf.conf for the modem."), QStringLiteral("path")});
    parser.addOption({QStringLiteral("no-modem"), QStringLiteral("Do not start the modem at start-up.")});
    parser.process(app);

    modemruntime::prepareDataFolder();
    SshWorker::globalInit();
    qmlRegisterType<TerminalView>("RadioSSH.Terminal", 1, 0, "TerminalView");

#ifdef Q_OS_ANDROID
    androidptt::install();
    androidnotify::install();
    androidui::installDeviceServices();
    androidui::hideSystemBars();
#endif

    AppController controller;
    controller.setOverrides(parser.isSet(QStringLiteral("no-modem")),
                            parser.isSet(QStringLiteral("modem-conf"))
                                ? QFileInfo(parser.value(QStringLiteral("modem-conf"))).absoluteFilePath()
                                : QString());
#ifdef Q_OS_ANDROID
    androidui::keepScreenOn(controller.settings().ui.keepScreenOn);
#endif

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    engine.load(QUrl(QStringLiteral("qrc:/qt/qml/RadioSSH/Main.qml")));
    if (engine.rootObjects().isEmpty()) return 1;

#ifdef Q_OS_ANDROID
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &app, [](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) androidui::hideSystemBars();
    });
#endif

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0) && defined(Q_OS_ANDROID)
    // One request at a time: Android shows one dialog, and a second request
    // made while the first is pending is dropped.
    auto afterMicrophone = [&controller] {
        controller.startup();
        androidnotify::requestPermission();
    };
    if (app.checkPermission(QMicrophonePermission()) == Qt::PermissionStatus::Granted) {
        afterMicrophone();
    } else {
        app.requestPermission(QMicrophonePermission(), &controller, [afterMicrophone, &controller](const QPermission &p) {
            if (p.status() != Qt::PermissionStatus::Granted) {
                emit controller.announce(QObject::tr("Microphone"),
                                         QObject::tr("Without the microphone permission the modem cannot receive. "
                                                     "Grant it in the Android settings of RadioSSH."));
            }
            afterMicrophone();
        });
    }
#else
    QTimer::singleShot(200, &controller, [&controller] { controller.startup(); });
#endif
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [] { androidui::stopKeepAlive(); });

    // RADIOSSH_SCREENSHOT_DIR=<folder> [RADIOSSH_SCREENSHOT_SIZE=412x860]:
    // render every page into PNG files and quit (offscreen platform), to
    // check the interface without a display.
    const QString shotDir = qEnvironmentVariable("RADIOSSH_SCREENSHOT_DIR");
    if (!shotDir.isEmpty()) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        const QStringList size = qEnvironmentVariable("RADIOSSH_SCREENSHOT_SIZE", QStringLiteral("1200x780")).split('x');
        if (window && size.size() == 2) {
            window->setVisibility(QWindow::Windowed);
            window->resize(size.at(0).toInt(), size.at(1).toInt());
        }
        const QString prefix = qEnvironmentVariable("RADIOSSH_SCREENSHOT_PREFIX", QStringLiteral("shot"));
        auto *stepper = new QTimer(&app);
        auto index = std::make_shared<int>(-1);
        QObject::connect(stepper, &QTimer::timeout, &app, [window, shotDir, prefix, index, stepper] {
            if (!window) { QCoreApplication::exit(2); return; }
            const int pages = window->property("pageCount").toInt();
            if (*index >= 0) window->grabWindow().save(QDir(shotDir).filePath(QStringLiteral("%1-%2.png").arg(prefix).arg(*index)));
            if (++*index >= pages) { stepper->stop(); QCoreApplication::quit(); return; }
            window->setProperty("pageIndex", *index);
        });
        stepper->start(1500);
    }
    const int rc = app.exec();
    SshWorker::globalCleanup();
    return rc;
}
