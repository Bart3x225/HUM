// HUM — a non-activating media overlay.

#include <QApplication>
#include "tray.h"
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include "art.h"
#include "backend.h"
#include "lyrics.h"
#include "prefs.h"
#include "remote.h"
#include "surface.h"
#include "theme.h"
#include "translator.h"
#ifdef Q_OS_WIN
#include "windows/audio.h"
#include "windows/focus.h"
#include "windows/hotkeys.h"
#include "windows/ipc.h"
#include "windows/players.h"
#include <QFontDatabase>
using Audio = WinAudio;
using Focus = WinFocus;
using Players = WinPlayers;
#else
#include "audio.h"
#include "focus.h"
#include "players.h"
#endif
#include <memory>

int main(int argc, char* argv[])
{
    if (argc == 2 && (QByteArray(argv[1]) == "--help" || QByteArray(argv[1]) == "-h")) {
        QTextStream(stdout) << "HUM — Heads Up Music\nhum settings | start | " << Remote::commands().join(" | ") << "\n";
        return 0;
    }
#ifdef Q_OS_WIN
    const bool noDisplay = false;
#else
    // A client launched from a tty can still address an existing instance.
    const bool noDisplay = qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM");
    if (noDisplay)
        qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QApplication app(argc, argv);
    app.setApplicationName("hum");
#ifndef Q_OS_WIN // Qt would append it to a title that already says HUM.
    app.setApplicationDisplayName("HUM");
#endif
    app.setApplicationVersion(HUM_VERSION);

    // Matches the window to hum.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("hum");
    app.setWindowIcon(QIcon::fromTheme("hum", QIcon(":/hum.svg")));

    QQuickStyle::setStyle("Material");
#ifdef Q_OS_WIN
    // JetBrains Mono ships beside the program; the settings use Segoe UI.
    for (const auto &font : QDir(app.applicationDirPath() + "/fonts").entryInfoList({"*.ttf"}))
        QFontDatabase::addApplicationFont(font.filePath());
    QFont::insertSubstitution("Noto Sans", "Segoe UI");
#endif

    const QString cmd = app.arguments().value(1, "toggle");
    const bool prefsOnly = cmd == "settings";
    const bool startOnly = cmd == "start";
    const bool shot = !qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT");
    const QString service = "eu.bartserver.HUM";
    if (app.arguments().size() > 2 || (!prefsOnly && !startOnly && !Remote::commands().contains(cmd))) {
        qWarning().noquote() << "hum settings |" << Remote::commands().join(" | ");
        return 2;
    }
    Backend backend;
    Remote remote(backend);
#ifdef Q_OS_WIN
    Ipc ipc;
    if (!prefsOnly && !shot) {
        if (cmd == "quit")
            return Ipc::closeAll() ? 0 : 1;
        if (!ipc.own(remote))
            return startOnly || !Ipc::send(cmd).isEmpty() ? 0 : 1;
        if (!startOnly && cmd != "toggle" && cmd != "expand")
            return 1;
        app.setQuitOnLastWindowClosed(false);
    }
#else
    auto bus = QDBusConnection::sessionBus();
    if (!prefsOnly && !shot) {
        if (!bus.isConnected()) {
            qWarning() << "HUM: no session bus";
            return 1;
        }
        if (!bus.registerObject("/HUM", &remote, QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllProperties)) {
            qWarning() << "HUM: cannot export IPC";
            return 1;
        }
        if (!bus.registerService(service)) {
            // A delayed login launch must not toggle a manually started HUD.
            if (startOnly)
                return bus.interface()->isServiceRegistered(service).value() ? 0 : 1;
            auto request = QDBusMessage::createMethodCall(service, "/HUM", service, "Send");
            request << cmd;
            QDBusReply<bool> r(bus.call(request, QDBus::Block, 2500));
            if (!r.isValid() || !r.value()) {
                qWarning() << "HUM: command rejected";
                return 1;
            }
            return 0;
        }
        if (!startOnly && cmd != "toggle" && cmd != "expand") {
            qWarning() << "HUM: use start, toggle or expand";
            return 1;
        }
        if (app.platformName().startsWith("wayland") && !hasLayer()) {
            qWarning() << "HUM: zwlr_layer_shell_v1 unavailable";
            return 1;
        }
        app.setQuitOnLastWindowClosed(false);
    }
#endif
    if (noDisplay && !shot) {
        qWarning() << "HUM: run from a desktop session";
        return 1;
    }

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    std::unique_ptr<QTemporaryDir> previewConfig;
    if (shot) {
        previewConfig = std::make_unique<QTemporaryDir>();
        if (!previewConfig->isValid())
            return 1;
    }
    QString root = shot ? previewConfig->path() : QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    QString state = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation);
#ifdef Q_OS_WIN
    // The portable version keeps everything in its own folder.
    if (!shot && QFile::exists(app.applicationDirPath() + "/portable.txt"))
        root = state = app.applicationDirPath() + "/data";
    const QString login = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#else
    const QString login = root + "/autostart/hum.desktop";
#endif
    Prefs prefs(backend, root + "/hum/config.json", login);
    auto speak = [&] { translator.choose(prefs.cfg.value("language").toString()); };
    QObject::connect(&prefs, &Prefs::updated, &translator, speak);
    speak();
#ifdef Q_OS_WIN
    if (prefsOnly && !shot)
        prefs.setOccupied(Hotkeys::occupied({prefs.cfg["expandKey"].toString(), prefs.cfg["toggleKey"].toString()}));
#endif
    if (prefsOnly && !shot && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")) {
        auto *query = new QProcess(&prefs);
        QObject::connect(query, &QProcess::finished, &prefs, [query, &prefs] {
            prefs.readBindings(QJsonDocument::fromJson(query->readAllStandardOutput()).array());
            query->deleteLater();
        });
        query->start("hyprctl", {"-j", "binds"});
        QObject::connect(&prefs, &Prefs::shortcutsSaved, &app, [] {
            QProcess::startDetached("hyprctl", {"reload"});
        });
    }
    std::unique_ptr<Art> art;
    std::unique_ptr<Players> players;
    std::unique_ptr<Audio> audio;

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    std::unique_ptr<Surface> surface;
    std::unique_ptr<Tray> tray;
    std::unique_ptr<Focus> focus;
#ifdef Q_OS_WIN
    std::unique_ptr<Hotkeys> hotkeys;
#endif
    engine.rootContext()->setContextProperty("prefs", &prefs);
    engine.load(QUrl(prefsOnly ? "qrc:/Settings.qml" : "qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    auto* w = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!w)
        return 1;
    if (!prefsOnly) {
        if (shot) {
            backend.command(cmd == "expand" ? "expand" : "toggle");
            w->show();
        } else {

            const auto dir = state + "/hum";
            if (!QDir().mkpath(dir))
                qWarning() << "HUM: cannot create state directory";
            surface = std::make_unique<Surface>(*w, backend, dir + "/position.ini");
            focus = std::make_unique<Focus>(backend);
            art = std::make_unique<Art>(backend);
            players = std::make_unique<Players>(backend);
            auto *lyrics = new Lyrics(backend);
            lyrics->setParent(&backend);
            audio = std::make_unique<Audio>(backend);
            QObject::connect(&backend, &Backend::action, &app, [](QString c) {
                if (c == "settings" && !QProcess::startDetached(QCoreApplication::applicationFilePath(), { "settings" }))
                    qWarning() << "HUM: cannot start settings";
            });
            remote.Send(startOnly ? QStringLiteral("toggle") : cmd);
            if (app.platformName() != "offscreen")
                tray = std::make_unique<Tray>(backend, remote, translator);
#ifdef Q_OS_WIN
            hotkeys = std::make_unique<Hotkeys>([&backend](int key) { backend.command(key ? "toggle" : "expand"); });
            auto bind = [&prefs, &hotkeys, &tray] {
                const auto failed = hotkeys->set({prefs.cfg["expandKey"].toString(), prefs.cfg["toggleKey"].toString()});
                if (!failed.isEmpty() && tray)
                    tray->item.showMessage("HUM · " + failed.join(", "), QObject::tr("This shortcut is already in use."));
            };
            QObject::connect(&prefs, &Prefs::updated, &app, bind);
            bind();
#endif
        }
    }
    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject* shortcut : engine.rootObjects().constFirst()->findChildren<QObject*>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst()))
                if (!window->grabWindow().save(shot)) {
                    QCoreApplication::exit(1);
                    return;
                }
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
