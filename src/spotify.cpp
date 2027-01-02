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
const QString liked = "*liked"; // Stands for the liked songs, which are no playlist.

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
    if (reply->bytesAvailable() > limit)
        return {};
    const auto json = QJsonDocument::fromJson(reply->readAll());
    return json.isArray() ? QJsonObject {{"items", json.array()}} : json.object();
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
    if (token.contains("scope"))
        scope = token.value("scope").toString();
    return !refresh.isEmpty();
}

SpotifyAccount SpotifyAccount::load(const QString &file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 65536)
        return {};
    const auto json = QJsonDocument::fromJson(f.readAll()).object();
    auto secret = [&](const char *key) { return QString::fromUtf8(sealed(json.value(QLatin1String(key)).toString().toLatin1(), false)); };
    return {json.value("client").toString(), secret("refresh"), secret("access"), json.value("expires").toInteger(), json.value("scope").toString()};
}

bool SpotifyAccount::save(const QString &file) const
{
    auto secret = [](const QString &text) { return QString::fromLatin1(sealed(text.toUtf8(), true)); };
    const QJsonObject json {{"client", client}, {"refresh", secret(refresh)}, {"access", secret(access)}, {"expires", expires}, {"scope", scope}};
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
    settle.setSingleShot(true);
    settle.setInterval(350);
    connect(&settle, &QTimer::timeout, this, &Spotify::lookUp);
    complaint.setSingleShot(true);
    complaint.setInterval(4000);
    connect(&complaint, &QTimer::timeout, this, [this] {
        if (const auto like = b.data.value("like").toMap(); like.contains("error"))
            showLike(like.value("on").toBool());
    });
    reload();
}

void Spotify::reload()
{
    const auto next = SpotifyAccount::load(file);
    if (next.client != account.client || next.refresh != account.refresh) {
        // HUM stores its own renewals at once, so this is another sign-in or none.
        // Nothing of the previous account may stay on the card.
        account = next;
        tune.clear();
        track.clear();
        ++seek;
        saving = false;
        b.put("like", QVariantMap());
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
    follow();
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
        if (index >= rows.size())
            return;
        if (list.page.id == liked)
            return playLiked(qMax(0, index));
        QJsonObject body {{"context_uri", "spotify:playlist:" + list.page.id}};
        if (index >= 0)
            body["offset"] = QJsonObject {{"position", rows.at(index).position}};
        play(body);
    } else if (verb == "like") {
        toggleLike();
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

void Spotify::fetch(std::function<void()> then)
{
    b.library.report(true);
    const auto id = b.library.page.id;
    const int offset = b.library.page.offset;
    if (id == liked && !account.library())
        return fail("login");
    const auto path = (id.isEmpty() ? QString("me/playlists") : id == liked ? QString("me/tracks") : "playlists/" + id + "/items") + QString("?limit=50&offset=%1").arg(offset);
    send("GET", path, {}, [this, id, offset, then, mine = serial](int status, const QJsonObject &body) {
        if (mine != serial)
            return;
        if (status != 200) {
            // Spotify hides the contents of its own playlists, but can still play them.
            const bool hidden = !id.isEmpty() && id != liked && (status == 404 || (status == 403 && !body.isEmpty()));
            fail(hidden ? "hidden" : problem(status, body));
            return;
        }
        static const QRegularExpression safeId("^[A-Za-z0-9]{1,64}$");
        const auto items = body.value("items").toArray();
        QList<Library::Row> rows;
        if (id.isEmpty() && !offset)
            rows << Library::Row {liked, tr("Liked Songs"), {}, 0};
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
        if (then)
            then();
    });
}

// Spotify cannot start the liked songs as a playlist, so it gets the songs themselves:
// the chosen one and those after it.
void Spotify::playLiked(int index)
{
    auto start = [this, index] {
        QJsonArray songs;
        const auto &rows = b.library.page.rows;
        for (int i = index; i < rows.size() && songs.size() < 100; ++i)
            if (!rows.at(i).id.isEmpty())
                songs << "spotify:track:" + rows.at(i).id;
        if (!songs.isEmpty())
            play({{"uris", songs}});
    };
    if (b.library.more() && !b.library.loading() && b.library.rowCount() - index < 50)
        fetch(start);
    else
        start();
}

void Spotify::play(const QJsonObject &body, const QString &device)
{
    b.library.report(b.library.loading());
    const auto path = "me/player/play" + (device.isEmpty() ? QString() : "?device_id=" + QString::fromLatin1(QUrl::toPercentEncoding(device)));
    send("PUT", path, body, [this, body, device, mine = serial](int status, const QJsonObject &reply) {
        if (mine != serial || (status >= 200 && status < 300))
            return;
        if (status != 404 || !device.isEmpty()) {
            fail(status == 404 ? "device" : problem(status, reply));
            return;
        }
        // Nothing is playing anywhere. Wake a Spotify that is open, this computer's first.
        send("GET", "me/player/devices", {}, [this, body, mine](int status, const QJsonObject &reply) {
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
                play(body, chosen);
            else
                fail(status == 200 ? "device" : problem(status, reply));
        });
    });
}

void Spotify::send(const QByteArray &verb, const QString &path, const QJsonObject &body, Done done, bool again)
{
    if (!account.connected())
        return done(401, {});
    if (!quiet.hasExpired())
        return done(429, {});
    if (account.access.isEmpty() || QDateTime::currentSecsSinceEpoch() > account.expires - 60)
        return refresh([this, verb, path, body, done, again](int status) {
            if (status == 200)
                send(verb, path, body, done, again);
            else
                done(status, {});
        });
    auto request = requestFor(QUrl("https://api.spotify.com/v1/" + path));
    request.setRawHeader("Authorization", "Bearer " + account.access.toLatin1());
    const auto sent = body.isEmpty() ? QByteArray() : QJsonDocument(body).toJson(QJsonDocument::Compact);
    if (!sent.isEmpty())
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto *reply = verb == "GET" ? network->get(request)
                                : network->sendCustomRequest(request, verb, sent);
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

void Spotify::refresh(std::function<void(int)> then)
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
        int result = 200;
        if (SpotifyAccount::load(file).refresh != used.refresh)
            return reload();
        if (auto next = used; status == 200 && next.take(body)) {
            account = next;
            if (!account.save(file))
                qWarning("HUM: could not save the Spotify sign-in");
        } else if (body.value("error").toString() == "invalid_grant") {
            SpotifyAccount {used.client, {}, {}, 0}.save(file);
            reload();
            result = 401;
        } else {
            result = status == 429 || !status ? status : status >= 400 && status < 500 ? 403 : 500;
        }
        for (const auto &request : held)
            request(result);
    });
}

// Keeps the heart beside the title true while the card is expanded.
void Spotify::follow()
{
    const auto mode = b.data.value("mode").toString();
    if (!account.connected() || (mode != "pinned" && mode != "hover")) {
        expanded = false;
        return;
    }
    const auto media = b.data.value("media").toMap();
    const auto player = media.value("id").toString() + ' ' + media.value("desktop").toString();
    const auto title = media.value("title").toString();
    // A phone does not say which app plays; lookUp compares the titles then.
    const bool fits = !title.isEmpty() && !media.value("speech").toBool()
        && (player.contains("spotify", Qt::CaseInsensitive) || player.contains("kdeconnect"));
    const auto now = fits ? QStringList {player, title, media.value("artist").toString(), media.value("track").toString()}.join('\n') : QString();
    const bool again = !expanded && (!checked.isValid() || checked.hasExpired(30000)); // Liked elsewhere meanwhile?
    expanded = true;
    if (now == tune && !again)
        return;
    ++seek;
    if (now != tune) {
        tune = now;
        track.clear();
        b.put("like", QVariantMap());
    }
    if (tune.isEmpty())
        settle.stop();
    else
        settle.start();
}

void Spotify::lookUp()
{
    const auto media = b.data.value("media").toMap();
    const auto title = media.value("title").toString();
    checked.start();
    if (!account.library()) {
        if (!tune.section('\n', 0, 0).contains("kdeconnect"))
            showLike(false); // A click explains what is missing.
        return;
    }
    static const QRegularExpression known("^(?:/com/spotify/track/|spotify:track:)([A-Za-z0-9]{1,64})$");
    if (const auto match = known.match(media.value("track").toString()); match.hasMatch())
        return check(match.captured(1));
    send("GET", "me/player/currently-playing", {}, [this, title, mine = seek](int status, const QJsonObject &body) {
        const auto item = body.value("item").toObject();
        static const QRegularExpression safe("^[A-Za-z0-9]{1,64}$");
        const auto id = item.value("id").toString();
        if (mine == seek && status == 200 && item.value("type").toString() == "track" && safe.match(id).hasMatch()
            && item.value("name").toString().compare(title, Qt::CaseInsensitive) == 0)
            check(id);
    });
}

void Spotify::check(const QString &id)
{
    send("GET", "me/library/contains?uris=spotify%3Atrack%3A" + id, {}, [this, id, mine = seek](int status, const QJsonObject &body) {
        const auto answer = body.value("items").toArray();
        if (mine != seek || status != 200 || answer.isEmpty())
            return; // No heart is better than a wrong one.
        track = id;
        showLike(answer.first().toBool());
    });
}

void Spotify::showLike(bool on, const QString &error)
{
    QVariantMap like {{"on", on}};
    if (!error.isEmpty()) {
        like["error"] = error;
        complaint.start();
    }
    b.put("like", like);
}

void Spotify::toggleLike()
{
    const auto like = b.data.value("like").toMap();
    if (saving || !like.contains("on"))
        return;
    if (!account.library())
        return showLike(false, "scope");
    if (track.isEmpty())
        return;
    const bool on = !like.value("on").toBool();
    saving = true;
    ++seek; // An older answer would undo this.
    showLike(on);
    send(on ? "PUT" : "DELETE", "me/library?uris=spotify%3Atrack%3A" + track, {}, [this, on, id = track](int status, const QJsonObject &) {
        saving = false;
        if (id == track && (status < 200 || status >= 300))
            showLike(!on, status == 401 || status == 403 ? "scope" : "save");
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
    b.put("spotify", QVariantMap {{"connected", account.connected()}, {"library", account.library()}, {"client", client.isEmpty() ? account.client : client},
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
        {"scope", "playlist-read-private%20playlist-read-collaborative%20user-read-playback-state%20user-modify-playback-state%20user-library-read%20user-library-modify"},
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
