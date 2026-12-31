#include "players.h"
#include "../backend.h"
#include "../selection.h"
#include "apps.h"
#include "volume.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QMutex>
#include <atomic>
#include <thread>

#include <unknwn.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

using namespace winrt::Windows::Media::Control;
using winrt::Windows::Storage::Streams::DataReader;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Media = GlobalSystemMediaTransportControlsSession;
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;

namespace {
constexpr int limit = 4 * 1024 * 1024;

QString text(const winrt::hstring &value) { return QString::fromWCharArray(value.c_str(), qsizetype(value.size())); }
qint64 micro(winrt::Windows::Foundation::TimeSpan span) { return span.count() / 10; }

// A frozen player must not hang the worker.
template <class T> auto result(const T &operation)
{
    if (operation.wait_for(std::chrono::seconds(3)) != winrt::Windows::Foundation::AsyncStatus::Completed) {
        operation.Cancel();
        throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
    }
    return operation.GetResults();
}
}

QImage withoutPadding(const QImage &image)
{
    constexpr QRect inner(33, 0, 234, 234);
    if (image.size() != QSize(300, 300))
        return image;
    // Only when both side strips and the bottom corners are one flat color.
    const auto edge = image.pixelColor(2, 150);
    for (int y = 4; y < 296; y += 12)
        for (int x : {2, 16, 29, 271, 284, 297}) {
            const auto c = image.pixelColor(x, y);
            if (qAbs(c.red() - edge.red()) + qAbs(c.green() - edge.green()) + qAbs(c.blue() - edge.blue())
                + qAbs(c.alpha() - edge.alpha()) > 24)
                return image;
        }
    return image.copy(inner);
}

// All WinRT and COM calls may block on another process, so they stay here.
struct WinPlayers::Worker {
    struct Wake {
        HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        std::atomic<bool> list {true}, media {true};
        ~Wake() { CloseHandle(event); }
        void set() { SetEvent(event); }
    };
    struct Order { QString id, command; double value; quint64 action; };
    struct Known {
        Media session {nullptr};
        winrt::event_token playback, properties, timeline;
        std::shared_ptr<std::atomic<bool>> stale = std::make_shared<std::atomic<bool>>(true);
        QVariantMap metadata;
        QByteArray cover;
        int coverRetries = 0;
        QDeadlineTimer coverAt; // When to look again for a cover that was not there.
    };

    WinPlayers &owner;
    std::shared_ptr<Wake> wake = std::make_shared<Wake>();
    std::atomic<bool> stopping {false}, visible {false};
    QMutex mutex;
    QList<Order> orders;
    QMap<QString, Known> known;
    std::thread thread;

    explicit Worker(WinPlayers &p) : owner(p), thread([this] { run(); }) { }
    ~Worker()
    {
        stopping = true;
        wake->set();
        thread.join();
    }

    void forget(Known &k)
    {
        try {
            k.session.PlaybackInfoChanged(k.playback);
            k.session.MediaPropertiesChanged(k.properties);
            k.session.TimelinePropertiesChanged(k.timeline);
        } catch (const winrt::hresult_error &) { } // The player has already gone.
    }

    void list(const Manager &manager)
    {
        for (auto &k : known)
            forget(k);
        known.clear();
        for (const auto &session : manager.GetSessions()) {
            Known k;
            k.session = session;
            const auto app = text(session.SourceAppUserModelId());
            auto id = app;
            for (int n = 2; known.contains(id); ++n)
                id = app + '#' + QString::number(n);
            auto signal = wake;
            k.playback = session.PlaybackInfoChanged([signal](auto &&, auto &&) { signal->set(); });
            k.timeline = session.TimelinePropertiesChanged([signal](auto &&, auto &&) { signal->set(); });
            k.properties = session.MediaPropertiesChanged([signal, stale = k.stale](auto &&, auto &&) {
                *stale = true;
                signal->set();
            });
            known.insert(id, k);
        }
    }

    void describe(Known &k)
    {
        *k.stale = false;
        const auto media = result(k.session.TryGetMediaPropertiesAsync());
        auto artist = text(media.Artist());
        if (artist.isEmpty())
            artist = text(media.AlbumArtist());
        QVariantMap metadata {{"xesam:title", text(media.Title())}, {"xesam:album", text(media.AlbumTitle())}};
        if (!artist.isEmpty())
            metadata["xesam:artist"] = QStringList {artist};
        if (metadata != k.metadata)
            k.coverRetries = 6;
        else if (k.coverRetries > 0)
            --k.coverRetries;
        k.metadata = metadata;
        k.cover.clear();
        // Windows may announce a song before its cover is ready, without a later event.
        k.coverAt.setRemainingTime(700);
        const auto thumbnail = media.Thumbnail();
        if (!thumbnail)
            return;
        try {
            const auto stream = result(thumbnail.OpenReadAsync());
            if (!stream.Size() || stream.Size() > limit)
                return;
            const DataReader reader(stream.GetInputStreamAt(0));
            const auto size = result(reader.LoadAsync(uint32_t(stream.Size())));
            k.cover.resize(size);
            reader.ReadBytes(winrt::array_view<uint8_t>(reinterpret_cast<uint8_t *>(k.cover.data()), size));
        } catch (const winrt::hresult_error &) {
            k.cover.clear(); // Often still being written.
            return;
        }
        const auto image = QImage::fromData(k.cover);
        const auto cut = withoutPadding(image);
        if (cut.size() != image.size()) {
            QBuffer buffer(&k.cover);
            buffer.open(QIODevice::WriteOnly | QIODevice::Truncate);
            cut.save(&buffer, "PNG");
        }
    }

    Sessions read()
    {
        Sessions all;
        Volumes volumes;
        for (auto i = known.begin(); i != known.end(); ++i) {
            try {
                if (*i->stale || (i->cover.isEmpty() && i->coverRetries > 0 && i->coverAt.hasExpired())) {
                    try {
                        describe(*i);
                    } catch (const winrt::hresult_error &) {
                        *i->stale = true; // A busy player; ask again on the next round.
                        if (i->metadata.isEmpty())
                            continue;
                    }
                }
                const auto info = i->session.GetPlaybackInfo();
                const auto can = info.Controls();
                const auto time = i->session.GetTimelineProperties();
                const auto app = appFor(i.key().section('#', 0, 0));
                const auto processes = processesFor(app, volumes.audible());
                Session s;
                s.pid = processes.root;
                s.cover = i->cover;
                auto metadata = i->metadata;
                metadata["mpris:length"] = qMax<qint64>(0, micro(time.EndTime()) - micro(time.StartTime()));
                if (!s.cover.isEmpty())
                    metadata["mpris:artUrl"] = "memory:" + QString::fromLatin1(
                        QCryptographicHash::hash(s.cover, QCryptographicHash::Sha1).toHex());
                const auto status = info.PlaybackStatus();
                s.fields = {{"Metadata", metadata}, {"DesktopEntry", app.name}, {"CanControl", true},
                    {"PlaybackStatus", status == Status::Playing || status == Status::Changing ? "Playing"
                                       : status == Status::Paused ? "Paused" : "Stopped"},
                    {"CanPlay", can.IsPlayEnabled() || can.IsPlayPauseToggleEnabled()},
                    {"CanPause", can.IsPauseEnabled() || can.IsPlayPauseToggleEnabled()},
                    {"CanGoNext", can.IsNextEnabled()}, {"CanGoPrevious", can.IsPreviousEnabled()},
                    {"CanSeek", can.IsPlaybackPositionEnabled()}};
                const double volume = volumes.get(processes.all);
                if (volume >= 0)
                    s.fields["Volume"] = volume;
                s.time.position = micro(time.Position()) - micro(time.StartTime());
                // FILETIME ticks; players that never report a time leave it near zero.
                const auto stamp = time.LastUpdatedTime().time_since_epoch().count() / 10000 - 11644473600000LL;
                const auto now = QDateTime::currentMSecsSinceEpoch();
                s.time.at = stamp > 0 && stamp <= now + 1000 ? stamp : 0;
                if (const auto rate = info.PlaybackRate())
                    s.time.rate = rate.Value();
                all.insert(i.key(), s);
            } catch (const winrt::hresult_error &) {
                continue; // It is closing. SessionsChanged removes it.
            }
        }
        return all;
    }

    bool execute(const Order &order)
    {
        if (order.command == "sys")
            return Volumes::master(order.value);
        const auto i = known.find(order.id);
        if (i == known.end())
            return false;
        if (order.command == "volume") {
            Volumes volumes;
            return volumes.set(processesFor(appFor(order.id.section('#', 0, 0)), volumes.audible()).all, order.value);
        }
        if (order.command == "play")
            return result(i->session.TryTogglePlayPauseAsync());
        if (order.command == "next")
            return result(i->session.TrySkipNextAsync());
        if (order.command == "prev")
            return result(i->session.TrySkipPreviousAsync());
        const auto start = i->session.GetTimelineProperties().StartTime().count();
        return result(i->session.TryChangePlaybackPositionAsync(start + qint64(order.value) * 10));
    }

    void run()
    {
        winrt::init_apartment();
        Manager manager {nullptr};
        while (!stopping) {
            try {
                if (!manager) {
                    manager = result(Manager::RequestAsync());
                    auto signal = wake;
                    manager.SessionsChanged([signal](auto &&, auto &&) {
                        signal->list = true;
                        signal->set();
                    });
                }
                if (wake->list.exchange(false))
                    list(manager);
                QList<Order> todo;
                {
                    QMutexLocker lock(&mutex);
                    todo.swap(orders);
                }
                for (const auto &order : todo) {
                    bool ok = false;
                    try {
                        ok = execute(order);
                    } catch (const winrt::hresult_error &) { }
                    QMetaObject::invokeMethod(&owner, [p = &owner, ok, action = order.action] {
                        if (action == p->lastAction)
                            p->b.put("controlError", !ok);
                    }, Qt::QueuedConnection);
                }
                QMetaObject::invokeMethod(&owner, [p = &owner, all = read()] { p->publish(all); }, Qt::QueuedConnection);
            } catch (const winrt::hresult_error &) {
                manager = nullptr; // The media service restarted, or this Windows has none.
                wake->list = true;
            }
            // Volume and process changes have no event here. Look rarely while hidden.
            WaitForSingleObject(wake->event, manager && visible ? 1000 : 4000);
        }
        for (auto &k : known)
            forget(k);
        known.clear();
        manager = nullptr;
        winrt::clear_factory_cache();
        winrt::uninit_apartment();
    }
};

WinPlayers::WinPlayers(Backend &owner) : b(owner)
{
    connect(&b, &Backend::action, this, &WinPlayers::act);
    connect(&b, &Backend::adjusted, this, &WinPlayers::adjust);
    connect(&b, &Backend::changed, this, &WinPlayers::syncTimeline);
    positionTimer.setInterval(850);
    connect(&positionTimer, &QTimer::timeout, this, &WinPlayers::readPosition);
    worker = std::make_unique<Worker>(*this);
}

WinPlayers::~WinPlayers() = default;

void WinPlayers::publish(const Sessions &next)
{
    sessions = next;
    QMap<QString, QVariantMap> fields;
    for (auto i = sessions.cbegin(); i != sessions.cend(); ++i)
        fields.insert(i.key(), i->fields);
    auto media = choose(fields, b.data.value("media").toMap().value("id").toString());
    if (!media.isEmpty()) {
        const auto &chosen = sessions[media.value("id").toString()];
        media.insert("pid", chosen.pid);
        b.cover = chosen.cover;
    }
    const auto changed = b.data.value("media").toMap() != media;
    b.put("media", media);
    if (!changed && tracking)
        readPosition(); // A seek changes only the timeline.
}

qint64 WinPlayers::estimate(const Timeline &time, bool playing, qint64 length, qint64 now)
{
    const auto moved = playing && time.at ? qint64((now - time.at) * 1000 * time.rate) : 0;
    const auto position = qMax<qint64>(0, time.position + moved);
    return length > 0 ? qMin(position, length) : position;
}

void WinPlayers::syncTimeline()
{
    const auto mode = b.data.value("mode");
    if (worker)
        worker->visible = mode != "hidden";
    const bool open = mode == "hover" || mode == "pinned";
    const auto media = b.data.value("media").toMap();
    const bool active = (open || lyricsVisible(b.data)) && media.value("length").toLongLong() > 0;
    const auto key = trackKey(media);
    const bool running = media.value("playing").toBool();
    if (tracking == active && timeline == key && playing == running)
        return;
    if (timeline != key) {
        // Same player, new song: its old timeline may linger for a moment.
        switched = !timeline.isEmpty() && timeline.first() == key.first() ? QDateTime::currentMSecsSinceEpoch() : 0;
        timeline = key;
    }
    tracking = active;
    playing = running;
    positionTimer.stop();
    if (!tracking) {
        b.put("position", -1LL);
        return;
    }
    readPosition();
    if (playing)
        positionTimer.start();
}

void WinPlayers::readPosition()
{
    const auto media = b.data.value("media").toMap();
    const auto i = sessions.constFind(media.value("id").toString());
    if (!tracking || i == sessions.cend())
        return;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    auto time = i->time;
    if (switched && time.at && time.at < switched - 1500)
        time = {0, switched, time.rate}; // Not measured since the song began.
    b.put("position", estimate(time, media.value("playing").toBool(), media.value("length").toLongLong(), now));
}

void WinPlayers::order(const QString &command, double value)
{
    {
        QMutexLocker lock(&worker->mutex);
        worker->orders << Worker::Order {b.data.value("media").toMap().value("id").toString(), command, value, ++lastAction};
    }
    worker->wake->set();
}

void WinPlayers::act(const QString &command)
{
    const auto media = b.data.value("media").toMap();
    if (command == "sys+" || command == "sys-") {
        order("sys", command == "sys+" ? .05 : -.05);
    } else if (command == "louder" || command == "quieter") {
        const double volume = media.value("volume", -1).toDouble();
        if (volume >= 0)
            order("volume", qBound(0., volume + (command == "louder" ? .05 : -.05), 1.));
    } else if ((command == "play" || command == "next" || command == "prev") && media.value(command).toBool()) {
        order(command);
    }
}

void WinPlayers::adjust(const QString &control, double value)
{
    const auto media = b.data.value("media").toMap();
    const auto mode = b.data.value("mode");
    if (mode != "hover" && mode != "pinned")
        return;
    if (control == "volume" && media.value("volume", -1).toDouble() >= 0) {
        order("volume", value);
    } else if (control == "position" && media.value("canSeek").toBool()) {
        const auto length = media.value("length").toLongLong();
        const auto target = qMin(length - 1, qRound64(value * length));
        auto &time = sessions[media.value("id").toString()].time;
        time.position = target;
        time.at = QDateTime::currentMSecsSinceEpoch();
        b.put("position", target);
        order("position", double(target));
    }
}
