#include "backend.h"
#include "audio.h"
#include "meter.h"

#include <QtTest>
#include <cmath>
#include <cstring>

class AudioTests : public QObject {
    Q_OBJECT

    static QByteArray tone(int bin)
    {
        QByteArray pcm(2048, 0);
        for (int i = 0; i < 1024; ++i) {
            const qint16 sample = qRound(12000 * std::sin(2 * M_PI * bin * i / 1024));
            std::memcpy(pcm.data() + 2 * i, &sample, sizeof(sample));
        }
        return pcm;
    }

    QTemporaryDir tools;

    void fake(const QString &name, const QByteArray &body)
    {
        QFile file(tools.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QByteArray script = "#!/bin/bash\necho $$ >> \"$0.pids\"\n" + body + "\n";
        QCOMPARE(file.write(script), script.size());
        QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::ExeOwner | QFile::WriteOwner));
    }

    QList<QByteArray> pids(const QString &name) const
    {
        QFile file(tools.filePath(name + ".pids"));
        if (!file.open(QIODevice::ReadOnly))
            return {};
        auto lines = file.readAll().split('\n');
        lines.removeAll(QByteArray());
        return lines;
    }

    static bool running(const QByteArray &pid)
    {
        return QFile::exists("/proc/" + QString::fromLatin1(pid));
    }

private slots:
    void initTestCase()
    {
        // Even a missing test double must not connect to a real sound server.
        QVERIFY(tools.isValid());
        QVERIFY(qputenv("PULSE_SERVER", "unix:" + tools.filePath("absent").toUtf8()));
        QVERIFY(qputenv("PATH", tools.path().toUtf8()));
    }

    void init()
    {
        QTest::failOnWarning(QRegularExpression(".*QProcess.*"));
        for (const QString &file : QDir(tools.path()).entryList(QDir::Files))
            QVERIFY(QFile::remove(tools.filePath(file)));
        fake("pactl", R"(if [[ $1 == subscribe ]]; then read -r line; exit; fi
[[ $* == '-f json list sink-inputs' ]] || exit 1
printf '%s' '[{"index":4,"properties":{"application.name":"Discord"}},{"index":77,"properties":{"node.name":"spotify"}}]')");
        fake("parec", "[ \"$*\" = '--raw --device=@DEFAULT_MONITOR@ --client-name=HUM "
                      "--format=s16ne --rate=48000 --channels=1 --latency-msec=35 "
                      "--monitor-stream=77 --property=node.dont-fallback=true --property=node.dont-reconnect=true' ] || exit 1\n"
                      "printf '%2048s' ''\nread -r line");
    }

    void realSpectrum()
    {
        const QByteArray silence(2048, 0);
        const int bins[] = { 1, 2, 4, 6, 10, 15, 24, 39, 62, 99, 150, 236 };
        for (int band = 0; band < 12; ++band) {
            Meter meter;
            QVERIFY(meter.feed(silence.chopped(1)).isEmpty());
            const auto quiet = meter.feed(silence);
            QCOMPARE(quiet.value("pulse").toDouble(), 0.0);
            QCOMPARE(quiet.value("level").toDouble(), 0.0);
            const auto frame = meter.feed(tone(bins[band]));
            const auto bars = frame.value("bars").toList();
            QCOMPARE(bars.size(), 12);
            for (int i = 0; i < bars.size(); ++i) {
                QCOMPARE(bars[i].typeId(), QMetaType::Double);
                QVERIFY(bars[i].toDouble() >= 0 && bars[i].toDouble() <= 1);
                if (i != band)
                    QVERIFY(bars[i].toDouble() < bars[band].toDouble());
            }
            for (const auto key : { "pulse", "level" }) {
                QCOMPARE(frame.value(key).typeId(), QMetaType::Double);
                QVERIFY(frame.value(key).toDouble() > 0 && frame.value(key).toDouble() <= 1);
            }
            auto decay = meter.feed(silence);
            const auto height = decay.value("bars").toList()[band].toDouble();
            QVERIFY(height > 0 && height < bars[band].toDouble());
            for (int i = 1; i < 30; ++i)
                decay = meter.feed(silence);
            QCOMPARE(decay, quiet);
        }
    }

    void selectedBandsDrivePulseOnly()
    {
        Backend b;
        Audio audio(b);
        const int bins[] = {1, 2, 4, 6, 10, 15, 24, 39, 62, 99, 150, 236};
        auto play = [&](int mask, int band, int gain = 100) {
            b.put("cfg", QVariantMap{{"pulseBands", mask}, {"pulseSensitivity", gain}});
            audio.reset();
            audio.consume(tone(bins[band]));
            return b.data["frame"].toMap();
        };
        for (int band = 0; band < 12; ++band) {
            auto hit = play(1 << band, band);
            auto miss = play(4095 ^ (1 << band), band, 300);
            QVERIFY2(hit["pulse"].toDouble() > .7, qPrintable(QString::number(band)));
            QCOMPARE(miss["pulse"].toDouble(), 0.);
            QCOMPARE(miss["bars"], hit["bars"]);
            QCOMPARE(miss["level"], hit["level"]);
        }
        QCOMPARE(play(0, 1)["pulse"].toDouble(), 0.);
        QVERIFY(play(7, 1, 50)["pulse"].toDouble() < play(7, 1, 200)["pulse"].toDouble());
        play(7, 1);
        b.put("cfg", QVariantMap{{"pulseBands", 2048}, {"pulseSensitivity", 100}});
        audio.consume(tone(2));
        QCOMPARE(b.data["frame"].toMap()["pulse"].toDouble(), 0.);
        audio.consume(tone(236));
        QVERIFY(b.data["frame"].toMap()["pulse"].toDouble() > .7);
    }

    void peakModeIgnoresTrembling()
    {
        constexpr int size = Meter::frameBytes / 2, seconds = 8;
        constexpr double rate = 48000;
        // Kicks at a tempo, and a steady bass whose loudness trembles nine times a second.
        auto run = [&](double bpm, double kick, double bass, bool peakMode) {
            Meter meter;
            QList<double> pulses;
            for (int frame = 0; frame < seconds * rate / size; ++frame) {
                QByteArray pcm(Meter::frameBytes, Qt::Uninitialized);
                for (int i = 0; i < size; ++i) {
                    const double t = (frame * size + i) / rate;
                    const double into = bpm ? std::fmod(t, 60 / bpm) : 0;
                    const double value = kick * std::exp(-into * 14) * std::sin(2 * M_PI * 62 * into)
                        + bass * (.75 + .25 * std::sin(2 * M_PI * 9 * t)) * std::sin(2 * M_PI * 50 * t);
                    qToLittleEndian(qint16(32000 * qBound(-1., value, 1.)), pcm.data() + 2 * i);
                }
                pulses << meter.feed(pcm, 3, 150, peakMode).value("pulse").toDouble();
            }
            return pulses.mid(pulses.size() / 4); // Skip the start, where anything is a hit.
        };
        auto jumps = [](const QList<double> &pulses) {
            int count = 0;
            for (int i = 2; i < pulses.size(); ++i)
                count += pulses[i - 1] <= pulses[i - 2] && pulses[i] > pulses[i - 1] + .03;
            return count;
        };
        const double heard = seconds * .75;
        const auto trembling = run(0, 0, .5, true);
        QVERIFY2(jumps(run(0, 0, .5, false)) > 10, "the old way has to shake, or this proves nothing");
        QCOMPARE(jumps(trembling), 0);
        QCOMPARE(*std::max_element(trembling.begin(), trembling.end()), 0.);
        for (double bpm : {80., 120., 174.}) {
            for (double bass : {0., .22}) {
                const auto pulses = run(bpm, .75, bass, true);
                const double beats = heard * bpm / 60;
                const auto what = QString("%1 bpm, bass %2: %3 jumps for %4 beats").arg(bpm).arg(bass).arg(jumps(pulses)).arg(beats);
                // A beat may drown in the bass now and then; a wrong jump is worse.
                QVERIFY2(jumps(pulses) >= .9 * beats - 1 && jumps(pulses) <= beats + 1.5, qPrintable(what));
                QVERIFY(*std::max_element(pulses.begin(), pulses.end()) > .7);
                // It falls by the same amount every time.
                QList<double> falls;
                for (int i = pulses.size() / 2; i < pulses.size(); ++i) // Once the tempo is known.
                    if (pulses[i] > 0 && pulses[i] < pulses[i - 1])
                        falls << pulses[i - 1] - pulses[i];
                const auto [low, high] = std::minmax_element(falls.begin(), falls.end());
                QVERIFY2(*high - *low < .012, qPrintable(what));
            }
        }
    }

    void softHitAndBatchedFrames()
    {
        auto soft = tone(2);
        for (int i = 0; i < soft.size(); i += 2) {
            qint16 sample;
            std::memcpy(&sample, soft.data() + i, 2);
            sample /= 60;
            std::memcpy(soft.data() + i, &sample, 2);
        }
        Meter quiet, sensitive;
        QCOMPARE(quiet.feed(soft, 7, 50)["pulse"].toDouble(), 0.);
        QVERIFY(sensitive.feed(soft, 7, 200)["pulse"].toDouble() > 0);
        QCOMPARE(quiet.feed(soft, 7, 200)["pulse"].toDouble(), 0.);
        Backend b;
        Audio audio(b);
        audio.consume(tone(236)); // Defaults respond to bass, not treble.
        QCOMPARE(b.data["frame"].toMap()["pulse"].toDouble(), 0.);
        audio.consume(tone(2) + QByteArray(3 * Meter::frameBytes, 0));
        QVERIFY(b.data["frame"].toMap()["pulse"].toDouble() > .7);
    }

    void denseBassHits()
    {
        Meter meter;
        auto strong = tone(2);
        auto bed = strong;
        for (int i = 0; i < bed.size(); i += 2) {
            qint16 sample;
            std::memcpy(&sample, bed.data() + i, 2);
            sample = qRound(sample * .68);
            std::memcpy(bed.data() + i, &sample, 2);
        }
        for (int i = 0; i < 40; ++i)
            meter.feed(bed);
        int hits = 0;
        for (int i = 0; i < 16; ++i) {
            const double peak = meter.feed(strong)["pulse"].toDouble();
            meter.feed(strong);
            meter.feed(bed);
            const double valley = meter.feed(bed)["pulse"].toDouble();
            if (peak > .7 && valley < .5 * peak)
                ++hits;
        }
        QCOMPARE(hits, 16);
    }

    void sustainedBassDoesNotPulseAgain()
    {
        Meter meter;
        const auto bass = tone(2);
        double previous = meter.feed(bass).value("pulse").toDouble();
        QVERIFY(previous > 0);
        for (int i = 0; i < 30; ++i) {
            const auto pulse = meter.feed(bass).value("pulse").toDouble();
            QVERIFY(pulse <= previous);
            previous = pulse;
        }
        QCOMPARE(previous, 0.0);
        for (int i = 0; i < 30; ++i)
            meter.feed(QByteArray(2048, 0));
        QVERIFY(meter.feed(bass).value("pulse").toDouble() > 0);
    }

    void monitorOnly()
    {
        Backend b;
        Audio audio(b);
        QCOMPARE(audio.args(77).filter("--device"), QStringList { "--device=@DEFAULT_MONITOR@" });
        QVERIFY(audio.args(77).contains("--monitor-stream=77"));
        QVERIFY(audio.args(77).contains("--property=node.dont-reconnect=true"));
        const auto pcm = tone(4);
        audio.consume(pcm.first(1023));
        QVERIFY(b.data["frame"].toMap().isEmpty());
        audio.consume(pcm.sliced(1023));
        const auto first = b.data["frame"].toMap();
        QCOMPARE(first.value("level").toDouble(), Meter().feed(pcm).value("level").toDouble());
        QCOMPARE(first.value("bars").toList().size(), 12);
        audio.reset();
        QVERIFY(b.data["frame"].toMap().isEmpty());
        const QByteArray silence(2048, 0);
        audio.consume(pcm.repeated(10) + silence + pcm.first(1));
        QCOMPARE(b.data["frame"].toMap(), Meter().feed(silence));
        audio.consume(pcm.sliced(1));
        QCOMPARE(b.data["frame"].toMap(), first);
    }

    void noMixWhenPlayerMissingOrAmbiguous()
    {
        Backend b;
        Audio audio(b);
        b.command("toggle");
        QTest::qWait(150);
        QVERIFY(pids("parec").isEmpty());
        fake("pactl", R"(if [[ $1 == subscribe ]]; then read -r line; exit; fi
printf '%s' '[{"index":8,"properties":{"application.name":"Spotify"}},{"index":9,"properties":{"application.name":"Spotify"}}]')");
        b.put("media", player());
        QTRY_VERIFY_WITH_TIMEOUT(pids("pactl").size() >= 2, 800);
        QTest::qWait(120);
        QVERIFY(pids("parec").isEmpty());
        QVERIFY(b.data["frame"].toMap().isEmpty());
    }

    static QVariantMap player() {
        return {{"id", "org.mpris.MediaPlayer2.spotify"}, {"desktop", "spotify"}, {"playing", true}};
    }

    void switchPauseAndConflictingInstance()
    {
        fake("pactl", R"(if [[ $1 == subscribe ]]; then read -r line; exit; fi
printf '%s' '[{"index":8,"properties":{"application.name":"Spotify","application.process.id":"51"}},{"index":77,"properties":{"node.name":"Studio","application.process.id":"37"}},{"index":98,"properties":{"media.role":"game","application.process.id":"37"}}]')");
        Backend b;
        auto m = player();
        m["pid"] = 37;
        b.put("media", m);
        Audio audio(b);
        b.command("toggle");
        QTRY_VERIFY_WITH_TIMEOUT(!b.data["frame"].toMap().isEmpty(), 700);
        m["playing"] = false;
        b.put("media", m);
        QVERIFY(b.data["frame"].toMap().isEmpty());
        QTRY_VERIFY(!running(pids("parec").first()));
        m["playing"] = true;
        m["pid"] = 52; // Another instance owns the only same-name stream.
        b.put("media", m);
        QTRY_VERIFY_WITH_TIMEOUT(pids("pactl").size() >= 4, 600);
        QTest::qWait(100);
        QCOMPARE(pids("parec").size(), 1);
        m["id"] = "org.mpris.MediaPlayer2.studio";
        m["desktop"] = "Studio";
        m["pid"] = 37;
        b.put("media", m);
        QTRY_VERIFY_WITH_TIMEOUT(!b.data["frame"].toMap().isEmpty(), 700);
        QCOMPARE(pids("parec").size(), 2);
    }

    void browserAudioProcess()
    {
        // Chromium browsers own MPRIS in the main process and play from a child.
        fake("browser", "( /usr/bin/sleep 8; : ) &\necho $! > \"$0.child\"\n"
                        "/usr/bin/sleep 8 &\necho $! > \"$0.other\"\nwait");
        QProcess browser;
        browser.start(tools.filePath("browser"), QStringList());
        QVERIFY(browser.waitForStarted());
        auto pid = [&](const QString &name) {
            QFile f(tools.filePath("browser." + name));
            return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed() : QByteArray();
        };
        QTRY_VERIFY(!pid("child").isEmpty() && !pid("other").isEmpty());
        auto streams = [&](const QByteArray &process) {
            fake("pactl", "if [[ $1 == subscribe ]]; then read -r line; exit; fi\n"
                "printf '%s' '[{\"index\":77,\"properties\":{\"application.name\":\"Browser\","
                "\"application.process.id\":\"" + process + "\"}}]'");
        };
        auto m = player();
        m["id"] = "org.mpris.MediaPlayer2.browser.instance1";
        m["desktop"] = "browser";
        m["pid"] = browser.processId();
        {
            // A different program started by the browser, such as a game, is not it.
            streams(pid("other"));
            Backend b;
            b.put("media", m);
            Audio audio(b);
            b.command("toggle");
            QTRY_VERIFY_WITH_TIMEOUT(pids("pactl").size() >= 2, 800);
            QTest::qWait(150);
            QVERIFY(pids("parec").isEmpty());
        }
        streams(pid("child"));
        Backend b;
        b.put("media", m);
        Audio audio(b);
        b.command("toggle");
        QTRY_VERIFY_WITH_TIMEOUT(!b.data["frame"].toMap().isEmpty(), 1000);
        browser.kill();
        browser.waitForFinished();
    }

    void mixesAllStreamsOfThePlayer()
    {
        // A browser with two tabs has two streams, and nothing tells which one MPRIS means.
        QFile pcm(tools.filePath("tone"));
        QVERIFY(pcm.open(QIODevice::WriteOnly));
        pcm.write(tone(4).repeated(20));
        pcm.close();
        fake("pactl", R"(if [[ $1 == subscribe ]]; then read -r line; exit; fi
printf '%s' '[{"index":8,"properties":{"application.process.id":"37"}},{"index":9,"properties":{"application.process.id":"37"}},{"index":10,"properties":{"application.process.id":"51"}}]')");
        // The quiet tab sends silence, or nothing at all.
        for (const QByteArray quiet : {"printf '%40960s' '' | /usr/bin/tr ' ' '\\0'", ":"}) {
            QFile::remove(tools.filePath("parec.pids"));
            fake("parec", "echo \"$*\" >> \"$0.args\"\ncase \"$*\" in *monitor-stream=8\\ *) " + quiet
                + ";; *) /usr/bin/cat \"${0%/*}/tone\";; esac\nread -r line");
            Backend b;
            auto m = player();
            m["pid"] = 37;
            b.put("media", m);
            Audio audio(b);
            b.command("toggle");
            QTRY_VERIFY_WITH_TIMEOUT(b.data["frame"].toMap()["level"].toDouble() > 0.05, 1000);
            QCOMPARE(pids("parec").size(), 2);
            QFile args(tools.filePath("parec.args"));
            QVERIFY(args.open(QIODevice::ReadOnly));
            QVERIFY(!args.readAll().contains("monitor-stream=10 "));
        }
    }

    void visibleOnly()
    {
        Backend b;
        b.put("media", player());
        QByteArray last;
        {
            Audio audio(b);
            b.put("hover", true);
            QVERIFY(pids("parec").isEmpty());
            b.command("toggle");
            QTRY_VERIFY_WITH_TIMEOUT(b.data["frame"].toMap()["level"].toDouble() > 0, 1000);
            QCOMPARE(pids("parec").size(), 1);
            const auto pid = pids("parec").first();
            b.command("enter");
            b.command("expand");
            QTRY_VERIFY_WITH_TIMEOUT(b.data["frame"].toMap().isEmpty(), 700);
            QVERIFY(running(pid));
            QCOMPARE(pids("parec").size(), 1);
            QVERIFY(!b.data["audioError"].toBool());
            b.command("toggle");
            QTRY_VERIFY_WITH_TIMEOUT(!running(pid), 500);
            b.command("toggle");
            QTRY_VERIFY_WITH_TIMEOUT(!b.data["frame"].toMap().isEmpty(), 1000);
            QCOMPARE(pids("parec").size(), 2);
            last = pids("parec").last();
        }
        QVERIFY(!running(last));
    }

    void serverUnavailable()
    {
        fake("parec", "[ \"$2\" = '--device=@DEFAULT_MONITOR@' ] || exit 1\n"
                      "[ -f \"$0.ready\" ] || exit 1\nprintf '%2048s' ''\nread -r line");
        Backend b;
        b.put("media", player());
        b.command("expand");
        Audio audio(b);
        QTRY_VERIFY_WITH_TIMEOUT(b.data["audioError"].toBool(), 500);
        QVERIFY(b.data["frame"].toMap().isEmpty());
        QCOMPARE(pids("parec").size(), 1);
        QFile ready(tools.filePath("parec.ready"));
        QVERIFY(ready.open(QIODevice::WriteOnly));
        QTRY_VERIFY_WITH_TIMEOUT(!b.data["audioError"].toBool(), 2500);
        QVERIFY(!b.data["frame"].toMap().isEmpty());
        QCOMPARE(pids("parec").size(), 2);
    }

    void missingTool()
    {
        QVERIFY(QFile::remove(tools.filePath("parec")));
        Backend b;
        b.put("media", player());
        Audio audio(b);
        b.command("toggle");
        QTRY_VERIFY_WITH_TIMEOUT(b.data["audioError"].toBool(), 500);
        b.command("toggle");
        QVERIFY(!b.data["audioError"].toBool());
        QVERIFY(b.data["frame"].toMap().isEmpty());
    }

    void fastToggleAndQuit()
    {
        Backend b;
        b.put("media", player());
        {
            Audio audio(b);
            QSignalSpy changes(&b, &Backend::changed);
            for (int i = 0; i < 21; ++i)
                b.command("toggle");
            QTRY_VERIFY_WITH_TIMEOUT(!b.data["frame"].toMap().isEmpty(), 750);
            QVERIFY(!b.data["audioError"].toBool());
            QCOMPARE(changes.size(), 22);
            b.command("toggle");
            QVERIFY(b.data["frame"].toMap().isEmpty());
            b.command("toggle");
        }
    }

    void cleanup()
    {
        for (auto tool : { "parec", "pactl" }) {
            for (const auto &pid : pids(tool))
                QVERIFY(!running(pid));
        }
    }

    void serverChangeRestartsMonitor()
    {
        fake("pactl", "if [[ $1 != subscribe ]]; then echo '[{\"index\":77,\"properties\":{\"node.name\":\"spotify\"}}]'; exit; fi\n"
                      "echo $$ > \"$0.watcher\"\n"
                      "[ \"$*\" = subscribe ] && [ \"$LC_ALL\" = C ] || exit 1\n"
                      "echo \"Event 'change' on source #1\"\nread -t 0.1 -r line\n"
                      "echo \"Event 'change' on server #0\"\n"
                      "echo \"Event 'change' on server #0\"\nread -r line");
        Backend b;
        b.put("media", player());
        Audio audio(b);
        bool failed = false;
        connect(&b, &Backend::changed, this, [&] { failed |= b.data["audioError"].toBool(); });
        b.command("toggle");
        QTRY_COMPARE_WITH_TIMEOUT(pids("parec").size(), 2, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(!b.data["frame"].toMap().isEmpty(), 500);
        QVERIFY(!failed);
        QVERIFY(!running(pids("parec").first()));
        QFile subscriber(tools.filePath("pactl.watcher"));
        QVERIFY(subscriber.open(QIODevice::ReadOnly));
        const auto watcher = subscriber.readAll().trimmed();
        QVERIFY(running(watcher));
        b.command("toggle");
        QTRY_VERIFY_WITH_TIMEOUT(!running(watcher), 500);
    }

    void quitWhileStarting()
    {
        Backend b;
        b.put("media", player());
        QElapsedTimer clock;
        clock.start();
        {
            Audio audio(b);
            b.command("toggle");
        }
        QVERIFY(clock.elapsed() < 500);
    }
};

QTEST_GUILESS_MAIN(AudioTests)
#include "audio_tests.moc"
