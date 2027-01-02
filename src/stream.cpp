#include "stream.h"
#include "backend.h"

#include <QColor>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTcpSocket>

namespace {
QByteArray message(const char *name, const QJsonObject &data)
{
    return QByteArray("event: ") + name + "\ndata: " + QJsonDocument(data).toJson(QJsonDocument::Compact) + "\n\n";
}

QByteArray resource(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

void reply(QTcpSocket *socket, const QByteArray &status, const QByteArray &type, const QByteArray &body)
{
    socket->write("HTTP/1.1 " + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size())
        + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n"
          "Content-Security-Policy: default-src 'none'; img-src data:; font-src 'self'; connect-src 'self'; "
          "style-src 'unsafe-inline'; script-src 'self' 'unsafe-inline'\r\n\r\n" + body);
    socket->disconnectFromHost();
}
}

Stream::Stream(Backend &owner, QObject *look, quint16 port) : b(owner), card(look), wanted(port)
{
    pace.setSingleShot(true);
    pace.setInterval(33);
    connect(&pace, &QTimer::timeout, this, &Stream::push);
    connect(&server, &QTcpServer::newConnection, this, &Stream::accept);
    connect(&b, &Backend::changed, this, &Stream::sync);
    sync();
}

void Stream::sync()
{
    const bool on = b.data.value("cfg").toMap().value("stream").toBool();
    if (on != server.isListening()) {
        if (!on) {
            server.close();
            pace.stop();
            for (const auto &viewer : std::exchange(viewers, {}))
                if (viewer)
                    viewer->abort();
        } else if (!property("failed").toBool() && !server.listen(QHostAddress::LocalHost, wanted)) {
            setProperty("failed", true); // Say it once, not with every audio frame.
            qWarning("HUM: port %d for the stream overlay is taken", wanted);
        }
    }
    if (!on)
        setProperty("failed", false);
    if (!viewers.isEmpty() && !pace.isActive())
        pace.start();
}

void Stream::accept()
{
    while (auto *socket = server.nextPendingConnection()) {
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        auto *patience = new QTimer(socket);
        connect(patience, &QTimer::timeout, socket, &QTcpSocket::abort);
        patience->start(5000);
        auto read = [this, socket, patience] {
            if (!patience->isActive()) {
                socket->readAll(); // Answered already.
                return;
            }
            const auto head = socket->peek(8192);
            if (!head.contains("\r\n\r\n")) {
                if (head.size() >= 8192)
                    socket->abort();
                return;
            }
            patience->stop();
            socket->readAll();
            answer(socket, head);
        };
        connect(socket, &QTcpSocket::readyRead, this, read);
        if (socket->bytesAvailable())
            read();
    }
}

void Stream::answer(QTcpSocket *socket, const QByteArray &head)
{
    const auto lines = head.split('\n');
    const auto request = lines.first().trimmed().split(' ');
    QByteArray host;
    for (const auto &line : lines)
        if (line.toLower().startsWith("host:"))
            host = line.mid(5).trimmed().toLower();
    host = host.left(host.contains(':') ? host.lastIndexOf(':') : host.size());
    // Another site could point its own name here to read what you listen to.
    if (host != "127.0.0.1" && host != "localhost" && host != alias)
        return reply(socket, "403 Forbidden", "text/plain", "Unknown address");
    if (request.size() != 3 || request.at(0) != "GET")
        return reply(socket, "405 Method Not Allowed", "text/plain", "GET only");
    const auto path = request.at(1).split('?').first();
    if (path == "/")
        return reply(socket, "200 OK", "text/html; charset=utf-8", resource(":/stream.html"));
    if (path == "/minecraft.ttf")
        return reply(socket, "200 OK", "font/ttf", resource(":/MinecraftHUM.ttf"));
    if (path == "/scenes.js")
        return reply(socket, "200 OK", "text/javascript; charset=utf-8", resource(":/scenes.js"));
    if (path != "/events")
        return reply(socket, "404 Not Found", "text/plain", "Not found");
    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
                  "X-Content-Type-Options: nosniff\r\nConnection: keep-alive\r\n\r\nretry: 1500\n\n");
    socket->write(message("look", look()));
    viewers << socket;
}

QJsonObject Stream::look() const
{
    const auto media = b.data.value("media").toMap(), art = b.data.value("art").toMap(), cfg = b.data.value("cfg").toMap();
    auto color = [this](const char *name, const char *fallback) {
        const auto value = card ? card->property(name).value<QColor>() : QColor();
        return (value.isValid() ? value : QColor(fallback)).name();
    };
    return {{"title", media.value("title").toString()}, {"artist", media.value("artist").toString()},
        {"playing", media.value("playing").toBool()}, {"speech", media.value("speech").toBool()},
        {"cover", art.value("image").toString()}, {"logo", b.data.value("logo").toString()},
        {"base", color("base", "#191622")}, {"ink", color("ink", "#ffffff")}, {"accent", color("accent", "#a78bfa")},
        {"curve", card ? card->property("curve").toDouble() : 23}, {"font", card ? card->property("face").toString() : QString()},
        {"opacity", card ? card->property("solidity").toInt() : cfg.value("opacity", 80).toInt()}, {"gain", cfg.value("sensitivity", 175).toInt()},
        {"motion", cfg.value("motion", true).toBool()}, {"scene", card ? card->property("scene").toString() : QString()},
        {"effect", card && card->property("effect").toBool()}, {"typed", card && card->property("typed").toBool()},
        {"kick", card ? card->property("kick").toDouble() : 1}, {"tone", card ? card->property("tone").toString() : QString()}};
}

void Stream::push()
{
    viewers.removeIf([](const QPointer<QTcpSocket> &viewer) { return !viewer || viewer->state() != QTcpSocket::ConnectedState; });
    if (viewers.isEmpty())
        return;
    const auto frame = b.data.value("frame").toMap();
    QByteArray data;
    if (const auto next = message("look", look()); next != shown)
        data = shown = next;
    data += message("frame", {{"bars", QJsonArray::fromVariantList(frame.value("bars").toList())},
        {"pulse", frame.value("pulse").toDouble()}, {"level", frame.value("level").toDouble()}});
    for (const auto &viewer : viewers) {
        if (viewer->bytesToWrite() > 8 * 1024 * 1024)
            viewer->abort(); // It stopped reading; the page reconnects by itself.
        else
            viewer->write(data);
    }
}
