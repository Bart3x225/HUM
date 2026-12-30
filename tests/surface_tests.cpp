#include "backend.h"
#include "layout.h"
#include "surface.h"
#include <QGuiApplication>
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
