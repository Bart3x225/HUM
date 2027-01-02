// HUM — a non-activating media overlay.

#include <QApplication>
#include <QFontDatabase>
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
#include "games.h"
#include "lyrics.h"
#include "prefs.h"
#include "remote.h"
#include "spotify.h"
#include "tidal.h"
#include "stream.h"
#include "surface.h"
#include "theme.h"
#include "translator.h"
#include "update.h"
#ifdef Q_OS_WIN
#include "windows/audio.h"
#include "windows/focus.h"
#include "windows/hotkeys.h"
#include "windows/ipc.h"
#include "windows/players.h"
using Audio = WinAudio;
using Focus = WinFocus;
using Players = WinPlayers;
#else
#include "audio.h"
#include "focus.h"
#include "players.h"
#endif
#include <memory>
#ifndef Q_OS_WIN
#include <unistd.h>
static QByteArray restartPath;
#endif

static int run(int argc, char* argv[])
{
    if (argc == 2 && QByteArray(argv[1]) == "--version") {
        QTextStream(stdout) << "HUM " HUM_VERSION "\n";
        return 0;
    }
    if (argc == 2 && (QByteArray(argv[1]) == "--help" || QByteArray(argv[1]) == "-h")) {
        QTextStream(stdout) << "HUM — Heads Up Music\nhum settings | start | " << Remote::commands().join(" | ") << "\n";
        return 0;
    }
#ifdef Q_OS_WIN
    const bool noDisplay = false;
#else
    // A client launched from a tty can still address an existing instance.
    const bool noDisplay = qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM");
    if (argc == 2 && QByteArray(argv[1]) == "--autostart") { // For bin/install.sh.
        QCoreApplication app(argc, argv);
        const Autostart login(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/autostart/hum.desktop");
        return login.enabled() || login.setEnabled(true) ? 0 : 1;
    }
    const bool x11 = !noDisplay && (argc < 2 || QByteArray(argv[1]) != "settings") && needsX11();
    if (noDisplay || x11)
        qputenv("QT_QPA_PLATFORM", noDisplay ? "offscreen" : "xcb");
#endif
    QApplication app(argc, argv);
#ifndef Q_OS_WIN
    if (x11) // The settings window can stay on Wayland.
        qunsetenv("QT_QPA_PLATFORM");
#endif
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
    // JetBrains Mono ships beside the program, except in packages and own builds.
    for (const auto &font : QDir(app.applicationDirPath() + "/fonts").entryInfoList({"*.ttf"}))
        QFontDatabase::addApplicationFont(font.filePath());
#ifdef Q_OS_WIN // The settings use Segoe UI.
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
        prefs.setOccupied(Hotkeys::occupied({prefs.cfg["expandKey"].toString(), prefs.cfg["toggleKey"].toString(), prefs.cfg["likeKey"].toString()}));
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
    std::unique_ptr<Spotify> spotify;
    std::unique_ptr<Tidal> tidal;
    std::unique_ptr<TidalLogin> tidalLogin;
    std::unique_ptr<Stream> stream;
    std::unique_ptr<SpotifyLogin> spotifyLogin;

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    std::unique_ptr<Surface> surface;
    std::unique_ptr<Tray> tray;
    std::unique_ptr<Focus> focus;
    std::unique_ptr<Games> games;
    std::unique_ptr<Updater> updater;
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
            games = std::make_unique<Games>(backend, dir + "/games.ini");
            art = std::make_unique<Art>(backend);
            players = std::make_unique<Players>(backend);
            auto *lyrics = new Lyrics(backend);
            lyrics->setParent(&backend);
            audio = std::make_unique<Audio>(backend);
            spotify = std::make_unique<Spotify>(backend, dir + "/spotify.json");
#ifdef Q_OS_WIN // A beta; elsewhere the links open no official app.
            tidal = std::make_unique<Tidal>(backend, dir + "/tidal.json");
#endif
            stream = std::make_unique<Stream>(backend, w->findChild<QObject *>("card"));
            QObject::connect(&backend, &Backend::action, &app, [](QString c) {
                if (c == "settings" && !QProcess::startDetached(QCoreApplication::applicationFilePath(), { "settings" }))
                    qWarning() << "HUM: cannot start settings";
            });
            const auto target = Updater::target();
            updater = std::make_unique<Updater>(backend, dir, target);
#ifndef Q_OS_WIN
            QObject::connect(updater.get(), &Updater::restart, &app, [&app, target] {
                restartPath = QFile::encodeName(target.program);
                // Give the name up now, or the new program would find it still taken.
                QDBusConnection::sessionBus().unregisterService("eu.bartserver.HUM");
                app.exit(Updater::restartCode);
            });
#endif
            QObject::connect(updater.get(), &Updater::available, &app, [&tray](const QString &version) {
                if (tray)
                    tray->tell(QObject::tr("HUM %1 is ready").arg(version), QObject::tr("Choose Update in the tray menu or in Settings."));
            });
            const bool wait = startOnly || cmd == "toggle";
            if (wait)
                backend.awaitMedia();
            else
                remote.Send(cmd);
            if (app.platformName() != "offscreen")
                tray = std::make_unique<Tray>(backend, remote, translator);
            // Opened by hand with nothing playing, HUM would seem not to start at all.
            if (wait && !startOnly)
                QTimer::singleShot(1500, &app, [&backend, &tray] {
                    if (tray && backend.data.value("mode") == "hidden")
                        tray->tell(QObject::tr("HUM is running"), QObject::tr("The card appears when you play something."));
                });
#ifdef Q_OS_WIN
            hotkeys = std::make_unique<Hotkeys>([&backend](int key) { backend.command(QStringList {"expand", "toggle", "like"}.value(key)); });
            auto bind = [&prefs, &hotkeys, &tray] {
                const auto failed = hotkeys->set({prefs.cfg["expandKey"].toString(), prefs.cfg["toggleKey"].toString(), prefs.cfg["likeKey"].toString()});
                if (!failed.isEmpty() && tray)
                    tray->tell("HUM · " + failed.join(", "), QObject::tr("This shortcut is already in use."));
            };
            QObject::connect(&prefs, &Prefs::updated, &app, bind);
            bind();
#endif
        }
    }
    if (prefsOnly && !shot) {
        spotifyLogin = std::make_unique<SpotifyLogin>(backend, state + "/hum/spotify.json");
#ifdef Q_OS_WIN
        tidalLogin = std::make_unique<TidalLogin>(backend, state + "/hum/tidal.json");
#endif
        // The running HUD downloads and installs; this window shows how far it is.
        auto *poll = new QTimer(&app);
        auto refresh = [&backend, dir = state + "/hum"] {
            const bool ready = backend.data.value("update").toMap().value("state") == "ready";
            backend.put("update", Updater::stored(dir));
            // The update is in place, and this window still belongs to the old version.
            if (ready && backend.data.value("update").toMap().value("state") == "none")
                QCoreApplication::quit();
        };
        QObject::connect(poll, &QTimer::timeout, &app, refresh);
        poll->start(500);
        refresh();
        QObject::connect(&backend, &Backend::action, &app, [service](const QString &command) {
            if (command != "update" && command != "checkUpdate")
                return;
#ifdef Q_OS_WIN
            Ipc::send(command);
#else
            auto request = QDBusMessage::createMethodCall(service, "/HUM", service, "Send");
            request << command;
            QDBusConnection::sessionBus().asyncCall(request);
#endif
        });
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

int main(int argc, char* argv[])
{
    const int code = run(argc, argv);
#ifndef Q_OS_WIN
    // After an update, become the new program. The process stays the same, so a
    // service manager that started HUM does not notice.
    if (code == Updater::restartCode && !restartPath.isEmpty()) {
        execl(restartPath.constData(), "hum", "start", nullptr);
        return 1;
    }
#endif
    return code;
}
