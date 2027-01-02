#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <QTimer>

class Backend;
class QTcpSocket;

// Shows the card in streaming programs: a small web page for the browser source of
// OBS or the Link source of TikTok LIVE Studio. Only this computer can open it, and
// it listens only while cfg.stream is on.
class Stream final : public QObject {
public:
    static constexpr quint16 standard = 8899;
    // TikTok LIVE Studio refuses addresses such as 127.0.0.1. This name leads there too.
    static constexpr auto alias = "hum.bartserver.eu";
    // The card supplies its finished colors, so the page cannot disagree with it.
    Stream(Backend &b, QObject *card, quint16 port = standard);
    quint16 port() const { return server.serverPort(); }

private:
    void sync();
    void accept();
    void answer(QTcpSocket *socket, const QByteArray &head);
    QJsonObject look() const;
    void push();

    Backend &b;
    QPointer<QObject> card;
    quint16 wanted;
    QTcpServer server;
    QList<QPointer<QTcpSocket>> viewers;
    QTimer pace;
    QByteArray shown; // The last look sent, to repeat the cover only when it changes.
};
