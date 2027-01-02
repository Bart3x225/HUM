#include "tidal.h"
#include "backend.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QUrlQuery>
#ifdef Q_OS_WIN
#include "windows/apps.h"
#include <memory>
#include <windows.h>
#endif

namespace {
const QString liked = "*liked", found = "*search", pickable = "*pick";
constexpr int likesLimit = 250; // Pages, so a huge collection does not use up the quota.

bool safe(const QString &id)
{
    static const QRegularExpression pattern("^[A-Za-z0-9-]{1,64}$");
    return pattern.match(id).hasMatch();
}

QString cursorOf(const QJsonObject &links)
{
    const auto next = links.value("meta").toObject().value("nextCursor").toString();
    if (!next.isEmpty())
        return next;
    for (const auto &[key, value] : QUrlQuery(QUrl(links.value("next").toString())).queryItems(QUrl::FullyDecoded))
        if (key == "page[cursor]")
            return value;
    return {};
}

QString withCursor(const QString &path, const QString &cursor)
{
    return cursor.isEmpty() ? path
        : path + (path.contains('?') ? '&' : '?') + "page%5Bcursor%5D=" + QString::fromLatin1(QUrl::toPercentEncoding(cursor));
}

QStringList idsOf(const QJsonArray &data)
{
    QStringList ids;
    for (const auto value : data) {
        const auto item = value.toObject();
        if (const auto id = item.value("id").toString(); item.value("type").toString() == "tracks" && safe(id))
            ids << id;
    }
    return ids;
}

int secondsOf(const QString &iso)
{
    static const QRegularExpression pattern("^PT(?:(\\d+)H)?(?:(\\d+)M)?(?:(\\d+)(?:\\.\\d+)?S)?$");
    const auto m = pattern.match(iso);
    return m.captured(1).toInt() * 3600 + m.captured(2).toInt() * 60 + m.captured(3).toInt();
}

// Only letters and digits count: apps differ in brackets, dashes and apostrophes.
QString plain(const QString &text)
{
    QString out;
    for (const auto c : text.normalized(QString::NormalizationForm_KC).toCaseFolded())
        if (c.isLetterOrNumber())
            out += c;
    return out.isEmpty() ? text.trimmed() : out;
}

QJsonObject tracksBody(const QString &id)
{
    return {{"data", QJsonArray {QJsonObject {{"id", id}, {"type", "tracks"}}}}};
}

#ifdef Q_OS_WIN
// A link brings Tidal to the front. Give the game its place back, once.
void keepForeground(QObject *owner)
{
    auto name = [](HWND window) {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        return pid ? executable(pid) : QString();
    };
    const auto before = GetForegroundWindow();
    if (!before || name(before) == "tidal.exe")
        return;
    auto *timer = new QTimer(owner);
    timer->setInterval(50);
    QObject::connect(timer, &QTimer::timeout, owner, [timer, before, name, left = std::make_shared<int>(60)] {
        const auto now = GetForegroundWindow();
        const bool taken = now && now != before && name(now) == "tidal.exe";
        if (taken && IsWindow(before))
            SetForegroundWindow(before);
        if (taken || --*left <= 0) {
            timer->stop();
            timer->deleteLater();
        }
    });
    timer->start();
}
#endif
}

Provider TidalLogin::provider()
{
    const QStringList scopes {"collection.read", "collection.write", "playlists.read", "playlists.write", "search.read"};
    return {"tidal", "tidal-", "https://login.tidal.com/authorize", "https://auth.tidal.com/v1/oauth2/token",
        "^[A-Za-z0-9]{8,64}$", "localhost", false, scopes, scopes};
}

Tidal::Tidal(Backend &owner, const QString &path, QNetworkAccessManager *manager)
    : launch([](const QUrl &url) { return QDesktopServices::openUrl(url); }), b(owner), file(path),
      api("https://openapi.tidal.com/v2/", "https://auth.tidal.com/v1/oauth2/token", path, "application/vnd.api+json", manager),
      account(api.account)
{
    api.changed = [this] { reload(); };
    const auto folder = QFileInfo(file).absolutePath();
    QDir().mkpath(folder);
    watch.addPath(folder); // The settings window signs in and out.
    connect(&watch, &QFileSystemWatcher::directoryChanged, this, &Tidal::reload);
    connect(&b.library, &Library::asked, this, &Tidal::handle);
    connect(&b, &Backend::changed, this, &Tidal::sync);
    connect(&b, &Backend::action, this, [this](const QString &name) { if (name == "like") likeNow(); });
    settle.setSingleShot(true);
    settle.setInterval(350);
    connect(&settle, &QTimer::timeout, this, &Tidal::lookUp);
    notice.setSingleShot(true);
    notice.setInterval(2500);
    connect(&notice, &QTimer::timeout, this, [this] { b.put("notice", QString()); });
    complaint.setSingleShot(true);
    complaint.setInterval(4000);
    connect(&complaint, &QTimer::timeout, this, [this] {
        if (const auto like = b.data.value("like").toMap(); active && like.contains("error"))
            showLike(like.value("on").toBool());
    });
    reload();
}

void Tidal::reset()
{
    ++serial;
    ++seek;
    settle.stop();
    tune.clear();
    track.clear();
    matches.clear();
    home = {};
    age.invalidate();
    saving = wish = passing = false;
}

void Tidal::reload()
{
    const auto next = Account::load(file);
    if (next.client != account.client || next.refresh != account.refresh) {
        account = next;
        reset();
        ++generation;
        likes.clear();
        reading.clear();
        cursor.clear();
        pages = 0;
        likesKnown = likesBusy = false;
        if (active) {
            b.put("like", QVariantMap());
            b.library.show({});
            b.library.report(false, account.connected() ? "" : "login");
            if (open && account.connected())
                handle("home", -1);
        }
    }
    b.put("tidal", QVariantMap {{"connected", account.connected()}});
}

void Tidal::sync()
{
    if (const bool mine = b.data.value("service") == "tidal"; mine != active) {
        active = mine;
        reset();
        open = false;
        if (active) {
            b.library.show({});
            b.library.report(false);
            b.put("like", QVariantMap());
        }
    }
    if (!active)
        return;
    follow();
    const bool now = b.data.value("browse").toBool();
    if (!now && b.library.page.id == pickable) {
        ++serial;
        b.library.show(home);
        b.library.report(false);
    }
    const bool typing = now && b.library.page.id == found;
    b.put("typing", typing);
    if (!typing && std::exchange(passing, false) && b.data.value("mode") == "pinned" && b.data.value("hover").toBool())
        b.put("mode", "hover"); // It may close by itself again.
    if (now == open)
        return;
    open = now;
    if (open && !b.library.inside() && (!age.isValid() || age.hasExpired(5 * 60 * 1000)))
        handle("home", -1);
}

void Tidal::handle(const QString &verb, int index, const QString &text)
{
    if (!active)
        return;
    auto enter = [this](const QString &id, const QString &title) {
        ++serial;
        if (!b.library.inside())
            home = b.library.page;
        b.library.show({id, title, {}, 0, false});
    };
    auto &list = b.library;
    const auto &rows = list.page.rows;
    const bool there = index >= 0 && index < rows.size();
    if (verb == "home") {
        ++serial;
        list.show({});
        fetch();
    } else if (verb == "open" && !list.inside() && there) {
        const auto chosen = rows.at(index);
        enter(chosen.id, chosen.name);
        fetch();
    } else if (verb == "search") {
        term.clear();
        enter(found, tr("Search"));
        list.report(false);
        passing = b.data.value("mode") == "hover";
        b.put("mode", "pinned"); // Leaving with the pointer must not end the typing.
        sync();
    } else if (verb == "find" && list.page.id == found) {
        if (text.trimmed() == term)
            return;
        term = text.trimmed().left(200);
        enter(found, tr("Search"));
        list.report(false);
        if (!term.isEmpty())
            fetch();
    } else if (verb == "pick") {
        pick();
    } else if (verb == "choose" && list.page.id == pickable && there) {
        choose(rows.at(index));
    } else if (verb == "back" && list.inside()) {
        ++serial;
        const bool picking = list.page.id == pickable;
        list.show(home);
        list.report(false);
        if (picking)
            b.put("browse", false); // The heart opened it.
        else if (!age.isValid())
            handle("home", -1);
        sync();
    } else if ((verb == "more" && list.more() && !list.loading()) || verb == "retry") {
        fetch();
    } else if (verb == "play" && list.inside()) {
        if (there && list.page.id != pickable)
            play("track", rows.at(index).id);
        else if (index < 0 && !list.page.id.startsWith('*'))
            play("playlist", list.page.id);
    } else if (verb == "like") {
        toggleLike();
    }
}

void Tidal::fail(int status)
{
    b.library.report(false, status == 429 ? "limit" : status == 401 ? "login" : status == 403 ? "refused" : status ? "service" : "network");
}

// Titles and artists of up to one page of songs. The lists themselves carry only ids.
void Tidal::describe(const QStringList &ids, std::function<void(int, const Songs &)> done)
{
    if (ids.isEmpty())
        return done(200, {});
    QString path = "tracks?include=artists";
    for (const auto &id : ids.first(qMin(20, ids.size()))) // The most Tidal takes at once.
        path += "&filter%5Bid%5D=" + id;
    api.send("GET", path, {}, [this, done, rest = ids.mid(20)](int status, const QJsonObject &body) {
        QHash<QString, QString> names;
        for (const auto value : body.value("included").toArray()) {
            const auto item = value.toObject();
            if (item.value("type").toString() == "artists")
                names[item.value("id").toString()] = item.value("attributes").toObject().value("name").toString();
        }
        Songs songs;
        for (const auto value : body.value("data").toArray()) {
            const auto item = value.toObject(), about = item.value("attributes").toObject();
            Song song {about.value("title").toString(), about.value("version").toString(), {}, secondsOf(about.value("duration").toString())};
            for (const auto artist : item.value("relationships").toObject().value("artists").toObject().value("data").toArray())
                if (const auto name = names.value(artist.toObject().value("id").toString()); !name.isEmpty())
                    song.artists << name;
            if (!song.title.isEmpty())
                songs[item.value("id").toString()] = song;
        }
        if (status != 200 || rest.isEmpty())
            return done(status, songs);
        describe(rest, [done, songs](int status, const Songs &others) {
            auto all = songs;
            all.insert(others);
            done(status, all);
        });
    });
}

void Tidal::fetch()
{
    b.library.report(true);
    const auto id = b.library.page.id, from = b.library.page.next;
    const bool lists = id.isEmpty() || id == pickable, first = b.library.page.offset == 0;
    const bool searching = id == found && from.isEmpty();
    const auto path = withCursor(id.isEmpty() ? QString("userCollectionPlaylists/me/relationships/items?include=items")
        : id == pickable ? QString("playlists?filter%5Bowners.id%5D=me&sort=-lastModifiedAt")
        : id == liked ? QString("userCollectionTracks/me/relationships/items?sort=-addedAt")
        : searching ? "searchResults?include=tracks&filter%5Bquery%5D=" + QString::fromLatin1(QUrl::toPercentEncoding(term))
        : id == found ? "searchResults/" + results + "/relationships/tracks"
        : "playlists/" + id + "/relationships/items", from);
    api.send("GET", path, {}, [this, id, lists, first, searching, mine = serial](int status, const QJsonObject &reply) {
        if (mine != serial)
            return;
        if (status != 200)
            return fail(status);
        auto body = reply;
        if (searching) {
            const auto hit = reply.value("data").toArray().first().toObject();
            results = QString::fromLatin1(QUrl::toPercentEncoding(hit.value("id").toString()));
            body = hit.value("relationships").toObject().value("tracks").toObject();
        }
        const auto data = body.value("data").toArray();
        const auto next = cursorOf(body.value("links").toObject());
        const int offset = b.library.page.offset + int(data.size());
        auto finish = [this, id, next, offset](const QList<Library::Row> &rows) {
            b.library.page.next = next;
            b.library.append(rows, offset, !next.isEmpty());
            b.library.report(false);
            if (id.isEmpty())
                age.start();
        };
        QList<Library::Row> rows;
        if (lists) {
            if (id.isEmpty() && first)
                rows << Library::Row {liked, tr("Liked Songs"), {}, 0};
            QHash<QString, QJsonObject> about;
            for (const auto value : id.isEmpty() ? reply.value("included").toArray() : data)
                about[value.toObject().value("id").toString()] = value.toObject().value("attributes").toObject();
            for (const auto value : data) {
                const auto key = value.toObject().value("id").toString();
                const auto info = about.value(key);
                const auto name = info.value("name").toString();
                if (value.toObject().value("type").toString() != "playlists" || name.isEmpty() || !safe(key))
                    continue;
                const auto count = info.value("numberOfItems");
                rows << Library::Row {key, name, count.isDouble() ? tr("Songs: %1").arg(count.toInt()) : QString(), 0};
            }
            return finish(rows);
        }
        const auto ids = idsOf(data);
        describe(ids, [this, ids, finish, mine](int status, const Songs &songs) {
            if (mine != serial)
                return;
            if (status != 200)
                return fail(status);
            QList<Library::Row> rows;
            for (const auto &id : ids)
                if (const auto song = songs.value(id); !song.title.isEmpty())
                    rows << Library::Row {id, song.version.isEmpty() ? song.title : song.title + " (" + song.version + ')', song.artists.join(", "), 0};
            finish(rows);
        });
    });
}

void Tidal::play(const QString &kind, const QString &id)
{
    if (!safe(id))
        return;
    b.library.report(b.library.loading());
#ifdef Q_OS_WIN
    keepForeground(this);
#endif
    if (!launch(QUrl("tidal://" + kind + '/' + id + "?play=1")))
        b.library.report(false, "device");
}

// Holding the heart: choose one of your own playlists for the song that plays.
void Tidal::pick()
{
    if (track.isEmpty())
        return;
    picked = track;
    ++serial;
    if (!b.library.inside())
        home = b.library.page;
    b.library.show({pickable, tr("Add to a playlist"), {}, 0, false});
    b.put("browse", true);
    fetch();
}

void Tidal::choose(const Library::Row &list)
{
    if (b.library.loading())
        return; // A double click must not add the song twice.
    b.library.report(true);
    auto body = tracksBody(picked);
    body["meta"] = QJsonObject {{"onDuplicates", "SKIP"}};
    api.send("POST", "playlists/" + list.id + "/relationships/items", body, [this, mine = serial](int status, const QJsonObject &) {
        const bool ok = status >= 200 && status < 300;
        if (ok)
            tell("added");
        if (mine != serial)
            return;
        if (ok)
            handle("back", -1);
        else
            fail(status);
    });
}

// Keeps the heart beside the title true while the card is expanded.
void Tidal::follow()
{
    const auto mode = b.data.value("mode").toString();
    const bool expanded = mode == "pinned" || mode == "hover";
    if (!account.connected() || (!expanded && !wish))
        return;
    const auto media = b.data.value("media").toMap();
    const auto player = media.value("id").toString() + ' ' + media.value("desktop").toString();
    const bool fits = player.contains("tidal", Qt::CaseInsensitive) && !media.value("title").toString().isEmpty();
    const auto now = fits ? media.value("title").toString() + '\n' + media.value("artist").toString() : QString();
    if (now == tune)
        return;
    ++seek;
    tune = now;
    track.clear();
    matches.clear();
    b.put("like", QVariantMap());
    if (std::exchange(wish, false) && !expanded) { // Never like the song after the one meant.
        tune.clear();
        return;
    }
    if (tune.isEmpty())
        settle.stop();
    else
        settle.start();
}

// Tidal tells Windows only the title and the artist, so the song has to be found.
void Tidal::lookUp()
{
    const auto media = b.data.value("media").toMap();
    const auto title = media.value("title").toString(), artist = media.value("artist").toString();
    const int seconds = int(media.value("length").toLongLong() / 1000000);
    auto stop = [this](const QString &why) {
        if (std::exchange(wish, false))
            tell(why);
    };
    const auto query = QString::fromLatin1(QUrl::toPercentEncoding((title + ' ' + artist).left(200)));
    api.send("GET", "searchResults?include=tracks&filter%5Bquery%5D=" + query, {}, [=, this, mine = seek](int status, const QJsonObject &body) {
        if (mine != seek)
            return;
        if (status != 200)
            return stop(status == 401 || status == 403 ? "connect" : "failed");
        const auto ids = idsOf(body.value("data").toArray().first().toObject().value("relationships").toObject()
                                   .value("tracks").toObject().value("data").toArray());
        describe(ids, [=, this](int status, const Songs &songs) {
            if (mine != seek)
                return;
            if (status != 200)
                return stop("failed");
            QStringList fitting, others;
            for (const auto &id : ids) {
                const auto song = songs.value(id);
                const bool named = !song.title.isEmpty()
                    && (plain(title) == plain(song.title) || plain(title) == plain(song.title + song.version));
                bool by = false;
                for (const auto &name : song.artists)
                    by |= plain(artist).contains(plain(name));
                if (!named || !by)
                    continue;
                // Live and studio versions often share a title, but not the length.
                if (!seconds || !song.seconds || qAbs(seconds - song.seconds) <= 3)
                    fitting << id;
                else
                    others << id;
            }
            matches = fitting.isEmpty() && !seconds ? others : fitting;
            if (matches.isEmpty())
                return stop("nothing");
            judge();
            readLikes();
        });
    });
}

void Tidal::readLikes()
{
    if (likesBusy || (likesKnown && !likesAge.hasExpired(10 * 60 * 1000)))
        return;
    likesBusy = true;
    api.send("GET", withCursor("userCollectionTracks/me/relationships/items?sort=-addedAt", cursor), {},
        [this, mine = generation](int status, const QJsonObject &body) {
            if (mine != generation)
                return;
            likesBusy = false;
            if (status != 200)
                return; // Goes on from here with the next song.
            for (const auto &id : idsOf(body.value("data").toArray()))
                reading << id;
            cursor = cursorOf(body.value("links").toObject());
            if (cursor.isEmpty() || ++pages >= likesLimit) {
                likes = std::exchange(reading, {});
                cursor.clear();
                pages = 0;
                likesKnown = true;
                likesAge.start();
            }
            judge();
            readLikes();
        });
}

void Tidal::judge()
{
    if (matches.isEmpty() || saving)
        return;
    QString known;
    for (const auto &id : matches)
        if (known.isEmpty() && (likes.contains(id) || reading.contains(id)))
            known = id;
    track = known.isEmpty() ? matches.first() : known;
    if (!known.isEmpty())
        showLike(true);
    else if (likesKnown)
        showLike(false); // Until all are read, no heart is better than a wrong one.
    if (!std::exchange(wish, false))
        return;
    if (known.isEmpty())
        save(true);
    else
        tell("already");
}

void Tidal::showLike(bool on, const QString &error)
{
    QVariantMap like {{"on", on}};
    if (!error.isEmpty()) {
        like["error"] = error;
        complaint.start();
    }
    b.put("like", like);
}

void Tidal::toggleLike()
{
    const auto like = b.data.value("like").toMap();
    if (!saving && like.contains("on") && !track.isEmpty())
        save(!like.value("on").toBool());
}

void Tidal::save(bool on)
{
    saving = true;
    showLike(on);
    api.send(on ? "POST" : "DELETE", "userCollectionTracks/me/relationships/items", tracksBody(track),
        [this, on, id = track, mine = generation](int status, const QJsonObject &) {
            if (mine != generation)
                return;
            saving = false;
            const bool ok = status >= 200 && status < 300;
            if (ok && on) {
                likes << id;
            } else if (ok) {
                likes.remove(id);
                reading.remove(id);
            }
            const auto mode = b.data.value("mode").toString();
            if (id != track)
                return judge(); // Another song by now.
            if (!ok)
                showLike(!on, status == 401 || status == 403 ? "scope" : "save");
            else if (mode != "pinned" && mode != "hover")
                tell(on ? "liked" : "");
        });
}

// Only ever adds: in the middle of a game nobody sees that a song was already there.
void Tidal::likeNow()
{
    if (!active || saving || wish)
        return;
    if (!account.connected())
        return tell("connect");
    tune.clear();
    follow();
    const auto media = b.data.value("media").toMap();
    const auto player = media.value("id").toString() + ' ' + media.value("desktop").toString();
    if (!player.contains("tidal", Qt::CaseInsensitive) || media.value("title").toString().isEmpty())
        return tell("nothing");
    ++seek;
    settle.stop();
    tune = media.value("title").toString() + '\n' + media.value("artist").toString();
    track.clear();
    matches.clear();
    wish = true;
    lookUp();
}

void Tidal::tell(const QString &text)
{
    b.put("notice", text);
    notice.start();
}
