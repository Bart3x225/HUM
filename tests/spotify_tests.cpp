#include "backend.h"
#include "spotify.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTcpSocket>
#include <QUrlQuery>
#include <QtTest>

namespace {
// Spotify is played by this object: no test leaves the computer.
class FakeReply : public QNetworkReply {
public:
    QByteArray verb, sent, payload;
    FakeReply(const QNetworkRequest &request, const QByteArray &method, QIODevice *body, QObject *parent)
        : QNetworkReply(parent), verb(method), sent(body ? body->readAll() : QByteArray())
    {
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly);
    }
    void abort() override { }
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
    void complete(const QJsonObject &body, int status = 200, const QByteArray &retryAfter = {})
    {
        // Some answers are a bare list, which a test writes as {"array": [...]}.
        payload = (body.contains("array") ? QJsonDocument(body.value("array").toArray()) : QJsonDocument(body)).toJson();
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        if (!retryAfter.isEmpty())
            setRawHeader("Retry-After", retryAfter);
        if (status >= 400)
            setError(UnknownContentError, "Refused");
        setFinished(true);
        emit finished();
    }
    void drop()
    {
        setError(TimeoutError, "Gone");
        setFinished(true);
        emit finished();
    }
    QJsonObject json() const { return QJsonDocument::fromJson(sent).object(); }
    QString field(const QString &name) const { return QUrlQuery(QString::fromLatin1(sent)).queryItemValue(name, QUrl::FullyDecoded); }
};

class FakeNetwork : public QNetworkAccessManager {
public:
    QList<FakeReply *> all;
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *body) override
    {
        const QByteArray verb = op == GetOperation ? "GET" : op == PostOperation ? "POST"
            : request.attribute(QNetworkRequest::CustomVerbAttribute).toByteArray();
        if (request.url().scheme() != "https"
            || !QStringList {"api.spotify.com", "accounts.spotify.com"}.contains(request.url().host()))
            qFatal("Unexpected address");
        return all.emplace_back(new FakeReply(request, verb, body, this));
    }
    FakeReply *take() { return all.isEmpty() ? nullptr : all.takeFirst(); }
};

QJsonObject list(const QString &prefix, int from, int count, bool more)
{
    QJsonArray items;
    for (int i = from; i < from + count; ++i)
        items << QJsonObject {{"id", prefix + QString::number(i)}, {"name", QString("List %1").arg(i)},
            {"owner", QJsonObject {{"display_name", "Bart"}}}};
    return {{"items", items}, {"next", more ? QJsonValue("https://api.spotify.com/v1/me/playlists?offset=50") : QJsonValue()}};
}

QJsonObject song(const QString &name, const QStringList &artists)
{
    QJsonArray people;
    for (const auto &a : artists)
        people << QJsonObject {{"name", a}};
    return {{"item", QJsonObject {{"id", "s" + name}, {"name", name}, {"artists", people}}}};
}

struct Hud {
    QTemporaryDir dir;
    QString file = dir.filePath("hum/spotify.json");
    Backend b;
    FakeNetwork net;
    std::unique_ptr<Spotify> spotify;
    explicit Hud(qint64 validFor = 3600, const QString &scope = "user-library-read user-library-modify playlist-modify-private playlist-modify-public")
    {
        SpotifyAccount {QString(32, 'a'), "refresh-1", "access-1", QDateTime::currentSecsSinceEpoch() + validFor, scope}.save(file);
        spotify = std::make_unique<Spotify>(b, file, &net);
        b.command("expand");
    }
    QString name(int row) { return b.library.data(b.library.index(row), Qt::UserRole).toString(); }
    QString detail(int row) { return b.library.data(b.library.index(row), Qt::UserRole + 1).toString(); }
    void tune(const QString &title, const QString &track, const QString &player = "org.mpris.MediaPlayer2.spotify")
    {
        b.put("media", QVariantMap {{"id", player}, {"title", title}, {"artist", "A"}, {"track", track}, {"playing", true}});
    }
    QVariantMap like() { return b.data["like"].toMap(); }
    void openFirst()
    {
        b.command("browse");
        net.take()->complete(list("p", 0, 2, false));
        b.library.ask("open", 1);
    }
};
}

class SpotifyTests : public QObject {
    Q_OBJECT
private slots:
    void asksNothingUntilOpened()
    {
        Hud hud;
        QVERIFY(hud.b.data["spotify"].toMap()["connected"].toBool());
        hud.b.command("play");
        QVERIFY(hud.net.all.isEmpty());
        hud.b.command("browse");
        QCOMPARE(hud.net.all.size(), 1);
        QVERIFY(hud.b.library.loading());
        auto *reply = hud.net.take();
        QCOMPARE(reply->url().toString(), "https://api.spotify.com/v1/me/playlists?limit=50&offset=0");
        QCOMPARE(reply->request().rawHeader("Authorization"), "Bearer access-1");
        reply->complete(list("p", 0, 50, true));
        QCOMPARE(hud.b.library.rowCount(), 51); // The liked songs come first.
        QCOMPARE(hud.name(0), "Liked Songs");
        QCOMPARE(hud.name(4), "List 3");
        QCOMPARE(hud.detail(4), "Bart");
        hud.b.library.ask("more");
        hud.b.library.ask("more");
        QCOMPARE(hud.net.all.size(), 1);
        reply = hud.net.take();
        QVERIFY(reply->url().query().contains("offset=50"));
        reply->complete(list("p", 50, 3, false));
        QCOMPARE(hud.b.library.rowCount(), 54);
        hud.b.library.ask("more");
        QVERIFY(hud.net.all.isEmpty());
        // Collapsing closes the list; opening it again soon shows the same rows.
        hud.b.command("expand");
        QVERIFY(!hud.b.data["browse"].toBool());
        hud.b.command("browse");
        QVERIFY(!hud.b.data["browse"].toBool());
        hud.b.command("expand");
        hud.b.command("browse");
        QVERIFY(hud.net.all.isEmpty());
        QCOMPARE(hud.b.library.rowCount(), 54);
    }

    void playsTheChosenSong()
    {
        Hud hud;
        hud.openFirst();
        auto *reply = hud.net.take();
        QCOMPARE(reply->url().path(), "/v1/playlists/p0/items");
        // A removed song keeps its place, so later ones must not shift.
        reply->complete({{"items", QJsonArray {song("One", {"A", "B"}), QJsonObject {{"item", QJsonValue()}}, song("Three", {"C"})}}});
        QCOMPARE(hud.b.library.title(), "List 0");
        QCOMPARE(hud.b.library.rowCount(), 2);
        QCOMPARE(hud.detail(0), "A, B");
        QCOMPARE(hud.name(1), "Three");
        hud.b.library.ask("play", 1);
        reply = hud.net.take();
        QCOMPARE(reply->verb, "PUT");
        QCOMPARE(reply->url().toString(), "https://api.spotify.com/v1/me/player/play");
        QCOMPARE(reply->json(), QJsonObject({{"context_uri", "spotify:playlist:p0"}, {"offset", QJsonObject {{"position", 2}}}}));
        reply->complete({}, 204);
        QVERIFY(hud.b.library.error().isEmpty());
        hud.b.library.ask("play");
        QCOMPARE(hud.net.take()->json(), QJsonObject({{"context_uri", "spotify:playlist:p0"}}));
        hud.b.library.ask("play", 99);
        QVERIFY(hud.net.all.isEmpty());
        hud.b.library.ask("back");
        QCOMPARE(hud.b.library.rowCount(), 3);
        QVERIFY(!hud.b.library.inside());
        QVERIFY(hud.net.all.isEmpty());
    }

    void wakesADevice()
    {
        Hud hud;
        hud.openFirst();
        hud.net.take()->complete({{"items", QJsonArray {song("One", {"A"})}}});
        hud.b.library.ask("play", 0);
        hud.net.take()->complete({{"error", QJsonObject {{"status", 404}, {"reason", "NO_ACTIVE_DEVICE"}}}}, 404);
        auto *devices = hud.net.take();
        QCOMPARE(devices->url().path(), "/v1/me/player/devices");
        devices->complete({{"devices", QJsonArray {
            QJsonObject {{"id", "tv"}, {"type", "Computer"}, {"is_restricted", true}},
            QJsonObject {{"id", "phone"}, {"type", "Smartphone"}}, QJsonObject {{"id", "pc 1"}, {"type", "Computer"}}}}});
        auto *again = hud.net.take();
        QCOMPARE(again->url().query(QUrl::FullyEncoded), "device_id=pc%201");
        again->complete({}, 404);
        QCOMPARE(hud.b.library.error(), "device");
        QVERIFY(hud.net.all.isEmpty());
        hud.b.library.ask("play", 0);
        hud.net.take()->complete({}, 404);
        hud.net.take()->complete({{"devices", QJsonArray {}}});
        QCOMPARE(hud.b.library.error(), "device");
    }

    void lateRepliesAndHiddenLists()
    {
        Hud hud;
        hud.openFirst();
        auto *slow = hud.net.take();
        hud.b.library.ask("back");
        hud.b.library.ask("open", 2);
        auto *fresh = hud.net.take();
        slow->complete({{"items", QJsonArray {song("Old", {"A"})}}});
        QCOMPARE(hud.b.library.rowCount(), 0);
        QVERIFY(hud.b.library.loading());
        fresh->complete({}, 404);
        QCOMPARE(hud.b.library.error(), "hidden");
        hud.b.library.ask("play");
        QCOMPARE(hud.net.take()->json().value("context_uri").toString(), "spotify:playlist:p1");
    }

    void refreshesOnceAndKeepsTheNewToken()
    {
        Hud hud(-10);
        hud.b.command("browse");
        hud.b.library.ask("retry");
        QCOMPARE(hud.net.all.size(), 1); // Two requests wait for one renewal.
        auto *reply = hud.net.take();
        QCOMPARE(reply->url().toString(), "https://accounts.spotify.com/api/token");
        QCOMPARE(reply->field("grant_type"), "refresh_token");
        QCOMPARE(reply->field("refresh_token"), "refresh-1");
        QCOMPARE(reply->field("client_id"), QString(32, 'a'));
        reply->complete({{"access_token", "access-2"}, {"expires_in", 3600}, {"refresh_token", "refresh-2"}});
        QCOMPARE(SpotifyAccount::load(hud.file).refresh, "refresh-2");
        QCOMPARE(hud.net.all.size(), 2);
        QCOMPARE(hud.net.all.first()->request().rawHeader("Authorization"), "Bearer access-2");
        // A token that Spotify rejects early is renewed once, not forever.
        hud.net.take()->complete({}, 401);
        hud.net.take()->complete(list("p", 0, 1, false));
        hud.net.take()->complete({{"access_token", "access-3"}});
        QCOMPARE(SpotifyAccount::load(hud.file).refresh, "refresh-2");
        hud.net.take()->complete({}, 401);
        QCOMPARE(hud.b.library.error(), "login");
        QVERIFY(hud.net.all.isEmpty());
    }

    void expiredSignIn()
    {
        Hud hud(-10);
        hud.b.command("browse");
        hud.net.take()->drop();
        QCOMPARE(hud.b.library.error(), "network");
        QVERIFY(SpotifyAccount::load(hud.file).connected()); // Offline is no reason to sign out.
        hud.b.library.ask("retry");
        hud.net.take()->complete({{"error", "invalid_grant"}}, 400);
        QCOMPARE(hud.b.library.error(), "login");
        const auto left = SpotifyAccount::load(hud.file);
        QVERIFY(!left.connected());
        QCOMPARE(left.client, QString(32, 'a'));
        QVERIFY(!hud.b.data["spotify"].toMap()["connected"].toBool());
    }

    void signOutDuringRefresh()
    {
        Hud hud(-10);
        hud.b.command("browse");
        auto *reply = hud.net.take();
        SpotifyAccount {QString(32, 'a'), {}, {}, 0}.save(hud.file);
        reply->complete({{"access_token", "access-2"}, {"refresh_token", "refresh-2"}});
        QVERIFY(!SpotifyAccount::load(hud.file).connected());
        QVERIFY(hud.net.all.isEmpty());
    }

    void respectsTheLimit()
    {
        Hud hud;
        hud.b.command("browse");
        hud.net.take()->complete({{"error", QJsonObject {{"reason", "QUOTA_EXCEEDED"}}}}, 429, "600");
        QCOMPARE(hud.b.library.error(), "limit");
        hud.b.library.ask("retry");
        QVERIFY(hud.net.all.isEmpty());
        QCOMPARE(hud.b.library.error(), "limit");
    }

    void followsTheSettingsWindow()
    {
        Hud hud;
        hud.b.command("browse");
        hud.net.take()->complete(list("p", 0, 3, false));
        SpotifyAccount {QString(32, 'a'), {}, {}, 0}.save(hud.file);
        QTRY_VERIFY(!hud.b.data["spotify"].toMap()["connected"].toBool());
        QCOMPARE(hud.b.library.rowCount(), 0);
        SpotifyAccount {QString(32, 'b'), "other", "access-9", QDateTime::currentSecsSinceEpoch() + 3600}.save(hud.file);
        QTRY_VERIFY(hud.b.data["spotify"].toMap()["connected"].toBool());
        QCOMPARE(hud.net.take()->request().rawHeader("Authorization"), "Bearer access-9");
    }

    void likesTheCurrentSong()
    {
        Hud hud;
        const QJsonObject no {{"array", QJsonArray {false}}}, yes {{"array", QJsonArray {true}}};
        hud.tune("One", "/com/spotify/track/first");
        hud.tune("Two", "/com/spotify/track/second"); // Skipping asks only about the last one.
        QVERIFY(hud.like().isEmpty());
        QTRY_COMPARE(hud.net.all.size(), 1);
        auto *reply = hud.net.take();
        QCOMPARE(reply->url().toString(QUrl::FullyEncoded), "https://api.spotify.com/v1/me/library/contains?uris=spotify%3Atrack%3Asecond");
        reply->complete(no);
        QCOMPARE(hud.like(), QVariantMap({{"on", false}}));
        hud.b.library.ask("like");
        hud.b.library.ask("like"); // A double click is one wish.
        QCOMPARE(hud.net.all.size(), 1);
        QVERIFY(hud.like()["on"].toBool());
        reply = hud.net.take();
        QCOMPARE(reply->verb, "PUT");
        QCOMPARE(reply->url().toString(QUrl::FullyEncoded), "https://api.spotify.com/v1/me/library?uris=spotify%3Atrack%3Asecond");
        reply->complete({});
        QVERIFY(hud.like()["on"].toBool());
        hud.b.library.ask("like");
        reply = hud.net.take();
        QCOMPARE(reply->verb, "DELETE");
        reply->drop(); // Not removed after all.
        QCOMPARE(hud.like(), QVariantMap({{"on", true}, {"error", "save"}}));
        // A late answer must not land on the next song.
        hud.b.library.ask("like");
        auto *late = hud.net.take();
        hud.tune("Three", "/com/spotify/track/third");
        QVERIFY(hud.like().isEmpty());
        late->drop();
        QVERIFY(hud.like().isEmpty());
        QTRY_COMPARE(hud.net.all.size(), 1);
        hud.net.take()->complete(yes);
        QVERIFY(hud.like()["on"].toBool());
        // Audio frames, a collapsed card, other players and the DJ cost no requests.
        hud.b.put("frame", QVariantMap {{"level", 0.5}});
        hud.b.command("expand");
        hud.tune("Four", "/com/spotify/track/fourth");
        QTest::qWait(500);
        QVERIFY(hud.net.all.isEmpty());
        hud.tune("Video", "", "org.mpris.MediaPlayer2.chromium.instance1");
        hud.b.command("expand");
        QTest::qWait(500);
        QVERIFY(hud.net.all.isEmpty() && hud.like().isEmpty());
    }

    static QJsonObject entry(const QString &id, const QString &name)
    {
        return {{"id", id}, {"name", name}, {"uri", "spotify:track:" + id}, {"artists", QJsonArray {QJsonObject {{"name", "A"}}}}};
    }

    void queue()
    {
        Hud hud;
        hud.b.command("browse");
        hud.net.take()->complete(list("p", 0, 2, false));
        hud.b.library.ask("upnext");
        auto *reply = hud.net.take();
        QCOMPARE(reply->url().path(), "/v1/me/player/queue");
        reply->complete({{"queue", QJsonArray {entry("n1", "First"), entry("n2", "Second")}}});
        QCOMPARE(hud.b.library.kind(), "queue");
        QCOMPARE(hud.name(1), "Second");
        hud.b.library.ask("play", 1); // Spotify has no jump, and starting it alone would lose the rest.
        QVERIFY(hud.net.all.isEmpty());
        hud.b.library.ask("back");
        QCOMPARE(hud.b.library.rowCount(), 3);
        QVERIFY(hud.net.all.isEmpty());
        hud.b.library.ask("open", 1);
        auto local = entry("x", "My file");
        local["uri"] = "spotify:local:a:b:c:1";
        hud.net.take()->complete({{"items", QJsonArray {QJsonObject {{"item", entry("t1", "Song")}}, QJsonObject {{"item", local}}}}});
        hud.b.library.ask("queue", 1);
        QVERIFY(hud.net.all.isEmpty());
        hud.b.library.ask("queue", 0);
        reply = hud.net.take();
        QCOMPARE(reply->verb, "POST");
        QCOMPARE(reply->url().toString(QUrl::FullyEncoded), "https://api.spotify.com/v1/me/player/queue?uri=spotify%3Atrack%3At1");
        reply->complete({}, 204);
        QCOMPARE(hud.b.data["notice"].toString(), "queued");
        hud.b.library.ask("queue", 0);
        hud.net.take()->complete({}, 404);
        QCOMPARE(hud.b.library.error(), "device");
    }

    void search()
    {
        Hud hud;
        hud.b.command("browse");
        hud.net.take()->complete(list("p", 0, 2, false));
        QVERIFY(!hud.b.data["typing"].toBool());
        hud.b.library.ask("search");
        QVERIFY(hud.b.data["typing"].toBool());
        QVERIFY(hud.net.all.isEmpty());
        hud.b.library.ask("find", -1, "zo");
        auto *old = hud.net.take();
        hud.b.library.ask("find", -1, QStringLiteral(" żółć & q=1 "));
        hud.b.library.ask("find", -1, QStringLiteral("żółć & q=1")); // Enter after the pause.
        QCOMPARE(hud.net.all.size(), 1);
        auto *reply = hud.net.take();
        const QUrlQuery query(reply->url());
        QCOMPARE(query.queryItemValue("q", QUrl::FullyDecoded), QStringLiteral("żółć & q=1"));
        QCOMPARE(query.queryItemValue("limit"), "10");
        reply->complete({{"tracks", QJsonObject {{"items", QJsonArray {entry("s1", "Found")}}, {"next", QJsonValue()}}}});
        old->complete({{"tracks", QJsonObject {{"items", QJsonArray {entry("s0", "Late")}}}}});
        QCOMPARE(hud.b.library.rowCount(), 1);
        QCOMPARE(hud.name(0), "Found");
        hud.b.library.ask("play", 0);
        QCOMPARE(hud.net.take()->json().value("uris").toArray(), QJsonArray {"spotify:track:s1"});
        hud.b.library.ask("back");
        QVERIFY(!hud.b.data["typing"].toBool());
        hud.b.library.ask("search");
        hud.b.command("expand"); // Collapsing returns the keyboard too.
        QVERIFY(!hud.b.data["typing"].toBool());
    }

    void searchGivesTheCardBack()
    {
        Hud hud;
        auto mode = [&] { return hud.b.data["mode"].toString(); };
        hud.b.put("hover", true);
        hud.b.command("expand");
        hud.b.command("enter");
        QCOMPARE(mode(), "hover");
        hud.b.command("browse");
        hud.net.take()->complete(list("p", 0, 2, false));
        hud.b.library.ask("search");
        QCOMPARE(mode(), "pinned"); // Stays open while you type.
        hud.b.library.ask("find", -1, "one");
        hud.net.take()->complete({{"tracks", QJsonObject {{"items", QJsonArray {entry("s1", "Found")}}}}});
        hud.b.library.ask("play", 0);
        hud.net.take()->complete({}, 204);
        QCOMPARE(mode(), "pinned");
        hud.b.library.ask("back");
        QCOMPARE(mode(), "hover");
        QVERIFY(hud.b.data["browse"].toBool());
        hud.b.command("leave");
        QCOMPARE(mode(), "compact");
        // Pinned with the shortcut, it stays pinned.
        hud.b.command("expand");
        hud.b.command("browse");
        hud.b.library.ask("search");
        hud.b.library.ask("back");
        QCOMPARE(mode(), "pinned");
        // Collapsed while typing, it must not open again.
        hud.b.command("expand");
        hud.b.command("enter");
        hud.b.command("browse");
        hud.b.library.ask("search");
        hud.b.command("expand");
        QCOMPARE(mode(), "compact");
    }

    void addsToAPlaylist()
    {
        Hud hud;
        hud.tune("One", "/com/spotify/track/first");
        QTRY_COMPARE(hud.net.all.size(), 1);
        hud.net.take()->complete({{"array", QJsonArray {false}}});
        hud.b.library.ask("pick");
        QVERIFY(hud.b.data["browse"].toBool());
        auto *reply = hud.net.take();
        QCOMPARE(reply->url().path(), "/v1/me");
        reply->complete({{"id", "bart"}});
        auto playlist = [](const QString &id, const QString &owner, bool shared = false) {
            return QJsonObject {{"id", id}, {"name", id}, {"collaborative", shared}, {"owner", QJsonObject {{"id", owner}}}};
        };
        // A page of other people's playlists alone must not look like the end.
        hud.net.take()->complete({{"items", QJsonArray {playlist("x", "spotify")}}, {"next", "more"}});
        QCOMPARE(hud.net.all.size(), 1);
        hud.net.take()->complete({{"items", QJsonArray {playlist("y", "someone"), playlist("mine", "bart"), playlist("ours", "friend", true)}}});
        QCOMPARE(hud.b.library.rowCount(), 2);
        hud.tune("Two", "/com/spotify/track/second"); // The song held is the one added.
        hud.b.library.ask("choose", 0);
        hud.b.library.ask("choose", 0);
        QCOMPARE(hud.net.all.size(), 1);
        reply = hud.net.take();
        QCOMPARE(reply->verb, "POST");
        QCOMPARE(reply->url().path(), "/v1/playlists/mine/items");
        QCOMPARE(reply->json().value("uris").toArray(), QJsonArray {"spotify:track:first"});
        reply->complete({{"snapshot_id", "1"}}, 201);
        QCOMPARE(hud.b.data["notice"].toString(), "added");
        QVERIFY(!hud.b.data["browse"].toBool() && !hud.b.library.inside());
        // An approval from HUM 0.6 does not cover it.
        Hud older(3600, "user-library-read user-library-modify");
        older.tune("One", "/com/spotify/track/first");
        QTRY_COMPARE(older.net.all.size(), 1);
        older.net.take()->complete({{"array", QJsonArray {true}}});
        older.b.library.ask("pick");
        QCOMPARE(older.like()["error"].toString(), "scope");
        QVERIFY(older.like()["on"].toBool() && older.net.all.isEmpty());
    }

    void likesFromTheKeyboard()
    {
        Hud hud;
        const QJsonObject no {{"array", QJsonArray {false}}}, yes {{"array", QJsonArray {true}}};
        auto notice = [&] { return hud.b.data["notice"].toString(); };
        hud.b.command("like"); // Nothing plays.
        QCOMPARE(notice(), "nothing");
        QVERIFY(hud.net.all.isEmpty());
        hud.b.command("expand"); // Back to the compact card.
        QCOMPARE(hud.b.data["mode"].toString(), "compact");
        hud.tune("One", "/com/spotify/track/first");
        QTest::qWait(450);
        QVERIFY(hud.net.all.isEmpty());
        hud.b.command("like");
        hud.b.command("like");
        QCOMPARE(hud.net.all.size(), 1);
        hud.net.take()->complete(no);
        auto *reply = hud.net.take();
        QCOMPARE(reply->verb, "PUT");
        QVERIFY(reply->url().toString(QUrl::FullyEncoded).endsWith("track%3Afirst"));
        reply->complete({});
        QCOMPARE(notice(), "liked");
        hud.b.command("like"); // Never removes.
        hud.net.take()->complete(yes);
        QCOMPARE(notice(), "already");
        QVERIFY(hud.net.all.isEmpty());
        // The song changed before Spotify answered: the next one was not meant.
        hud.b.command("like");
        reply = hud.net.take();
        hud.tune("Two", "/com/spotify/track/second");
        reply->complete(no);
        QTest::qWait(450);
        QVERIFY(hud.net.all.isEmpty());
        hud.b.command("like");
        hud.net.take()->drop();
        QCOMPARE(notice(), "failed");
        QTRY_VERIFY_WITH_TIMEOUT(notice().isEmpty(), 3500);
    }

    void likesOnAPhone()
    {
        Hud hud;
        const QString phone = "org.mpris.MediaPlayer2.kdeconnect.mpris_1";
        auto now = [](const QString &name) { return QJsonObject {{"item", QJsonObject {{"id", "abc"}, {"type", "track"}, {"name", name}}}}; };
        hud.tune("One", "/org/mpris/MediaPlayer2", phone);
        QTRY_COMPARE(hud.net.all.size(), 1);
        auto *reply = hud.net.take();
        QCOMPARE(reply->url().path(), "/v1/me/player/currently-playing");
        reply->complete(now("Something else")); // Another app plays on the phone.
        QVERIFY(hud.net.all.isEmpty() && hud.like().isEmpty());
        hud.tune("Two", "/org/mpris/MediaPlayer2", phone);
        QTRY_COMPARE(hud.net.all.size(), 1);
        hud.net.take()->complete(now("Two"));
        reply = hud.net.take();
        QVERIFY(reply->url().toString(QUrl::FullyEncoded).endsWith("contains?uris=spotify%3Atrack%3Aabc"));
        reply->complete({{"array", QJsonArray {true}}});
        QVERIFY(hud.like()["on"].toBool());
    }

    void olderSignInAsksToReconnect()
    {
        Hud hud(3600, "");
        hud.tune("One", "/com/spotify/track/first");
        QTRY_COMPARE(hud.like(), QVariantMap({{"on", false}}));
        hud.b.library.ask("like");
        QCOMPARE(hud.like()["error"].toString(), "scope");
        QVERIFY(!hud.like()["on"].toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!hud.like().contains("error"), 5000);
        hud.b.command("browse");
        hud.net.take()->complete(list("p", 0, 2, false));
        hud.b.library.ask("open", 0);
        QCOMPARE(hud.b.library.error(), "login");
        QVERIFY(hud.net.all.isEmpty());
        // Connecting again brings the rights without a restart.
        hud.b.library.ask("back");
        SpotifyAccount {QString(32, 'a'), "refresh-2", "access-2", QDateTime::currentSecsSinceEpoch() + 3600, "user-library-read user-library-modify"}.save(hud.file);
        QTRY_COMPARE(hud.net.all.size(), 2); // The open list and the heart.
        QStringList paths;
        while (auto *reply = hud.net.take())
            paths << reply->url().path();
        QVERIFY(paths.contains("/v1/me/playlists") && paths.contains("/v1/me/library/contains"));
    }

    void playsLikedSongs()
    {
        Hud hud;
        hud.b.command("browse");
        hud.net.take()->complete(list("p", 0, 2, false));
        hud.b.library.ask("open", 0);
        QCOMPARE(hud.b.library.title(), "Liked Songs");
        auto page = [](int from, int count, bool more) {
            QJsonArray items;
            for (int i = from; i < from + count; ++i)
                items << QJsonObject {{"track", QJsonObject {{"id", i == 41 ? QJsonValue() : QJsonValue(QString("t%1").arg(i))}, {"name", QString("Song %1").arg(i)}}}};
            return QJsonObject {{"items", items}, {"next", more ? QJsonValue("x") : QJsonValue()}};
        };
        auto *reply = hud.net.take();
        QCOMPARE(reply->url().toString(), "https://api.spotify.com/v1/me/tracks?limit=50&offset=0");
        reply->complete(page(0, 50, true));
        // Near the end of what is loaded, the next songs come along first.
        hud.b.library.ask("play", 40);
        reply = hud.net.take();
        QVERIFY(reply->url().query().contains("offset=50"));
        reply->complete(page(50, 50, false));
        QCOMPARE(hud.b.library.rowCount(), 100);
        reply = hud.net.take();
        QCOMPARE(reply->url().path(), "/v1/me/player/play");
        const auto songs = reply->json().value("uris").toArray();
        QCOMPARE(songs.size(), 59); // One of them is a local file.
        QCOMPARE(songs.first().toString(), "spotify:track:t40");
        QCOMPARE(songs.at(1).toString(), "spotify:track:t42");
        QVERIFY(!reply->json().contains("context_uri"));
        reply->complete({}, 404);
        hud.net.take()->complete({{"devices", QJsonArray {QJsonObject {{"id", "pc"}, {"type", "Computer"}}}}});
        reply = hud.net.take(); // Waking a device starts the same songs.
        QCOMPARE(reply->json().value("uris").toArray(), songs);
        reply->complete({}, 204);
        hud.b.library.ask("play");
        QCOMPARE(hud.net.take()->json().value("uris").toArray().size(), 99);
    }

    void storedPrivately()
    {
        QTemporaryDir dir;
        const auto file = dir.filePath("new/spotify.json");
        QVERIFY(SpotifyAccount({QString(32, 'a'), "secret-r", "secret-a", 5}).save(file));
        const auto back = SpotifyAccount::load(file);
        QCOMPARE(back.refresh, "secret-r");
        QCOMPARE(back.access, "secret-a");
        QCOMPARE(back.expires, 5);
#ifdef Q_OS_WIN
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(!f.readAll().contains("secret"));
#else
        QCOMPARE(QFile::permissions(file) & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther), QFile::Permissions());
#endif
    }

    void signsInThroughTheBrowser()
    {
        QTemporaryDir dir;
        const auto file = dir.filePath("spotify.json");
        Backend b;
        FakeNetwork net;
        SpotifyLogin login(b, file, &net);
        auto status = [&](const char *key) { return b.data["spotify"].toMap().value(key); };
        QDesktopServices::setUrlHandler("https", this, "opened");
        b.library.ask("connect", -1, "not an id");
        QCOMPARE(status("error").toString(), "client");
        QVERIFY(address.isEmpty());
        b.library.ask("connect", -1, "  " + QString(32, 'c') + " ");
        QCOMPARE(status("phase").toString(), "waiting");
        QCOMPARE(address.host(), "accounts.spotify.com");
        const QUrlQuery query(address);
        const QUrl redirect(query.queryItemValue("redirect_uri", QUrl::FullyDecoded));
        QCOMPARE(redirect.host(), "127.0.0.1");
        QCOMPARE(redirect.path(), "/callback");
        const auto scope = query.queryItemValue("scope", QUrl::FullyDecoded).split(' ');
        QVERIFY(scope.contains("user-modify-playback-state") && scope.contains("user-library-modify") && scope.contains("user-library-read"));
        const auto state = query.queryItemValue("state");
        QVERIFY(state.size() >= 32);
        auto visit = [&](const QString &path) {
            QTcpSocket browser;
            browser.connectToHost("127.0.0.1", quint16(redirect.port()));
            QByteArray page;
            connect(&browser, &QTcpSocket::readyRead, this, [&] { page += browser.readAll(); });
            connect(&browser, &QTcpSocket::connected, this, [&] { browser.write("GET " + path.toLatin1() + " HTTP/1.1\r\nHost: x\r\n\r\n"); });
            [&] { QTRY_VERIFY(page.contains("<body") || browser.state() == QAbstractSocket::UnconnectedState); }();
            return page;
        };
        QVERIFY(visit("/favicon.ico").startsWith("HTTP/1.1 404"));
        QVERIFY(visit("/callback?code=evil&state=guess").startsWith("HTTP/1.1 400"));
        QVERIFY(net.all.isEmpty());
        QVERIFY(visit("/callback?code=good%2Bcode&state=" + state).startsWith("HTTP/1.1 200"));
        QTRY_COMPARE(net.all.size(), 1);
        auto *reply = net.take();
        QCOMPARE(reply->field("code"), "good+code");
        QCOMPARE(reply->field("redirect_uri"), redirect.toString());
        QCOMPARE(reply->field("client_id"), QString(32, 'c'));
        const auto verifier = reply->field("code_verifier");
        QVERIFY(verifier.size() >= 43);
        QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(verifier.toLatin1(), QCryptographicHash::Sha256)
                                         .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)),
                 query.queryItemValue("code_challenge"));
        QVERIFY(!reply->sent.contains("secret"));
        reply->complete({{"access_token", "a"}, {"refresh_token", "r"}, {"expires_in", 3600}, {"scope", "user-library-read user-library-modify playlist-modify-private playlist-modify-public"}});
        QVERIFY(status("connected").toBool() && status("library").toBool());
        QVERIFY(status("phase").toString().isEmpty());
        QTcpServer free;
        QVERIFY(free.listen(QHostAddress::LocalHost, quint16(redirect.port()))); // HUM stopped listening.
        free.close();
        b.library.ask("disconnect");
        QVERIFY(!status("connected").toBool());
        QCOMPARE(status("client").toString(), QString(32, 'c'));
        b.library.ask("connect", -1, QString(32, 'c'));
        b.library.ask("cancel");
        QVERIFY(status("phase").toString().isEmpty() && status("error").toString().isEmpty());
        QDesktopServices::unsetUrlHandler("https");
    }

public slots:
    void opened(const QUrl &url) { address = url; }

private:
    QUrl address;
};

QTEST_MAIN(SpotifyTests)
#include "spotify_tests.moc"
