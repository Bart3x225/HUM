#include "spotify.h"
#include "backend.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSysInfo>
#include <QTcpSocket>
#include <QUrlQuery>
#ifdef Q_OS_WIN
#include <windows.h>
#include <wincrypt.h>
#endif

namespace {
constexpr qint64 limit = 8 * 1024 * 1024;
const QString accounts = "https://accounts.spotify.com/";

// Linux keeps the tokens in a file only its owner can read. Windows also ties
// them to the signed-in user, since the portable folder may sit anywhere.
QByteArray sealed(const QByteArray &plain, bool seal)
{
#ifdef Q_OS_WIN
    if (plain.isEmpty())
        return {};
    auto raw = seal ? plain : QByteArray::fromBase64(plain);
    DATA_BLOB in {DWORD(raw.size()), reinterpret_cast<BYTE *>(raw.data())}, out {};
    const bool ok = seal ? CryptProtectData(&in, L"HUM", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)
                         : CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
    if (!ok)
        return {};
    const QByteArray result(reinterpret_cast<char *>(out.pbData), out.cbData);
    LocalFree(out.pbData);
    return seal ? result.toBase64() : result;
#else
    Q_UNUSED(seal)
    return plain;
#endif
}

QNetworkRequest requestFor(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "HUM/" HUM_VERSION " (https://github.com/Bart3x225/HUM)");
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(12000);
    // A redirect could carry the token to another host.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    return request;
}

QNetworkReply *postToken(QNetworkAccessManager *network, const QList<QPair<QByteArray, QString>> &fields)
{
    QByteArray body;
    for (const auto &[key, value] : fields)
        body += (body.isEmpty() ? "" : "&") + key + '=' + QUrl::toPercentEncoding(value);
    auto request = requestFor(QUrl(accounts + "api/token"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    return network->post(request, body);
}

int statusOf(QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

QJsonObject bodyOf(QNetworkReply *reply)
{
    return reply->bytesAvailable() > limit ? QJsonObject() : QJsonDocument::fromJson(reply->readAll()).object();
}

QString randomText(int bytes)
{
    QByteArray data(bytes, Qt::Uninitialized);
    for (auto &c : data)
        c = char(QRandomGenerator::system()->bounded(256));
    return QString::fromLatin1(data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}
}

bool SpotifyAccount::take(const QJsonObject &token)
{
    const auto next = token.value("access_token").toString();
    if (next.isEmpty())
        return false;
    access = next;
    expires = QDateTime::currentSecsSinceEpoch() + token.value("expires_in").toInt(3600);
    // Spotify does not always send a new refresh token; the old one then stays valid.
    if (const auto renewed = token.value("refresh_token").toString(); !renewed.isEmpty())
        refresh = renewed;
    return !refresh.isEmpty();
}

SpotifyAccount SpotifyAccount::load(const QString &file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 65536)
        return {};
    const auto json = QJsonDocument::fromJson(f.readAll()).object();
    auto secret = [&](const char *key) { return QString::fromUtf8(sealed(json.value(QLatin1String(key)).toString().toLatin1(), false)); };
    return {json.value("client").toString(), secret("refresh"), secret("access"), json.value("expires").toInteger()};
}

bool SpotifyAccount::save(const QString &file) const
{
    auto secret = [](const QString &text) { return QString::fromLatin1(sealed(text.toUtf8(), true)); };
    const QJsonObject json {{"client", client}, {"refresh", secret(refresh)}, {"access", secret(access)}, {"expires", expires}};
    if (!refresh.isEmpty() && json.value("refresh").toString().isEmpty())
        return false;
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    f.setDirectWriteFallback(false);
    const auto bytes = QJsonDocument(json).toJson();
    return f.open(QIODevice::WriteOnly) && f.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
        && f.write(bytes) == bytes.size() && f.commit();
}

Spotify::Spotify(Backend &owner, const QString &path, QNetworkAccessManager *manager)
    : b(owner), file(path), network(manager ? manager : new QNetworkAccessManager(this))
{
    const auto folder = QFileInfo(file).absolutePath();
    QDir().mkpath(folder);
    watch.addPath(folder); // The settings window signs in and out.
    connect(&watch, &QFileSystemWatcher::directoryChanged, this, &Spotify::reload);
    connect(&b.library, &Library::asked, this, &Spotify::handle);
    connect(&b, &Backend::changed, this, &Spotify::sync);
    reload();
}

void Spotify::reload()
{
    const auto next = SpotifyAccount::load(file);
    if (next.client != account.client || next.refresh != account.refresh) {
        // HUM stores its own renewals at once, so this is another sign-in or none.
        // Nothing of the previous account may stay on the card.
        account = next;
        ++serial;
        home = {};
        age.invalidate();
        b.library.show({});
        b.library.report(false, account.connected() ? "" : "login");
        if (open && account.connected())
            handle("home", -1);
    }
    b.put("spotify", QVariantMap {{"connected", account.connected()}});
}

void Spotify::sync()
{
    const bool now = b.data.value("browse").toBool();
    if (now == open)
        return;
    open = now;
    if (open && !b.library.inside() && (!age.isValid() || age.hasExpired(5 * 60 * 1000)))
        handle("home", -1);
}

void Spotify::handle(const QString &verb, int index)
{
    auto &list = b.library;
    const auto &rows = list.page.rows;
    if (verb == "home") {
        ++serial;
        list.show({});
        fetch();
    } else if (verb == "open" && !list.inside() && index >= 0 && index < rows.size()) {
        ++serial;
        home = list.page;
        const auto chosen = rows.at(index);
        list.show({chosen.id, chosen.name, {}, 0, false});
        fetch();
    } else if (verb == "back" && list.inside()) {
        ++serial;
        list.show(home);
        list.report(false);
    } else if (verb == "more" && list.more() && !list.loading()) {
        fetch();
    } else if (verb == "retry") {
        fetch();
    } else if (verb == "play" && list.inside()) {
        if (index < 0)
            play(-1);
        else if (index < rows.size())
            play(rows.at(index).position);
    }
}

void Spotify::fail(const QString &code)
{
    b.library.report(false, code);
}

QString Spotify::problem(int status, const QJsonObject &body) const
{
    const auto error = body.value("error").toObject();
    if (status == 429)
        return "limit";
    if (status == 401)
        return "login";
    if (status == 403)
        return error.value("reason").toString() == "PREMIUM_REQUIRED" ? "premium" : "refused";
    return status ? "service" : "network";
}

void Spotify::fetch()
{
    b.library.report(true);
    const auto id = b.library.page.id;
    const int offset = b.library.page.offset;
    const auto path = (id.isEmpty() ? QString("me/playlists") : "playlists/" + id + "/items") + QString("?limit=50&offset=%1").arg(offset);
    send("GET", path, {}, [this, id, offset, mine = serial](int status, const QJsonObject &body) {
        if (mine != serial)
            return;
        if (status != 200) {
            // Spotify hides the contents of its own playlists, but can still play them.
            fail(!id.isEmpty() && (status == 404 || status == 403) ? "hidden" : problem(status, body));
            return;
        }
        static const QRegularExpression safeId("^[A-Za-z0-9]{1,64}$");
        const auto items = body.value("items").toArray();
        QList<Library::Row> rows;
        for (int i = 0; i < items.size(); ++i) {
            const auto entry = items.at(i).toObject();
            if (id.isEmpty()) {
                const auto key = entry.value("id").toString();
                if (safeId.match(key).hasMatch())
                    rows << Library::Row {key, entry.value("name").toString(),
                        entry.value("owner").toObject().value("display_name").toString(), offset + i};
                continue;
            }
            auto song = entry.value("item").toObject();
            if (song.isEmpty())
                song = entry.value("track").toObject();
            const auto name = song.value("name").toString();
            if (name.isEmpty())
                continue; // No longer on Spotify.
            QStringList artists;
            for (const auto artist : song.value("artists").toArray())
                artists << artist.toObject().value("name").toString();
            artists.removeAll(QString());
            if (artists.isEmpty())
                artists << song.value("show").toObject().value("name").toString();
            rows << Library::Row {song.value("id").toString(), name, artists.join(", "), offset + i};
        }
        b.library.append(rows, offset + int(items.size()), !items.isEmpty() && body.value("next").isString());
        b.library.report(false);
        if (id.isEmpty())
            age.start();
    });
}

void Spotify::play(int position, const QString &device)
{
    const auto id = b.library.page.id;
    QJsonObject body {{"context_uri", "spotify:playlist:" + id}};
    if (position >= 0)
        body["offset"] = QJsonObject {{"position", position}};
    b.library.report(b.library.loading());
    const auto path = "me/player/play" + (device.isEmpty() ? QString() : "?device_id=" + QString::fromLatin1(QUrl::toPercentEncoding(device)));
    send("PUT", path, body, [this, position, device, mine = serial](int status, const QJsonObject &reply) {
        if (mine != serial || (status >= 200 && status < 300))
            return;
        if (status != 404 || !device.isEmpty()) {
            fail(status == 404 ? "device" : problem(status, reply));
            return;
        }
        // Nothing is playing anywhere. Wake a Spotify that is open, this computer's first.
        send("GET", "me/player/devices", {}, [this, position, mine](int status, const QJsonObject &reply) {
            if (mine != serial)
                return;
            QString chosen;
            int best = 0;
            for (const auto value : reply.value("devices").toArray()) {
                const auto d = value.toObject();
                if (d.value("is_restricted").toBool() || d.value("id").toString().isEmpty())
                    continue;
                const int score = d.value("name").toString().compare(QSysInfo::machineHostName(), Qt::CaseInsensitive) == 0 ? 3
                    : d.value("type").toString().compare("computer", Qt::CaseInsensitive) == 0 ? 2 : 1;
                if (score > best) {
                    best = score;
                    chosen = d.value("id").toString();
                }
            }
            if (!chosen.isEmpty())
                play(position, chosen);
            else
                fail(status == 200 ? "device" : problem(status, reply));
        });
    });
}

void Spotify::send(const QByteArray &verb, const QString &path, const QJsonObject &body, Done done, bool again)
{
    if (!account.connected())
        return fail("login");
    if (!quiet.hasExpired())
        return fail("limit");
    if (account.access.isEmpty() || QDateTime::currentSecsSinceEpoch() > account.expires - 60)
        return refresh([this, verb, path, body, done, again] { send(verb, path, body, done, again); });
    auto request = requestFor(QUrl("https://api.spotify.com/v1/" + path));
    request.setRawHeader("Authorization", "Bearer " + account.access.toLatin1());
    if (verb != "GET")
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto *reply = verb == "GET" ? network->get(request)
                                : network->sendCustomRequest(request, verb, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, verb, path, body, done, again] {
        reply->deleteLater();
        const int status = statusOf(reply);
        if (status == 401 && !again) {
            account.access.clear();
            send(verb, path, body, done, true);
            return;
        }
        if (status == 429) // Never retried automatically: that would only use up more of the quota.
            quiet.setRemainingTime(1000LL * qBound(1, reply->rawHeader("Retry-After").toInt(), 24 * 3600));
        // A dropped connection can still carry the status of its headers.
        const bool cut = reply->error() != QNetworkReply::NoError && status < 300;
        done(cut ? 0 : status, bodyOf(reply));
    });
}

void Spotify::refresh(std::function<void()> then)
{
    waiting << then;
    if (waiting.size() > 1)
        return; // Spotify retires a refresh token once it is used, so ask only once.
    const auto used = account;
    auto *reply = postToken(network, {{"grant_type", "refresh_token"}, {"refresh_token", used.refresh}, {"client_id", used.client}});
    connect(reply, &QNetworkReply::finished, this, [this, reply, used] {
        reply->deleteLater();
        const auto held = std::exchange(waiting, {});
        const int status = statusOf(reply);
        const auto body = bodyOf(reply);
        // The settings window may have signed out or in again in the meantime.
        if (SpotifyAccount::load(file).refresh != used.refresh)
            return reload();
        if (auto next = used; status == 200 && next.take(body)) {
            account = next;
            if (!account.save(file))
                qWarning("HUM: could not save the Spotify sign-in");
        } else if (body.value("error").toString() == "invalid_grant") {
            SpotifyAccount {used.client, {}, {}, 0}.save(file);
            reload();
            return fail("login");
        } else {
            return fail(status == 429 ? "limit" : status >= 400 && status < 500 ? "refused" : status ? "service" : "network");
        }
        for (const auto &request : held)
            request();
    });
}

SpotifyLogin::SpotifyLogin(Backend &owner, const QString &path, QNetworkAccessManager *manager)
    : b(owner), file(path), network(manager ? manager : new QNetworkAccessManager(this))
{
    patience.setSingleShot(true);
    patience.setInterval(5 * 60 * 1000);
    connect(&patience, &QTimer::timeout, this, [this] { finish("timeout"); });
    connect(&server, &QTcpServer::newConnection, this, &SpotifyLogin::accept);
    connect(&b.library, &Library::asked, this, [this](const QString &verb, int, const QString &text) {
        if (verb == "connect") {
            begin(text.trimmed());
        } else if (verb == "cancel") {
            finish();
        } else if (verb == "disconnect") {
            SpotifyAccount {SpotifyAccount::load(file).client, {}, {}, 0}.save(file);
            finish();
        }
    });
    finish();
}

void SpotifyLogin::publish(const QString &phase, const QString &error)
{
    const auto account = SpotifyAccount::load(file);
    b.put("spotify", QVariantMap {{"connected", account.connected()}, {"client", client.isEmpty() ? account.client : client},
        {"phase", phase}, {"error", error}, {"redirect", redirect()}});
}

void SpotifyLogin::finish(const QString &error)
{
    ++attempt;
    patience.stop();
    server.close();
    state.clear();
    verifier.clear();
    publish({}, error);
}

void SpotifyLogin::begin(const QString &id)
{
    finish();
    client = id;
    static const QRegularExpression valid("^[0-9a-fA-F]{32}$");
    if (!valid.match(client).hasMatch())
        return publish({}, "client");
    // Any port will do for Spotify as long as the path matches.
    if (!server.listen(QHostAddress::LocalHost, port) && !server.listen(QHostAddress::LocalHost))
        return publish({}, "port");
    verifier = randomText(48);
    state = randomText(24);
    const auto challenge = QCryptographicHash::hash(verifier.toLatin1(), QCryptographicHash::Sha256)
                               .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    QUrlQuery query {{"client_id", client}, {"response_type", "code"},
        {"redirect_uri", QString::fromLatin1(QUrl::toPercentEncoding(redirect(server.serverPort())))}, {"state", state},
        {"scope", "playlist-read-private%20playlist-read-collaborative%20user-read-playback-state%20user-modify-playback-state"},
        {"code_challenge_method", "S256"}, {"code_challenge", QString::fromLatin1(challenge)}};
    QUrl url(accounts + "authorize");
    url.setQuery(query);
    patience.start();
    publish("waiting");
    if (!QDesktopServices::openUrl(url))
        finish("browser");
}

void SpotifyLogin::accept()
{
    while (auto *socket = server.nextPendingConnection()) {
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(10000, socket, &QTcpSocket::abort);
        auto read = [this, socket] {
            if (socket->property("answered").toBool())
                return;
            if (!socket->canReadLine()) {
                if (socket->bytesAvailable() > 8192)
                    socket->abort();
                return;
            }
            socket->setProperty("answered", true);
            answer(socket, socket->readLine(8192));
        };
        connect(socket, &QTcpSocket::readyRead, this, read);
        read();
    }
}

void SpotifyLogin::answer(QTcpSocket *socket, const QByteArray &line)
{
    auto respond = [socket](const QByteArray &status, const QString &text) {
        const auto page = QString("<!DOCTYPE html><meta charset=utf-8><title>HUM</title><body style=\"font:20px sans-serif;"
                                  "background:#111;color:#eee;display:grid;place-items:center;height:90vh\">%1").arg(text.toHtmlEscaped()).toUtf8();
        socket->write("HTTP/1.1 " + status + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: "
                      + QByteArray::number(page.size()) + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + page);
        socket->disconnectFromHost();
    };
    const auto parts = line.split(' ');
    const QUrl url(QString::fromLatin1(parts.value(1)), QUrl::StrictMode);
    const QUrlQuery query(url);
    if (parts.value(0) != "GET" || url.path() != "/callback")
        return respond("404 Not Found", "HUM");
    // Another page in the browser could call this address; only Spotify knows the state.
    if (state.isEmpty() || query.queryItemValue("state") != state)
        return respond("400 Bad Request", "HUM");
    const auto code = query.queryItemValue("code", QUrl::FullyDecoded);
    if (code.isEmpty()) {
        respond("200 OK", tr("HUM was not connected. You can close this tab."));
        finish("denied");
        return;
    }
    respond("200 OK", tr("Done. You can close this tab and go back to HUM."));
    exchange(code);
}

void SpotifyLogin::exchange(const QString &code)
{
    state.clear(); // A code works once.
    auto *reply = postToken(network, {{"grant_type", "authorization_code"}, {"code", code},
        {"redirect_uri", redirect(server.serverPort())}, {"client_id", client}, {"code_verifier", verifier}});
    connect(reply, &QNetworkReply::finished, this, [this, reply, mine = attempt] {
        reply->deleteLater();
        if (mine != attempt)
            return;
        SpotifyAccount account;
        account.client = client;
        const int status = statusOf(reply);
        if (status != 200 || !account.take(bodyOf(reply)))
            finish(status ? "refused" : "network");
        else
            finish(account.save(file) ? QString() : "save");
    });
}
