#pragma once

#include "account.h"
#include "library.h"
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QHash>
#include <QSet>
#include <QUrl>

// Runs in the HUD for Tidal what Spotify does for Spotify, as far as Tidal allows.
// Its API has no remote control, so songs start through tidal:// links in its app and
// there is no queue. Nothing is asked until the card is expanded.
class Tidal final : public QObject {
    Q_OBJECT
public:
    Tidal(Backend &b, const QString &file, QNetworkAccessManager *network = nullptr);
    std::function<bool(const QUrl &)> launch; // Opens a link in the Tidal app.

private:
    struct Song { QString title, version; QStringList artists; int seconds = 0; };
    using Songs = QHash<QString, Song>;
    void reload();
    void reset();
    void sync();
    void handle(const QString &verb, int index, const QString &text = {});
    void fetch();
    void describe(const QStringList &ids, std::function<void(int status, const Songs &songs)> done);
    void play(const QString &kind, const QString &id);
    void pick();
    void choose(const Library::Row &list);
    void follow();
    void lookUp();
    void readLikes();
    void judge();
    void toggleLike();
    void likeNow();
    void save(bool on);
    void tell(const QString &notice);
    void showLike(bool on, const QString &error = {});
    void fail(int status);

    Backend &b;
    QString file;
    Api api;
    Account &account;
    QFileSystemWatcher watch;
    Library::Page home; // The playlists, kept while one of them is open.
    QElapsedTimer age;
    quint64 serial = 0; // Replies for a list that is no longer shown are dropped.
    bool open = false, active = false;

    QString term, results, picked; // The search, its id, and the song to add to a playlist.
    QString tune, track;  // What plays, and its Tidal id once that is known.
    QStringList matches;  // Ids that could be this song: it may be on several albums.
    // Tidal cannot say whether one song is liked, so all ids are read once.
    QSet<QString> likes, reading;
    QString cursor;
    QElapsedTimer likesAge;
    int pages = 0;
    bool likesKnown = false, likesBusy = false;
    quint64 generation = 0;
    QTimer settle, complaint, notice;
    quint64 seek = 0;
    bool saving = false, passing = false;
    bool wish = false; // The shortcut waits for the song to be recognized.
};

class TidalLogin final : public BrowserLogin {
public:
    static Provider provider();
    TidalLogin(Backend &b, const QString &file, QNetworkAccessManager *network = nullptr) : BrowserLogin(b, provider(), file, network) { }
};
