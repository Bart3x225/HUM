#pragma once

#include <QLocalSocket>
#include <QObject>
#include <QTimer>
#include <functional>

class Backend;
class QJsonDocument;

// Publishes backend "focus" {app, screen}: the class of the focused window and
// the monitor it is on. Hyprland only, and connected only while cfg.follow or cfg.gameSafe is on.
class Focus final : public QObject {
public:
    // Tests pass their own directory with .socket.sock and .socket2.sock.
    explicit Focus(Backend &owner, const QString &directory = {});
    ~Focus() override;

private:
    void sync();
    void query();
    void ask(const QByteArray &command, std::function<void(const QJsonDocument &)> done);

    Backend &b;
    QString dir;
    QLocalSocket events;
    QTimer settle, retry;
    bool active = false;
    quint64 turn = 0;
};
