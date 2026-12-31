#include "audio.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

namespace {
// Command name and parent of a process.
QPair<QByteArray, qint64> process(qint64 pid)
{
    QFile file(QString("/proc/%1/stat").arg(pid));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const auto stat = file.readAll(); // "pid (name) state parent ...", and the name may hold anything.
    const auto open = stat.indexOf('('), close = stat.lastIndexOf(')');
    if (open < 0 || close < open)
        return {};
    return {stat.mid(open + 1, close - open - 1), stat.mid(close + 2).split(' ').value(1).toLongLong()};
}

// Browsers play from a child of the process that owns MPRIS. The names must
// match too: a game started from the browser is also its child.
bool childOf(qint64 pid, qint64 player)
{
    const auto name = process(player).first;
    for (int depth = 0; depth < 8 && pid > 1 && !name.isEmpty(); ++depth) {
        const auto [own, parent] = process(pid);
        if (own != name)
            return false;
        if (parent == player)
            return true;
        pid = parent;
    }
    return false;
}

// Pulse clients may have no process id (notably Spotify on PipeWire).
// Prefer a unique PID; otherwise require an exact app identity, never a substring.
QList<qint64> matchStreams(const QJsonArray &inputs, const QStringList &source)
{
    const auto pid = source.value(2);
    QStringList names {source.value(0).section('.', 3, 3), source.value(1)};
    names.removeAll(QString());
    QList<qint64> byPid, byChild, byName;
    for (const auto &item : inputs) {
        const auto obj = item.toObject();
        const auto index = obj["index"].toInteger(-1);
        if (index < 0 || index >= 0xffffffffLL || obj["corked"].toBool() || obj["mute"].toBool())
            continue;
        const auto props = obj["properties"].toObject();
        const auto role = props["media.role"].toString().toLower();
        if (role == "event" || role == "notification" || role == "phone" || role == "game")
            continue;
        const auto clientPid = props["application.process.id"].toVariant().toString();
        if (pid.toLongLong() > 0 && clientPid.toLongLong() > 0) {
            if (pid == clientPid) byPid << index;
            else if (childOf(clientPid.toLongLong(), pid.toLongLong())) byChild << index;
            continue; // An explicit conflict is stronger evidence than a matching name.
        }
        for (auto key : {"application.name", "node.name", "application.process.binary", "application.id"}) {
            if (names.contains(props[key].toString(), Qt::CaseInsensitive)) {
                byName << index;
                break;
            }
        }
    }
    // Everything the player's own process plays is the player. A shared name may
    // belong to another program, so that must be unique.
    if (byPid.isEmpty() && byChild.isEmpty())
        return byName.size() == 1 ? byName : QList<qint64> {};
    return byPid.isEmpty() ? byChild : byPid;
}
}

Audio::Audio(Backend &owner) : b(owner), feed(owner)
{
    idle.setSingleShot(true);
    connect(&idle, &QTimer::timeout, this, &Audio::reset);
    probe.setSingleShot(true);
    connect(&probe, &QTimer::timeout, this, &Audio::discover);
    deadline.setSingleShot(true);
    connect(&deadline, &QTimer::timeout, &lookup, &QProcess::kill);
    lookup.setStandardErrorFile(QProcess::nullDevice());
    connect(&lookup, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        deadline.stop();
        const auto doc = QJsonDocument::fromJson(lookup.readAllStandardOutput());
        if (!active) return;
        if (requested != source) {
            probe.start(0);
            return;
        }
        const bool ok = status == QProcess::NormalExit && !code && doc.isArray();
        select(ok ? matchStreams(doc.array(), source) : QList<qint64> {});
        if (!ok) b.put("audioError", true);
        if (!probe.isActive()) probe.start(streams.isEmpty() ? 1800 : 15000);
    });
    connect(&lookup, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || !active) return;
        deadline.stop();
        select({});
        b.put("audioError", true);
        probe.start(2000);
    });
    for (auto &recorder : recorders) {
        setup(recorder, "parec", {}, &recorder);
        connect(&recorder, &QProcess::readyReadStandardOutput, this, [this, &recorder] {
            const auto bytes = recorder.readAllStandardOutput();
            if (active && recorder.index >= 0 && !recorder.stopping) {
                idle.start(350);
                recorder.pcm += bytes;
                mix();
                b.put("audioError", false);
            }
        });
    }
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    events.setProcessEnvironment(env);
    setup(events, "pactl", { "subscribe" });
    connect(&events, &QProcess::readyReadStandardOutput, this, [this] {
        while (events.canReadLine()) {
            const auto line = events.readLine();
            if (!active || events.stopping) continue;
            if (line.contains("on server")) {
                select({});
                probe.start(250);
            } else if (line.contains("on sink-input")) {
                if (line.contains("'remove'")) {
                    auto left = streams;
                    if (left.removeAll(line.trimmed().split('#').last().toLongLong()))
                        select(left);
                }
                if (!probe.isActive() || probe.remainingTime() > 90) probe.start(90);
            }
        }
    });
    connect(&b, &Backend::changed, this, &Audio::sync);
    sync();
}

void Audio::discover()
{
    if (!active) return;
    if (lookup.state() != QProcess::NotRunning) {
        probe.start(100);
        return;
    }
    requested = source;
    deadline.start(2000);
    lookup.start("pactl", {"-f", "json", "list", "sink-inputs"});
}

void Audio::select(QList<qint64> next)
{
    next = next.mid(qMax<qsizetype>(0, next.size() - qsizetype(std::size(recorders)))); // Newest last.
    if (streams == next) return;
    streams = next;
    for (auto &recorder : recorders) {
        if (recorder.index < 0 || next.removeAll(recorder.index))
            continue; // Leave the streams that stay alone.
        recorder.index = -1;
        recorder.pcm.clear();
        recorder.stop();
    }
    for (auto &recorder : recorders) {
        if (recorder.index >= 0 || next.isEmpty())
            continue;
        recorder.index = next.takeFirst();
        if (!recorder.stopping) recorder.start("parec", args(recorder.index));
    }
    if (streams.isEmpty()) reset();
}

void Audio::mix()
{
    // Wait up to 100 ms for the slowest stream, then count it as silent.
    constexpr qsizetype patience = 48000 / 10 * 2;
    qsizetype shortest = -1, longest = 0;
    for (const auto &recorder : recorders) {
        if (recorder.index < 0) continue;
        shortest = shortest < 0 ? recorder.pcm.size() : qMin(shortest, recorder.pcm.size());
        longest = qMax(longest, recorder.pcm.size());
    }
    const auto count = qMax(shortest, longest - patience) / 2;
    if (count <= 0) return;
    QList<int> sum(count, 0);
    for (auto &recorder : recorders) {
        const auto own = qMin(count, recorder.pcm.size() / 2);
        for (qsizetype i = 0; i < own; ++i)
            sum[i] += qFromLittleEndian<qint16>(recorder.pcm.constData() + 2 * i);
        recorder.pcm.remove(0, 2 * own);
    }
    QByteArray mixed(2 * count, Qt::Uninitialized);
    for (qsizetype i = 0; i < count; ++i)
        qToLittleEndian(qint16(qBound(-32768, sum[i], 32767)), mixed.data() + 2 * i);
    consume(mixed);
}

void Audio::setup(Worker &worker, const QString &program, const QStringList &arguments, Recorder *recorder)
{
    worker.setProgram(program);
    worker.setArguments(arguments);
    worker.setStandardErrorFile(QProcess::nullDevice());
    worker.retry.setSingleShot(true);
    connect(&worker.retry, &QTimer::timeout, this, [this, &worker] {
        if (active && !worker.stopping) worker.start();
    });
    auto stopped = [this, &worker, recorder] {
        const bool expected = worker.stopping;
        worker.stopping = false;
        if (!active) return;
        if (&worker == &events) {
            worker.retry.start(expected ? 0 : 1500);
        } else if (expected) {
            if (recorder->index >= 0) recorder->start("parec", args(recorder->index));
        } else if (recorder->index >= 0) {
            auto left = streams;
            left.removeAll(recorder->index);
            select(left);
            b.put("audioError", left.isEmpty());
            probe.start(1200); // Resolve again; a recycled index may belong to a game.
        }
    };
    connect(&worker, &QProcess::finished, this, stopped);
    connect(&worker, &QProcess::errorOccurred, this, [stopped](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) stopped();
    });
}

void Audio::Worker::stop()
{
    retry.stop();
    stopping = state() != QProcess::NotRunning;
    if (stopping) kill();
}

void Audio::sync()
{
    const auto media = b.data.value("media").toMap();
    const auto id = media.value("id").toString();
    QStringList next;
    if (b.data.value("mode") != "hidden" && media.value("playing").toBool() && !id.isEmpty())
        next = QStringList{id, media.value("desktop").toString(), media.value("pid").toString()};
    if (source == next) return;
    source = next;
    active = !source.isEmpty();
    probe.stop();
    select({});
    b.put("audioError", false);
    if (!active) {
        events.stop();
        if (lookup.state() != QProcess::NotRunning) lookup.kill();
    } else {
        if (events.state() == QProcess::NotRunning && !events.retry.isActive()) events.start();
        probe.start(0);
    }
}

Audio::~Audio()
{
    QList<QProcess *> workers {&lookup, &events};
    for (auto &recorder : recorders)
        workers << &recorder;
    for (auto *worker : std::as_const(workers)) {
        worker->disconnect(this);
        if (worker->state() != QProcess::NotRunning) {
            worker->kill();
            worker->waitForFinished(250);
        }
    }
}

QStringList Audio::args(qint64 index)
{
    return { "--raw", "--device=@DEFAULT_MONITOR@", "--client-name=HUM",
        "--format=s16ne", "--rate=48000", "--channels=1", "--latency-msec=35",
        "--monitor-stream=" + QString::number(index), "--property=node.dont-fallback=true",
        "--property=node.dont-reconnect=true" };
}

void Audio::consume(const QByteArray &chunk)
{
    feed.consume(chunk);
}

void Audio::reset()
{
    idle.stop();
    feed.reset();
}
