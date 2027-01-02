#include "account.h"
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

QNetworkReply *postToken(QNetworkAccessManager *network, const QString &url, const QList<QPair<QByteArray, QString>> &fields)
{
    QByteArray body;
    for (const auto &[key, value] : fields)
        body += (body.isEmpty() ? "" : "&") + key + '=' + QUrl::toPercentEncoding(value);
    auto request = requestFor(QUrl(url));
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

bool Account::take(const QJsonObject &token)
{
    const auto next = token.value("access_token").toString();
    if (next.isEmpty())
        return false;
    access = next;
    expires = QDateTime::currentSecsSinceEpoch() + token.value("expires_in").toInt(3600);
    // A service does not always send a new refresh token; the old one then stays valid.
    if (const auto renewed = token.value("refresh_token").toString(); !renewed.isEmpty())
        refresh = renewed;
    if (token.contains("scope"))
        scope = token.value("scope").toString();
    return !refresh.isEmpty();
}

Account Account::load(const QString &file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 65536)
        return {};
    const auto json = QJsonDocument::fromJson(f.readAll()).object();
    auto secret = [&](const char *key) { return QString::fromUtf8(sealed(json.value(QLatin1String(key)).toString().toLatin1(), false)); };
    return {json.value("client").toString(), secret("refresh"), secret("access"), json.value("expires").toInteger(), json.value("scope").toString()};
}

bool Account::save(const QString &file) const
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

Api::Api(const QString &address, const QString &tokenAddress, const QString &path, const QByteArray &contentType, QNetworkAccessManager *manager)
    : base(address), tokens(tokenAddress), file(path), type(contentType), network(manager ? manager : new QNetworkAccessManager(this))
{
}

void Api::send(const QByteArray &verb, const QString &path, const QJsonObject &body, Done done, bool again)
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
    auto request = requestFor(QUrl(base + path));
    request.setRawHeader("Authorization", "Bearer " + account.access.toLatin1());
    request.setRawHeader("Accept", type);
    const auto sent = body.isEmpty() ? QByteArray() : QJsonDocument(body).toJson(QJsonDocument::Compact);
    if (!sent.isEmpty())
        request.setHeader(QNetworkRequest::ContentTypeHeader, type);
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

void Api::refresh(std::function<void(int)> then)
{
    waiting << then;
    if (waiting.size() > 1)
        return; // A refresh token may work only once.
    const auto used = account;
    auto *reply = postToken(network, tokens, {{"grant_type", "refresh_token"}, {"refresh_token", used.refresh}, {"client_id", used.client}});
    connect(reply, &QNetworkReply::finished, this, [this, reply, used] {
        reply->deleteLater();
        const auto held = std::exchange(waiting, {});
        const int status = statusOf(reply);
        const auto body = bodyOf(reply);
        // The settings window may have signed out or in again in the meantime.
        int result = 200;
        if (Account::load(file).refresh != used.refresh)
            return changed();
        if (auto next = used; status == 200 && next.take(body)) {
            account = next;
            if (!account.save(file))
                qWarning("HUM: could not save the sign-in");
        } else if (body.value("error").toString() == "invalid_grant") {
            Account {used.client, {}, {}, 0}.save(file);
            changed();
            result = 401;
        } else {
            result = status == 429 || !status ? status : status >= 400 && status < 500 ? 403 : 500;
        }
        for (const auto &request : held)
            request(result);
    });
}

BrowserLogin::BrowserLogin(Backend &owner, const Provider &provider, const QString &path, QNetworkAccessManager *manager)
    : b(owner), service(provider), file(path), network(manager ? manager : new QNetworkAccessManager(this))
{
    patience.setSingleShot(true);
    patience.setInterval(5 * 60 * 1000);
    connect(&patience, &QTimer::timeout, this, [this] { finish("timeout"); });
    connect(&server, &QTcpServer::newConnection, this, &BrowserLogin::accept);
    connect(&b.library, &Library::asked, this, [this](const QString &verb, int, const QString &text) {
        if (verb == service.prefix + "connect") {
            begin(text.trimmed());
        } else if (verb == service.prefix + "cancel") {
            finish();
        } else if (verb == service.prefix + "disconnect") {
            Account {Account::load(file).client, {}, {}, 0}.save(file);
            finish();
        }
    });
    finish();
}

void BrowserLogin::publish(const QString &phase, const QString &error)
{
    const auto account = Account::load(file);
    b.put(service.key, QVariantMap {{"connected", account.connected()}, {"library", account.connected() && account.allows(service.needed)}, {"client", client.isEmpty() ? account.client : client},
        {"phase", phase}, {"error", error}, {"redirect", redirect(port)}});
}

void BrowserLogin::finish(const QString &error)
{
    ++attempt;
    patience.stop();
    server.close();
    state.clear();
    verifier.clear();
    publish({}, error);
}

void BrowserLogin::begin(const QString &id)
{
    finish();
    client = id;
    if (!QRegularExpression(service.client).match(client).hasMatch())
        return publish({}, "client");
    if (!server.listen(QHostAddress::LocalHost, port) && !(service.anyPort && server.listen(QHostAddress::LocalHost)))
        return publish({}, "port");
    verifier = randomText(48);
    state = randomText(24);
    const auto challenge = QCryptographicHash::hash(verifier.toLatin1(), QCryptographicHash::Sha256)
                               .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    QUrlQuery query {{"client_id", client}, {"response_type", "code"},
        {"redirect_uri", QString::fromLatin1(QUrl::toPercentEncoding(redirect(server.serverPort())))}, {"state", state},
        {"scope", service.scopes.join("%20")},
        {"code_challenge_method", "S256"}, {"code_challenge", QString::fromLatin1(challenge)}};
    QUrl url(service.authorize);
    url.setQuery(query);
    patience.start();
    publish("waiting");
    if (!QDesktopServices::openUrl(url))
        finish("browser");
}

void BrowserLogin::accept()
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

void BrowserLogin::answer(QTcpSocket *socket, const QByteArray &line)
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
    // Another page in the browser could call this address; only the service knows the state.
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

void BrowserLogin::exchange(const QString &code)
{
    state.clear(); // A code works once.
    auto *reply = postToken(network, service.token, {{"grant_type", "authorization_code"}, {"code", code},
        {"redirect_uri", redirect(server.serverPort())}, {"client_id", client}, {"code_verifier", verifier}});
    connect(reply, &QNetworkReply::finished, this, [this, reply, mine = attempt] {
        reply->deleteLater();
        if (mine != attempt)
            return;
        Account account;
        account.client = client;
        const int status = statusOf(reply);
        if (status != 200 || !account.take(bodyOf(reply)))
            finish(status ? "refused" : "network");
        else
            finish(account.save(file) ? QString() : "save");
    });
}
