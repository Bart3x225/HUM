#pragma once

#include "account.h"
#include "library.h"
#include <QElapsedTimer>
#include <QFileSystemWatcher>

using SpotifyAccount = Account;

// Runs in the HUD: lists playlists, starts songs and likes the one that plays. It
// asks Spotify for nothing until the card is expanded.
class Spotify final : public QObject {
    Q_OBJECT
public:
    Spotify(Backend &b, const QString &file, QNetworkAccessManager *network = nullptr);

private:
    void reload();
    void sync();
    void handle(const QString &verb, int index, const QString &text = {});
    void pick();
    void choose(const Library::Row &list);
    void enqueue(const QString &uri);
    void fetch(std::function<void()> then = {});
    void playLiked(int index);
    void play(const QJsonObject &body, const QString &device = {});
    void follow();
    void lookUp();
    void check(const QString &id);
    void toggleLike();
    void likeNow();
    void tell(const QString &notice);
    void showLike(bool on, const QString &error = {});
    void fail(const QString &code);
    QString problem(int status, const QJsonObject &body) const;

    Backend &b;
    QString file;
    Api api;
    Account &account;
    QFileSystemWatcher watch;
    Library::Page home; // The playlists, kept while one of them is open.
    QElapsedTimer age;
    quint64 serial = 0; // Replies for a list that is no longer shown are dropped.
    bool open = false;
    bool active = true; // False while the card belongs to another service.

    QString me, term, picked; // The account's id, the search, and the song to add to a playlist.
    QString tune, track; // What plays, and its Spotify id once that is known.
    QTimer settle, complaint, notice; // Skipping through songs must not cost a request each.
    QElapsedTimer checked;
    quint64 seek = 0;
    bool expanded = false, saving = false;
    bool passing = false; // The search pinned a card that was only open under the pointer.
    bool wish = false; // The shortcut waits for the song to be recognized.
};

class SpotifyLogin final : public BrowserLogin {
public:
    static Provider provider();
    SpotifyLogin(Backend &b, const QString &file, QNetworkAccessManager *network = nullptr) : BrowserLogin(b, provider(), file, network) { }
};
