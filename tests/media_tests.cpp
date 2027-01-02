#include "art.h"
#include "backend.h"
#include "lyrics.h"
#include "players.h"
#include "selection.h"

#include <QBuffer>
#include <QDBusConnection>
#include <QDBusVirtualObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QUrlQuery>
#include <QtTest>
#include <sys/stat.h>

namespace {
const QString path = "/org/mpris/MediaPlayer2";
const QString api = "org.mpris.MediaPlayer2.Player";
const QString props = "org.freedesktop.DBus.Properties";

// All HTTPS tests complete in memory, without DNS, sockets or a TLS server.
class TestReply : public QNetworkReply {
public:
    bool aborted = false;
    QByteArray payload;
    explicit TestReply(const QNetworkRequest &request, QObject *parent) : QNetworkReply(parent)
    {
        setRequest(request);
        open(QIODevice::ReadOnly);
    }
    void abort() override { aborted = true; }
    qint64 bytesAvailable() const override { return payload.size() + QNetworkReply::bytesAvailable(); }
    qint64 readData(char *data, qint64 max) override
    {
        const auto size = qMin(max, qint64(payload.size()));
        if (!size)
            return -1;
        memcpy(data, payload.constData(), size);
        payload.remove(0, size);
        return size;
    }
    void fail(NetworkError code)
    {
        setError(code, "Test failure");
        setFinished(true);
        emit finished();
    }
    void complete(const QByteArray &bytes, int code = 200, const QByteArray &retryAfter = {})
    {
        payload = bytes;
        if (!retryAfter.isEmpty())
            setRawHeader("Retry-After", retryAfter);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, code);
        emit readyRead();
        setFinished(true);
        emit finished();
    }
};

class TestNetwork : public QNetworkAccessManager {
public:
    QList<TestReply *> replies;
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *) override
    {
        if (op != GetOperation)
            qFatal("Expected a GET request");
        auto *reply = new TestReply(request, this);
        replies << reply;
        return reply;
    }
};

class TestArt : public Art {
public:
    using Art::Art;
    QList<TestReply *> replies;
    QNetworkReply *get(const QNetworkRequest &request) override
    {
        auto *reply = new TestReply(request, this);
        replies << reply;
        return reply;
    }
};

// A separate connection exercises real wire types and lets tests delay individual replies.
class TestPlayer : public QDBusVirtualObject {
public:
    QString id;
    QDBusConnection bus;
    QVariantMap fields { { "PlaybackStatus", "Paused" }, { "CanControl", true },
        { "CanPlay", true }, { "CanPause", true }, { "CanGoNext", true }, { "Volume", 0.4 },
        { "Metadata", QVariantMap { { "xesam:title", "Track" }, { "xesam:artist", QStringList { "One", "Two" } },
              { "mpris:trackid", QVariant::fromValue(QDBusObjectPath("/track/1")) } } } };
    int reads = 0;
    QStringList calls;
    bool denyVolume = false;
    bool delayNext = false;
    bool hold = false;
    QDBusMessage delayed;
    bool change(const QVariantMap &changes, const QStringList &invalid = {})
    {
        fields.insert(changes);
        auto message = QDBusMessage::createSignal(path, props, "PropertiesChanged");
        message << api << changes << invalid;
        return bus.send(message);
    }

    explicit TestPlayer(QString name)
        : id("org.mpris.MediaPlayer2." + name), bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, name))
    {
    }
    ~TestPlayer() override { QDBusConnection::disconnectFromBus(bus.name()); }
    bool start() { return bus.registerVirtualObject(path, this) && bus.registerService(id); }
    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &m, const QDBusConnection &connection) override
    {
        if (m.interface() == props && m.member() == "GetAll") {
            ++reads;
            if (hold && m.arguments().first() == api) {
                delayed = m.createReply(QVariant(fields));
                return true;
            }
            const QVariantMap desktop { { "DesktopEntry", "TestApp" } };
            return connection.send(m.createReply(QVariant(m.arguments().first() == api ? fields : desktop)));
        }
        if (m.interface() == props && m.member() == "Get" && m.arguments().at(1)=="Position")
            return connection.send(m.createReply(QVariant::fromValue(QDBusVariant(fields["Position"]))));
        if (m.member() == "SetPosition" && m.arguments().at(0).value<QDBusObjectPath>().path() == "/track/1")
            fields["Position"] = m.arguments().at(1);
        calls << m.member();
        if (m.interface() == props && m.member() == "Set") {
            if (denyVolume)
                return connection.send(m.createErrorReply(QDBusError::AccessDenied, "Read-only"));
            fields["Volume"] = m.arguments().at(2).value<QDBusVariant>().variant();
        }
        if (delayNext && m.member() == "Next") {
            delayed = m.createErrorReply(QDBusError::Failed, "Stale");
            return true;
        }
        return connection.send(m.createReply());
    }
};
}

class MediaTests : public QObject {
    Q_OBJECT
private slots:
    void initialTieIsNotReplyOrder()
    {
        TestPlayer a("Alpha"), z("Zulu");
        a.hold = true;
        QVERIFY(a.start());
        QVERIFY(z.start());
        Backend b;
        Players p(b);
        auto selected = [&] { return b.data.value("media").toMap().value("id").toString(); };
        QTRY_COMPARE(selected(), z.id);
        QTRY_COMPARE(a.reads, 2);
        QVERIFY(a.bus.send(a.delayed));
        QTRY_COMPARE_WITH_TIMEOUT(selected(), a.id, 500);
        QVERIFY(z.change({ { "PlaybackStatus", "Playing" } }));
        QTRY_COMPARE(selected(), z.id);
        QVERIFY(a.change({ { "PlaybackStatus", "Playing" } }));
        QVERIFY(z.change({ { "Volume", 0.3 } }));
        QTRY_COMPARE(b.data.value("media").toMap().value("volume"), 0.3);
        QCOMPARE(selected(), z.id);
    }

    void remoteConsentAndLimits()
    {
        Backend b;
        TestArt art(b);
        auto allow = [&](bool yes) { b.put("cfg", QVariantMap { { "https", yes } }); };
        auto show = [&](int n) {
            b.put("media", QVariantMap { { "url", QString("https://example.invalid/%1").arg(n) } });
        };
        show(1);
        QVERIFY(art.replies.isEmpty());
        b.put("cfg", QVariantMap { { "https", "no" } });
        QVERIFY(art.replies.isEmpty());
        allow(true);
        QCOMPARE(art.replies.size(), 1);
        auto *first = art.replies.first();
        const auto request = first->request();
        QCOMPARE(request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(), int(QNetworkRequest::ManualRedirectPolicy));
        QCOMPARE(request.attribute(QNetworkRequest::CookieSaveControlAttribute).toInt(), int(QNetworkRequest::Manual));
        QVERIFY(request.transferTimeout() > 0);
        QCOMPARE(first->readBufferSize(), 4 * 1024 * 1024 + 1);
        for (int i = 0; i < 50; ++i)
            b.put("frame", QVariantMap { { "pulse", i } });
        QCOMPARE(art.replies.size(), 1);
        QImage image(8, 8, QImage::Format_RGB32);
        image.fill(Qt::green);
        QBuffer buffer;
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&buffer, "PNG"));
        allow(false);
        QVERIFY(first->aborted);
        first->complete(buffer.data());
        QVERIFY(QThreadPool::globalInstance()->waitForDone(1000));
        QCoreApplication::processEvents();
        QVERIFY(b.data.value("art").toMap().isEmpty());
        allow(true);
        QCOMPARE(art.replies.size(), 2);
        art.replies.last()->complete(buffer.data(), 302);
        QVERIFY(QThreadPool::globalInstance()->waitForDone(1000));
        QCoreApplication::processEvents();
        QVERIFY(b.data.value("art").toMap().isEmpty());
        show(2);
        auto *large = art.replies.last();
        large->complete(QByteArray(4 * 1024 * 1024 + 1, 'a'));
        QVERIFY(large->aborted);
        show(3);
        art.replies.last()->complete(buffer.data());
        QTRY_COMPARE(b.data.value("art").toMap().value("tint").value<QColor>(), QColor(Qt::green));
        allow(false);
        QVERIFY(b.data.value("art").toMap().isEmpty());
    }

    void lateArtworkWithoutTrackChange()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Backend b;
        TestArt art(b);
        QImage image(32, 32, QImage::Format_RGB32);
        image.fill(Qt::cyan);
        const auto file = dir.filePath("late.png");
        b.put("media", QVariantMap{{"url", QUrl::fromLocalFile(file).toString()}});
        QVERIFY(QThreadPool::globalInstance()->waitForDone(1000));
        QCoreApplication::processEvents();
        QVERIFY(image.save(file));
        QTRY_COMPARE_WITH_TIMEOUT(b.data["art"].toMap()["tint"].value<QColor>(), QColor(Qt::cyan), 900);
    }

    void transientCoverFailure()
    {
        Backend b;
        TestArt art(b);
        b.put("cfg", QVariantMap{{"https", true}});
        b.put("media", QVariantMap{{"url", "https://example.invalid/cover"}});
        QCOMPARE(art.replies.size(), 1);
        art.replies.last()->complete({}, 503);
        QTRY_COMPARE_WITH_TIMEOUT(art.replies.size(), 2, 900);
        QImage image(8, 8, QImage::Format_RGB32);
        image.fill(Qt::cyan);
        QBuffer buffer;
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&buffer, "PNG"));
        art.replies.last()->complete(buffer.data());
        QTRY_COMPARE(b.data["art"].toMap()["tint"].value<QColor>(), QColor(Qt::cyan));
        b.put("media", QVariantMap{{"url", "https://example.invalid/second"}});
        art.replies.last()->complete({}, 503);
        b.put("cfg", QVariantMap{{"https", false}});
        QTest::qWait(550);
        QCOMPARE(art.replies.size(), 3);
        QVERIFY(b.data["art"].toMap().isEmpty());
    }

    void localCoversAndSwitches()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto cover = dir.filePath("cover.png");
        const auto other = dir.filePath("other.png");
        const auto fifo = dir.filePath("fifo");
        QVERIFY(::mkfifo(QFile::encodeName(fifo).constData(), 0600) == 0);
        QImage image(100, 100, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(cover));
        image.fill(Qt::blue);
        QVERIFY(image.save(other));
        Backend b;
        auto show = [&](const QString &file, const QString &track) {
            b.put("media", QVariantMap { { "id", "Example" }, { "desktop", "../../not-an-icon" },
                { "url", QUrl::fromLocalFile(file).toString() }, { "track", track } });
        };
        auto tint = [&] { return b.data.value("art").toMap().value("tint").value<QColor>(); };
        show(cover, "A");
        Art loader(b);
        QTRY_COMPARE(tint(), QColor(Qt::red));
        QVERIFY(b.data.value("logo").toString().startsWith("data:image/png;base64,"));
        QVERIFY(image.save(cover));
        for (int i = 0; i < 10; ++i)
            b.put("frame", QVariantMap { { "pulse", i } });
        QCOMPARE(tint(), QColor(Qt::red));
        show(cover, "B");
        QVERIFY(!tint().isValid());
        QTRY_COMPARE(tint(), QColor(Qt::blue));
        image.fill(Qt::red);
        QVERIFY(image.save(cover));
        show(fifo, "C");
        show(cover, "D");
        show(other, "E");
        QTRY_COMPARE(tint(), QColor(Qt::blue));
        QVERIFY(QThreadPool::globalInstance()->waitForDone(1000));
        QCoreApplication::processEvents();
        QCOMPARE(tint(), QColor(Qt::blue));
        b.put("media", QVariantMap {});
        QVERIFY(b.data.value("art").toMap().isEmpty());
    }

    void coverColorStandsOut()
    {
        auto tint = [](const QImage &image) {
            QBuffer buffer;
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "PNG");
            return Art::decode(buffer.data()).value("tint").value<QColor>();
        };
        auto cover = [](QColor back, QColor subject, int size) {
            QImage image(256, 256, QImage::Format_RGB32);
            image.fill(back);
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x)
                    image.setPixelColor(100 + x, 100 + y, subject);
            return image;
        };
        // A small subject wins over black, white, grey and a muddy background.
        for (const QColor back : {QColor("#000000"), QColor("#ffffff"), QColor("#808080"), QColor("#2d302d")}) {
            const auto color = tint(cover(back, "#e0307a", 60));
            QVERIFY2(qAbs(color.hslHue() - 335) < 12 && color.hslSaturationF() > 0.6, qPrintable(back.name() + color.name()));
        }
        // The larger of two equally vivid colors wins.
        auto two = cover("#101010", "#e0307a", 60);
        for (int y = 0; y < 256; ++y)
            for (int x = 0; x < 90; ++x)
                two.setPixelColor(x, y, "#2060e0");
        QVERIFY(qAbs(tint(two).hslHue() - 220) < 12);
        // A few stray pixels are noise, and a grey cover stays grey.
        QVERIFY(tint(cover("#707070", "#e0307a", 8)).hslSaturationF() < 0.05);
        QVERIFY(tint(cover("#000000", "#d0d0d0", 90)).hslSaturationF() < 0.05);
    }

    void coverColor()
    {
        QImage source(320, 160, QImage::Format_ARGB32);
        source.fill(Qt::red);
        auto bytes = [&] {
            QBuffer buffer;
            buffer.open(QIODevice::WriteOnly);
            source.save(&buffer, "PNG");
            return buffer.data();
        };
        const auto art = Art::decode(bytes());
        QCOMPARE(art.value("aspect").toDouble(), 2.0);
        QCOMPARE(art.value("tint").value<QColor>(), QColor(Qt::red));
        auto data = art.value("image").toString();
        QVERIFY(data.startsWith("data:image/png;base64,"));
        QCOMPARE(QImage::fromData(QByteArray::fromBase64(data.section(',', 1).toLatin1())).size(), QSize(128, 64));
        source.fill(Qt::transparent);
        QVERIFY(Art::decode(bytes()).isEmpty());
        QVERIFY(Art::decode("not an image").isEmpty());
        QVERIFY(Art::decode("<svg xmlns='http://www.w3.org/2000/svg' width='1' height='1'/>").isEmpty());
        QVERIFY(Art::decode(QByteArray(4 * 1024 * 1024 + 1, 'a')).isEmpty());
        QVERIFY(Art::allowed(QUrl("file:///local.png"), false));
        QVERIFY(!Art::allowed(QUrl("https://example.org/a.png"), false));
        QVERIFY(Art::allowed(QUrl("https://example.org/a.png"), true));
        for (const auto *url : { "file://host/a.png", "file:relative", "file:////host/file", "file:///a%00b",
                 "http://example.org/a.png", "https://user@host/img", "https://host:444/img", "data:image/png,abc" })
            QVERIFY2(!Art::allowed(QUrl(url), true), url);
    }

    void systemVolumeOnlyOnExplicitRequest()
    {
        QTemporaryDir tools;
        QVERIFY(tools.isValid());
        const auto pathBefore = qgetenv("PATH");
        auto restore = qScopeGuard([&] { qputenv("PATH", pathBefore); });
        QVERIFY(qputenv("PATH", tools.path().toUtf8()));
        Backend b;
        Players p(b);
        b.command("sys-");
        QTRY_VERIFY_WITH_TIMEOUT(b.data.value("controlError").toBool(), 500);
        QFile tool(tools.filePath("wpctl"));
        QVERIFY(tool.open(QIODevice::WriteOnly));
        QVERIFY(tool.write("#!/bin/sh\n[ \"$*\" = 'set-volume -l 1.0 @DEFAULT_AUDIO_SINK@ 5%+' ]\n") > 0);
        tool.close();
        QVERIFY(tool.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        b.command("sys+");
        QTRY_VERIFY(!b.data.value("controlError").toBool());
        b.command("sys-");
        QTRY_VERIFY(b.data.value("controlError").toBool());
    }

    void lyricsConsentAndSwitches()
    {
        Backend b;
        TestNetwork net;
        Lyrics lyrics(b, &net);
        auto lines = [&] { return b.data.value("lyrics").toMap(); };
        auto allow = [&](QVariant yes) { b.put("cfg", QVariantMap { { "lyrics", yes } }); };
        QVariantMap media { { "id", "Example" }, { "track", "/one" }, { "artist", "A+B & C" },
            { "title", "Track #1" }, { "album", "Record" }, { "length", 180700000LL } };
        b.put("media", media);
        allow(true);
        QVERIFY(net.replies.isEmpty());
        allow("no");
        b.command("toggle");
        QVERIFY(net.replies.isEmpty());
        allow(true);
        QCOMPARE(net.replies.size(), 1);
        auto *old = net.replies.first();
        const auto request = old->request();
        QCOMPARE(request.url().adjusted(QUrl::RemoveQuery), QUrl("https://lrclib.net/api/get"));
        const QUrlQuery query(request.url());
        QCOMPARE(query.queryItems().size(), 4);
        QCOMPARE(query.queryItemValue("artist_name", QUrl::FullyDecoded), "A+B & C");
        QVERIFY(request.url().toEncoded().contains("A%2BB"));
        QCOMPARE(query.queryItemValue("track_name", QUrl::FullyDecoded), "Track #1");
        QCOMPARE(query.queryItemValue("album_name"), "Record");
        QCOMPARE(query.queryItemValue("duration"), "181");
        QCOMPARE(request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(), int(QNetworkRequest::ManualRedirectPolicy));
        QCOMPARE(request.attribute(QNetworkRequest::CookieSaveControlAttribute).toInt(), int(QNetworkRequest::Manual));
        QVERIFY(request.transferTimeout() > 0);
        media["track"] = "/two";
        b.put("media", media);
        QVERIFY(old->aborted);
        QCOMPARE(net.replies.size(), 2);
        net.replies.last()->complete(R"({"syncedLyrics":"[00:00.00]A\n[00:01.00]B\n[00:02.00]C"})");
        QVERIFY(lines().isEmpty());
        b.put("position", 1000000LL);
        QCOMPARE(lines(), (QVariantMap { { "previous", "A" }, { "current", "B" }, { "next", "C" }, { "index", 1 } }));
        old->complete(R"({"syncedLyrics":"[00:00]old"})");
        QCOMPARE(lines().value("current"), "B");
        b.put("frame", 1);
        b.command("expand");
        QCOMPARE(net.replies.size(), 2);
        allow(false);
        QVERIFY(lines().isEmpty());
        allow(true);
        QCOMPARE(net.replies.size(), 3);
        b.command("toggle");
        QVERIFY(net.replies.last()->aborted);
        net.replies.last()->complete(R"({"syncedLyrics":"[00:00]late"})");
        QVERIFY(lines().isEmpty());
    }

    void lyricsSearchAndFailures()
    {
        Backend b;
        TestNetwork net;
        Lyrics lyrics(b, &net);
        b.command("toggle");
        b.put("cfg", QVariantMap { { "lyrics", true } });
        b.put("position", 0LL);
        QVariantMap media { { "title", "Test" }, { "length", 180000000LL } };
        b.put("media", media);
        QVERIFY(net.replies.isEmpty());
        media["artist"] = "Unit";
        b.put("media", media);
        QCOMPARE(net.replies.size(), 1);
        const auto url = net.replies.first()->request().url();
        QCOMPARE(url.adjusted(QUrl::RemoveQuery), QUrl("https://lrclib.net/api/search"));
        QCOMPARE(QUrlQuery(url).queryItems().size(), 2);
        const QByteArray match = R"({"artistName":"unit","trackName":"Test","duration":179.5,"syncedLyrics":"[00:00]A"})";
        net.replies.first()->complete(R"([{"artistName":"Other","trackName":"Test","duration":180,"syncedLyrics":"[00:00]B"},
            {"artistName":"Unit","trackName":"Test","duration":190,"syncedLyrics":"[00:00]C"},)" + match + "]");
        QCOMPARE(b.data.value("lyrics").toMap().value("current"), "A");
        auto reject = [&](const QByteArray &body, int status = 200) {
            const auto count = net.replies.size();
            media["track"] = QString::number(count);
            b.put("media", media);
            QCOMPARE(net.replies.size(), count + 1);
            QVERIFY(b.data.value("lyrics").toMap().isEmpty());
            net.replies.last()->complete(body, status);
            QVERIFY(b.data.value("lyrics").toMap().isEmpty());
        };
        reject("[" + match + "," + match + "]"); // Ambiguous.
        reject("[" + match + "]", 302);
        media["album"] = "Record";
        reject(match, 503);
        reject("invalid");
        reject(R"({"plainLyrics":"untimed"})");
        reject(R"({"instrumental":true,"syncedLyrics":"[00:00]B"})");
        reject(QByteArray(1024 * 1024, 'x'));
        QVERIFY(net.replies.last()->aborted);
    }

    void lyricsRetryTransientFailures()
    {
        Backend b;
        TestNetwork net;
        Lyrics lyrics(b, &net);
        b.command("toggle");
        b.put("cfg", QVariantMap { { "lyrics", true } });
        b.put("position", 0LL);
        QVariantMap media { { "artist", "Unit" }, { "title", "Test" }, { "album", "Record" }, { "length", 180000000LL } };
        auto show = [&](const QString &track) {
            media["track"] = track;
            b.put("media", media);
        };
        const QByteArray song = R"({"syncedLyrics":"[00:00]A"})";
        auto current = [&] { return b.data.value("lyrics").toMap().value("current").toString(); };
        show("/timeout");
        QCOMPARE(net.replies.size(), 1);
        const auto url = net.replies.last()->request().url();
        net.replies.last()->fail(QNetworkReply::OperationCanceledError);
        QCOMPARE(net.replies.size(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(net.replies.size(), 2, 2000);
        QCOMPARE(net.replies.last()->request().url(), url);
        net.replies.last()->complete(song);
        QCOMPARE(current(), "A");

        auto *retry = lyrics.findChild<QTimer *>("retryDeadline");
        QVERIFY(retry);
        // Spaced out and bounded, also when the service stays down.
        show("/down");
        int delay = 0, retries = 0;
        for (net.replies.last()->complete({}, 503); retry->isActive(); net.replies.last()->complete({}, 503)) {
            QVERIFY(++retries < 10);
            QVERIFY(retry->interval() > delay);
            delay = retry->interval();
            retry->start(0);
            QTRY_COMPARE(net.replies.size(), 3 + retries);
        }
        QCOMPARE(retries, 3);
        // Refused requests are final. Redirects are never followed.
        for (int status : { 400, 302 }) {
            show(QString("/final/%1").arg(status));
            net.replies.last()->complete({}, status);
            QVERIFY(!retry->isActive());
        }
        // A retry belongs to its track and to the permission to send it.
        show("/skipped");
        net.replies.last()->complete({}, 500);
        QVERIFY(retry->isActive());
        show("/next");
        QVERIFY(!retry->isActive());
        net.replies.last()->fail(QNetworkReply::HostNotFoundError);
        QVERIFY(retry->isActive());
        b.put("cfg", QVariantMap { { "lyrics", false } });
        QVERIFY(!retry->isActive());
        b.put("cfg", QVariantMap { { "lyrics", true } });
        // The server's pause applies to every request, not only to the refused one.
        const auto count = net.replies.size();
        net.replies.last()->complete({}, 429, "2");
        QVERIFY(retry->interval() >= 2000);
        show("/limited");
        QCOMPARE(net.replies.size(), count);
        QVERIFY(retry->isActive());
        QTRY_COMPARE_WITH_TIMEOUT(net.replies.size(), count + 1, 4000);
        net.replies.last()->complete(song);
        QCOMPARE(current(), "A");
    }

    void lyricsSearchAfterNoExactMatch()
    {
        Backend b;
        TestNetwork net;
        Lyrics lyrics(b, &net);
        b.command("toggle");
        b.put("cfg", QVariantMap { { "lyrics", true } });
        b.put("position", 0LL);
        QVariantMap media { { "artist", "Unit" }, { "title", "Test" }, { "album", "Deluxe" }, { "length", 180000000LL } };
        auto show = [&](const QString &track) {
            media["track"] = track;
            b.put("media", media);
        };
        auto path = [&] { return net.replies.last()->request().url().path(); };
        auto current = [&] { return b.data.value("lyrics").toMap().value("current").toString(); };
        auto *retry = lyrics.findChild<QTimer *>("retryDeadline");
        QVERIFY(retry);

        // Listed under other albums: take the closest timed version of the same song.
        show("/album");
        QCOMPARE(path(), "/api/get");
        net.replies.last()->complete({}, 404);
        QCOMPARE(net.replies.size(), 2);
        QCOMPARE(path(), "/api/search");
        net.replies.last()->complete(R"([
            {"artistName":"Unit","trackName":"Test","duration":180,"syncedLyrics":null},
            {"artistName":"Unit","trackName":"Test","duration":182,"syncedLyrics":"[00:00]Far"},
            {"artistName":"UNIT","trackName":"test","duration":181,"syncedLyrics":"[00:00]Near"},
            {"artistName":"Unit","trackName":"Test","duration":240,"syncedLyrics":"[00:00]Long"},
            {"artistName":"Other","trackName":"Test","duration":180,"syncedLyrics":"[00:00]Cover"}])");
        QCOMPARE(current(), "Near");
        QVERIFY(!retry->isActive());

        // LRCLIB may add a missing song after the first question. Look once more, then stop.
        show("/late");
        QCOMPARE(current(), "");
        net.replies.last()->complete({}, 404);
        net.replies.last()->complete("[]");
        QCOMPARE(net.replies.size(), 4);
        QVERIFY(retry->isActive() && retry->interval() >= 5000);
        retry->start(0);
        QTRY_COMPARE(net.replies.size(), 5);
        QCOMPARE(path(), "/api/get");
        net.replies.last()->complete(R"({"syncedLyrics":"[00:00]Late"})");
        QCOMPARE(current(), "Late");

        show("/none");
        net.replies.last()->complete({}, 404);
        net.replies.last()->complete("[]");
        retry->start(0);
        QTRY_COMPARE(net.replies.size(), 8);
        net.replies.last()->complete({}, 404);
        QCOMPARE(net.replies.size(), 8);
        QVERIFY(!retry->isActive());
    }

    void lrcBoundaries()
    {
        Backend b;
        TestNetwork net;
        Lyrics lyrics(b, &net);
        b.command("expand");
        b.put("cfg", QVariantMap { { "lyrics", true } });
        b.put("media", QVariantMap { { "artist", "Unit" }, { "title", "Test" },
            { "album", "Fixture" }, { "length", 180000000LL } });
        QCOMPARE(net.replies.size(), 1);
        net.replies.first()->complete(R"({"syncedLyrics":"[ar:Unit]\n[00:60]invalid\n[01:01.005]D\r\n[00:01.2][00:03.40] A \n[0:02]B\n[00:04.0]\n[offset:+100]"})");
        auto at = [&](qint64 usec) {
            b.put("position", usec);
            return b.data.value("lyrics").toMap().value("current").toString();
        };
        QCOMPARE(at(1099999), "");
        QCOMPARE(at(1100000), "A");
        QCOMPARE(at(1900000), "B");
        QCOMPARE(at(3300000), "A");
        QCOMPARE(at(3900000), "");
        QCOMPARE(at(60904999), "");
        QCOMPARE(at(60905000), "D");
        QCOMPARE(at(3300000), "A");
        QCOMPARE(at(-1), "");
    }

    void lyricsPlaybackAndSeek()
    {
        TestPlayer player("Clock");
        auto meta = player.fields["Metadata"].toMap();
        meta["mpris:length"] = 240000000LL;
        meta["xesam:album"] = "Record";
        player.fields["Metadata"] = meta;
        player.fields["Position"] = 0LL;
        QVERIFY(player.start());
        Backend b;
        Players p(b);
        TestNetwork net;
        Lyrics lyrics(b, &net);
        b.put("cfg", QVariantMap { { "lyrics", true } });
        b.command("toggle");
        QTRY_COMPARE(net.replies.size(), 1);
        QTRY_COMPARE(b.data.value("position", -1), 0LL);
        net.replies.first()->complete(R"({"syncedLyrics":"[00:00]A\n[00:00.15]B\n[00:10]C"})");
        auto current = [&] { return b.data.value("lyrics").toMap().value("current").toString(); };
        QCOMPARE(current(), "A");
        QTest::qWait(200);
        QCOMPARE(current(), "A");
        QVERIFY(player.change({ { "PlaybackStatus", "Playing" } }));
        QTRY_COMPARE_WITH_TIMEOUT(current(), "B", 600);
        // A seek back to the last polled position still resets interpolation.
        auto seek = [&](qint64 us) {
            player.fields["Position"] = us;
            auto message = QDBusMessage::createSignal(path, api, "Seeked");
            message << us;
            return player.bus.send(message);
        };
        QVERIFY(seek(0));
        QTRY_COMPARE_WITH_TIMEOUT(current(), "A", 300);
        QVERIFY(seek(10000000));
        QTRY_COMPARE(current(), "C");
        QVERIFY(player.change({ { "PlaybackStatus", "Paused" } }));
        QTRY_VERIFY(!b.data.value("media").toMap().value("playing").toBool());
        QVERIFY(seek(0));
        QTRY_COMPARE(current(), "A");
        QTest::qWait(200);
        QCOMPARE(current(), "A");
        QCOMPARE(net.replies.size(), 1);
        meta["xesam:album"] = "Different";
        QVERIFY(player.change({ { "Metadata", meta } }));
        QTRY_COMPARE(net.replies.size(), 2);
        QVERIFY(b.data.value("lyrics").toMap().isEmpty());
        net.replies.last()->complete(R"({"syncedLyrics":"[00:00]D"})");
        QTRY_COMPARE(current(), "D");
        // Some players keep the last track metadata after stopping.
        QVERIFY(player.change({ { "PlaybackStatus", "Stopped" } }));
        QTRY_VERIFY_WITH_TIMEOUT(b.data.value("lyrics").toMap().isEmpty(), 500);
        QCOMPARE(net.replies.size(), 2);
    }

    void localPlayerBeatsPhone()
    {
        // KDE Connect mirrors a phone: it plays, but there is no local sound to show.
        const QString phone = "org.mpris.MediaPlayer2.kdeconnect.mpris_1", local = "org.mpris.MediaPlayer2.spotify";
        QMap<QString, QVariantMap> p {{phone, {{"PlaybackStatus", "Playing"}}}, {local, {{"PlaybackStatus", "Playing"}}}};
        QCOMPARE(choose(p, "").value("id").toString(), local);
        QCOMPARE(choose(p, phone).value("id").toString(), local);
        p[local]["PlaybackStatus"] = "Paused";
        QCOMPARE(choose(p, local).value("id").toString(), phone);
        p[phone]["PlaybackStatus"] = "Paused";
        QCOMPARE(choose(p, phone).value("id").toString(), local);
        p.remove(local);
        QCOMPARE(choose(p, "").value("id").toString(), phone);
    }

    void pauseDoesNotFlashThePhone()
    {
        // The phone mirrors the same track, but reports a pause a moment later.
        TestPlayer phone("kdeconnect.mpris_1"), local("spotify");
        for (auto *p : {&phone, &local}) {
            p->fields["PlaybackStatus"] = "Playing";
            QVERIFY(p->start());
        }
        Backend b;
        Players players(b);
        auto id = [&] { return b.data["media"].toMap()["id"].toString(); };
        QTRY_COMPARE(id(), local.id);
        bool lost = false;
        connect(&b, &Backend::changed, this, [&] { lost |= id() != local.id; });
        for (int i = 0; i < 2; ++i) {
            QVERIFY(local.change({{"PlaybackStatus", "Paused"}}));
            QTRY_VERIFY(!b.data["media"].toMap()["playing"].toBool());
            QTest::qWait(600);
            QVERIFY(phone.change({{"PlaybackStatus", "Paused"}}));
            QTest::qWait(1700);
            QVERIFY(!lost);
            for (auto *p : {&local, &phone})
                QVERIFY(p->change({{"PlaybackStatus", "Playing"}}));
            QTRY_VERIFY(b.data["media"].toMap()["playing"].toBool());
        }
        // Music that really goes on playing on the phone still takes over.
        QVERIFY(local.change({{"PlaybackStatus", "Paused"}}));
        QTRY_COMPARE_WITH_TIMEOUT(id(), phone.id, 3000);
        QVERIFY(local.change({{"PlaybackStatus", "Playing"}}));
        QTRY_COMPARE_WITH_TIMEOUT(id(), local.id, 300);
    }

    void compactLyricsTimeline()
    {
        TestPlayer player("Compact");
        auto meta = player.fields["Metadata"].toMap();
        meta["mpris:length"] = 240000000LL;
        meta["xesam:album"] = "Test record";
        player.fields["Metadata"] = meta;
        player.fields["CanSeek"] = true;
        player.fields["Position"] = 6000000LL;
        player.fields["PlaybackStatus"] = "Playing";
        QVERIFY(player.start());
        Backend b;
        Players p(b);
        b.command("toggle");
        QTRY_COMPARE(b.data["media"].toMap()["id"], player.id);
        QCOMPARE(b.data["media"].toMap()["album"].toString(), "Test record");
        QTRY_COMPARE(b.data["media"].toMap()["pid"].toLongLong(), QCoreApplication::applicationPid());
        QCOMPARE(b.data["position"].toLongLong(), -1LL);
        b.put("cfg", QVariantMap{{"lyrics", true}});
        QTRY_COMPARE(b.data["position"].toLongLong(), 6000000LL);
        player.fields["Position"] = 10000000LL;
        QTRY_COMPARE_WITH_TIMEOUT(b.data["position"].toLongLong(), 10000000LL, 1300);
        b.adjust("volume", .3);
        b.adjust("position", .5);
        QTest::qWait(50);
        QCOMPARE(player.fields["Volume"].toDouble(), .4);
        QCOMPARE(player.fields["Position"].toLongLong(), 10000000LL);
        b.put("cfg", QVariantMap{{"lyrics", false}});
        QCOMPARE(b.data["position"].toLongLong(), -1LL);
        b.put("cfg", QVariantMap{{"lyrics", true}});
        QTRY_COMPARE(b.data["position"].toLongLong(), 10000000LL);
        b.command("toggle");
        QCOMPARE(b.data["position"].toLongLong(), -1LL);
    }

    void timelineAndSliders()
    {
        TestPlayer player("Sliders");
        auto meta = player.fields["Metadata"].toMap();
        meta["mpris:length"] = 240000000LL;
        player.fields["Metadata"] = meta;
        player.fields["Position"] = 30000000LL;
        player.fields["CanSeek"] = true;
        QVERIFY(player.start());
        Backend b;
        Players p(b);
        b.command("expand");
        auto m = [&] {return b.data.value("media").toMap();};
        QTRY_COMPARE(m()["id"],player.id);
        QCOMPARE(m()["length"].toLongLong(),240000000LL);
        QVERIFY(m()["canSeek"].toBool());
        QTRY_COMPARE(b.data.value("position").toLongLong(),30000000LL);
        auto slide = [&](QString key, double value) {
            return QMetaObject::invokeMethod(&b,"adjust",Q_ARG(QString,key),Q_ARG(double,value));
        };
        QVERIFY(slide("volume",.78));
        QTRY_COMPARE(player.fields["Volume"].toDouble(),.78);
        QVERIFY(slide("position",.75));
        QTRY_COMPARE(player.fields["Position"].toLongLong(),180000000LL);
        QVERIFY(player.change({{"CanSeek",false}}));
        QTRY_VERIFY(!m()["canSeek"].toBool());
        QVERIFY(slide("position",.2));
        QVERIFY(slide("volume",1.4));
        QTest::qWait(70);
        QCOMPARE(player.fields["Position"].toLongLong(),180000000LL);
        QCOMPARE(player.fields["Volume"].toDouble(),.78);
    }

    void actionRepliesStayWithPlayer()
    {
        TestPlayer player("Controls");
        QVERIFY(player.start());
        Backend b;
        Players p(b);
        auto media = [&] { return b.data.value("media").toMap(); };
        QTRY_COMPARE(media().value("id"), player.id);
        player.denyVolume = true;
        b.command("louder");
        QTRY_VERIFY_WITH_TIMEOUT(b.data.value("controlError").toBool(), 600);
        QCOMPARE(player.calls, QStringList { "Set" });
        player.denyVolume = false;
        b.command("prev"); // Unsupported.
        b.command("play");
        QTRY_VERIFY(!b.data.value("controlError").toBool());
        QCOMPARE(player.calls, (QStringList { "Set", "PlayPause" }));
        b.command("quieter");
        b.command("quieter");
        QTRY_VERIFY(qFuzzyCompare(media().value("volume").toDouble(), 0.3));
        player.delayNext = true;
        b.command("next");
        QTRY_COMPARE(player.calls.last(), "Next");
        TestPlayer other("Other");
        other.fields["PlaybackStatus"] = "Playing";
        QVERIFY(other.start());
        QTRY_COMPARE(media().value("id"), other.id);
        QVERIFY(player.bus.send(player.delayed));
        QVERIFY(player.change({ { "Volume", 0.2 } }));
        QVERIFY(other.change({ { "Volume", 0.1 } }));
        QTRY_COMPARE(media().value("volume"), 0.1);
        QVERIFY(!b.data.value("controlError").toBool());
    }

    void switchesAndLateReplies()
    {
        TestPlayer first("First"), second("Second");
        QVERIFY(first.start());
        Backend b;
        Players p(b);
        auto media = [&] { return b.data.value("media").toMap(); };
        QTRY_COMPARE(media().value("id"), first.id);
        second.hold = true;
        second.fields["PlaybackStatus"] = "Playing";
        QVERIFY(second.start());
        QTRY_COMPARE_WITH_TIMEOUT(second.reads, 2, 600);
        QVERIFY(second.change({ { "Volume", 0.9 } }));
        QVERIFY(second.bus.send(second.delayed));
        QTRY_COMPARE(media().value("id"), second.id);
        QCOMPARE(media().value("volume"), 0.9);
        QVERIFY(second.change({ { "Position", 200 } }));
        QVERIFY(first.change({ { "PlaybackStatus", "Playing" } }));
        QVERIFY(second.change({ { "PlaybackStatus", "Stopped" } }));
        QTRY_COMPARE(media().value("id"), first.id);
        QCOMPARE(second.reads, 2);
        second.delayed = {};
        QVERIFY(second.change({}, { "Volume" }));
        QTRY_COMPARE(second.reads, 3);
        QVERIFY(second.bus.unregisterService(second.id));
        TestPlayer replacement("New");
        replacement.id = second.id;
        replacement.fields["Volume"] = 0.1;
        QVERIFY(replacement.start());
        QVERIFY(first.bus.unregisterService(first.id));
        QTRY_COMPARE(media().value("volume"), 0.1);
        QVERIFY(second.bus.send(second.delayed));
        QVERIFY(replacement.change({ { "PlaybackStatus", "Playing" } }));
        QTRY_VERIFY(media().value("playing").toBool());
        QCOMPARE(media().value("volume"), 0.1);
        QVERIFY(replacement.bus.unregisterService(replacement.id));
        QTRY_VERIFY(media().isEmpty());
    }

    void discoverExistingPlayer()
    {
        TestPlayer player("Existing");
        QVERIFY(player.start());
        Backend b;
        Players p(b);
        QTRY_COMPARE_WITH_TIMEOUT(b.data.value("media").toMap().value("desktop"), "TestApp", 1500);
        const auto m = b.data.value("media").toMap();
        QCOMPARE(m.value("id"), player.id);
        QCOMPARE(m.value("title"), "Track");
        QCOMPARE(m.value("artist"), "One, Two");
        QCOMPARE(m.value("track"), "/track/1");
        QCOMPARE(m.value("volume"), 0.4);
        QCOMPARE(player.reads, 2);
    }

    void playerDispatch()
    {
        Backend b;
        Players p(b);
        QCOMPARE(p.request("next").type(), QDBusMessage::InvalidMessage);
        b.put("media", QVariantMap { { "id", "org.mpris.MediaPlayer2.Test" }, { "next", true }, { "volume", .99 } });
        QCOMPARE(p.request("next").member(), "Next");
        const auto set = p.request("louder");
        QCOMPARE(set.member(), "Set");
        QCOMPARE(set.arguments().last().value<QDBusVariant>().variant().toDouble(), 1.0);
        QCOMPARE(p.request("play").type(), QDBusMessage::InvalidMessage);
        QCOMPARE(p.request("sys+").type(), QDBusMessage::InvalidMessage);
        QCOMPARE(p.request("Raise").type(), QDBusMessage::InvalidMessage);
    }

    void capabilitiesAndMetadata()
    {
        const QString id = "org.mpris.MediaPlayer2.Test.instance";
        QVariantMap fields { { "PlaybackStatus", "Paused" }, { "CanControl", true }, { "CanPlay", true },
            { "CanGoPrevious", true }, { "Volume", 0.4 }, { "Metadata", QVariantMap {
                { "xesam:title", "Song" }, { "xesam:artist", QStringList { "One", "Two" } },
                { "mpris:artUrl", "file:///image" } } } };
        auto state = [&] { return choose({ { id, fields } }, {}); };
        auto m = state();
        QCOMPARE(m.value("desktop"), "Test");
        QCOMPARE(m.value("artist"), "One, Two");
        QCOMPARE(m.value("title"), "Song");
        QCOMPARE(m.value("url"), "file:///image");
        QCOMPARE(m.value("volume"), 0.4);
        QVERIFY(m.value("prev").toBool());
        QVERIFY(m.value("play").toBool());
        QVERIFY(!m.value("playing").toBool());
        fields["PlaybackStatus"] = "Playing";
        QVERIFY(!state().value("play").toBool());
        fields["Volume"] = true;
        QCOMPARE(state().value("volume"), -1.0);
        fields["Volume"] = "invalid";
        QCOMPARE(state().value("volume"), -1.0);
        fields["Volume"] = 0.5;
        fields["CanControl"] = false;
        QCOMPARE(state().value("volume"), -1.0);
        QVERIFY(!state().value("prev").toBool());
    }

    void recognizesTheDj()
    {
        auto talks = [](const QString &id, const QString &title, const QString &artist) {
            const QVariantMap meta {{"xesam:title", title}, {"xesam:artist", QStringList {artist}}};
            return choose({{"org.mpris.MediaPlayer2." + id, {{"PlaybackStatus", "Playing"}, {"Metadata", meta}}}}, "").value("speech").toBool();
        };
        QVERIFY(talks("spotify", "Up next", "DJ X"));
        QVERIFY(talks("spotify", QStringLiteral("Następnie"), "DJ X"));
        QVERIFY(talks("spotify", "In any other language", "DJ X"));
        QVERIFY(talks("chromium.instance7", QStringLiteral("Następnie"), "DJ X"));
        QVERIFY(!talks("chromium.instance7", "Some song", "DJ X"));
        QVERIFY(!talks("spotify", "Up next", "Somebody"));
        QVERIFY(!talks("spotify", "DJ X", "DJ Xavier"));
    }

    void selectPlaying()
    {
        QMap<QString, QVariantMap> p {
            { "a", { { "PlaybackStatus", "Paused" } } },
            { "b", { { "PlaybackStatus", "Playing" }, { "CanControl", true }, { "CanPause", true } } }
        };
        auto m = choose(p, "a");
        QCOMPARE(m.value("id"), "b");
        QVERIFY(m.value("play").toBool());
        QVERIFY(!m.value("next").toBool());
        QCOMPARE(m.value("volume"), -1.0);
        p["a"]["PlaybackStatus"] = "Playing";
        QCOMPARE(choose(p, "b").value("id"), "b");
        QCOMPARE(choose(p, "").value("id"), "a");
        p.remove("b");
        QCOMPARE(choose(p, "b").value("id"), "a");
        QVERIFY(choose({}, "a").isEmpty());
    }
};

// CTest must never connect these fixtures or send actions to the desktop bus.
int main(int argc, char **argv)
{
    if (argc < 2 || QByteArray(argv[1]) != "--private-media-bus") {
        QStringList args { "--", QString::fromLocal8Bit(argv[0]), "--private-media-bus" };
        for (int i = 1; i < argc; ++i)
            args << QString::fromLocal8Bit(argv[i]);
        QProcess child;
        child.setProcessChannelMode(QProcess::ForwardedChannels);
        child.start("dbus-run-session", args);
        return child.waitForFinished(60000) && child.exitStatus() == QProcess::NormalExit ? child.exitCode() : 1;
    }
    --argc;
    ++argv;
    QGuiApplication app(argc, argv);
    MediaTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "media_tests.moc"
