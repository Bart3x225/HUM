#include "focus.h"
#include "backend.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

Focus::Focus(Backend &owner, const QString &directory) : b(owner), dir(directory)
{
    const auto instance = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (dir.isEmpty() && !instance.isEmpty())
        dir = qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + instance;
    // One switch emits several events. Ask once, after Hyprland has settled.
    settle.setSingleShot(true);
    settle.setInterval(60);
    connect(&settle, &QTimer::timeout, this, &Focus::query);
    retry.setSingleShot(true);
    retry.setInterval(2000);
    connect(&retry, &QTimer::timeout, this, [this] {
        events.abort();
        events.connectToServer(dir + "/.socket2.sock", QIODevice::ReadOnly);
    });
    connect(&events, &QLocalSocket::connected, &settle, qOverload<>(&QTimer::start));
    connect(&events, &QLocalSocket::readyRead, this, [this] {
        while (events.canReadLine()) {
            const auto line = events.readLine();
            if (line.startsWith("activewindow") || line.startsWith("focusedmon") || line.startsWith("movewindow"))
                settle.start();
        }
    });
    auto lost = [this] { if (active) retry.start(); };
    connect(&events, &QLocalSocket::disconnected, this, lost);
    connect(&events, &QLocalSocket::errorOccurred, this, lost);
    connect(&b, &Backend::changed, this, &Focus::sync);
    sync();
}

Focus::~Focus()
{
    events.disconnect(this);
}

void Focus::sync()
{
    const auto cfg = b.data.value("cfg").toMap();
    const bool wanted = !dir.isEmpty() && (cfg.value("follow").toBool() || cfg.value("gameSafe").toBool());
    if (wanted == active)
        return;
    active = wanted;
    ++turn;
    if (active) {
        events.connectToServer(dir + "/.socket2.sock", QIODevice::ReadOnly);
        return;
    }
    settle.stop();
    retry.stop();
    events.abort();
    b.put("focus", QVariantMap {});
}

void Focus::ask(const QByteArray &command, std::function<void(const QJsonDocument &)> done)
{
    // Hyprland answers one command per connection and closes it.
    auto *socket = new QLocalSocket(this);
    connect(socket, &QLocalSocket::connected, socket, [socket, command] { socket->write(command); });
    connect(socket, &QLocalSocket::disconnected, this, [this, socket, done, asked = turn] {
        const auto reply = QJsonDocument::fromJson(socket->readAll());
        socket->deleteLater();
        if (asked == turn && !reply.isNull())
            done(reply);
    });
    connect(socket, &QLocalSocket::errorOccurred, socket, [socket](QLocalSocket::LocalSocketError error) {
        if (error != QLocalSocket::PeerClosedError)
            socket->deleteLater();
    });
    QTimer::singleShot(1000, socket, &QObject::deleteLater);
    socket->connectToServer(dir + "/.socket.sock");
}

void Focus::query()
{
    if (b.data.value("typing").toBool())
        return; // The card itself has the keyboard; the game is still the app in use.
    ++turn; // Drop replies to an older question.
    ask("j/monitors", [this](const QJsonDocument &monitors) {
        ask("j/activewindow", [this, monitors](const QJsonDocument &reply) {
            const auto window = reply.object();
            auto app = window["class"].toString();
            if (app.isEmpty())
                app = window["initialClass"].toString();
            if (app == "hum")
                return; // Our own settings window is not a place to go to.
            QString screen;
            for (const auto &item : monitors.array()) {
                const auto monitor = item.toObject();
                if (window.isEmpty() ? monitor["focused"].toBool() : monitor["id"] == window["monitor"])
                    screen = monitor["name"].toString();
            }
            if (!screen.isEmpty())
                b.put("focus", QVariantMap {{"app", app.left(128)}, {"screen", screen}});
        });
    });
}
