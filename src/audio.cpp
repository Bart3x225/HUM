#include "audio.h"

Audio::Audio(Backend &owner) : b(owner)
{
    idle.setSingleShot(true);
    connect(&idle, &QTimer::timeout, this, &Audio::reset);

    setup(recorder, "parec", args());
    connect(&recorder, &QProcess::readyReadStandardOutput, this, [this] {
        const auto bytes = recorder.readAllStandardOutput();
        if (active && !recorder.stopping) {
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
            if (active && !events.stopping && line.contains("on server")) {
                // Reopen the default monitor once the output switch has settled.
                recorder.stop();
                recorder.retry.start(300);
                reset();
            }
        }
    });
    connect(&b, &Backend::changed, this, &Audio::sync);
    sync();
}

void Audio::setup(Worker &worker, const QString &program, const QStringList &arguments)
{
    worker.setProgram(program);
    worker.setArguments(arguments);
    worker.setStandardErrorFile(QProcess::nullDevice());
    worker.retry.setSingleShot(true);
    connect(&worker.retry, &QTimer::timeout, this, [this, &worker] {
        if (active && !worker.stopping)
            worker.start();
    });
    auto stopped = [this, &worker] {
        const bool expected = worker.stopping;
        worker.stopping = false;
        if (!active || worker.retry.isActive())
            return;
        // If shown again during shutdown, wait for the old child before restarting.
        worker.retry.start(expected ? 0 : 1500);
        if (!expected && &worker == &recorder) {
            reset();
            b.put("audioError", true);
        }
    };
    connect(&worker, &QProcess::finished, this, stopped);
    connect(&worker, &QProcess::errorOccurred, this, [stopped](QProcess::ProcessError error) {
        // Failed starts are the one case where QProcess won't emit finished().
        if (error == QProcess::FailedToStart)
            stopped();
    });
}

void Audio::Worker::stop()
{
    retry.stop();
    stopping = state() != QProcess::NotRunning;
    if (stopping)
        kill();
}

void Audio::sync()
{
    const auto mode = b.data.value("mode").toString();
    const bool visible = mode == "compact" || mode == "pinned" || mode == "hover";
    if (active == visible)
        return;
    active = visible;
    for (auto *worker : { &events, &recorder }) {
        if (!active)
            worker->stop();
        else if (!worker->stopping)
            worker->start();
    }
    if (!active) {
        b.put("audioError", false);
        reset();
    }
}

Audio::~Audio()
{
    // The event loop may already be gone. Reap only at teardown, never on hide.
    for (auto *worker : { &recorder, &events }) {
        worker->disconnect(this);
        worker->stop();
    }
    for (auto *worker : { &recorder, &events }) {
        if (worker->state() != QProcess::NotRunning)
            worker->waitForFinished(250);
    }
}

QStringList Audio::args()
{
    // Never retry with an unspecified device: the default source may be a microphone.
    return { "--raw", "--device=@DEFAULT_MONITOR@", "--client-name=HuM",
        "--format=s16ne", "--rate=48000", "--channels=1", "--latency-msec=35",
        // On PipeWire, also request sink-only links and a fresh stream on unplug.
        "--property=stream.capture.sink=true", "--property=node.dont-reconnect=true" };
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
    const int mask = cfg.value("pulseBands", 7).toInt();
    const int sensitivity = cfg.value("pulseSensitivity", 100).toInt();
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
