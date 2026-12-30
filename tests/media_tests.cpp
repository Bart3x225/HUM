#include "art.h"
#include "backend.h"
#include "players.h"
#include "selection.h"

#include <QBuffer>
#include <QDBusConnection>
#include <QDBusVirtualObject>
#include <QNetworkReply>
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
    void complete(const QByteArray &bytes, int code = 200)
    {
        payload = bytes;
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, code);
        emit readyRead();
        setFinished(true);
        emit finished();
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
