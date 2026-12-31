#include "autostart.h"
#include "backend.h"
#include "prefs.h"
#include "windows/apps.h"
#include "windows/audio.h"
#include "windows/focus.h"
#include "windows/hotkeys.h"
#include "windows/ipc.h"
#include "windows/players.h"
#include "windows/volume.h"

#include <QPainter>
#include <QtTest>
#include <unknwn.h>
#include <mmsystem.h>
#include <systemmediatransportcontrolsinterop.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Storage.h>
#include <thread>

namespace Controls = winrt::Windows::Media;
using WinPlayersSession = WinPlayers::Session;

class WindowsTests : public QObject {
    Q_OBJECT

    static WinPlayersSession session(const char *status, const char *title)
    {
        WinPlayersSession s;
        s.fields = {{"PlaybackStatus", status}, {"CanControl", true}, {"CanPlay", true}, {"CanPause", true},
                    {"CanSeek", true}, {"DesktopEntry", "Player"},
                    {"Metadata", QVariantMap {{"xesam:title", title}, {"mpris:length", 200000000LL}}}};
        return s;
    }

    // Two seconds of 440 Hz, broken into beats.
    static QByteArray tone()
    {
        QByteArray wav;
        constexpr int count = 48000 * 2;
        QDataStream out(&wav, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        out.writeRawData("RIFF", 4);
        out << quint32(36 + count * 2);
        out.writeRawData("WAVEfmt ", 8);
        out << quint32(16) << quint16(1) << quint16(1) << quint32(48000) << quint32(96000) << quint16(2) << quint16(16);
        out.writeRawData("data", 4);
        out << quint32(count * 2);
        for (int i = 0; i < count; ++i)
            out << qint16((i % 24000 < 18000 ? 8000 : 0) * std::sin(2 * M_PI * 440 * i / 48000));
        return wav;
    }

    struct Player {
        HWND window = nullptr;
        Controls::SystemMediaTransportControls controls {nullptr};
        QTemporaryDir dir;
        QString error;

        bool start()
        {
            using namespace Controls;
            window = CreateWindowExW(0, L"STATIC", L"HUM test player", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, nullptr,
                                     nullptr, GetModuleHandleW(nullptr), nullptr);
            QImage art(128, 128, QImage::Format_RGB32);
            art.fill(QColor("#d8563f"));
            const auto file = dir.filePath("cover.png");
            try {
                const auto interop = winrt::get_activation_factory<SystemMediaTransportControls,
                                                                   ISystemMediaTransportControlsInterop>();
                winrt::check_hresult(interop->GetForWindow(window, winrt::guid_of<SystemMediaTransportControls>(),
                                                           winrt::put_abi(controls)));
                controls.IsEnabled(true);
                controls.IsPlayEnabled(true);
                controls.IsPauseEnabled(true);
                controls.IsNextEnabled(true);
                controls.IsPreviousEnabled(true);
                const auto display = controls.DisplayUpdater();
                display.Type(MediaPlaybackType::Music);
                display.MusicProperties().Title(L"Midnight Sun");
                display.MusicProperties().Artist(L"Soft Focus");
                if (art.save(file)) {
                    // Wait on another thread: this one is a single-threaded apartment.
                    std::thread([&] {
                        winrt::init_apartment();
                        try {
                            const auto native = QDir::toNativeSeparators(file).toStdWString();
                            const auto stored = winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(native).get();
                            display.Thumbnail(winrt::Windows::Storage::Streams::RandomAccessStreamReference::CreateFromFile(stored));
                        } catch (const winrt::hresult_error &e) {
                            qWarning("cover: 0x%08x", quint32(e.code().value));
                        }
                    }).join();
                }
                display.Update();
                SystemMediaTransportControlsTimelineProperties time;
                time.EndTime(std::chrono::seconds(180));
                time.MaxSeekTime(std::chrono::seconds(180));
                time.Position(std::chrono::seconds(60));
                controls.UpdateTimelineProperties(time);
                controls.PlaybackStatus(MediaPlaybackStatus::Playing);
                return true;
            } catch (const winrt::hresult_error &e) {
                error = QString::number(quint32(e.code().value), 16);
                return false;
            }
        }
        ~Player()
        {
            if (window)
                DestroyWindow(window);
        }
    };

    // Asks Windows directly, without any HUM code.
    static bool systemHasCover()
    {
        bool found = false;
        std::thread([&] {
            winrt::init_apartment();
            try {
                const auto manager = Controls::Control::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
                for (const auto &session : manager.GetSessions())
                    found |= bool(session.TryGetMediaPropertiesAsync().get().Thumbnail());
            } catch (const winrt::hresult_error &e) {
                qWarning("media properties: 0x%08x", quint32(e.code().value));
            }
        }).join();
        return found;
    }

private slots:
    void autostartEntry()
    {
        QTemporaryDir d;
        Autostart entry(d.filePath("run.ini"));
        QVERIFY(!entry.enabled());
        QVERIFY(entry.setEnabled(true) && entry.enabled());
        const auto value = QSettings(d.filePath("run.ini"), QSettings::IniFormat).value("HUM").toString();
        QVERIFY(value.startsWith('"') && value.endsWith(".exe\" start") && !value.contains('/'));
        QVERIFY(entry.setEnabled(false) && !entry.enabled());
    }

    void shortcuts()
    {
        const QStringList own {"SHIFT+CTRL+ALT+F23", "CTRL+ALT+F23"};
        Hotkeys keys([](int) { });
        if (!keys.set(own).isEmpty())
            QSKIP("Those test shortcuts are taken here");
        // The settings window is another process, so our own keys look taken to it.
        QVERIFY(Hotkeys::occupied({}).contains(own.first()));
        QVERIFY(!Hotkeys::occupied(own).contains(own.first()));
        QVERIFY(keys.set({}).isEmpty());
        QVERIFY(!Hotkeys::occupied({}).contains(own.first()));
        QTemporaryDir d;
        Backend b;
        Prefs prefs(b, d.filePath("config.json"));
        for (auto combo : {Prefs::expandDefault, Prefs::toggleDefault})
            QCOMPARE(prefs.chord(combo), QString(combo));
        QCOMPARE(prefs.chord("win+shift+x"), QString("SUPER+SHIFT+X"));
    }

    void secondInstance()
    {
        Backend b;
        Remote remote(b);
        Ipc first;
        QVERIFY(first.own(remote));
        Ipc second;
        QVERIFY(!second.own(remote));
        QString reply;
        std::unique_ptr<QThread> client(QThread::create([&] { reply = Ipc::send("toggle"); }));
        client->start();
        QTRY_VERIFY(client->isFinished());
        QCOMPARE(reply, QString("compact"));
        QCOMPARE(b.data["mode"].toString(), "compact");
        client.reset(QThread::create([&] { reply = Ipc::send("nonsense"); }));
        client->start();
        QTRY_VERIFY(client->isFinished());
        QVERIFY(reply.isEmpty());
    }

    void spotifyCover()
    {
        QImage padded(300, 300, QImage::Format_ARGB32);
        padded.fill(Qt::black);
        QImage art(234, 234, QImage::Format_ARGB32);
        art.fill(Qt::red);
        {
            QPainter p(&padded);
            p.drawImage(33, 0, art);
        }
        QCOMPARE(withoutPadding(padded).size(), QSize(234, 234));
        QCOMPARE(withoutPadding(padded).pixelColor(0, 233), QColor(Qt::red));
        padded.setPixelColor(2, 4, Qt::green); // A real picture that fills the square.
        QCOMPARE(withoutPadding(padded).size(), QSize(300, 300));
        QCOMPARE(withoutPadding(art).size(), QSize(234, 234));
    }

    void timelineEstimate()
    {
        const WinPlayers::Timeline t {10000000, 5000, 1};
        QCOMPARE(WinPlayers::estimate(t, true, 60000000, 7000), 12000000);
        QCOMPARE(WinPlayers::estimate(t, false, 60000000, 7000), 10000000);
        QCOMPARE(WinPlayers::estimate(t, true, 11000000, 7000), 11000000);
        QCOMPARE(WinPlayers::estimate({10000000, 5000, 2}, true, 60000000, 7000), 14000000);
        QCOMPARE(WinPlayers::estimate({10000000, 0, 1}, true, 60000000, 7000), 10000000);
    }

    void choosesAndSwitches()
    {
        Backend b;
        WinPlayers players(b);
        const auto now = QDateTime::currentMSecsSinceEpoch();
        auto a = session("Playing", "One"), c = session("Paused", "Two");
        a.pid = 42;
        a.cover = "bytes";
        a.time = {150000000, now, 1};
        players.publish({{"a", a}, {"c", c}});
        auto media = [&] { return b.data["media"].toMap(); };
        QCOMPARE(media()["id"].toString(), "a");
        QCOMPARE(media()["pid"].toUInt(), 42u);
        QCOMPARE(b.cover, QByteArray("bytes"));
        b.command("expand");
        QVERIFY(b.data["position"].toLongLong() >= 150000000);
        // The next song starts at zero, although its timeline is still the old one.
        a.fields["Metadata"] = QVariantMap {{"xesam:title", "Next"}, {"mpris:length", 200000000LL}};
        a.time.at = now - 60000;
        players.publish({{"a", a}, {"c", c}});
        QVERIFY(b.data["position"].toLongLong() < 5000000);
        a.fields["PlaybackStatus"] = "Paused";
        c.fields["PlaybackStatus"] = "Playing";
        players.publish({{"a", a}, {"c", c}});
        QCOMPARE(media()["id"].toString(), "c");
        players.publish({});
        QVERIFY(media().isEmpty());
        QCOMPARE(b.data["position"].toLongLong(), -1);
    }

    void processTree()
    {
        App app;
        app.exe = executable(GetCurrentProcessId());
        QVERIFY(app.exe.endsWith(".exe"));
        const auto found = processesFor(app, {});
        QVERIFY(found.all.contains(GetCurrentProcessId()));
        QVERIFY(processesFor(App(), {}).all.isEmpty());
        QCOMPARE(processesFor(App(), {}).root, 0u);
    }

    void focusOnlyWhenAsked()
    {
        Backend b;
        WinFocus focus(b);
        QTest::qWait(150);
        QVERIFY(b.data["focus"].toMap().isEmpty());
        b.put("cfg", QVariantMap {{"follow", true}});
        QTest::qWait(150); // Our own window never counts, so there may be nothing to report.
        QVERIFY(b.data["focus"].toMap()["app"].toString() != executable(GetCurrentProcessId()));
        b.put("cfg", QVariantMap {{"follow", false}});
        QVERIFY(b.data["focus"].toMap().isEmpty());
    }

    // Publishes a song the way a real player does and follows it end to end.
    void systemMediaSession()
    {
        Player player;
        if (!player.start())
            QSKIP(qPrintable("No media controls here: " + player.error));
        std::atomic<int> pressed {-1};
        player.controls.ButtonPressed([&](auto &&, const Controls::SystemMediaTransportControlsButtonPressedEventArgs &e) {
            pressed = int(e.Button());
        });
        Backend b;
        WinPlayers players(b);
        b.command("expand");
        auto media = [&] { return b.data["media"].toMap(); };
        QTRY_COMPARE_WITH_TIMEOUT(media()["title"].toString(), "Midnight Sun", 15000);
        QCOMPARE(media()["artist"].toString(), "Soft Focus");
        QTRY_VERIFY(media()["playing"].toBool());
        for (int i = 0; i < 80 && b.cover.isEmpty(); ++i)
            QTest::qWait(100);
        if (b.cover.isEmpty()) {
            // Windows itself loses a cover in about 3% of runs, even for a new
            // client and after another update. HUM only has to show what it gets.
            QVERIFY2(!systemHasCover(), "Windows has a cover that HUM missed");
            qWarning("Windows did not provide the cover this time");
        } else {
            QCOMPARE(QImage::fromData(b.cover).size(), QSize(128, 128));
        }
        QCOMPARE(media()["length"].toLongLong(), 180000000);
        QTRY_VERIFY(b.data["position"].toLongLong() >= 60000000);
        QCOMPARE(media()["pid"].toUInt(), quint32(GetCurrentProcessId()));
        QVERIFY(media()["next"].toBool());
        b.command("next");
        QTRY_COMPARE_WITH_TIMEOUT(pressed.load(), int(Controls::SystemMediaTransportControlsButton::Next), 5000);
        player.controls.PlaybackStatus(Controls::MediaPlaybackStatus::Paused);
        QTRY_VERIFY_WITH_TIMEOUT(!media()["playing"].toBool(), 5000);
    }

    // tests/windows-live.ps1 runs this as "some player" for the installed app.
    void demo()
    {
        const int seconds = qEnvironmentVariableIntValue("HUM_DEMO");
        if (!seconds)
            QSKIP("Only for the live test");
        Player player;
        QVERIFY2(player.start(), qPrintable(player.error));
        const auto sound = tone();
        PlaySoundA(sound.constData(), nullptr, SND_MEMORY | SND_ASYNC | SND_LOOP | SND_NODEFAULT);
        QTest::qWait(seconds * 1000);
        PlaySoundA(nullptr, nullptr, 0);
    }

    // Plays a quiet tone from this process and captures only this process.
    void capturesOneProcess()
    {
        const auto wav = tone();
        if (!PlaySoundA(wav.constData(), nullptr, SND_MEMORY | SND_ASYNC | SND_LOOP | SND_NODEFAULT))
            QSKIP("No sound device here");
        Backend b;
        b.command("toggle");
        b.put("media", QVariantMap {{"playing", true}, {"pid", quint32(GetCurrentProcessId())}});
        WinAudio audio(b);
        auto level = [&] { return b.data["frame"].toMap()["level"].toDouble(); };
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 6000 && level() < 0.05 && !b.data["audioError"].toBool())
            QTest::qWait(50);
        PlaySoundA(nullptr, nullptr, 0);
        if (b.data["audioError"].toBool() || !waveOutGetNumDevs())
            QSKIP("Process capture is not available here");
        QVERIFY(level() > 0.05);
        QTRY_VERIFY_WITH_TIMEOUT(level() < 0.01, 3000);
    }
};

QTEST_MAIN(WindowsTests)
#include "windows_tests.moc"
