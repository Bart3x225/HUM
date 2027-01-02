#include "backend.h"
#include "stream.h"

#include <QTcpSocket>
#include <QtTest>

class StreamTests : public QObject {
    Q_OBJECT
    static QByteArray get(quint16 port, const QByteArray &path, const QByteArray &host = "127.0.0.1", const QByteArray &verb = "GET")
    {
        QTcpSocket socket;
        QByteArray all;
        socket.connectToHost(QHostAddress::LocalHost, port);
        socket.write(verb + ' ' + path + " HTTP/1.1\r\nHost: " + host + ':' + QByteArray::number(port) + "\r\n\r\n");
        QDeadlineTimer limit(2000);
        while (!limit.hasExpired() && socket.state() != QTcpSocket::UnconnectedState) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            all += socket.readAll();
        }
        return all;
    }
private slots:
    void listensOnlyWhenAsked()
    {
        Backend b;
        Stream stream(b, nullptr, 0);
        QCOMPARE(stream.port(), 0);
        b.put("cfg", QVariantMap {{"stream", true}});
        QVERIFY(stream.port());
        b.put("cfg", QVariantMap {{"stream", false}});
        QCOMPARE(stream.port(), 0);
    }
    void servesOnlyKnownNames()
    {
        Backend b;
        b.put("cfg", QVariantMap {{"stream", true}});
        Stream stream(b, nullptr, 0);
        for (const QByteArray host : {"127.0.0.1", "localhost", "hum.bartserver.eu", "HUM.bartserver.eu"})
            QVERIFY(get(stream.port(), "/?a=1", host).contains("EventSource"));
        for (const QByteArray host : {"evil.example", "hum.bartserver.eu.evil.example", ""})
            QVERIFY(get(stream.port(), "/", host).startsWith("HTTP/1.1 403"));
        QVERIFY(get(stream.port(), "/scenes.js").contains("function sceneStep"));
        QVERIFY(get(stream.port(), "/../config.json").startsWith("HTTP/1.1 404"));
        QVERIFY(get(stream.port(), "/", "localhost", "POST").startsWith("HTTP/1.1 405"));
        QVERIFY(!get(stream.port(), "/").contains("Access-Control-Allow-Origin"));
    }
    void followsTheMusic()
    {
        Backend b;
        b.put("cfg", QVariantMap {{"stream", true}});
        b.put("media", QVariantMap {{"title", "One"}, {"playing", true}});
        b.put("art", QVariantMap {{"image", "data:image/png;base64,AAAA"}});
        Stream stream(b, nullptr, 0);
        QTcpSocket viewer;
        QByteArray all;
        connect(&viewer, &QTcpSocket::readyRead, &viewer, [&] { all += viewer.readAll(); });
        viewer.connectToHost(QHostAddress::LocalHost, stream.port());
        viewer.write("GET /events HTTP/1.1\r\nHost: localhost\r\n\r\n");
        QTRY_VERIFY(all.contains("\"title\":\"One\""));
        b.put("frame", QVariantMap {{"bars", QVariantList {0.5}}, {"level", 0.25}});
        QTRY_VERIFY(all.contains("\"level\":0.25"));
        all.clear(); // Sound alone must not send the cover again.
        for (int i = 1; i < 6; ++i) {
            b.put("frame", QVariantMap {{"level", i / 8.}});
            QTest::qWait(40);
        }
        QVERIFY(all.contains("event: frame") && !all.contains("base64"));
        b.put("media", QVariantMap {{"title", QStringLiteral("Zażółć\nevent: x")}, {"playing", true}});
        QTRY_VERIFY(all.contains(QStringLiteral("Zażółć\\nevent: x").toUtf8())); // A title cannot forge an event.
        b.put("cfg", QVariantMap {{"stream", false}});
        QTRY_COMPARE(viewer.state(), QTcpSocket::UnconnectedState);
    }
};
QTEST_GUILESS_MAIN(StreamTests)
#include "stream_tests.moc"
