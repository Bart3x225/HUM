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
        fake("pactl", "read -r line");
        fake("parec", "[ \"$*\" = '--raw --device=@DEFAULT_MONITOR@ --client-name=HuM "
                      "--format=s16ne --rate=48000 --channels=1 --latency-msec=35 "
                      "--property=stream.capture.sink=true --property=node.dont-reconnect=true' ] || exit 1\n"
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
        QCOMPARE(audio.args().filter("--device"), QStringList { "--device=@DEFAULT_MONITOR@" });
        QVERIFY(audio.args().contains("--property=stream.capture.sink=true"));
        QVERIFY(audio.args().contains("--property=node.dont-reconnect=true"));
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

    void visibleOnly()
    {
        Backend b;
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
        fake("pactl", "[ \"$*\" = subscribe ] && [ \"$LC_ALL\" = C ] || exit 1\n"
                      "echo \"Event 'change' on source #1\"\nread -t 0.1 -r line\n"
                      "echo \"Event 'change' on server #0\"\n"
                      "echo \"Event 'change' on server #0\"\nread -r line");
        Backend b;
        Audio audio(b);
        bool failed = false;
        connect(&b, &Backend::changed, this, [&] { failed |= b.data["audioError"].toBool(); });
        b.command("toggle");
        QTRY_COMPARE_WITH_TIMEOUT(pids("parec").size(), 2, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(!b.data["frame"].toMap().isEmpty(), 500);
        QVERIFY(!failed);
        QVERIFY(!running(pids("parec").first()));
        QCOMPARE(pids("pactl").size(), 1);
        const auto watcher = pids("pactl").first();
        QVERIFY(running(watcher));
        b.command("toggle");
        QTRY_VERIFY_WITH_TIMEOUT(!running(watcher), 500);
    }

    void quitWhileStarting()
    {
        Backend b;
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
