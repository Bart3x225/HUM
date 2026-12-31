#include "backend.h"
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
        QCOMPARE(w.size(), QSize(352, 176));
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
        QCOMPARE(surf.region, QRect(16, 16, 320, 144));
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
        QCOMPARE(surf.region, QRect(16, 16, 320, 144));
        b.command("toggle");
        QVERIFY(surf.region.isEmpty());
        QVERIFY(w.flags().testFlag(Qt::WindowTransparentForInput));
        QVERIFY(w.isVisible());
        b.command("expand");
        QTest::qWait(190);
        QVERIFY(w.isVisible());
        QCOMPARE(surf.region, QRect(16, 16, 320, 144));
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
        QTRY_COMPARE_WITH_TIMEOUT(surf.region, QRect(16, 16, 320, 144), 1000);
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
        const auto origin = screen->geometry().topLeft();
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
        const auto bottom = w.screen()->geometry().bottom() + 1 - 176;
        b.put("hover", true);
        b.command("toggle");
        b.command("enter");
        b.moveBy(0, 10000, false);
        QCOMPARE(w.y(), bottom);
        QCOMPARE(b.data.value("offset").toInt(), 80);
        b.moveBy(-2, 0, true);
        b.command("leave");
        QCOMPARE(surf.region, QRect(16, 96, 320, 64));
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
        QCOMPARE(w.size(), QSize(440, 220));
        b.command("expand");
        b.moveBy(10000, 10000, true);
        const auto corner = w.screen()->geometry().bottomRight() + QPoint(1, 1);
        QCOMPARE(w.position(), corner - QPoint(440, 220));
        QCOMPARE(surf.region, QRect(20, 20, 400, 180));
        b.command("expand");
        b.put("hover", true);
        b.put("lyrics", QVariantMap{{"index", -1}});
        QCOMPARE(surf.region, QRect(20, 120, 400, 80));
        b.put("lyrics", QVariantMap{{"index", 0}});
        QCOMPARE(w.position(), corner - QPoint(440, 300));
        QCOMPARE(w.size(), QSize(440, 300));
        QCOMPARE(surf.region, QRect(20, 170, 400, 110));
        b.command("enter");
        QCOMPARE(surf.region, QRect(20, 20, 400, 260));
        cfg["scale"] = 160;
        b.put("cfg", cfg);
        QCOMPARE(w.size(), QSize(563, 384));
        QCOMPARE(w.position(), corner - QPoint(563, 384));
        QCOMPARE(surf.region, QRect(26, 26, 512, 332));
        cfg["scale"] = 125;
        cfg["lyrics"] = false;
        b.put("cfg", cfg);
        b.command("leave");
        QCOMPARE(w.position(), corner - QPoint(440, 220));
        QCOMPARE(surf.region, QRect(20, 120, 400, 80));
        b.command("safe");
        b.put("cfg", QVariantMap{{"scale", 75}, {"lyrics", true}});
        QCOMPARE(w.size(), QSize(264, 180));
        QVERIFY(surf.region.isEmpty());
        QVERIFY(w.flags().testFlag(Qt::WindowTransparentForInput));
        b.put("lyrics", QVariantMap{});
        QCOMPARE(w.size(), QSize(264, 132));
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
        QCOMPARE(w->size(), QSize(440, 300));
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
        QCOMPARE(bounds().y(), 170.0);
        b.command("expand");
        QCOMPARE(controls->y(), 127.0);
        for (int i = 0; i < 60 && !controls->isVisible(); ++i) {
            QVERIFY(bounds().bottom() <= w->height());
            QTest::qWait(10);
        }
        QVERIFY(controls->y() + controls->height() <= card->height());
        QTRY_COMPARE(card->height(), 208.0);
        QCOMPARE(bounds(), QRectF(surf.region));
        QTRY_VERIFY(controls->isEnabled());
        QSignalSpy moved(&b, &Backend::moved);
        QTest::mousePress(w, Qt::LeftButton, {}, {380, 110}); // lyric row, not header
        QTest::mouseRelease(w, Qt::LeftButton, {}, {380, 110});
        QVERIFY(moved.isEmpty());
        b.put("frame", QVariantMap{{"pulse", 1.0}});
        QTRY_VERIFY(card->scale() > 1.045);
        const auto start = w->position();
        QTest::mousePress(w, Qt::LeftButton, {}, {380, 85});
        QTest::mouseMove(w, {396, 73});
        // The window followed the pointer. Release at the same global point.
        QTest::mouseRelease(w, Qt::LeftButton, {}, {380, 85});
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
        QCOMPARE(controls->y(), 63.0);
        QCOMPARE(card->height(), 144.0);
        QCOMPARE(bounds(), QRectF(surf.region));
        content->setParentItem(parent);
        QCOMPARE(card->window(), w);
    }

    void screenRoundTrip()
    {
        QTemporaryDir d;
        const auto path = d.filePath("position.ini");
        const auto screens = qGuiApp->screens();
        QCOMPARE(screens.size(), 2);
        const auto first = screens.first()->geometry().topLeft();
        const auto second = screens.last()->geometry().topLeft();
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
        QCOMPARE(hit("compact", true, 80), QRect(16, 96, 320, 64));
        QCOMPARE(hit("pinned", false, 80), QRect(16, 16, 320, 144));
        QCOMPARE(hit("hover", true, 33), QRect(16, 16, 320, 144));
        // X Shape scales the original edges only once, including the screen-space offset.
        QCOMPARE(hit("pinned", false, 0, {160, true}, 1.25), QRect(32, 32, 640, 416));
        QCOMPARE(hit("compact", true, 135, {113, true}, 1.25), QRect(23, 191, 452, 125));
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
    qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" + QFile::encodeName(config.fileName()));
    QGuiApplication app(argc, argv);
    SurfaceTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "surface_tests.moc"
