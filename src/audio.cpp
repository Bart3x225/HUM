#include "audio.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {
// Pulse clients may have no process id (notably Spotify on PipeWire).
// Prefer a unique PID; otherwise require an exact app identity, never a substring.
qint64 matchStream(const QJsonArray &inputs, const QStringList &source)
{
    const auto pid = source.value(2);
    QStringList names {source.value(0).section('.', 3, 3), source.value(1)};
    names.removeAll(QString());
    QList<qint64> byPid, byName;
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
            continue; // An explicit conflict is stronger evidence than a matching name.
        }
        for (auto key : {"application.name", "node.name", "application.process.binary", "application.id"}) {
            if (names.contains(props[key].toString(), Qt::CaseInsensitive)) {
                byName << index;
                break;
            }
        }
    }
    const auto &matches = byPid.isEmpty() ? byName : byPid;
    return matches.size() == 1 ? matches.first() : -1;
}
}

Audio::Audio(Backend &owner) : b(owner)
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
        select(ok ? matchStream(doc.array(), source) : -1);
        if (!ok) b.put("audioError", true);
        if (!probe.isActive()) probe.start(stream < 0 ? 1800 : 15000);
    });
    connect(&lookup, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || !active) return;
        deadline.stop();
        select(-1);
        b.put("audioError", true);
        probe.start(2000);
    });
    setup(recorder, "parec", {});
    connect(&recorder, &QProcess::readyReadStandardOutput, this, [this] {
        const auto bytes = recorder.readAllStandardOutput();
        if (active && stream >= 0 && !recorder.stopping) {
            idle.start(350);
            consume(bytes);
            b.put("audioError", false);
        }
    });
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    events.setProcessEnvironment(env);
    setup(events, "pactl", { "subscribe" });
    connect(&events, &QProcess::readyReadStandardOutput, this, [this] {
        while (events.canReadLine()) {
            const auto line = events.readLine();
            if (!active || events.stopping) continue;
            if (line.contains("on server")) {
                select(-1);
                probe.start(250);
            } else if (line.contains("on sink-input")) {
                if (line.contains("'remove'") && line.trimmed().endsWith("#" + QByteArray::number(stream)))
                    select(-1);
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

void Audio::select(qint64 index)
{
    if (stream == index) return;
    stream = index;
    recorder.stop();
    reset();
    if (stream >= 0 && !recorder.stopping) recorder.start("parec", args(stream));
}

void Audio::setup(Worker &worker, const QString &program, const QStringList &arguments)
{
    worker.setProgram(program);
    worker.setArguments(arguments);
    worker.setStandardErrorFile(QProcess::nullDevice());
    worker.retry.setSingleShot(true);
    connect(&worker.retry, &QTimer::timeout, this, [this, &worker] {
        if (active && !worker.stopping) worker.start();
    });
    auto stopped = [this, &worker] {
        const bool expected = worker.stopping;
        worker.stopping = false;
        if (!active) return;
        if (&worker == &events) {
            worker.retry.start(expected ? 0 : 1500);
        } else if (expected) {
            if (stream >= 0) recorder.start("parec", args(stream));
        } else {
            stream = -1;
            reset();
            b.put("audioError", true);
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
    select(-1);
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
    for (auto *worker : {&lookup, static_cast<QProcess *>(&recorder), static_cast<QProcess *>(&events)}) {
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
    constexpr int size = Meter::frameBytes;
    buffer += chunk;
    const auto frames = buffer.size() / size;
    if (!frames)
        return;

    // Drop stale frames after a stall without losing the partial sample at the end.
    QVariantMap last;
    const auto cfg = b.data.value("cfg").toMap();
    const int mask = cfg.value("pulseBands", 3).toInt();
    const int sensitivity = cfg.value("pulseSensitivity", 150).toInt();
    double peak = 0;
    for (auto i = frames > 4 ? frames - 1 : 0; i < frames; ++i) {
        last = meter.feed(QByteArrayView(buffer).sliced(i * size, size), mask, sensitivity);
        peak = qMax(peak, last.value("pulse").toDouble());
    }
    if (!last.isEmpty()) last["pulse"] = peak;
    buffer.remove(0, frames * size);
    b.put("frame", last);
}

void Audio::reset()
{
    idle.stop();
    buffer.clear();
    meter.reset();
    b.put("frame", QVariantMap {});
}
