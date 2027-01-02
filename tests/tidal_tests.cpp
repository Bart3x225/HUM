#include "backend.h"
#include "fake_network.h"
#include "spotify.h"
#include "tidal.h"

#include <QDesktopServices>
#include <QTcpSocket>
#include <QtTest>

namespace {
const QString all = "collection.read collection.write playlists.read playlists.write search.read";

QJsonObject ref(const QString &id, const QString &type = "tracks") { return {{"id", id}, {"type", type}}; }
QJsonObject page(const QStringList &ids, const QString &next = {})
{
    QJsonArray data;
    for (const auto &id : ids)
        data << ref(id);
    QJsonObject links {{"self", "x"}};
    if (!next.isEmpty())
        links["meta"] = QJsonObject {{"nextCursor", next}};
    return {{"data", data}, {"links", links}};
}
QJsonObject results(const QStringList &ids, const QString &next = {})
{
    return {{"data", QJsonArray {QJsonObject {{"id", "find me"}, {"type", "searchResults"},
        {"relationships", QJsonObject {{"tracks", page(ids, next)}}}}}}};
}
QStringList values(FakeReply *reply, const QString &name)
{
    QStringList all;
    for (const auto &[key, value] : QUrlQuery(reply->url()).queryItems(QUrl::FullyDecoded))
        if (key == name)
            all << value;
    return all;
}
struct T { QString id, title, artist, duration = "PT3M20S", version = {}; };
QJsonObject songs(const QList<T> &list)
{
    QJsonArray data, included;
    for (const auto &t : list) {
        data << QJsonObject {{"id", t.id}, {"type", "tracks"},
            {"attributes", QJsonObject {{"title", t.title}, {"duration", t.duration}, {"version", t.version}}},
            {"relationships", QJsonObject {{"artists", QJsonObject {{"data", QJsonArray {ref("a" + t.id, "artists")}}}}}}};
        included << QJsonObject {{"id", "a" + t.id}, {"type", "artists"}, {"attributes", QJsonObject {{"name", t.artist}}}};
    }
    return {{"data", data}, {"included", included}};
}

struct Hud {
    QTemporaryDir dir;
    QString file = dir.filePath("hum/tidal.json");
    Backend b;
    FakeNetwork net;
    QList<QUrl> opened;
    std::unique_ptr<Tidal> tidal;
    Hud()
    {
        Account {"client1234567890", "refresh-1", "access-1", QDateTime::currentSecsSinceEpoch() + 3600, all}.save(file);
        tidal = std::make_unique<Tidal>(b, file, &net);
        tidal->launch = [this](const QUrl &url) { opened << url; return true; };
        b.command("expand");
    }
    QString name(int row) { return b.library.data(b.library.index(row), Qt::UserRole).toString(); }
    QString detail(int row) { return b.library.data(b.library.index(row), Qt::UserRole + 1).toString(); }
    QVariantMap like() { return b.data["like"].toMap(); }
    QString notice() { return b.data["notice"].toString(); }
    void tune(const QString &title, const QString &artist = "Low Tide", const QString &player = "com.squirrel.TIDAL.TIDAL")
    {
        b.put("media", QVariantMap {{"id", player}, {"title", title}, {"artist", artist}, {"length", 200000000LL}, {"playing", true}});
    }
    QString path() { return net.all.isEmpty() ? QString() : net.all.first()->url().path(); }
};
}

class TidalTests : public QObject {
    Q_OBJECT
private slots:
    void playlistsAndSongs()
    {
        Hud hud;
        QCOMPARE(hud.b.data["service"].toString(), "tidal");
        QVERIFY(hud.net.all.isEmpty());
        hud.b.command("browse");
        auto *reply = hud.net.take();
        QCOMPARE(reply->url().toString(), "https://openapi.tidal.com/v2/userCollectionPlaylists/me/relationships/items?include=items");
        QCOMPARE(reply->request().rawHeader("Accept"), "application/vnd.api+json");
        QCOMPARE(reply->request().rawHeader("Authorization"), "Bearer access-1");
        reply->complete({{"data", QJsonArray {ref("11-aa", "playlists"), ref("22-bb", "playlists"), ref("../evil", "playlists")}}, {"links", QJsonObject()},
            {"included", QJsonArray {QJsonObject {{"id", "22-bb"}, {"type", "playlists"}, {"attributes", QJsonObject {{"name", "Second"}}}},
                QJsonObject {{"id", "11-aa"}, {"type", "playlists"}, {"attributes", QJsonObject {{"name", "First"}, {"numberOfItems", 12}}}},
                QJsonObject {{"id", "../evil"}, {"type", "playlists"}, {"attributes", QJsonObject {{"name", "Evil"}}}}}}});
        QCOMPARE(hud.b.library.rowCount(), 3);
        QCOMPARE(hud.name(0), "Liked Songs");
        QCOMPARE(hud.name(1), "First");
        QVERIFY(hud.detail(1).contains("12"));
        hud.b.library.ask("open", 1);
        reply = hud.net.take();
        QCOMPARE(reply->url().path(), "/v2/playlists/11-aa/relationships/items");
        auto first = page({"3", "1", "2"}, "next+/=");
        auto data = first["data"].toArray();
        data << ref("9", "videos");
        first["data"] = data;
        reply->complete(first);
        reply = hud.net.take();
        QCOMPARE(reply->url().path(), "/v2/tracks");
        QCOMPARE(values(reply, "filter[id]"), QStringList({"3", "1", "2"}));
        reply->complete(songs({{"1", "One", "A"}, {"3", "Three", "C", "PT1M", "Live"}})); // The second is gone, the order is another.
        QCOMPARE(hud.b.library.rowCount(), 2);
        QCOMPARE(hud.name(0), "Three (Live)");
        QCOMPARE(hud.detail(1), "A");
        QVERIFY(!hud.b.library.data(hud.b.library.index(0), Qt::UserRole + 2).toBool()); // No queue.
        hud.b.library.ask("more");
        reply = hud.net.take();
        QCOMPARE(values(reply, "page[cursor]").value(0), "next+/=");
        reply->complete(page({"4"}));
        hud.net.take()->complete(songs({{"4", "Four", "D"}}));
        QCOMPARE(hud.b.library.rowCount(), 3);
        QVERIFY(!hud.b.library.more());
        hud.b.library.ask("play", 2);
        hud.b.library.ask("play");
        QCOMPARE(hud.opened, QList<QUrl>({QUrl("tidal://track/4?play=1"), QUrl("tidal://playlist/11-aa?play=1")}));
        hud.tidal->launch = [](const QUrl &) { return false; };
        hud.b.library.ask("play", 0);
        QCOMPARE(hud.b.library.error(), "device");
        hud.b.library.ask("back");
        QCOMPARE(hud.b.library.rowCount(), 3);
        QVERIFY(hud.net.all.isEmpty());
    }

    void search()
    {
        Hud hud;
        hud.b.command("browse");
        hud.net.take()->complete({{"data", QJsonArray()}});
        hud.b.library.ask("search");
        QVERIFY(hud.b.data["typing"].toBool());
        hud.b.library.ask("find", -1, "zo");
        auto *old = hud.net.take();
        hud.b.library.ask("find", -1, QStringLiteral("żółć & q=1"));
        auto *reply = hud.net.take();
        QCOMPARE(values(reply, "filter[query]").value(0), QStringLiteral("żółć & q=1"));
        reply->complete(results({"7"}, "c2"));
        old->complete(results({"6"}));
        QCOMPARE(hud.net.all.size(), 1); // The late answer asks for nothing more.
        hud.net.take()->complete(songs({{"7", "Found", "A"}}));
        QCOMPARE(hud.name(0), "Found");
        hud.b.library.ask("more");
        QCOMPARE(hud.path(), "/v2/searchResults/find me/relationships/tracks");
        hud.net.take()->complete(page({}));
        QVERIFY(!hud.b.library.more());
        hud.b.library.ask("play", 0);
        QCOMPARE(hud.opened, QList<QUrl> {QUrl("tidal://track/7?play=1")});
        hud.b.library.ask("back");
        QVERIFY(!hud.b.data["typing"].toBool());
    }

    void heart()
    {
        Hud hud;
        hud.tune("Skipped");
        hud.tune(QStringLiteral("Night Crossing (Live)"));
        QTRY_COMPARE(hud.net.all.size(), 1);
        auto *reply = hud.net.take();
        QCOMPARE(values(reply, "filter[query]").value(0), "Night Crossing (Live) Low Tide");
        reply->complete(results({"1", "2", "3", "4", "5"}));
        // Another title, artist or length is another song. Two albums may hold the same one.
        hud.net.take()->complete(songs({{"1", "Night Crossing", "Low Tide"}, {"2", "Night Crossing", "Somebody", "PT3M20S", "Live"},
            {"3", "Night Crossing", "Low Tide", "PT5M", "Live"}, {"4", "Night Crossing", "Low Tide", "PT3M21S", "Live"},
            {"5", "Night Crossing - Live", "Low Tide"}}));
        QCOMPARE(hud.path(), "/v2/userCollectionTracks/me/relationships/items");
        QVERIFY(hud.like().isEmpty()); // Not known yet.
        auto linked = page({"90", "91"});
        linked["links"] = QJsonObject {{"next", "/userCollectionTracks/me/relationships/items?page[cursor]=more"}};
        hud.net.take()->complete(linked);
        QCOMPARE(values(hud.net.all.first(), "page[cursor]"), QStringList {"more"});
        QVERIFY(hud.like().isEmpty());
        hud.net.take()->complete(page({"5"}));
        QVERIFY(hud.net.all.isEmpty());
        QCOMPARE(hud.like(), QVariantMap({{"on", true}}));
        hud.b.library.ask("like");
        hud.b.library.ask("like");
        QCOMPARE(hud.net.all.size(), 1);
        reply = hud.net.take();
        QCOMPARE(reply->verb, "DELETE");
        QCOMPARE(reply->json(), QJsonObject({{"data", QJsonArray {ref("5")}}}));
        QCOMPARE(reply->request().header(QNetworkRequest::ContentTypeHeader).toString(), "application/vnd.api+json");
        reply->complete({});
        QCOMPARE(hud.like(), QVariantMap({{"on", false}}));
        hud.b.library.ask("like");
        reply = hud.net.take();
        QCOMPARE(reply->verb, "POST");
        reply->drop();
        QCOMPARE(hud.like(), QVariantMap({{"on", false}, {"error", "save"}}));
        // The next song needs no second look at the whole collection.
        hud.tune("Other");
        QVERIFY(hud.like().isEmpty());
        QTRY_COMPARE(hud.net.all.size(), 1);
        hud.net.take()->complete(results({"90"}));
        hud.net.take()->complete(songs({{"90", "Other", "Low Tide"}}));
        QVERIFY(hud.net.all.isEmpty());
        QCOMPARE(hud.like(), QVariantMap({{"on", true}}));
        hud.tune("Unknown");
        QTRY_COMPARE(hud.net.all.size(), 1);
        hud.net.take()->complete(results({}));
        QVERIFY(hud.net.all.isEmpty() && hud.like().isEmpty());
    }

    void shortcut()
    {
        Hud hud;
        hud.b.command("expand");
        QCOMPARE(hud.b.data["mode"].toString(), "compact");
        hud.b.command("like");
        QCOMPARE(hud.notice(), "nothing");
        hud.tune("One");
        QTest::qWait(450);
        QVERIFY(hud.net.all.isEmpty());
        hud.b.command("like");
        hud.b.command("like");
        QCOMPARE(hud.net.all.size(), 1);
        hud.net.take()->complete(results({"1"}));
        hud.net.take()->complete(songs({{"1", "One", "Low Tide"}}));
        QCOMPARE(hud.net.all.first()->verb, "POST"); // Before reading what is liked.
        hud.net.take()->complete({});
        QCOMPARE(hud.notice(), "liked");
        hud.net.take()->complete(page({"1"}));
        hud.b.command("like");
        hud.net.take()->complete(results({"1"}));
        hud.net.take()->complete(songs({{"1", "One", "Low Tide"}}));
        QCOMPARE(hud.notice(), "already");
        QVERIFY(hud.net.all.isEmpty());
        hud.b.command("like");
        auto *late = hud.net.take();
        hud.tune("Two"); // Not the song that was meant.
        late->complete(results({"1"}));
        QTest::qWait(450);
        QVERIFY(hud.net.all.isEmpty());
        hud.b.command("like");
        hud.net.take()->drop();
        QCOMPARE(hud.notice(), "failed");
    }

    void addsToAPlaylist()
    {
        Hud hud;
        hud.tune("One");
        QTRY_COMPARE(hud.net.all.size(), 1);
        hud.net.take()->complete(results({"1"}));
        hud.net.take()->complete(songs({{"1", "One", "Low Tide"}}));
        hud.net.take()->complete(page({}));
        hud.b.library.ask("pick");
        auto *reply = hud.net.take();
        QCOMPARE(values(reply, "filter[owners.id]").value(0), "me");
        reply->complete({{"data", QJsonArray {QJsonObject {{"id", "mine-1"}, {"type", "playlists"}, {"attributes", QJsonObject {{"name", "Mine"}}}}}}});
        hud.b.library.ask("choose", 0);
        hud.b.library.ask("choose", 0);
        QCOMPARE(hud.net.all.size(), 1);
        reply = hud.net.take();
        QCOMPARE(reply->url().path(), "/v2/playlists/mine-1/relationships/items");
        QCOMPARE(reply->json()["data"].toArray(), QJsonArray {ref("1")});
        reply->complete({});
        QCOMPARE(hud.notice(), "added");
        QVERIFY(!hud.b.data["browse"].toBool());
    }

    void sharesTheCardWithSpotify()
    {
        Hud hud;
        const auto other = hud.dir.filePath("spotify/spotify.json");
        Account {QString(32, 'a'), "r", "a", QDateTime::currentSecsSinceEpoch() + 3600, ""}.save(other);
        Spotify spotify(hud.b, other, &hud.net);
        auto service = [&] { return hud.b.data["service"].toString(); };
        hud.tune("One", "A", "Spotify.exe");
        QCOMPARE(service(), "spotify");
        hud.b.command("browse");
        QCOMPARE(hud.net.all.size(), 1);
        QCOMPARE(hud.net.take()->url().host(), "api.spotify.com");
        hud.tune("One"); // The open list stays.
        QCOMPARE(service(), "spotify");
        hud.b.command("browse");
        QCOMPARE(service(), "tidal");
        for (auto *reply : std::exchange(hud.net.all, {}))
            QVERIFY(reply->url().host() != "api.spotify.com");
        hud.b.command("browse");
        QCOMPARE(hud.net.take()->url().host(), "openapi.tidal.com");
        hud.tune("Film", "A", "Chrome"); // Neither: the last one stays.
        QCOMPARE(service(), "tidal");
    }

    void signsIn()
    {
        QTemporaryDir dir;
        Backend b;
        FakeNetwork net;
        TidalLogin login(b, dir.filePath("tidal.json"), &net);
        SpotifyLogin other(b, dir.filePath("spotify.json"), &net);
        QCOMPARE(b.data["tidal"].toMap()["redirect"].toString(), "http://localhost:8898/callback");
        QDesktopServices::setUrlHandler("https", this, "opened");
        b.library.ask("tidal-connect", -1, "no spaces!");
        QCOMPARE(b.data["tidal"].toMap()["error"].toString(), "client");
        b.library.ask("tidal-connect", -1, "g5wLq3a1BkdLqoca");
        QCOMPARE(b.data["tidal"].toMap()["phase"].toString(), "waiting");
        QVERIFY(b.data["spotify"].toMap()["phase"].toString().isEmpty());
        QCOMPARE(address.host(), "login.tidal.com");
        const QUrlQuery query(address);
        QCOMPARE(query.queryItemValue("redirect_uri", QUrl::FullyDecoded), "http://localhost:8898/callback");
        QCOMPARE(query.queryItemValue("scope", QUrl::FullyDecoded), all);
        QTcpSocket browser;
        browser.connectToHost("127.0.0.1", 8898);
        browser.write("GET /callback?code=abc&state=" + query.queryItemValue("state").toLatin1() + " HTTP/1.1\r\n\r\n");
        QTRY_COMPARE(net.all.size(), 1);
        auto *reply = net.take();
        QCOMPARE(reply->url().toString(), "https://auth.tidal.com/v1/oauth2/token");
        reply->complete({{"access_token", "a"}, {"refresh_token", "r"}, {"expires_in", 86400}, {"scope", all}});
        QVERIFY(b.data["tidal"].toMap()["connected"].toBool() && b.data["tidal"].toMap()["library"].toBool());
        QVERIFY(!b.data["spotify"].toMap()["connected"].toBool());
        QDesktopServices::unsetUrlHandler("https");
    }

public slots:
    void opened(const QUrl &url) { address = url; }

private:
    QUrl address;
};

QTEST_MAIN(TidalTests)
#include "tidal_tests.moc"
