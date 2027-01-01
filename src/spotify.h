#pragma once

#include "library.h"
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QJsonObject>
#include <QTcpServer>
#include <QTimer>
#include <functional>

class Backend;
class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

// Access to one Spotify account through the user's own Spotify app. The Client ID
// outlives a disconnect, because Spotify asks for a new sign-in every six months.
struct SpotifyAccount {
    QString client, refresh, access;
    qint64 expires = 0; // Of the access token, in UTC seconds.
    bool connected() const { return !client.isEmpty() && !refresh.isEmpty(); }
    bool take(const QJsonObject &token);
    static SpotifyAccount load(const QString &file);
    bool save(const QString &file) const;
};

// Runs in the HUD: lists playlists and starts songs. It asks Spotify for nothing
// until the list is opened.
class Spotify final : public QObject {
    Q_OBJECT
public:
    Spotify(Backend &b, const QString &file, QNetworkAccessManager *network = nullptr);

private:
    using Done = std::function<void(int status, const QJsonObject &body)>;
    void reload();
    void sync();
    void handle(const QString &verb, int index);
    void fetch();
    void play(int position, const QString &device = {});
    void send(const QByteArray &verb, const QString &path, const QJsonObject &body, Done done, bool again = false);
    void refresh(std::function<void()> then);
    void fail(const QString &code);
    QString problem(int status, const QJsonObject &body) const;

    Backend &b;
    QString file;
    QNetworkAccessManager *network;
    QFileSystemWatcher watch;
    SpotifyAccount account;
    Library::Page home; // The playlists, kept while one of them is open.
    QElapsedTimer age;
    QDeadlineTimer quiet; // Spotify's Retry-After covers the whole app.
    QList<std::function<void()>> waiting; // Requests held back by a token refresh.
    quint64 serial = 0; // Replies for a list that is no longer shown are dropped.
    bool open = false;
};

// Runs in the settings window: signs in through the browser with PKCE, so no
// secret and no password ever reach HUM.
class SpotifyLogin final : public QObject {
    Q_OBJECT
public:
    static constexpr quint16 port = 8898;
    static QString redirect(quint16 port = SpotifyLogin::port) { return QString("http://127.0.0.1:%1/callback").arg(port); }
    SpotifyLogin(Backend &b, const QString &file, QNetworkAccessManager *network = nullptr);

private:
    void begin(const QString &client);
    void accept();
    void answer(class QTcpSocket *socket, const QByteArray &line);
    void exchange(const QString &code);
    void finish(const QString &error = {});
    void publish(const QString &phase, const QString &error = {});

    Backend &b;
    QString file;
    QNetworkAccessManager *network;
    QTcpServer server;
    QTimer patience;
    QString client, state, verifier;
    quint64 attempt = 0;
};
