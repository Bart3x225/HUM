#include "backend.h"
#include "focus.h"
#include "layout.h"
#include "surface.h"
#include "theme.h"
#include "translator.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QtTest>

class SurfaceTests : public QObject {
    Q_OBJECT
private slots:
    void nativeInput()
    {
        QVERIFY(!hasLayer());
        QTemporaryDir d;
        QVERIFY(d.isValid());
        QQuickWindow w;
        Backend b;
        Surface surf(w, b, d.filePath("position.ini"));
        QVERIFY(!w.isVisible());
        QCOMPARE(w.size(), QSize(400, 224));
        int maps = 0;
        connect(&w, &QWindow::visibleChanged, this, [&](bool visible) {
            if (!visible)
                return;
            ++maps;
            QVERIFY(w.flags().testFlag(Qt::WindowDoesNotAcceptFocus));
            QVERIFY(w.flags().testFlag(Qt::WindowTransparentForInput));
            QVERIFY(surf.region.isEmpty());
        });
        b.command("toggle");
        QCOMPARE(maps, 1);
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        b.command("expand");
        QVERIFY(w.flags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(!w.flags().testFlag(Qt::WindowTransparentForInput));
        QCOMPARE(surf.region, QRect(40, 40, 320, 144));
        b.command("safe");
        QVERIFY(w.isVisible());
        QVERIFY(w.flags().testFlag(Qt::WindowTransparentForInput));
        QVERIFY(surf.region.isEmpty());
        b.command("toggle");
        QTRY_VERIFY(!w.isVisible());
        b.command("toggle");
        QCOMPARE(maps, 2);
        QVERIFY(QTest::qWaitForWindowExposed(&w));
    }

    void hideDropsInputBeforeFade()
    {
        QTemporaryDir d;
        QQuickWindow w;
        Backend b;
        b.command("expand");
        Surface surf(w, b, d.filePath("position.ini"));
        QVERIFY(w.isVisible());
        QCOMPARE(surf.region, QRect(40, 40, 320, 144));
        b.command("toggle");
        QVERIFY(surf.region.isEmpty());
        QVERIFY(w.flags().testFlag(Qt::WindowTransparentForInput));
        QVERIFY(w.isVisible());
        b.command("expand");
        QTest::qWait(190);
        QVERIFY(w.isVisible());
        QCOMPARE(surf.region, QRect(40, 40, 320, 144));
        b.command("toggle");
        for (int i = 0; i < 10; ++i) {
            b.put("frame", QVariantMap{{"pulse", i}});
            QTest::qWait(22);
        }
        QVERIFY(!w.isVisible());
        QVERIFY(surf.region.isEmpty());
    }

    void reopenDuringHideNotification()
    {
        QTemporaryDir d;
        QQuickWindow w;
        w.create();
        Backend b;
        Surface surf(w, b, d.filePath("position.ini"));
        b.command("toggle");
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        bool insideHide = false;
        connect(&w, &QWindow::visibleChanged, &surf, [&](bool visible) {
            if (visible) {
                QVERIFY(!insideHide);
                return;
            }
            insideHide = true;
            b.command("expand");
            insideHide = false;
        });
        b.command("toggle");
        QTRY_COMPARE_WITH_TIMEOUT(surf.region, QRect(40, 40, 320, 144), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(w.isExposed(), 1000);
        b.command("safe");
        QVERIFY(surf.region.isEmpty());
    }

    void dragSavesOnRelease()
    {
        QTemporaryDir d;
        QVERIFY(d.isValid());
        const auto path = d.filePath("position.ini");
        auto *screen = qGuiApp->primaryScreen();
        const auto origin = screen->geometry().topLeft() - QPoint(24, 24);
        {
            QQuickWindow w;
            Backend b;
            Surface surf(w, b, path);
            b.command("toggle");
            const auto start = w.position();
            b.moveBy(-15, 20, true);
            QCOMPARE(w.position(), start);
            QVERIFY(!QFile::exists(path));
            b.command("expand");
            b.moveBy(-10000, -10000, false);
            QCOMPARE(w.position(), origin);
            b.moveBy(21, 12, false);
            QCOMPARE(w.position(), origin + QPoint(21, 12));
            QVERIFY(!QFile::exists(path));
            b.moveBy(4, 8, true);
            QVERIFY(QFile::exists(path));
            QCOMPARE(w.position(), origin + QPoint(25, 20));
        }
        QQuickWindow w;
        Backend b;
        Surface surf(w, b, path);
        b.command("toggle");
        QCOMPARE(w.position(), origin + QPoint(25, 20));
        QVERIFY(surf.region.isEmpty());
    }

    void bottomDragFollowsMovingHeader()
    {
        QTemporaryDir d;
        QQuickWindow w;
        Backend b;
        Surface surf(w, b, d.filePath("position.ini"));
        const auto bottom = w.screen()->geometry().bottom() + 1 - 176 - 24;
        b.put("hover", true);
        b.command("toggle");
        b.command("enter");
        b.moveBy(0, 10000, false);
        QCOMPARE(w.y(), bottom);
        QCOMPARE(b.data.value("offset").toInt(), 80);
        b.moveBy(-2, 0, true);
        b.command("leave");
        QCOMPARE(surf.region, QRect(40, 120, 320, 64));
        b.command("expand");
        b.moveBy(0, -5, false);
        QCOMPARE(w.y(), bottom - 5);
        QCOMPARE(b.data.value("offset").toInt(), 0);
        b.moveBy(0, 0, true);
        b.command("safe");
        QVERIFY(surf.region.isEmpty());
    }

    void resizeAtBottomEdge()
    {
        QTemporaryDir d;
        QQuickWindow w;
        Backend b;
        QVariantMap cfg {{"scale", 125}, {"lyrics", true}};
        b.put("cfg", cfg);
        Surface surf(w, b, d.filePath("position.ini"));
        QCOMPARE(w.size(), QSize(500, 360));
        b.command("expand");
        b.moveBy(10000, 10000, true);
        const auto corner = w.screen()->geometry().bottomRight() + QPoint(1, 1) + QPoint(30, 30);
        QCOMPARE(w.position(), corner - QPoint(500, 360));
        QCOMPARE(surf.region, QRect(50, 50, 400, 180));
        b.command("expand");
        b.put("hover", true);
        // A line that comes and goes only changes the card, never the window.
        const auto still = w.geometry();
        b.put("lyrics", QVariantMap{{"index", -1}});
        QCOMPARE(surf.region, QRect(50, 200, 400, 80));
        b.put("lyrics", QVariantMap{{"index", 0}});
        QCOMPARE(w.geometry(), still);
        QCOMPARE(surf.region, QRect(50, 200, 400, 110));
        b.command("enter");
        QCOMPARE(surf.region, QRect(50, 50, 400, 260));
        cfg["scale"] = 160;
        b.put("cfg", cfg);
        QCOMPARE(w.size(), QSize(640, 461));
        QCOMPARE(surf.region, QRect(64, 64, 512, 333));
        cfg["scale"] = 125;
        cfg["lyrics"] = false;
        b.put("cfg", cfg);
        b.command("leave");
        QCOMPARE(w.size(), QSize(500, 280));
        QCOMPARE(w.position(), corner - QPoint(500, 280));
        QCOMPARE(surf.region, QRect(50, 120, 400, 80));
        b.command("safe");
        b.put("cfg", QVariantMap{{"scale", 75}, {"lyrics", true}});
        QCOMPARE(w.size(), QSize(300, 216));
        QVERIFY(surf.region.isEmpty());
        QVERIFY(w.flags().testFlag(Qt::WindowTransparentForInput));
        b.put("lyrics", QVariantMap{});
        QCOMPARE(w.size(), QSize(300, 216));
    }

    void playlistsTakeInput()
    {
        QTemporaryDir d;
        QQuickWindow w;
        Backend b;
        Surface surf(w, b, d.filePath("position.ini"));
        b.command("browse"); // Nothing to open while hidden.
        QVERIFY(!b.data["browse"].toBool());
        b.command("expand");
        b.command("browse");
        QCOMPARE(w.size(), QSize(400, 456));
        QCOMPARE(surf.region, QRect(40, 40, 320, 376));
        // At the bottom edge the card moves up for the list and returns afterwards.
        b.command("browse");
        b.moveBy(0, 10000, true);
        const auto at = w.position();
        b.command("browse");
        QCOMPARE(w.position(), at - QPoint(0, 232));
        b.command("expand");
        QVERIFY(surf.region.isEmpty());
        QCOMPARE(w.position(), at);
        QCOMPARE(w.size(), QSize(400, 224));
    }

    void scaledCardAndDrag()
    {
        QTemporaryDir d;
        Theme theme(d.path());
        Translator translator(d.filePath("language"));
        Backend b;
        b.put("cfg", QVariantMap{{"scale", 125}, {"lyrics", true}});
        b.put("lyrics", QVariantMap{{"index", 0}});
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("backend", &b);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.load(QUrl("qrc:/Main.qml"));
        auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        QVERIFY(w);
        QCOMPARE(w->size(), QSize(500, 360));
        Surface surf(*w, b, d.filePath("position.ini"));
        auto *card = w->findChild<QQuickItem *>("card");
        auto *controls = w->findChild<QQuickItem *>("controls");
        auto *content = w->findChild<QQuickItem *>("hudContent");
        QVERIFY(card && controls && content);
        b.command("expand");
        QVERIFY(QTest::qWaitForWindowExposed(w));
        b.moveBy(-10000, 10000, true);
        b.command("expand");
        b.put("hover", true);
        QTRY_COMPARE(card->height(), 88.0);
        QTRY_COMPARE(card->scale(), 1.0);
        auto bounds = [&] { return card->mapRectToScene(card->boundingRect()); };
        QCOMPARE(bounds(), QRectF(surf.region));
        QCOMPARE(bounds().y(), 200.0);
        b.command("expand");
        QCOMPARE(controls->y(), 63.0); // Lyrics go below them.
        for (int i = 0; i < 60 && !controls->isVisible(); ++i) {
            QVERIFY(bounds().bottom() <= w->height());
            QTest::qWait(10);
        }
        QVERIFY(controls->y() + controls->height() <= card->height());
        QTRY_COMPARE(card->height(), 208.0);
        QCOMPARE(bounds(), QRectF(surf.region));
        QTRY_VERIFY(controls->isEnabled());
        QSignalSpy moved(&b, &Backend::moved);
        QTest::mousePress(w, Qt::LeftButton, {}, {410, 270}); // lyric row, not header
        QTest::mouseRelease(w, Qt::LeftButton, {}, {410, 270});
        QVERIFY(moved.isEmpty());
        b.put("frame", QVariantMap{{"pulse", 1.0}});
        QTRY_VERIFY(card->scale() > 1.045);
        const auto start = w->position();
        QTest::mousePress(w, Qt::LeftButton, {}, {410, 115});
        QTest::mouseMove(w, {426, 103});
        // The window followed the pointer. Release at the same global point.
        QTest::mouseRelease(w, Qt::LeftButton, {}, {410, 115});
        QVERIFY(moved.size() >= 2);
        QCOMPARE(moved.first().at(0).toInt(), 16);
        QCOMPARE(moved.first().at(1).toInt(), -12);
        QCOMPARE(w->position(), start + QPoint(16, -12));
        b.put("frame", QVariantMap{});
        QTRY_COMPARE(card->scale(), 1.0);
        QQuickWindow preview;
        auto *parent = content->parentItem();
        content->setParentItem(preview.contentItem());
        QCOMPARE(card->window(), &preview);
        QCOMPARE(bounds(), QRectF(surf.region));
        b.put("lyrics", QVariantMap{});
        // The row closes gradually instead of vanishing with its text.
        auto *strip = w->findChild<QQuickItem *>("lyricsStrip");
        QVERIFY(strip && strip->isVisible());
        QTRY_VERIFY(card->height() < 200 && card->height() > 150);
        QVERIFY(strip->isVisible() && strip->opacity() < 1 && strip->opacity() > 0);
        QTRY_COMPARE(card->height(), 144.0);
        QVERIFY(!strip->isVisible());
        QCOMPARE(controls->y(), 63.0);
        QCOMPARE(bounds(), QRectF(surf.region));
        content->setParentItem(parent);
        QCOMPARE(card->window(), w);
    }

    void followsAppsAcrossScreens()
    {
        QTemporaryDir d;
        const auto path = d.filePath("position.ini");
        const auto a = qGuiApp->screens().first()->geometry().topLeft() - QPoint(24, 24);
        const auto second = qGuiApp->screens().last()->geometry().topLeft() - QPoint(24, 24);
        auto focus = [](const char *app, const char *screen) {
            return QVariantMap {{"app", app}, {"screen", screen}};
        };
        const QVariantMap cfg {{"follow", true}, {"motion", false}};
        auto put = [](Backend &b, QPoint at) {
            b.command("expand");
            b.moveBy(-10000, -10000, false);
            b.moveBy(at.x(), at.y(), true);
            b.command("expand");
        };
        {
            QQuickWindow w;
            Backend b;
            b.put("cfg", cfg);
            Surface surf(w, b, path);
            b.command("toggle");
            b.put("focus", focus("game/x", "A"));
            put(b, {100, 50});
            QCOMPARE(w.position(), a + QPoint(100, 50));
            b.put("focus", focus("discord", "B"));
            QCOMPARE(w.screen()->name(), "B");
            put(b, {30, 300});
            QCOMPARE(w.position(), second + QPoint(30, 300));
            // Unknown app: that monitor's last spot. Known app: its own spot.
            b.put("focus", focus("browser", "A"));
            QCOMPARE(w.position(), a + QPoint(100, 50));
            put(b, {400, 400});
            b.put("focus", focus("game/x", "A"));
            QCOMPARE(w.position(), a + QPoint(100, 50));
            b.put("focus", focus("", "A"));
            QCOMPARE(w.position(), a + QPoint(100, 50));
            // The usual spot travels with an app opened on the other monitor.
            b.put("focus", focus("discord", "A"));
            QCOMPARE(w.position(), a + QPoint(30, 300));
            // A card deliberately kept on the other monitor stays there.
            b.put("focus", focus("mail", "A"));
            b.command("screen");
            QCOMPARE(w.screen()->name(), "B");
            b.put("focus", focus("game/x", "A"));
            QCOMPARE(w.screen()->name(), "A");
            b.put("focus", focus("mail", "A"));
            QCOMPARE(w.screen()->name(), "B");
            b.put("focus", focus("game/x", "unplugged"));
            QCOMPARE(w.screen()->name(), "B");
        }
        QQuickWindow w;
        Backend b;
        b.put("cfg", cfg);
        Surface surf(w, b, path);
        b.command("toggle");
        b.put("focus", focus("discord", "B"));
        QCOMPARE(w.position(), second + QPoint(30, 300));
        // Never from under the pointer; catch up when it leaves.
        b.put("hover", true);
        b.command("enter");
        b.put("focus", focus("game/x", "A"));
        QCOMPARE(w.screen()->name(), "B");
        b.command("leave");
        QCOMPARE(w.position(), a + QPoint(100, 50));
        b.put("cfg", QVariantMap {{"follow", false}});
        b.put("focus", focus("discord", "B"));
        QCOMPARE(w.screen()->name(), "A");
        // With motion the card fades out before it reappears elsewhere.
        b.put("cfg", QVariantMap {{"follow", true}, {"motion", true}});
        QVERIFY(b.data["moving"].toBool());
        QCOMPARE(w.screen()->name(), "A");
        QTRY_COMPARE(w.screen()->name(), "B");
        QVERIFY(!b.data["moving"].toBool());
        QVERIFY(w.isVisible());
    }

    void readsHyprlandFocus()
    {
        QTemporaryDir d;
        QLocalServer events, requests;
        QVERIFY(events.listen(d.filePath(".socket2.sock")) && requests.listen(d.filePath(".socket.sock")));
        QByteArray window = R"({"class":"discord","monitor":1})";
        int asked = 0;
        connect(&requests, &QLocalServer::newConnection, this, [&] {
            auto *s = requests.nextPendingConnection();
            connect(s, &QLocalSocket::readyRead, s, [&, s] {
                ++asked;
                s->write(s->readAll() == "j/monitors"
                    ? QByteArray(R"([{"id":0,"name":"A","focused":true},{"id":1,"name":"B","focused":false}])") : window);
                s->disconnectFromServer();
            });
        });
        Backend b;
        Focus focus(b, d.path());
        QTest::qWait(120);
        QVERIFY(!events.hasPendingConnections()); // Off means no connection at all.
        b.put("cfg", QVariantMap {{"follow", true}});
        QTRY_VERIFY(events.hasPendingConnections());
        auto *hypr = events.nextPendingConnection();
        auto now = [&] { return b.data["focus"].toMap(); };
        QTRY_COMPARE(now()["app"].toString(), "discord");
        QCOMPARE(now()["screen"].toString(), "B");
        window = R"({"class":"","initialClass":"steam_app_1","monitor":0})";
        const int before = asked;
        hypr->write("focusedmon>>A,1\nactivewindow>>x,y\nactivewindowv2>>1\n");
        QTRY_COMPARE(now()["app"].toString(), "steam_app_1");
        QCOMPARE(asked - before, 2); // The burst became one question.
        window = R"({"class":"hum","monitor":1})";
        hypr->write("activewindow>>hum,HUM\n");
        QTRY_COMPARE(asked - before, 4);
        QTest::qWait(60);
        QCOMPARE(now()["app"].toString(), "steam_app_1");
        window = "{}";
        hypr->write("activewindow>>,\n");
        QTRY_COMPARE(now()["app"].toString(), "");
        QCOMPARE(now()["screen"].toString(), "A");
        b.put("cfg", QVariantMap {{"follow", false}});
        QVERIFY(now().isEmpty());
        QTRY_COMPARE(hypr->state(), QLocalSocket::UnconnectedState);
    }

    void screenRoundTrip()
    {
        QTemporaryDir d;
        const auto path = d.filePath("position.ini");
        const auto screens = qGuiApp->screens();
        QCOMPARE(screens.size(), 2);
        const auto first = screens.first()->geometry().topLeft() - QPoint(24, 24);
        const auto second = screens.last()->geometry().topLeft() - QPoint(24, 24);
        {
            QQuickWindow w;
            Backend b;
            Surface surf(w, b, path);
            b.command("expand");
            b.moveBy(-10000, -10000, true);
            b.command("screen");
            QCOMPARE(w.screen(), screens.last());
            b.moveBy(-10000, -10000, false);
            b.moveBy(36, 12, true);
            QCOMPARE(w.position(), second + QPoint(36, 12));
            b.command("safe");
            b.command("screen");
            QVERIFY(w.isVisible());
            QCOMPARE(w.position(), first);
            QVERIFY(surf.region.isEmpty());
            b.command("toggle");
            b.command("screen");
            QTRY_VERIFY(!w.isVisible());
        }
        QQuickWindow w;
        Backend b;
        Surface surf(w, b, path);
        b.command("toggle");
        QCOMPARE(w.screen(), screens.last());
        QCOMPARE(w.position(), second + QPoint(36, 12));
        QVERIFY(surf.region.isEmpty());
    }

    void clampedPlacement()
    {
        QCOMPARE(position({9999, 9999}, {1280, 720}), qMakePair(QPoint(928, 544), 80));
        QCOMPARE(position({-5, -12}, {1280, 720}), qMakePair(QPoint(), 0));
        QCOMPARE(position({20, 566}, {1280, 720}), qMakePair(QPoint(20, 544), 22));
        QCOMPARE(position({250, 120}, {200, 80}), qMakePair(QPoint(), 0));
    }

    void hitPolicy()
    {
        QCOMPARE(hit("compact", false, 0), QRect());
        QCOMPARE(hit("hidden", true, 0), QRect());
        QCOMPARE(hit("unknown", true, 0), QRect());
        QCOMPARE(hit("hover", false, 0), QRect());
        QCOMPARE(hit("compact", true, 80), QRect(40, 120, 320, 64));
        QCOMPARE(hit("pinned", false, 80), QRect(40, 40, 320, 144));
        QCOMPARE(hit("hover", true, 33), QRect(40, 40, 320, 144));
        // X Shape scales the original edges only once, including the screen-space offset.
        QCOMPARE(hit("pinned", false, 0, {160, true}, 1.25), QRect(80, 80, 640, 416));
        QCOMPARE(hit("compact", true, 135, {113, true}, 1.25), QRect(56, 225, 452, 125));
        QVERIFY(hit("compact", false, 135, {113, true}, 1.25).isEmpty());
    }
};

int main(int argc, char **argv)
{
    // Two virtual outputs, one with a negative desktop origin. Never map a real window.
    QTemporaryDir d;
    QFile config(d.filePath("outputs.json"));
    if (!d.isValid() || !config.open(QIODevice::WriteOnly))
        return 1;
    config.write("{\"screens\":[{\"name\":\"A\",\"width\":1280,\"height\":960},"
                 "{\"name\":\"B\",\"x\":-1024,\"width\":1024,\"height\":768}]}");
    config.close();
    // A relative path: the colon of a Windows drive would end the option.
    const auto old = QDir::currentPath();
    QDir::setCurrent(d.path());
    qputenv("QT_QPA_PLATFORM", "offscreen:configfile=outputs.json");
    QGuiApplication app(argc, argv);
    QDir::setCurrent(old);
    SurfaceTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "surface_tests.moc"
