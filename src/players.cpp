#include "players.h"
#include "backend.h"
#include "selection.h"

#include <QDBusPendingCallWatcher>
#include <QDBusReply>
#include <QProcess>
#include <QTimer>

namespace {
const QString dbus = "org.freedesktop.DBus";
const QString busPath = "/org/freedesktop/DBus";
const QString path = "/org/mpris/MediaPlayer2";
const QString root = "org.mpris.MediaPlayer2";
const QString api = "org.mpris.MediaPlayer2.Player";
const QString props = "org.freedesktop.DBus.Properties";
}

Players::Players(Backend &owner) : b(owner)
{
    connect(&b, &Backend::action, this, &Players::act);
    connect(&b, &Backend::adjusted, this, &Players::adjust);
    connect(&b, &Backend::changed, this, &Players::syncTimeline);
    positionTimer.setInterval(850);
    handoff.setSingleShot(true);
    handoff.setInterval(2000);
    connect(&handoff, &QTimer::timeout, this, [this] {
        handedOff = true;
        publish();
        handedOff = false;
    });
    connect(&positionTimer, &QTimer::timeout, this, &Players::readPosition);
    bus.connect({}, path, api, "Seeked", this, SLOT(seeked(qlonglong,QDBusMessage)));
    bus.connect(dbus, busPath, dbus, "NameOwnerChanged", this, SLOT(ownerChanged(QString,QString,QString)));
    bus.connect({}, path, props, "PropertiesChanged", this, SLOT(changed(QString,QVariantMap,QStringList,QDBusMessage)));
    ask(QDBusMessage::createMethodCall(dbus, busPath, dbus, "ListNames"), [this](const QDBusMessage &reply) {
        const QDBusReply<QStringList> names(reply);
        for (const auto &id : names.value()) {
            if (!id.startsWith(root + '.') || players.contains(id))
                continue;
            auto lookup = QDBusMessage::createMethodCall(dbus, busPath, dbus, "GetNameOwner");
            lookup << id;
            players[id].initial = true;
            ask(lookup, [this, id](const QDBusMessage &r) {
                auto i = players.find(id);
                if (i == players.end() || !i->owner.isEmpty())
                    return;
                const QDBusReply<QString> name(r);
                if (name.isValid())
                    add(id, name.value());
                else
                    players.erase(i);
            });
        }
    });
}

void Players::ask(QDBusMessage message, std::function<void(const QDBusMessage &)> done)
{
    message.setAutoStartService(false);
    auto *call = new QDBusPendingCallWatcher(bus.asyncCall(message, 1200), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [call, done] {
        call->deleteLater();
        done(call->reply());
    });
}

void Players::add(const QString &id, const QString &owner)
{
    players[id].owner = owner;
    auto pid = QDBusMessage::createMethodCall(dbus, busPath, dbus, "GetConnectionUnixProcessID");
    pid << owner;
    ask(pid, [this, id, owner](const QDBusMessage &reply) {
        auto i = players.find(id);
        const QDBusReply<uint> result(reply);
        if (i == players.end() || i->owner != owner || !result.isValid())
            return;
        i->pid = result.value();
        publish();
    });
    refreshDesktop(id);
    refresh(id);
}

void Players::ownerChanged(const QString &id, const QString &, const QString &newOwner)
{
    if (!id.startsWith(root + '.'))
        return;
    if (players.remove(id))
        publish();
    if (!newOwner.isEmpty())
        add(id, newOwner);
}

void Players::changed(const QString &interface, QVariantMap fields, QStringList invalid, const QDBusMessage &message)
{
    if (interface != api && interface != root)
        return;
    fields.remove("Position");
    invalid.removeAll("Position");
    if (fields.isEmpty() && invalid.isEmpty())
        return;
    for (auto i = players.begin(); i != players.end(); ++i) {
        if (i->owner != message.service())
            continue;
        if (interface == root) {
            if (invalid.contains("DesktopEntry"))
                refreshDesktop(i.key());
            else if (fields.contains("DesktopEntry")) {
                i->desktopRevision = 0;
                i->desktop = fields.value("DesktopEntry").toString();
            }
            continue;
        }
        i->fields.insert(fields);
        // A signal can arrive between GetAll and its reply. The newer values win.
        if (i->revision)
            i->newer.insert(fields);
        for (const auto &name : invalid)
            i->fields.remove(name);
        if (!invalid.isEmpty() || (!i->revision && !i->fields.contains("PlaybackStatus")))
            refresh(i.key());
    }
    publish();
}

void Players::refreshDesktop(const QString &id)
{
    auto &player = players[id];
    const auto revision = player.desktopRevision = ++serial;
    auto get = QDBusMessage::createMethodCall(player.owner, path, props, "GetAll");
    get << root;
    ask(get, [this, id, revision](const QDBusMessage &reply) {
        auto i = players.find(id);
        if (i == players.end() || i->desktopRevision != revision)
            return;
        i->desktop = QDBusReply<QVariantMap>(reply).value().value("DesktopEntry").toString();
        publish();
    });
}

void Players::refresh(const QString &id)
{
    auto &player = players[id];
    player.newer.clear();
    const auto revision = player.revision = ++serial;
    auto get = QDBusMessage::createMethodCall(player.owner, path, props, "GetAll");
    get << api;
    ask(get, [this, id, revision](const QDBusMessage &reply) {
        auto i = players.find(id);
        if (i == players.end() || i->revision != revision)
            return;
        i->revision = 0;
        const QDBusReply<QVariantMap> fields(reply);
        if (fields.isValid()) {
            i->fields = fields.value();
            i->fields.insert(i->newer);
        }
        i->newer.clear();
        const bool initial = i->initial;
        i->initial = false;
        publish(initial);
    });
}

void Players::publish(bool initial)
{
    QMap<QString, QVariantMap> available;
    for (auto i = players.cbegin(); i != players.cend(); ++i) {
        if (i->fields.contains("PlaybackStatus")) {
            auto fields = i->fields;
            fields.insert("DesktopEntry", i->desktop);
            available.insert(i.key(), fields);
        }
    }
    const auto current = b.data.value("media").toMap().value("id").toString();
    // Slow startup replies still participate in the original name-order tie break.
    auto media = choose(available, initial ? QString() : current);
    if (!onPhone(media.value("id").toString())) {
        handoff.stop();
    } else if (!handedOff && !onPhone(current) && available.contains(current)) {
        // Usually the phone just has not noticed the pause yet. Stay put for now.
        if (!handoff.isActive())
            handoff.start();
        for (const auto &id : available.keys())
            if (onPhone(id))
                available.remove(id);
        media = choose(available, current);
    }
    if (!media.isEmpty())
        media.insert("pid", players.value(media.value("id").toString()).pid);
    if (media.value("id").toString() != current) {
        pendingVolume = -1;
        if (!systemAction) {
            ++lastAction;
            b.put("controlError", false);
        }
    }
    b.put("media", media);
}

QDBusMessage Players::request(const QString &command) const
{
    const auto media = b.data.value("media").toMap();
    const auto id = media.value("id").toString();
    if (!id.startsWith(root + '.'))
        return {};
    // Pin calls to the selected connection, not a later owner of its bus name.
    const auto destination = players.contains(id) ? players.value(id).owner : id;
    if (command == "louder" || command == "quieter") {
        const double volume = media.value("volume", -1).toDouble();
        if (volume < 0 || !std::isfinite(volume))
            return {};
        auto message = QDBusMessage::createMethodCall(destination, path, props, "Set");
        const double value = qBound(0., (pendingVolume < 0 ? volume : pendingVolume) + (command == "louder" ? .05 : -.05), 1.);
        message << api << QString("Volume") << QVariant::fromValue(QDBusVariant(value));
        return message;
    }
    static const QMap<QString, QString> methods {
        { "play", "PlayPause" }, { "prev", "Previous" }, { "next", "Next" }
    };
    if (!methods.contains(command) || !media.value(command).toBool())
        return {};
    return QDBusMessage::createMethodCall(destination, path, api, methods.value(command));
}

void Players::act(const QString &command)
{
    if (command == "sys+" || command == "sys-") {
        systemAction = true;
        pendingVolume = -1;
        const auto action = ++lastAction;
        auto *tool = new QProcess(this);
        auto finish = [this, action, tool](bool error) {
            tool->deleteLater();
            if (action == lastAction)
                b.put("controlError", error);
        };
        connect(tool, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
            finish(status != QProcess::NormalExit || code != 0);
        });
        connect(tool, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                finish(true);
        });
        QTimer::singleShot(3000, tool, &QProcess::kill);
        tool->start("wpctl", { "set-volume", "-l", "1.0", "@DEFAULT_AUDIO_SINK@", command == "sys+" ? "5%+" : "5%-" });
        return;
    }
    sendAction(request(command));
}

void Players::sendAction(const QDBusMessage &message)
{
    if (message.type() != QDBusMessage::MethodCallMessage)
        return;
    const auto id = b.data.value("media").toMap().value("id").toString();
    if (!players.contains(id) || players.value(id).owner.isEmpty())
        return;
    systemAction = false;
    const auto action = ++lastAction;
    if (message.member() == "Set")
        pendingVolume = message.arguments().last().value<QDBusVariant>().variant().toDouble();
    ask(message, [this, action, id](const QDBusMessage &reply) {
        if (action != lastAction)
            return;
        pendingVolume = -1;
        b.put("controlError", reply.type() == QDBusMessage::ErrorMessage);
        refresh(id);
    });
}

// MPRIS leaves Position out of PropertiesChanged. Query it only while visible,
// plus once on expansion, track change or pause. All times are microseconds.
void Players::syncTimeline()
{
    const auto mode = b.data.value("mode");
    const bool open = mode == "hover" || mode == "pinned";
    const auto media = b.data.value("media").toMap();
    const bool active = (open || lyricsVisible(b.data)) && media.value("length").toLongLong() > 0;
    const auto key = trackKey(media);
    const bool running = media.value("playing").toBool();
    if (tracking == active && timeline == key && playing == running)
        return;
    const bool switched = timeline != key;
    tracking = active;
    playing = running;
    timeline = key;
    ++positionToken;
    reading = false;
    positionTimer.stop();
    // GetAll can predate a track change; only use fresh position samples.
    if (!tracking || switched)
        b.put("position", -1LL);
    if (!tracking)
        return;
    readPosition();
    if (playing)
        positionTimer.start();
}

void Players::seeked(qlonglong value, const QDBusMessage &message)
{
    const auto id = b.data.value("media").toMap().value("id").toString();
    if (!players.contains(id) || players.value(id).owner != message.service())
        return;
    ++positionToken;
    reading = false;
    if (tracking)
        samplePosition(value);
}

void Players::samplePosition(qint64 value)
{
    // Backend suppresses equal writes, but seeking to the previous sample
    // (or a stalled player) must still reset the interpolated lyrics clock.
    if (lyricsVisible(b.data) && b.data.value("position") == value)
        b.put("positionRevision", ++serial);
    else
        b.put("position", value);
}

void Players::readPosition()
{
    const auto id = b.data.value("media").toMap().value("id").toString();
    const auto owner = players.value(id).owner;
    if (owner.isEmpty() || !tracking || reading)
        return;
    reading = true;
    auto get = QDBusMessage::createMethodCall(owner, path, props, "Get");
    get << api << QString("Position");
    ask(get, [this, token = positionToken, id](const QDBusMessage &reply) {
        if (token != positionToken)
            return;
        reading = false;
        const QDBusReply<QDBusVariant> result(reply);
        if (!result.isValid() || !players.contains(id))
            return;
        bool ok = false;
        const auto value = result.value().variant().toLongLong(&ok);
        samplePosition(ok ? value : -1);
    });
}

void Players::adjust(const QString &control, double value)
{
    const auto media = b.data.value("media").toMap();
    const auto id = media.value("id").toString();
    const auto owner = players.value(id).owner;
    const auto mode = b.data.value("mode");
    if ((mode != "hover" && mode != "pinned") || owner.isEmpty())
        return;
    if (control == "volume" && media.value("volume", -1).toDouble() >= 0) {
        auto message = QDBusMessage::createMethodCall(owner, path, props, "Set");
        message << api << QString("Volume") << QVariant::fromValue(QDBusVariant(value));
        sendAction(message);
    } else if (control == "position" && media.value("canSeek").toBool()) {
        const auto length = media.value("length").toLongLong();
        const auto target = qMin(length - 1, qRound64(value * length));
        const auto track = media.value("track").toString();
        const bool absolute = track.startsWith('/') && track != "/org/mpris/MediaPlayer2/TrackList/NoTrack"
            && QDBusObjectPath(track).path() == track;
        auto message = QDBusMessage::createMethodCall(owner, path, api, absolute ? "SetPosition" : "Seek");
        if (absolute)
            message << QVariant::fromValue(QDBusObjectPath(track)) << target;
        else {
            const auto current = b.data.value("position", -1).toLongLong();
            if (current < 0)
                return;
            message << qint64(target - current);
        }
        ++positionToken;
        reading = false;
        samplePosition(target);
        ask(message, [this, token = positionToken](const QDBusMessage &reply) {
            if (token != positionToken)
                return;
            b.put("controlError", reply.type() == QDBusMessage::ErrorMessage);
            readPosition();
        });
    }
}
