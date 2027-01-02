#pragma once

#include <QDeadlineTimer>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QTcpServer>
#include <QTimer>
#include <functional>

class Backend;
class QNetworkAccessManager;

// Access to one account of a music service through the user's own app there. The
// Client ID outlives a disconnect, because services ask for a new sign-in now and then.
struct Account {
    QString client, refresh, access;
    qint64 expires = 0; // Of the access token, in UTC seconds.
    QString scope = {}; // What the user allowed, separated by spaces.
    bool connected() const { return !client.isEmpty() && !refresh.isEmpty(); }
    bool allows(const QStringList &wanted) const
    {
        const auto allowed = scope.split(' ');
        for (const auto &one : wanted)
            if (!allowed.contains(one))
                return false;
        return true;
    }
    bool take(const QJsonObject &token);
    static Account load(const QString &file);
    bool save(const QString &file) const;
};

// Requests to one service. Renews the access and honors its limits.
class Api final : public QObject {
public:
    using Done = std::function<void(int status, const QJsonObject &body)>;
    Api(const QString &base, const QString &tokens, const QString &file, const QByteArray &type, QNetworkAccessManager *network);
    void send(const QByteArray &verb, const QString &path, const QJsonObject &body, Done done, bool again = false);
    Account account;
    std::function<void()> changed; // The stored sign-in is no longer the one in use.

private:
    void refresh(std::function<void(int status)> then);
    QString base, tokens, file;
    QByteArray type;
    QNetworkAccessManager *network;
    QDeadlineTimer quiet; // Retry-After covers the whole app.
    QList<std::function<void(int)>> waiting; // Requests held back by a token refresh.
};

struct Provider {
    QString key, prefix;  // Name in the state, and what its commands begin with.
    QString authorize, token;
    QString client;       // Pattern of a Client ID.
    QString host;         // Of the redirect address, as entered on the service's page.
    bool anyPort;         // Otherwise the address must match to the letter.
    QStringList scopes;   // Asked for.
    QStringList needed;   // An older sign-in without these is offered to connect again.
};

// Runs in the settings window: signs in through the browser with PKCE, so no
// secret and no password ever reach HUM.
class BrowserLogin : public QObject {
    Q_OBJECT
public:
    static constexpr quint16 port = 8898;
    BrowserLogin(Backend &b, const Provider &provider, const QString &file, QNetworkAccessManager *network = nullptr);

private:
    QString redirect(quint16 at) const { return QString("http://%1:%2/callback").arg(service.host).arg(at); }
    void begin(const QString &client);
    void accept();
    void answer(class QTcpSocket *socket, const QByteArray &line);
    void exchange(const QString &code);
    void finish(const QString &error = {});
    void publish(const QString &phase, const QString &error = {});

    Backend &b;
    Provider service;
    QString file;
    QNetworkAccessManager *network;
    QTcpServer server;
    QTimer patience;
    QString client, state, verifier;
    quint64 attempt = 0;
};
