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
        payload = QJsonDocument(body).toJson();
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
    explicit Hud(qint64 validFor = 3600)
    {
        SpotifyAccount {QString(32, 'a'), "refresh-1", "access-1", QDateTime::currentSecsSinceEpoch() + validFor}.save(file);
        spotify = std::make_unique<Spotify>(b, file, &net);
        b.command("expand");
    }
    QString name(int row) { return b.library.data(b.library.index(row), Qt::UserRole).toString(); }
    QString detail(int row) { return b.library.data(b.library.index(row), Qt::UserRole + 1).toString(); }
    void openFirst()
    {
        b.command("browse");
        net.take()->complete(list("p", 0, 2, false));
        b.library.ask("open", 0);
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
        QCOMPARE(hud.b.library.rowCount(), 50);
        QCOMPARE(hud.name(3), "List 3");
        QCOMPARE(hud.detail(3), "Bart");
        hud.b.library.ask("more");
        hud.b.library.ask("more");
        QCOMPARE(hud.net.all.size(), 1);
        reply = hud.net.take();
        QVERIFY(reply->url().query().contains("offset=50"));
        reply->complete(list("p", 50, 3, false));
        QCOMPARE(hud.b.library.rowCount(), 53);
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
        QCOMPARE(hud.b.library.rowCount(), 53);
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
        QCOMPARE(hud.b.library.rowCount(), 2);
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
        hud.b.library.ask("open", 1);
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
        QVERIFY(query.queryItemValue("scope", QUrl::FullyDecoded).split(' ').contains("user-modify-playback-state"));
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
        reply->complete({{"access_token", "a"}, {"refresh_token", "r"}, {"expires_in", 3600}});
        QVERIFY(status("connected").toBool());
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
