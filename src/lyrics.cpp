#include "lyrics.h"
#include "backend.h"
#include "selection.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUrlQuery>
#include <algorithm>
#include <limits>

namespace {
constexpr int limit = 512 * 1024;

QJsonObject uniqueMatch(const QJsonArray &results, const QString &artist, const QString &title, double duration)
{
    QJsonObject match;
    for (const auto &entry : results) {
        const auto candidate = entry.toObject();
        const auto seconds = candidate.value("duration").toDouble();
        if (seconds <= 0 || std::abs(seconds - duration) > 2.0
            || candidate.value("artistName").toString().trimmed().compare(artist, Qt::CaseInsensitive)
            || candidate.value("trackName").toString().trimmed().compare(title, Qt::CaseInsensitive))
            continue;
        if (!match.isEmpty())
            return {}; // Cannot disambiguate different recordings without an album.
        match = candidate;
    }
    return match;
}

// The caller already knows there is no entry for the exact album, so the same
// song from another release will do. Prefer the closest length.
QJsonObject closestMatch(const QJsonArray &results, const QString &artist, const QString &title, double duration)
{
    QJsonObject match;
    double best = 2.0;
    for (const auto &entry : results) {
        const auto candidate = entry.toObject();
        const auto off = std::abs(candidate.value("duration").toDouble() - duration);
        if (off > best || (off == best && !match.isEmpty())
            || candidate.value("syncedLyrics").toString().isEmpty()
            || candidate.value("artistName").toString().trimmed().compare(artist, Qt::CaseInsensitive)
            || candidate.value("trackName").toString().trimmed().compare(title, Qt::CaseInsensitive))
            continue;
        best = off;
        match = candidate;
    }
    return match;
}

QList<QPair<qint64, QString>> parseLrc(const QString &lrc)
{
    static const QRegularExpression stamp(R"(\G\[(\d{1,3}):([0-5]\d)(?:\.(\d{1,3}))?\]\h*)");
    static const QRegularExpression shift(R"((?im)^\h*\[offset:([+-]?\d{1,7})\]\s*$)");
    // Positive LRC offsets show the text earlier, in milliseconds.
    const int offset = shift.match(lrc).captured(1).toInt();
    QList<QPair<qint64, QString>> lines;
    for (const auto &raw : lrc.split('\n')) {
        if (raw.size() > 2048)
            continue;
        const auto row = raw.trimmed();
        const auto start = lines.size();
        qsizetype pos = 0;
        while (true) {
            const auto match = stamp.match(row, pos);
            if (!match.hasMatch())
                break;
            if (lines.size() >= 4096)
                return {};
            const qint64 seconds = match.captured(1).toInt() * 60 + match.captured(2).toInt();
            const int ms = match.captured(3).leftJustified(3, '0').toInt();
            lines.emplaceBack((seconds * 1000 + ms - offset) * 1000, QString());
            pos = match.capturedEnd();
        }
        // Multiple timestamps share a line; empty text marks a gap.
        const auto text = row.mid(pos).trimmed();
        for (auto i = start; i < lines.size(); ++i)
            lines[i].second = text;
    }
    std::stable_sort(lines.begin(), lines.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    return lines;
}
}

Lyrics::Lyrics(Backend &owner, QNetworkAccessManager *manager) : b(owner), network(manager)
{
    boundary.setSingleShot(true);
    boundary.setTimerType(Qt::PreciseTimer);
    connect(&boundary, &QTimer::timeout, this, &Lyrics::publish);
    retry.setObjectName("retryDeadline");
    retry.setSingleShot(true);
    connect(&retry, &QTimer::timeout, this, [this] { fetch(b.data.value("media").toMap()); });
    connect(&b, &Backend::changed, this, &Lyrics::sync);
    b.put("lyrics", QVariantMap {});
    sync();
}

void Lyrics::sync()
{
    const auto media = b.data.value("media").toMap();
    const auto key = lyricsVisible(b.data) ? trackKey(media) : QVariantList {};
    const auto position = b.data.value("position", -1LL).toLongLong();
    const auto serial = b.data.value("positionRevision").toULongLong();
    const bool running = !key.isEmpty() && position >= 0 && media.value("playing").toBool();
    const bool fresh = track != key || sample != position || revision != serial;
    if (!fresh && running == clock.isValid())
        return;
    // Freeze the estimate on pause; a fresh MPRIS sample always wins.
    anchor = fresh ? position : estimatedPosition();
    sample = position;
    revision = serial;
    if (running)
        clock.start();
    else
        clock.invalidate();
    if (track != key) {
        track = key;
        lines.clear();
        retry.stop();
        retries = 0;
        step = Exact;
        if (pending) {
            auto *old = pending.data();
            pending.clear();
            old->abort();
        }
        if (!track.isEmpty())
            fetch(media);
    }
    publish();
}

void Lyrics::fetch(const QVariantMap &media)
{
    const auto artist = media.value("artist").toString().trimmed();
    const auto title = media.value("title").toString().trimmed();
    const auto album = media.value("album").toString().trimmed();
    const double duration = media.value("length").toLongLong() / 1000000.0;
    if (media.value("speech").toBool() || artist.isEmpty() || title.isEmpty() || qRound64(duration) <= 0
        || artist.size() > 512 || title.size() > 512 || album.size() > 512)
        return;
    if (!quiet.hasExpired()) {
        retry.start(int(quiet.remainingTime()) + 1);
        return;
    }
    const bool search = album.isEmpty() || step == Search;
    QUrl url(search ? "https://lrclib.net/api/search" : "https://lrclib.net/api/get");
    QUrlQuery query;
    query.addQueryItem("artist_name", QUrl::toPercentEncoding(artist));
    query.addQueryItem("track_name", QUrl::toPercentEncoding(title));
    if (!search) {
        query.addQueryItem("album_name", QUrl::toPercentEncoding(album));
        query.addQueryItem("duration", QString::number(qRound64(duration)));
    }
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "HUM/" HUM_VERSION " (https://github.com/Bart3x225/HUM)");
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("Accept-Encoding", "identity");
    request.setTransferTimeout(6000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    if (!network)
        network = new QNetworkAccessManager(this);
    // Aborting an HTTP/2 request keeps its connection. If that one is dead,
    // every retry would time out on it as well.
    if (retries)
        network->clearConnectionCache();
    auto *reply = network->get(request);
    pending = reply;
    reply->setReadBufferSize(limit + 1);
    QTimer::singleShot(6000, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > limit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, search, artist, title, duration] {
        reply->deleteLater();
        if (reply != pending)
            return;
        pending.clear();
        if (reply->bytesAvailable() > limit)
            return;
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool failed = reply->error() != QNetworkReply::NoError;
        if (failed || status != 200) {
            // Other statuses, except the first 404, are the final answer for this track.
            if (status == 408 || status == 429 || status >= 500 || (failed && (!status || status == 200))) {
                retryLater(reply->rawHeader("Retry-After").toInt());
            } else if (status == 404 && !search && step == Exact) {
                step = Search;
                fetch(b.data.value("media").toMap());
            }
            return;
        }
        const auto json = QJsonDocument::fromJson(reply->read(limit + 1));
        const auto song = step == Search ? closestMatch(json.array(), artist, title, duration)
            : search ? uniqueMatch(json.array(), artist, title, duration) : json.object();
        if (step == Search && song.isEmpty()) {
            // LRCLIB can add a missing song shortly after it was first asked for.
            step = Recheck;
            retry.start(10000);
            return;
        }
        if (song.value("instrumental").toBool())
            return;
        lines = parseLrc(song.value("syncedLyrics").toString());
        publish();
    });
}

void Lyrics::retryLater(int seconds)
{
    static constexpr int delays[] { 1000, 4000, 15000 };
    if (seconds > 0) {
        // LRCLIB asks for some jitter on top of Retry-After.
        const int wait = 1000 * qMin(seconds, 3600);
        quiet.setRemainingTime(wait + QRandomGenerator::global()->bounded(wait / 4));
    }
    if (retries < int(std::size(delays)))
        retry.start(qMax<int>(delays[retries++], quiet.remainingTime()));
}

qint64 Lyrics::estimatedPosition() const
{
    const auto elapsed = clock.isValid() ? clock.nsecsElapsed() / 1000 : 0;
    return qMin(anchor, std::numeric_limits<qint64>::max() - elapsed) + elapsed;
}

void Lyrics::publish()
{
    boundary.stop();
    const auto position = estimatedPosition();
    int index = -1;
    if (position >= 0 && !lines.isEmpty()) {
        const auto next = std::upper_bound(lines.cbegin(), lines.cend(), position,
            [](qint64 time, const auto &line) { return time < line.first; });
        if (next != lines.cend() && clock.isValid())
            boundary.start(int((next->first - position + 999) / 1000));
        if (next != lines.cbegin() && !(next - 1)->second.isEmpty())
            index = int(next - lines.cbegin()) - 1;
    }
    if (displayed == index)
        return;
    displayed = index;
    if (index < 0) {
        b.put("lyrics", QVariantMap {});
        return;
    }
    b.put("lyrics", QVariantMap { { "previous", lines.value(index - 1).second },
        { "current", lines.at(index).second }, { "next", lines.value(index + 1).second }, { "index", index } });
}
