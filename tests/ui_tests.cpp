#include "art.h"
#include "backend.h"
#include "prefs.h"
#include "theme.h"
#include "translator.h"

#include <QPainter>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QtTest>

namespace {
// Synthetic PNGs exercise the same data URLs as Art without a player or network.
QString artwork(bool logo = false)
{
    QImage image(96, 96, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    if (logo) {
        p.setBrush(QColor("#51dfaa"));
        p.drawEllipse(0, 0, 96, 96);
        p.setBrush(QColor("#10242c"));
        p.drawPolygon(QPolygon({{34, 20}, {77, 48}, {34, 76}}));
    } else {
        QLinearGradient sky(0, 0, 0, 90);
        sky.setColorAt(0, QColor("#653881"));
        sky.setColorAt(1, QColor("#ff9661"));
        p.fillRect(image.rect(), sky);
        p.setBrush(QColor("#ffd9a8"));
        p.drawEllipse(38, 17, 44, 44);
        p.setBrush(QColor("#36244c"));
        p.drawPolygon(QPolygon({{0, 36}, {45, 70}, {96, 44}, {96, 96}, {0, 96}}));
    }
    p.end();
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return "data:image/png;base64," + QString::fromLatin1(bytes.toBase64());
}

struct Scene {
    QTemporaryDir dir;
    Theme theme {dir.path()};
    Translator translator {dir.filePath("language")};
    Backend backend;
    Prefs prefs {backend, dir.filePath("hum/config.json"), dir.filePath("autostart/hum.desktop")};
    QStringList warnings;
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;

    // On Omarchy every option is there; elsewhere some have nothing to control.
    explicit Scene(QString file = "Main", bool omarchy = true)
    {
        prefs.omarchy = omarchy;
#ifndef Q_OS_WIN
        prefs.hyprland = omarchy;
#endif
        qApp->installTranslator(&translator);
        QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
        QObject::connect(&engine, &QQmlEngine::warnings, &engine, [this](const QList<QQmlError> &list) {
            for (const auto &error : list)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("prefs", &prefs);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.load(QUrl("qrc:/" + file + ".qml"));
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    }

    ~Scene()
    {
        qApp->removeTranslator(&translator);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    QQuickItem *item(const QString &name)
    {
        if (auto *found = window->findChild<QQuickItem *>(name))
            return found;
        // Items of a Repeater belong to no object above them, only to an item.
        std::function<QQuickItem *(QQuickItem *)> walk = [&](QQuickItem *at) -> QQuickItem * {
            for (auto *child : at->childItems()) {
                if (child->objectName() == name)
                    return child;
                if (auto *found = walk(child))
                    return found;
            }
            return nullptr;
        };
        return walk(window->contentItem());
    }

    void click(QString name)
    {
        auto *button = item(name);
        QVERIFY2(button, qPrintable(name));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
            button->mapToScene(button->boundingRect().center()).toPoint());
    }

    void language(QByteArray code)
    {
        QFile f(dir.filePath("language"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(code), code.size());
        f.close();
        QTRY_COMPARE(translator.language(), QString::fromLatin1(code));
    }

    void lightTheme()
    {
        QVERIFY(QDir(dir.path()).mkdir("theme"));
        QFile f(dir.filePath("theme/colors.toml"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("background = #f4f4fa\nforeground = #383849\naccent = #6344bf\n");
        f.close();
        QTRY_VERIFY(theme.light());
    }

    void populate()
    {
        backend.put("media", QVariantMap {{"title", "Night Crossing"}, {"artist", "Low Tide"},
            {"desktop", "Studio"}, {"play", true}, {"prev", true}, {"next", true}, {"volume", .57},
            {"length", 215000000LL}, {"canSeek", true}});
        backend.put("position", 78000000LL);
        backend.put("art", QVariantMap {{"image", artwork()}, {"tint", QColor("#bc70af")}});
        backend.put("logo", artwork(true));
        backend.put("frame", QVariantMap {{"bars", QVariantList {.18, .38, .77, .44, .68, 1., .49, .24, .6, .35, .18, .08}}});
    }

    void capture(QString name)
    {
        if (qEnvironmentVariableIsEmpty("HUM_UI_SHOTS"))
            return;
        QTest::qWait(350);
        QVERIFY(window->grabWindow().save(qEnvironmentVariable("HUM_UI_SHOTS") + "/" + name + ".png"));
    }
};
}

class UiTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void coverChangesWithoutSkippingBack()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.backend.command("toggle");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_COMPARE(ui.item("card")->opacity(), 1.0);
        auto *cover = ui.item("artwork");
        QVERIFY(cover);
        for (int n = 0; n < 36; ++n) {
            ui.backend.put("art", QVariantMap{});
            QTest::qWait(5 + (n % 6) * 4);
            QImage image(128, n % 2 ? 128 : 96, QImage::Format_RGB32);
            const QColor expected = QColor::fromHsv(10 * n, 220, 240);
            // A non-trivial PNG keeps both asynchronous decoders busy.
            QRandomGenerator noise(n + 1);
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    image.setPixel(x, y, noise.generate() | 0xff000000);
            QPainter painter(&image);
            painter.fillRect(QRect(image.width() / 2 - 20, image.height() / 2 - 20, 40, 40), expected);
            painter.end();
            QBuffer buffer;
            QVERIFY(buffer.open(QIODevice::WriteOnly));
            QVERIFY(image.save(&buffer, "PNG"));
            auto art = Art::decode(buffer.data());
            QVERIFY(!art.isEmpty());
            art["tint"] = QColor("#112233"); // A tinted, empty card must never count as a cover.
            ui.backend.put("art", art);
            auto correct = [&] {
                auto center = cover->mapToScene(cover->boundingRect().center());
                const QColor actual = ui.window->grabWindow().pixelColor((center * ui.window->devicePixelRatio()).toPoint());
                return qAbs(actual.red() - expected.red()) < 4 && qAbs(actual.green() - expected.green()) < 4
                    && qAbs(actual.blue() - expected.blue()) < 4;
            };
            QTRY_VERIFY_WITH_TIMEOUT(correct(), 400);
        }
    }

    void compactCard()
    {
        Scene ui;
        QVERIFY(ui.window);
        auto *card = ui.item("card");
        QVERIFY(card);
        QVERIFY(!ui.window->isVisible());
        QCOMPARE(ui.window->size(), QSize(400, 224));
        ui.backend.command("toggle");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_COMPARE(card->opacity(), 1.0);
        QCOMPARE(card->size(), QSizeF(320, 64));
        auto *title = ui.item("track");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), "HUM");
        ui.capture("idle");
        ui.populate();
        QCOMPARE(title->property("text").toString(), "Night Crossing");
        auto *cover = ui.item("artwork");
        auto *badge = ui.item("badge");
        QVERIFY(cover && badge);
        QTRY_VERIFY(cover->isVisible() && badge->isVisible());
        auto coverColor = [&] {
            auto image = ui.window->grabWindow();
            return image.pixelColor(QPoint(53, 42) * ui.window->devicePixelRatio());
        };
        QTRY_VERIFY_WITH_TIMEOUT(coverColor().red() > 225 && coverColor().green() > 180, 1000);
        ui.capture("compact");
        const auto frame = ui.window->grabWindow();
        QVERIFY(!frame.isNull());
        QCOMPARE(frame.pixelColor(0, 0).alpha(), 0);
        ui.backend.put("offset", 80);
        QTRY_COMPARE(card->y(), 120.0);
        ui.backend.command("expand");
        QTRY_COMPARE(card->height(), 144.0);
        QTRY_COMPARE(card->y(), 40.0);
        ui.backend.put("frame", QVariantMap {{"pulse", 1.0}, {"bars", QVariantList {1.0}}});
        QTRY_VERIFY(card->scale() > 1.045 && card->scale() <= 1.05);
        auto cfg = ui.prefs.cfg;
        cfg["motion"] = false;
        cfg["palette"] = "manual";
        cfg["style"] = "custom";
        cfg["radius"] = 7;
        QVERIFY(ui.prefs.save(cfg));
        QTRY_COMPARE(card->scale(), 1.0);
        auto *surface = ui.item("surface");
        QVERIFY(surface);
        QCOMPARE(surface->property("radius").toInt(), 7);
        ui.backend.put("art", QVariantMap{});
        QTRY_COMPARE(surface->property("color").value<QColor>(), QColor(cfg["bg"].toString()));
        QVERIFY(!cover->isVisible());
        QVERIFY(badge->isVisible()); // Without cover art the source logo takes its place.
        QCOMPARE(badge->width(), 44.0);
        auto *bars = ui.item("spectrum");
        QVERIFY(bars && !bars->childItems().isEmpty());
        QVERIFY(bars->childItems().first()->height() > 30);
        ui.backend.put("media", QVariantMap {{"title", "<b>" + QString(500, 'x') + "</b>"}});
        QTRY_VERIFY(title->property("truncated").toBool());
        ui.backend.put("audioError", true);
        QVERIFY(ui.item("artist"));
        QCOMPARE(ui.item("artist")->property("text").toString(), "No audio monitor");
        ui.backend.command("toggle");
        QTRY_COMPARE(card->opacity(), 0.0);
    }

    void silenceCentresTheTitle()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        auto media = ui.backend.data["media"].toMap();
        media["playing"] = true;
        ui.backend.put("media", media);
        ui.backend.command("toggle");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *card = ui.item("card");
        auto *bars = ui.item("spectrum");
        auto *line = ui.item("track")->parentItem();
        auto centre = [&] { return line->x() + line->property("shownWidth").toReal() / 2; };
        QTRY_COMPARE(line->x(), 66.0);
        QVERIFY(bars->isVisible());
        const auto sound = ui.backend.data["frame"];
        // A gap between two songs changes nothing.
        ui.backend.put("frame", QVariantMap {});
        QTest::qWait(900);
        QVERIFY(bars->isVisible());
        ui.backend.put("frame", sound);
        QTest::qWait(300);
        QCOMPARE(line->x(), 66.0);
        // No sound at all, as from a phone, does.
        ui.backend.put("frame", QVariantMap {{"bars", QVariantList {0., 0.}}});
        QTRY_VERIFY_WITH_TIMEOUT(!bars->isVisible(), 3500);
        QTRY_VERIFY(qAbs(centre() - card->width() / 2) < 1);
        QVERIFY(line->x() >= 66);
        ui.capture("silent");
        media["title"] = "A much longer title that cannot fit on the card";
        ui.backend.put("media", media);
        QTRY_VERIFY(line->x() >= 65.9 && line->x() < 68);
        QVERIFY(line->x() + line->width() <= card->width());
        ui.capture("silent-long");
        ui.backend.put("frame", sound);
        QTRY_VERIFY(bars->isVisible());
        QTRY_COMPARE(line->x(), 66.0);
        QVERIFY(line->x() + line->width() <= bars->x());
        // Pausing counts as silence sooner.
        media["playing"] = false;
        ui.backend.put("media", media);
        ui.backend.put("frame", QVariantMap {});
        QTRY_VERIFY_WITH_TIMEOUT(!bars->isVisible(), 1200);
    }

    void djSpeaks()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        auto media = ui.backend.data["media"].toMap();
        media["playing"] = true;
        ui.backend.put("media", media);
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *wave = ui.item("speech");
        auto *labels = ui.item("labels");
        auto *cover = ui.item("artwork");
        auto *badge = ui.item("badge");
        QTRY_VERIFY(cover->isVisible() && !wave->isVisible());
        auto dj = media;
        dj["title"] = QStringLiteral("Następnie");
        dj["artist"] = "DJ X";
        dj["speech"] = true;
        ui.backend.put("media", dj);
        auto frame = ui.backend.data["frame"].toMap();
        frame["level"] = 0.4;
        ui.backend.put("frame", frame);
        QTRY_VERIFY(wave->isVisible() && !labels->isVisible() && !ui.item("spectrum")->isVisible());
        QVERIFY(!cover->isVisible() && badge->isVisible());
        QCOMPARE(badge->width(), 44.0);
        const auto phase = wave->property("phase").toReal();
        QTRY_VERIFY(wave->property("phase").toReal() > phase);
        ui.capture("dj");
        // Louder speech makes taller lines; a phone without sound still gets some.
        QTRY_VERIFY(wave->property("swell").toReal() > 0.9);
        const auto loud = wave->property("swell").toReal();
        frame["level"] = 0.05;
        ui.backend.put("frame", frame);
        QTRY_VERIFY(wave->property("swell").toReal() < loud / 2);
        // With the player turned down the same voice moves the lines just as much.
        wave->setProperty("recent", 0.02);
        qreal low = 1, high = 0;
        for (int i = 0; i < 30; ++i) {
            frame["level"] = i % 10 < 5 ? 0.02 : 0.002;
            ui.backend.put("frame", frame);
            QTest::qWait(40);
            if (i < 10) continue;
            low = qMin(low, wave->property("swell").toReal());
            high = qMax(high, wave->property("swell").toReal());
        }
        QVERIFY2(high > 0.85 && low < 0.45, qPrintable(QString("%1 to %2").arg(low).arg(high)));
        ui.backend.put("frame", QVariantMap {});
        QTRY_VERIFY_WITH_TIMEOUT(!wave->property("heard").toBool(), 3500);
        QVERIFY(wave->property("swell").toReal() > 0.15);
        // Names of buttons must stay readable, and a paused DJ is not talking.
        ui.backend.put("audioError", true);
        QTRY_VERIFY(labels->isVisible() && !wave->isVisible());
        ui.backend.put("audioError", false);
        QTRY_VERIFY(wave->isVisible());
        dj["playing"] = false;
        ui.backend.put("media", dj);
        QTRY_VERIFY(labels->isVisible() && !wave->isVisible());
        ui.backend.put("media", media);
        QTRY_VERIFY(cover->isVisible() && labels->isVisible());
        QCOMPARE(ui.item("track")->property("text").toString(), "Night Crossing");
    }

    void minecraftFont()
    {
        Scene ui;
        QVERIFY(ui.window);
        QVERIFY(ui.prefs.fonts().contains("Minecraft HUM"));
        QVERIFY(ui.prefs.defaults["fontFamily"] != "Minecraft HUM");
        ui.populate();
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto cfg = ui.prefs.cfg;
        cfg["fontFamily"] = "Noto Sans";
        QVERIFY(ui.prefs.save(cfg));
        auto face = [&] { return ui.item("track")->property("font").value<QFont>().family(); };
        QTRY_COMPARE(face(), "Noto Sans");
        auto media = ui.backend.data["media"].toMap();
        for (const QString artist : {"C418", "Lena Raine, C418", "c418 & Others"}) {
            media["title"] = QStringLiteral("Zażółć gęślą jaźń");
            media["artist"] = artist;
            ui.backend.put("media", media);
            QCOMPARE(face(), "Minecraft HUM");
            QCOMPARE(QFontInfo(ui.item("elapsed")->property("font").value<QFont>()).family(), "Minecraft HUM");
        }
        ui.capture("minecraft");
        for (const QString artist : {"XC418", "C4180", "Low Tide", ""}) {
            media["artist"] = artist;
            ui.backend.put("media", media);
            QCOMPARE(face(), "Noto Sans");
        }
        cfg["fontFamily"] = "Minecraft HUM"; // It can also be chosen for good.
        QVERIFY(ui.prefs.save(cfg));
        QTRY_COMPARE(face(), "Minecraft HUM");
    }

    void songsBringTheirLook_data()
    {
        QTest::addColumn<QString>("title");
        QTest::addColumn<QString>("artist");
        QTest::addColumn<QString>("album");
        QTest::addColumn<QString>("scene");
        auto row = [](const char *name, QString title, QString artist, QString album, QString scene) {
            QTest::newRow(name) << title << artist << album << scene;
        };
        row("composer", "Hopes and Dreams", "Toby Fox", "", "soul");
        row("blue", "MEGALOVANIA", "Toby Fox", "UNDERTALE Soundtrack", "soul-blue");
        row("in a browser", "DELTARUNE: Chapter 2 - A CYBER'S WORLD?", "Some channel", "", "soul");
        row("metal", "BFG Division", "Mick Gordon", "", "fire");
        row("later metal", "Unchained Predator", "Finishing Move Inc.", "DOOM: The Dark Ages (Original Soundtrack)", "fire");
        row("rapper", "Doomsday", "MF DOOM", "Operation: Doomsday", "");
        row("another rapper", "Ballskin", "DOOM", "Born Like This", "");
        row("first", "Still Alive", "Ellen McLain, Jonathan Coulton", "", "terminal");
        row("first in a browser", "Portal - Still Alive", "Some channel", "", "terminal");
        row("second", "Want You Gone", "Aperture Science Psychoacoustic Laboratories", "", "terminal-blue");
        row("same title", "Still Alive", "Lisa Miskovsky", "", "");
        row("same singer", "Code Monkey", "Jonathan Coulton", "", "");
        row("folk", "Korobeiniki", "Anybody", "", "blocks");
        row("cyrillic", QStringLiteral("Коробейники"), "Anybody", "", "blocks");
        row("theme", "Tetris Theme (Type A)", "Anybody", "", "blocks");
        row("only the word", "Tetris", "Somebody", "", "");
        row("plain", "Night Crossing", "Low Tide", "Portal", "");
    }

    void songsBringTheirLook()
    {
        QFETCH(QString, title);
        QFETCH(QString, artist);
        QFETCH(QString, album);
        QFETCH(QString, scene);
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        auto *card = ui.item("card");
        ui.backend.put("media", QVariantMap {{"title", title}, {"artist", artist}, {"album", album}, {"playing", true}});
        QCOMPARE(card->property("scene").toString(), scene);
        auto cfg = ui.prefs.cfg;
        cfg["surprises"] = false;
        QVERIFY(ui.prefs.save(cfg));
        QVERIFY(card->property("scene").toString().isEmpty());
    }

    void looksOfSongs()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        auto cfg = ui.prefs.cfg;
        cfg["style"] = "halo";
        QVERIFY(ui.prefs.save(cfg));
        ui.backend.command("toggle");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *card = ui.item("card");
        auto *track = ui.item("track");
        auto *line = track->parentItem();
        const auto plain = ui.backend.data["media"].toMap();
        const auto accent = card->property("accent");
        auto play = [&](const QString &title, const QString &artist) {
            auto media = plain;
            media["title"] = title;
            media["artist"] = artist;
            media["playing"] = true;
            ui.backend.put("media", media);
        };
        auto right = [&](QQuickItem *i) { return i->mapRectToItem(card, i->boundingRect()).right(); };
        auto left = [&](QQuickItem *i) { return i->mapRectToItem(card, i->boundingRect()).left(); };

        play("Hopes and Dreams", "Toby Fox");
        QVERIFY(line->property("busy").toBool()); // Typed out, yet whole for screen readers.
        QCOMPARE(track->property("text").toString(), "Hopes and Dreams");
        QCOMPARE(card->property("curve").toDouble(), 0.);
        QCOMPARE(card->property("face").toString(), "Minecraft HUM");
        auto *soul = ui.item("soul");
        QVERIFY(soul && soul->isVisible());
        QTest::qWait(250);
        ui.capture("scene-typing");
        QTRY_VERIFY(!line->property("busy").toBool() && !ui.item("artist")->parentItem()->property("busy").toBool());
        QVERIFY(right(soul) <= line->x() && left(soul) >= right(ui.item("artwork")));
        ui.capture("scene-soul");
        QCOMPARE(ui.prefs.unlocked(), QStringList {"soul"});
        QTRY_COMPARE(ui.backend.data["notice"].toString(), "unlocked");
        ui.backend.put("notice", "");
        // A hint on the card must not start the typing again.
        ui.backend.put("audioError", true);
        ui.backend.put("audioError", false);
        QVERIFY(!ui.item("artist")->parentItem()->property("busy").toBool());
        ui.backend.command("expand");
        ui.backend.put("like", QVariantMap {{"on", true}});
        play("MEGALOVANIA and a title that is much too long for it", "Toby Fox");
        QTRY_VERIFY(!line->property("busy").toBool());
        QTest::qWait(400);
        QVERIFY(right(ui.item("heart")) <= left(ui.item("spectrum")));
        ui.capture("scene-soul-open");
        ui.backend.command("expand");

        const QVariant sound = ui.backend.data["frame"];
        for (const auto &[title, artist, name] : {std::tuple {"BFG Division", "Mick Gordon", "fire"}, {"Korobeiniki", "Anybody", "blocks"}}) {
            play(title, artist);
            auto *drawing = ui.item("drawing");
            QVERIFY(drawing);
            const int steps = drawing->property("steps").toInt();
            QTRY_VERIFY(drawing->property("steps").toInt() > steps + 20);
            QVERIFY(left(drawing) >= line->x() + line->width());
            ui.capture(QString("scene-") + name);
            auto media = ui.backend.data["media"].toMap();
            media["playing"] = false; // Nothing runs while paused.
            ui.backend.put("media", media);
            QTest::qWait(60);
            const int still = drawing->property("steps").toInt();
            QTest::qWait(150);
            QCOMPARE(drawing->property("steps").toInt(), still);
        }

        play("Still Alive", "Ellen McLain, Jonathan Coulton");
        QTRY_VERIFY(!ui.item("drawing"));
        auto *cursor = ui.item("cursor");
        QTRY_VERIFY(!line->property("busy").toBool() && !ui.item("artist")->parentItem()->property("busy").toBool());
        QVERIFY(right(cursor) <= left(ui.item("spectrum")));
        ui.capture("scene-terminal");
        cfg["lyrics"] = true;
        QVERIFY(ui.prefs.save(cfg));
        ui.backend.put("lyrics", QVariantMap {{"index", 1}, {"previous", "Line before"}, {"current", "This line is typed like in the credits"}, {"next", "Line after"}});
        auto *strip = ui.item("lyricsStrip");
        QTRY_VERIFY(strip->property("typed").toInt() > 10);
        ui.capture("scene-terminal-lyrics");
        QTRY_COMPARE(strip->property("typed").toInt(), 38);
        play("Want You Gone", "Ellen McLain, Jonathan Coulton");
        ui.capture("scene-terminal-blue");

        // Everything returns with the next song.
        ui.backend.put("frame", sound);
        ui.backend.put("media", plain);
        QCOMPARE(card->property("accent"), accent);
        QCOMPARE(card->property("curve").toDouble(), 18.);
        QTRY_VERIFY(!ui.item("cursor")->isVisible() && !ui.item("soul"));
        QCOMPARE(line->x(), 66.);
        // Without motion there are colors, but no typing and no drawing.
        cfg["motion"] = false;
        QVERIFY(ui.prefs.save(cfg));
        play("BFG Division", "Mick Gordon");
        QTRY_VERIFY(!ui.item("drawing"));
        play("Hopes and Dreams", "Toby Fox");
        QVERIFY(!line->property("busy").toBool());
    }

    void unlockedStyles()
    {
        {
            Scene ui;
            QVERIFY(ui.window);
            ui.populate();
            ui.backend.command("toggle");
            ui.window->show();
            QVERIFY(QTest::qWaitForWindowExposed(ui.window));
            auto media = ui.backend.data["media"].toMap();
            media["title"] = "Korobeiniki";
            ui.backend.put("media", media);
            QVERIFY(ui.prefs.unlocked().isEmpty()); // Paused so far.
            media["playing"] = true;
            ui.backend.put("media", media);
            QCOMPARE(ui.prefs.unlocked(), QStringList {"blocks"});
            QTRY_COMPARE(ui.item("artist")->property("text").toString(), "New style unlocked");
            ui.capture("scene-unlocked");
            // As a style it stays for every song, but another song may bring its own.
            auto cfg = ui.prefs.cfg;
            cfg["style"] = "blocks";
            QVERIFY(ui.prefs.save(cfg));
            media["title"] = "Night Crossing";
            ui.backend.put("media", media);
            QCOMPARE(ui.item("card")->property("scene").toString(), "blocks");
            media["artist"] = "Mick Gordon";
            ui.backend.put("media", media);
            QCOMPARE(ui.item("card")->property("scene").toString(), "fire");
        }
        Scene ui("Settings");
        QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
        ui.language("pl");
        ui.window->resize(1582, 1500);
        QTest::qWait(60);
        auto *box = ui.item("styleBox");
        auto style = [&] { return ui.window->property("draft").toMap()["style"].toString(); };
        QCOMPARE(box->property("count").toInt(), 8);
        box->setProperty("currentIndex", 6);
        auto other = ui.prefs.cfg;
        other["style"] = "fire";
        ui.item("themeCode")->setProperty("text", ui.prefs.shareLook(other));
        ui.click("themeUse"); // A friend's code gives nothing away.
        QCOMPARE(ui.item("themeMessage")->property("text").toString(), QStringLiteral("Ten styl trzeba najpierw odkryć."));
        QCOMPARE(style(), "duo");
        ui.prefs.discover("fire"); // While the settings are open.
        QCOMPARE(box->property("count").toInt(), 9);
        QCOMPARE(style(), "duo");
        ui.click("themeUse");
        QCOMPARE(style(), "fire");
        QCOMPARE(box->property("displayText").toString(), QStringLiteral("Ogień"));
        QVERIFY(!ui.item("paletteBox")->isEnabled());
        QCOMPARE(ui.item("preview")->property("scene").toString(), "fire");
        QTest::qWait(200);
        ui.capture("scene-settings");
        ui.click("apply");
        QCOMPARE(ui.prefs.cfg["style"].toString(), "fire");
    }

    void stylesOfSongsCanBeChanged()
    {
        QVariantMap saved;
        QString code;
        {
            Scene ui("Settings");
            QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
            ui.language("pl");
            ui.window->resize(1582, 1700);
            ui.prefs.discover("fire");
            ui.prefs.discover("soul");
            QTest::qWait(60);
            auto looks = [&] { return ui.window->property("draft").toMap()["looks"].toMap(); };
            auto *box = ui.item("styleBox");
            QVERIFY(!ui.item("lookAccent"));
            box->setProperty("currentIndex", 8);
            QTest::qWait(60);
            QVERIFY(looks().isEmpty()); // Looking is not changing.
            QCOMPARE(ui.item("lookAccent")->property("text").toString(), "#ff5a24");
            QVERIFY(!ui.item("lookFont")->isVisible());
            ui.item("lookAccent")->setProperty("text", "#33FF66");
            ui.item("lookCurve")->setProperty("value", 20);
            QTest::qWait(60);
            ui.click("lookTyped");
            QCOMPARE(looks()["fire"].toMap(), QVariantMap({{"accent", "#33ff66"}, {"curve", 20}, {"typed", true}}));
            auto *card = ui.item("preview");
            QCOMPARE(card->property("accent").value<QColor>(), QColor("#33ff66"));
            QCOMPARE(card->property("tone").toString(), "#33ff66");
            QCOMPARE(card->property("curve").toInt(), 20);
            ui.capture("look-editor");
            // Another style has changes of its own, and these stay.
            box->setProperty("currentIndex", 9);
            QTest::qWait(60);
            QCOMPARE(ui.item("lookAccent")->property("text").toString(), "#ff2020");
            QVERIFY(ui.item("lookFont")->isVisible());
            ui.click("lookEffect");
            ui.click("lookFont");
            QCOMPARE(looks()["soul"].toMap(), QVariantMap({{"effect", false}, {"font", false}}));
            QTRY_VERIFY(!ui.item("soul"));
            ui.click("lookEffect"); // Back to the original leaves nothing behind.
            QCOMPARE(looks()["soul"].toMap(), QVariantMap({{"font", false}}));
            ui.click("lookReset");
            QVERIFY(!looks().contains("soul") && looks().contains("fire"));
            // A half-typed color is not saved.
            ui.item("lookInk")->setProperty("text", "#12");
            ui.click("apply");
            QVERIFY(ui.prefs.cfg["looks"].toMap().isEmpty());
            ui.click("lookReset");
            box->setProperty("currentIndex", 8);
            QTest::qWait(60);
            QCOMPARE(ui.item("lookCurve")->property("value").toInt(), 20);
            code = ui.prefs.shareLook(ui.window->property("draft").toMap());
            box->setProperty("currentIndex", 2); // The change is kept without choosing the style.
            ui.click("apply");
            QCOMPARE(ui.prefs.cfg["style"].toString(), "rounded");
            saved = ui.prefs.cfg;
            QCOMPARE(saved["looks"].toMap().size(), 1);
            // A friend's version replaces yours only for that style.
            box->setProperty("currentIndex", 8);
            QTest::qWait(60);
            ui.click("lookReset");
            QVERIFY(looks().isEmpty());
            ui.item("themeCode")->setProperty("text", code);
            ui.click("themeUse");
            QCOMPARE(looks()["fire"].toMap()["accent"].toString(), "#33ff66");
            QCOMPARE(ui.item("lookAccent")->property("text").toString(), "#33ff66");
        }
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        QVERIFY(ui.prefs.save(saved));
        ui.backend.command("toggle");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto media = ui.backend.data["media"].toMap();
        media["title"] = "BFG Division";
        media["artist"] = "Mick Gordon";
        media["playing"] = true;
        ui.backend.put("media", media);
        auto *card = ui.item("card");
        QCOMPARE(card->property("accent").value<QColor>(), QColor("#33ff66"));
        QCOMPARE(card->property("curve").toInt(), 20);
        QVERIFY(ui.item("track")->parentItem()->property("busy").toBool());
        QTest::qWait(1500);
        ui.capture("look-own-song");
        // Colors from the cover work here too.
        saved["looks"] = QVariantMap {{"fire", QVariantMap {{"cover", true}, {"effect", false}}}};
        QVERIFY(ui.prefs.save(saved));
        QVERIFY(card->property("cover").toBool());
        QTRY_VERIFY(!ui.item("drawing"));
        for (const auto &bad : {QVariantMap {{"fire", QVariantMap {{"accent", "green"}}}}, QVariantMap {{"fire", QVariantMap {{"curve", 99}}}},
                                QVariantMap {{"water", QVariantMap {}}}, QVariantMap {{"fire", QVariantMap {{"script", "x"}}}}}) {
            saved["looks"] = bad;
            QVERIFY(!ui.prefs.save(saved));
        }
    }

    void matchingLettersSlide()
    {
        Scene ui;
        QVERIFY(ui.window);
        auto change = [&](QString title, QString artist) {
            ui.backend.put("media", QVariantMap {{"title", title}, {"artist", artist}});
        };
        change("ABBA", "Tide");
        ui.backend.command("toggle");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_COMPARE(ui.item("card")->opacity(), 1.0);
        auto *track = ui.item("track");
        auto *artist = ui.item("artist");
        QVERIFY(track && artist);
        auto letters = [](QQuickItem *label, QString text) {
            QList<QQuickItem *> result;
            for (auto *item : label->parentItem()->childItems())
                if (item != label && item->property("text").toString() == text)
                    result << item;
            return result;
        };
        change("XXBB", "Wide");
        QCOMPARE(track->property("text").toString(), "XXBB");
        QCOMPARE(artist->property("text").toString(), "Wide");
        const auto bs = letters(track, "B");
        const auto as = letters(track, "A");
        const auto xs = letters(track, "X");
        QCOMPARE(bs.size(), 2);
        QCOMPARE(as.size(), 2);
        QCOMPARE(xs.size(), 2);
        QCOMPARE(letters(artist, "i").size(), 1);
        const auto start = bs.first()->x();
        QVERIFY(start < bs.last()->x());
        QCOMPARE(xs.first()->opacity(), 0.0);
        QCOMPARE(as.first()->opacity(), 1.0);
        QTest::qWait(70);
        QCOMPARE(letters(track, "B"), bs);
        QCOMPARE(letters(track, "A"), as);
        QCOMPARE(letters(track, "X"), xs);
        QVERIFY(bs.first()->x() > start && bs.first()->x() < bs.last()->x());
        QCOMPARE(bs.first()->opacity(), 1.0);
        QVERIFY(as.first()->opacity() > 0 && as.first()->opacity() < 1);
        QVERIFY(xs.first()->opacity() > 0 && xs.first()->opacity() < 1);
        const auto mid = bs.first()->x();
        QElapsedTimer transition;
        transition.start();
        change("BB", "Tide");
        QCOMPARE(letters(track, "B").size(), 2);
        QCOMPARE(letters(track, "B").first()->x(), mid);
        QTRY_VERIFY_WITH_TIMEOUT(letters(track, "B").isEmpty(), 700);
        QVERIFY2(transition.elapsed() >= 400, "Letter transition ended too early");
        QCOMPARE(track->property("text").toString(), "BB");
        QVERIFY(track->isVisible() && artist->isVisible());
        if (!qEnvironmentVariableIsEmpty("HUM_UI_SHOTS")) {
            change("Night Crossing", "Low Tide");
            QTRY_VERIFY_WITH_TIMEOUT(track->isVisible(), 700);
            ui.capture("before-morph");
            change("Bright Skies", "Rising Tide");
            for (int i = 1; i <= 5; ++i) {
                QTest::qWait(55);
                QVERIFY(ui.window->grabWindow().save(qEnvironmentVariable("HUM_UI_SHOTS") + QString("/morph-%1.png").arg(i)));
            }
            ui.capture("after-morph");
        }
    }

    void morphLayoutAndMotion()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.backend.command("toggle");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_COMPARE(ui.item("card")->opacity(), 1.0);
        auto *track = ui.item("track");
        QVERIFY(track);
        auto change = [&](QString title) { ui.backend.put("media", QVariantMap {{"title", title}}); };
        change("Cafe\u0301 · " + QString(500, 'x'));
        QVERIFY(track->property("truncated").toBool());
        QVERIFY(!track->isVisible());
        const auto parts = track->parentItem()->childItems();
        QVERIFY(parts.size() < 60);
        QStringList strings;
        for (auto *item : parts)
            if (item != track) strings << item->property("text").toString();
        QVERIFY(strings.contains("e\u0301") || strings.contains("é"));
        QVERIFY(strings.contains("…"));
        change("مرحبا 👨‍👩‍👧‍👦");
        QVERIFY(track->isVisible());
        QCOMPARE(track->property("text").toString(), "مرحبا 👨‍👩‍👧‍👦");
        change("First");
        change("Second");
        QVERIFY(!track->isVisible());
        ui.backend.put("cfg", QVariantMap {{"motion", false}, {"fontFamily", "DejaVu Sans"}});
        QVERIFY(track->isVisible());
        change("Third");
        QCOMPARE(track->property("text").toString(), "Third");
        QVERIFY(track->isVisible());
        for (auto *name : {"track", "artist", "elapsed", "duration"})
            QCOMPARE(ui.item(name)->property("font").value<QFont>().family(), "DejaVu Sans");
        ui.language("ar");
        ui.backend.put("cfg", QVariantMap {{"motion", true}});
        change("Fourth");
        QVERIFY(track->isVisible());
    }

    void transportShapes()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_COMPARE(ui.item("controls")->opacity(), 1.0);
        QImage play;
        for (auto *cmd : {"prev", "next", "play", "pause"}) {
            const bool pause = QByteArray(cmd) == "pause";
            if (pause) {
                auto media = ui.backend.data["media"].toMap();
                media["playing"] = true;
                ui.backend.put("media", media);
            }
            auto *key = ui.item(pause ? "play" : cmd);
            QVERIFY(key);
            // Inside the button, intermediate colors must come from smoothed
            // icon edges, not the circular button outline or the card border.
            auto center = key->mapToScene(key->boundingRect().center());
            auto dpr = ui.window->devicePixelRatio();
            auto icon = ui.window->grabWindow().copy(QRectF((center - QPointF(9, 9)) * dpr,
                                                            QSizeF(18, 18) * dpr).toAlignedRect());
            QSet<QRgb> colors;
            for (int y = 0; y < icon.height(); ++y)
                for (int x = 0; x < icon.width(); ++x) colors.insert(icon.pixel(x, y));
            QVERIFY2(colors.size() >= 4, cmd);
            if (QByteArray(cmd) == "play") play = icon;
            if (pause) QVERIFY(icon != play);
        }
        ui.capture("paused-control");
    }

    void panelClick()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *play = ui.item("play");
        QVERIFY(play);
        QTRY_VERIFY(play->isEnabled());
        ui.capture("expanded");
        QSignalSpy actions(&ui.backend, &Backend::action);
        for (auto cmd : {"prev", "play", "next", "screen", "settings"}) {
            ui.click(cmd);
            QCOMPARE(actions.size(), 1);
            QCOMPARE(actions.takeFirst().first().toString(), cmd);
        }
        QSignalSpy adjusted(&ui.backend, &Backend::adjusted);
        QVERIFY(!ui.item("sys+") && !ui.item("quieter"));
        QVERIFY(ui.item("volume") && ui.item("position"));
        QCOMPARE(ui.item("elapsed")->property("text").toString(), "1:18");
        QCOMPARE(ui.item("duration")->property("text").toString(), "3:35");
        for (auto cmd : {"position", "volume"}) {
            ui.click(cmd);
            QTRY_COMPARE_WITH_TIMEOUT(adjusted.size(), 1, 600);
            const auto sent = adjusted.takeFirst();
            QCOMPARE(sent.first().toString(), cmd);
            QVERIFY(qAbs(sent.last().toDouble() - .5) < .02);
        }
        ui.backend.put("media", QVariantMap {{"volume", -1}});
        for (auto cmd : {"prev", "play", "next", "volume", "position"}) {
            QVERIFY(!ui.item(cmd)->isEnabled());
            ui.click(cmd);
        }
        QVERIFY(actions.isEmpty());
        QVERIFY(adjusted.isEmpty());
        ui.populate();
        ui.click("safe");
        QCOMPARE(ui.backend.data["mode"].toString(), "compact");
        QVERIFY(!play->isEnabled());
        ui.click("play");
        QCOMPARE(actions.size(), 0);
    }

    void playlistsOnTheCard()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *card = ui.item("card");
        QTRY_VERIFY(ui.item("play")->isEnabled());
        QVERIFY(!ui.item("browse")->isVisible());
        ui.backend.put("spotify", QVariantMap {{"connected", true}});
        QVERIFY(ui.item("browse")->isVisible());
        QTest::qWait(50); // The row moves its buttons with the next frame.
        // All seven buttons stay apart and on the card.
        qreal right = 0;
        for (auto name : {"prev", "play", "next", "browse", "screen", "settings", "safe"}) {
            auto *key = ui.item(name);
            const auto box = key->mapRectToItem(card, key->boundingRect());
            QVERIFY2(box.left() >= right && box.right() <= card->width(), name);
            right = box.right();
        }
        QSignalSpy asked(&ui.backend.library, &Library::asked);
        ui.click("browse");
        QVERIFY(ui.backend.data["browse"].toBool());
        QTRY_COMPARE(card->height(), 376.0);
        ui.backend.library.report(true);
        QCOMPARE(ui.item("libraryNotice")->property("text").toString(), "Loading…");
        QList<Library::Row> rows;
        for (int i = 0; i < 50; ++i)
            rows << Library::Row {QString::number(i), i ? QString("Playlist %1").arg(i) : "Late night drive", "Bart", i};
        ui.backend.library.append(rows, 50, true);
        ui.backend.library.report(false);
        QVERIFY(!ui.item("libraryNotice")->isVisible());
        QVERIFY(!ui.item("libraryBack")->isVisible());
        auto *view = ui.item("libraryList");
        QVERIFY(view);
        // The view owns its rows, so findChild does not see them.
        auto press = [&](const QString &name) {
            QQuickItem *row = nullptr;
            auto find = [&] {
                for (auto *i : view->property("contentItem").value<QQuickItem *>()->childItems())
                    if (i->objectName() == name && i->isVisible())
                        row = i;
                return row != nullptr;
            };
            QTRY_VERIFY2(find(), qPrintable(name));
            QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, row->mapToScene(row->boundingRect().center()).toPoint());
        };
        ui.capture("playlists");
        QVERIFY(asked.isEmpty());
        press("song2");
        QCOMPARE(asked.size(), 1);
        QCOMPARE(asked.takeFirst(), QVariantList({"open", 2, QString()}));
        // The wheel works without keyboard focus, and the end of the list asks for more.
        const auto middle = view->mapToScene(view->boundingRect().center());
        for (int i = 0; i < 60 && asked.isEmpty(); ++i) {
            QWheelEvent wheel(middle, ui.window->mapToGlobal(middle), {}, {0, -480}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(ui.window, &wheel);
            QTest::qWait(15);
        }
        QTRY_COMPARE(asked.size(), 1);
        QCOMPARE(asked.takeFirst().first().toString(), "more");
        ui.backend.library.show({"p", "Late night drive with a very long name that cannot fit", {{"1", "Night Crossing", "Low Tide, Nova Pier", 0},
            {"2", "<b>Glass</b> Harbor", "Nova Pier", 1}, {"3", "Paper Lanterns", "Mild Fever", 2}}, 3, false});
        QTRY_VERIFY(ui.item("libraryBack")->isVisible());
        QTest::qWait(50);
        ui.capture("songs");
        press("song1");
        QCOMPARE(asked.takeFirst(), QVariantList({"play", 1, QString()}));
        ui.click("libraryPlay");
        QCOMPARE(asked.takeFirst(), QVariantList({"play", -1, QString()}));
        ui.backend.library.report(false, "device");
        QVERIFY(ui.item("libraryNotice")->isVisible());
        ui.capture("songs-error");
        QVERIFY(view->mapRectToScene(view->boundingRect()).bottom() <= ui.item("libraryNotice")->mapToScene({}).y());
        ui.click("libraryBack");
        QCOMPARE(asked.takeFirst().first().toString(), "back");
        ui.backend.library.show({"p", "Made by Spotify", {}, 0, false});
        ui.backend.library.report(false, "hidden");
        ui.capture("songs-hidden");
        // Larger cards, lyrics and every shape keep the list inside.
        auto cfg = ui.prefs.cfg;
        cfg["lyrics"] = true;
        cfg["motion"] = false;
        ui.backend.put("lyrics", QVariantMap {{"index", 0}, {"current", "A line"}});
        for (auto scale : {75, 160}) {
            cfg["scale"] = scale;
            QVERIFY(ui.prefs.save(cfg));
            QTRY_COMPARE(card->height(), 440.0);
            QVERIFY(QRectF(QPointF(), ui.window->size()).contains(card->mapRectToScene(card->boundingRect())));
            auto *shelf = ui.item("playlists");
            auto *strip = ui.item("lyricsStrip");
            QVERIFY(shelf->isVisible() && shelf->height() > 200);
            QVERIFY(strip->isVisible() && shelf->y() + shelf->height() <= strip->y());
            QVERIFY(strip->y() + strip->height() <= card->height());
        }
        ui.backend.command("safe");
        QVERIFY(!ui.backend.data["browse"].toBool());
        QTRY_COMPARE(card->height(), 88.0);
        QVERIFY(!ui.item("playlists")->isVisible());
        ui.backend.command("expand");
        QTRY_COMPARE(card->height(), 208.0);
    }

    void queueAndSearchOnTheCard()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.language("pl");
        ui.populate();
        ui.backend.put("spotify", QVariantMap {{"connected", true}});
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_VERIFY(ui.item("play")->isEnabled());
        auto &library = ui.backend.library;
        ui.click("browse");
        QTRY_COMPARE(ui.item("card")->height(), 376.0);
        QSignalSpy asked(&library, &Library::asked);
        ui.click("libraryNext");
        QCOMPARE(asked.takeFirst().first().toString(), "upnext");
        ui.click("librarySearch");
        QCOMPARE(asked.takeFirst().first().toString(), "search");
        auto songs = [](const QString &id, const QString &title) {
            return Library::Page {id, title, {{"1", "Night Crossing", "Low Tide", 0, "spotify:track:1"},
                {"2", "A very long song title that has to end before the button", "Somebody", 1, "spotify:track:2"}, {"3", "My own file", "Me", 2}}, 3, false};
        };
        auto inRow = [&](const QString &name) {
            QQuickItem *hit = nullptr;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *at) {
                if (at->objectName() == name && at->isVisible()) hit = at;
                for (auto *child : at->childItems()) walk(child);
            };
            walk(ui.item("libraryList"));
            return hit;
        };
        auto press = [&](QQuickItem *at) {
            QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, at->mapToScene(at->boundingRect().center()).toPoint());
        };
        library.show(songs("abc", "Late night drive"));
        QTRY_VERIFY(inRow("queue1"));
        QVERIFY(!inRow("queue2")); // A local file cannot be queued.
        ui.capture("songs-queue");
        press(inRow("queue1"));
        QCOMPARE(asked.size(), 1); // The row under the button does not start the song.
        QCOMPARE(asked.takeFirst(), QVariantList({"queue", 1, QString()}));
        library.show(songs("*queue", "Następne"));
        QTRY_VERIFY(inRow("song0"));
        press(inRow("song0"));
        QVERIFY(asked.isEmpty() && !ui.item("libraryPlay")->isVisible());
        // Typing: one request after a pause, Enter at once, Escape leaves.
        library.show({"*search", "Szukaj", {}, 0, false});
        auto *query = ui.item("libraryQuery");
        QTRY_VERIFY(query->isVisible());
        ui.window->requestActivate();
        QTRY_VERIFY(query->hasActiveFocus());
        ui.capture("search-empty");
        for (const char key : {'l', 'o', 'w'})
            QTest::keyClick(ui.window, key);
        QTRY_COMPARE(asked.size(), 1);
        QCOMPARE(asked.takeFirst(), QVariantList({"find", -1, "low"}));
        library.show(songs("*search", "Szukaj"));
        QCOMPARE(query->property("text").toString(), "low"); // New results keep the text and the cursor.
        QVERIFY(query->hasActiveFocus());
        QTRY_VERIFY(inRow("song0"));
        ui.capture("search");
        QTest::keyClick(ui.window, Qt::Key_Return);
        QCOMPARE(asked.size(), 1);
        asked.clear();
        press(inRow("song0"));
        QCOMPARE(asked.takeFirst(), QVariantList({"play", 0, QString()}));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QCOMPARE(asked.takeFirst().first().toString(), "back");
        // Holding the heart chooses a playlist and does not like the song as well.
        library.show({});
        ui.backend.put("like", QVariantMap {{"on", false}});
        auto *heart = ui.item("heart");
        QTRY_VERIFY(heart->isVisible());
        const auto at = heart->mapToScene(heart->boundingRect().center()).toPoint();
        QTest::mousePress(ui.window, Qt::LeftButton, {}, at);
        QTest::qWait(1000);
        QTest::mouseRelease(ui.window, Qt::LeftButton, {}, at);
        QCOMPARE(asked.size(), 1);
        QCOMPARE(asked.takeFirst().first().toString(), "pick");
        library.show({"*pick", "Dodaj do playlisty", {{"p1", "Moja", "Bart", 0}}, 1, false});
        QTRY_VERIFY(inRow("song0"));
        press(inRow("song0"));
        QCOMPARE(asked.takeFirst(), QVariantList({"choose", 0, QString()}));
    }

    void tidalOnTheCardAndInSettings()
    {
        {
            Scene ui("Settings");
            QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
            ui.language("pl");
#ifndef Q_OS_WIN
            QVERIFY(!ui.item("tidalButton")->isVisible()); // A beta for Windows only.
#endif
            ui.backend.put("tidal", QVariantMap {{"connected", false}, {"redirect", "http://localhost:8898/callback"}});
            ui.window->resize(1582, 1700);
            QTest::qWait(80);
            QCOMPARE(ui.item("tidalRedirect")->property("text").toString(), "http://localhost:8898/callback");
            QSignalSpy asked(&ui.backend.library, &Library::asked);
            ui.item("tidalClient")->setProperty("text", "g5wLq3a1BkdLqoca");
            ui.click("tidalButton");
            QCOMPARE(asked.takeFirst(), QVariantList({"tidal-connect", -1, "g5wLq3a1BkdLqoca"}));
            ui.backend.put("tidal", QVariantMap {{"connected", false}, {"error", "denied"}, {"redirect", "http://localhost:8898/callback"}});
            QVERIFY(ui.item("tidalError")->isVisible() && !ui.item("spotifyError")->isVisible());
            ui.capture("tidal-settings");
            ui.backend.put("tidal", QVariantMap {{"connected", true}, {"library", true}});
            QTest::qWait(50);
            ui.click("tidalButton");
            QCOMPARE(asked.takeFirst().first().toString(), "tidal-disconnect");
        }
        Scene ui;
        QVERIFY(ui.window);
        ui.language("pl");
        ui.populate();
        ui.backend.put("tidal", QVariantMap {{"connected", true}});
        QCOMPARE(ui.backend.data["service"].toString(), "tidal");
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_VERIFY(ui.item("play")->isEnabled());
        ui.click("browse");
        QTRY_COMPARE(ui.item("card")->height(), 376.0);
        ui.backend.library.show({"", "", {{"*liked", "Polubione utwory", "", 0}, {"1", "Night drive", "Utwory: 12", 0}}, 2, false});
        QTRY_VERIFY(ui.item("librarySearch")->isVisible());
        QVERIFY(!ui.item("libraryNext")->isVisible());
        QTest::qWait(300);
        ui.capture("tidal-card");
        ui.backend.library.show({"*liked", "Polubione utwory", {}, 0, false});
        QVERIFY(!ui.item("libraryPlay")->isVisible());
        ui.backend.library.report(false, "device");
        QTest::qWait(50);
        ui.capture("tidal-error");
        QTest::mouseMove(ui.window, {5, 5}); // A hovered button would show its own hint.
        ui.backend.put("notice", "nothing");
        QTRY_COMPARE(ui.item("artist")->property("text").toString(), "Tidal nie zna tego utworu");
    }

    void sharedLook()
    {
        Scene ui("Settings");
        QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
        ui.language("pl");
        ui.window->resize(1582, 1300);
        QTest::qWait(60);
        auto other = ui.prefs.cfg;
        other["style"] = "halo";
        other["palette"] = "lagoon";
        other["glowSize"] = 21;
        other["sparks"] = true;
        auto *field = ui.item("themeCode");
        auto message = [&] { return ui.item("themeMessage")->property("text").toString(); };
        // A control already touched must still follow the code.
        ui.click("sparks");
        ui.click("sparks");
        field->setProperty("text", "HUM1-broken");
        ui.click("themeUse");
        QVERIFY(message().contains("uszkodzony"));
        field->setProperty("text", ui.prefs.shareLook(other));
        ui.click("themeUse");
        QVERIFY(message().startsWith("Tak to"));
        const auto draft = ui.window->property("draft").toMap();
        for (const auto &key : Prefs::lookKeys())
            QVERIFY2(draft[key] == other[key] || draft[key].toInt() == other[key].toInt(), qPrintable(key));
        QCOMPARE(draft["style"].toString(), "halo");
        QVERIFY(ui.prefs.cfg["style"] != "halo"); // Only a preview so far.
        ui.item("stream")->setProperty("checked", true);
        QTest::qWait(60);
        ui.capture("settings-070");
        ui.click("apply");
        QCOMPARE(ui.prefs.cfg["palette"].toString(), "lagoon");
        QVERIFY(ui.prefs.cfg["stream"].toBool());
        ui.click("themeCopy");
        QCOMPARE(field->property("text").toString(), ui.prefs.shareLook(ui.prefs.cfg));
    }

    void heartBesideTheTitle()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *heart = ui.item("heart");
        auto *title = ui.item("track")->parentItem();
        auto *card = ui.item("card");
        QTRY_VERIFY(ui.item("play")->isEnabled());
        QVERIFY(!heart->isVisible());
        ui.backend.put("like", QVariantMap {{"on", false}});
        QVERIFY(heart->isVisible());
        QTest::qWait(400);
        auto left = [&](QQuickItem *i) { return i->mapRectToItem(card, i->boundingRect()).left(); };
        auto fits = [&] {
            return left(heart) >= left(title) + title->property("shownWidth").toReal()
                && (!ui.item("spectrum")->isVisible() || left(heart) + heart->width() <= left(ui.item("spectrum")))
                && left(heart) + heart->width() <= card->width();
        };
        QVERIFY(fits());
        ui.capture("heart-off");
        QSignalSpy asked(&ui.backend.library, &Library::asked), moved(&ui.backend, &Backend::moved);
        ui.click("heart");
        QCOMPARE(asked.size(), 1);
        QCOMPARE(asked.takeFirst().first().toString(), "like");
        QVERIFY(moved.isEmpty()); // The header around it still drags the card.
        const auto corner = card->mapToScene({30, 30}).toPoint();
        QTest::mousePress(ui.window, Qt::LeftButton, {}, corner);
        QTest::mouseRelease(ui.window, Qt::LeftButton, {}, corner);
        QCOMPARE(moved.size(), 1);
        QVERIFY(asked.isEmpty());
        ui.backend.put("like", QVariantMap {{"on", true}});
        auto media = ui.backend.data["media"].toMap();
        media["title"] = "A much longer title that cannot fit on the card";
        ui.backend.put("media", media);
        QTest::qWait(600);
        QVERIFY(fits());
        ui.capture("heart-long");
        ui.backend.put("frame", QVariantMap {});
        QTRY_VERIFY_WITH_TIMEOUT(!ui.item("spectrum")->isVisible(), 3500);
        QTest::qWait(400);
        QVERIFY(fits());
        ui.capture("heart-silent");
        ui.backend.put("like", QVariantMap {{"on", false}, {"error", "scope"}});
        QCOMPARE(ui.item("artist")->property("text").toString(), "Reconnect Spotify");
        ui.backend.put("like", QVariantMap {{"on", true}});
        media["speech"] = true;
        media["playing"] = true;
        ui.backend.put("media", media);
        QVERIFY(!heart->isVisible());
        media["speech"] = false;
        ui.backend.put("media", media);
        QVERIFY(heart->isVisible());
        ui.backend.command("expand");
        QVERIFY(!heart->isVisible()); // The compact card lets clicks through.
    }

    void spotifySettings()
    {
        Scene ui("Settings");
        QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
        ui.window->resize(1582, 1300);
        QTest::qWait(60);
        QSignalSpy asked(&ui.backend.library, &Library::asked);
        auto *button = ui.item("spotifyButton");
        auto *field = ui.item("spotifyClient");
        QVERIFY(button && field);
        QVERIFY(!button->isEnabled());
        ui.backend.put("spotify", QVariantMap {{"connected", false}, {"redirect", "http://127.0.0.1:8898/callback"}});
        QCOMPARE(ui.item("spotifyRedirect")->property("text").toString(), "http://127.0.0.1:8898/callback");
        ui.capture("spotify-off");
        ui.click("spotifyClient");
        for (char c : QByteArray("abc123"))
            QTest::keyClick(ui.window, c);
        ui.click("spotifyButton");
        QCOMPARE(asked.takeFirst(), QVariantList({"connect", -1, "abc123"}));
        ui.backend.put("spotify", QVariantMap {{"error", "client"}, {"client", "abc123"}});
        QVERIFY(ui.item("spotifyError")->isVisible());
        ui.language("pl");
        ui.capture("spotify-error-pl");
        ui.backend.put("spotify", QVariantMap {{"phase", "waiting"}});
        QVERIFY(!field->isVisible() && !ui.item("spotifyError")->isVisible());
        QTest::qWait(50);
        ui.click("spotifyButton");
        QCOMPARE(asked.takeFirst().first().toString(), "cancel");
        // Signed in before the liked songs: offer to connect again, keep the old access.
        ui.backend.put("spotify", QVariantMap {{"connected", true}, {"library", false}, {"client", "abc123"}});
        QTest::qWait(50);
        ui.capture("spotify-again-pl");
        ui.click("spotifyAgain");
        QCOMPARE(asked.takeFirst(), QVariantList({"connect", -1, "abc123"}));
        ui.backend.put("spotify", QVariantMap {{"connected", true}, {"phase", "waiting"}});
        QTest::qWait(50);
        ui.click("spotifyButton");
        QCOMPARE(asked.takeFirst().first().toString(), "cancel");
        ui.backend.put("spotify", QVariantMap {{"connected", true}, {"library", true}});
        QVERIFY(!ui.item("spotifyAgain")->isVisible());
        QTest::qWait(50);
        ui.capture("spotify-on-pl");
        ui.click("spotifyButton");
        QCOMPARE(asked.takeFirst().first().toString(), "disconnect");
    }

    void safeButtonRoundTrip()
    {
        Scene ui;
        QVERIFY(ui.window);
        auto cfg = ui.prefs.cfg;
        cfg["hover"] = true;
        QVERIFY(ui.prefs.save(cfg));
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *button = ui.item("safe");
        QVERIFY(button);
        QTRY_VERIFY(button->isEnabled());
        const auto initial = button->property("text").toString();
        ui.click("safe");
        QTRY_COMPARE(ui.item("card")->height(), 64.0);
        QVERIFY(!ui.backend.data["hover"].toBool());
        ui.backend.command("expand");
        QTRY_VERIFY(button->isEnabled());
        const auto active = button->property("text").toString();
        ui.capture("safe-active");
        ui.click("safe");
        QVERIFY(ui.backend.data["hover"].toBool());
        QVERIFY(initial != active);
        QCOMPARE(button->property("text").toString(), initial);
        QCOMPARE(ui.backend.data["mode"].toString(), "compact");
        QTest::mouseMove(ui.window, {5, 5});
        QTest::mouseMove(ui.window, {90, 50});
        QTRY_COMPARE_WITH_TIMEOUT(ui.backend.data["mode"].toString(), "hover", 800);
        ui.prefs.load();
        QVERIFY(ui.prefs.cfg["hover"].toBool());
    }

    void desktopHoverAndDrag()
    {
        Scene ui;
        auto passive = ui.prefs.cfg;
        passive["hover"] = false;
        QVERIFY(ui.prefs.save(passive));
        QVERIFY(ui.window);
        ui.backend.command("toggle");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto mode = [&] { return ui.backend.data["mode"].toString(); };
        QSignalSpy moved(&ui.backend, &Backend::moved);
        QPoint inside(90, 50), outside(5, 5);
        auto drag = [&] {
            QTest::mousePress(ui.window, Qt::LeftButton, {}, inside);
            QTest::mouseMove(ui.window, inside + QPoint(40, 4));
            QTest::mouseRelease(ui.window, Qt::LeftButton, {}, inside + QPoint(40, 4));
        };
        QTest::mouseMove(ui.window, inside);
        QTest::qWait(250);
        drag();
        QCOMPARE(mode(), "compact");
        QVERIFY(moved.isEmpty());
        QTest::mouseMove(ui.window, outside);
        auto cfg = ui.prefs.cfg;
        cfg["hover"] = true;
        QVERIFY(ui.prefs.save(cfg));
        QTest::mouseMove(ui.window, inside);
        QTest::qWait(80);
        QCOMPARE(mode(), "compact");
        QTRY_COMPARE_WITH_TIMEOUT(mode(), "hover", 800);
        QTRY_COMPARE(ui.item("card")->height(), 144.0);
        drag();
        QVERIFY(moved.size() >= 2);
        QCOMPARE(moved.first().first().toInt(), 40);
        QVERIFY(moved.last().last().toBool());
        QTest::mouseMove(ui.window, outside);
        QTest::qWait(130);
        QCOMPARE(mode(), "hover");
        QTRY_COMPARE_WITH_TIMEOUT(mode(), "compact", 800);
        ui.backend.command("expand");
        QTest::mouseMove(ui.window, inside);
        QTest::mouseMove(ui.window, outside);
        QTest::qWait(410);
        QCOMPARE(mode(), "pinned");
        ui.backend.command("safe");
        QTest::mouseMove(ui.window, inside);
        QTest::qWait(240);
        QCOMPARE(mode(), "compact");
    }

    void liveThemeAndLanguage()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        ui.language("pl");
        ui.lightTheme();
        auto *track = ui.item("track");
        QVERIFY(track);
        QTRY_COMPARE(track->property("text").toString(), QStringLiteral("HUM"));
        QTRY_COMPARE(track->property("color").value<QColor>(), ui.theme.foreground());
        ui.capture("light-pl");
        ui.populate();
        auto media = ui.backend.data["media"].toMap();
        media["playing"] = true;
        media["volume"] = 1.0;
        ui.backend.put("media", media);
        ui.capture("playing-pl");
        ui.language("ar");
        QTRY_VERIFY(track->mapToScene({}).x() > ui.item("spectrum")->mapToScene({}).x());
        ui.capture("expanded-rtl");
    }

    void sensitivityPreview()
    {
        Scene ui("Settings");
        QVERIFY(ui.window);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *slider = ui.item("sensitivity");
        QVERIFY(slider);
        QCOMPARE(slider->property("value").toInt(), 175);
        auto *bar = ui.item("spectrum")->childItems().first();
        slider->setProperty("value", 50);
        QTRY_VERIFY_WITH_TIMEOUT(bar->height() < 8, 500);
        slider->setProperty("value", 250);
        QTRY_VERIFY_WITH_TIMEOUT(bar->height() > 14, 500);
        ui.click("apply");
        ui.prefs.load();
        QCOMPARE(ui.prefs.cfg["sensitivity"].toInt(), 250);
    }

    void pulseSettings()
    {
        Scene ui("Settings");
        QVERIFY(ui.window);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        ui.language("pl");
        auto *slider = ui.item("pulseSensitivity");
        auto *row = ui.item("pulseBands");
        QVERIFY(slider && row);
        QCOMPARE(slider->property("value").toInt(), 150);
        QCOMPARE(ui.window->property("bandMask").toInt(), 3);
        slider->forceActiveFocus(Qt::TabFocusReason);
        QTest::qWait(100);
        auto buttons = row->childItems();
        QVERIFY(buttons.size() >= 12);
        for (auto index : {1, 11}) {
            auto *key = buttons[index];
            QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier,
                              key->mapToScene(key->boundingRect().center()).toPoint());
        }
        QCOMPARE(ui.window->property("bandMask").toInt(), 2049);
        slider->setProperty("value", 165);
        QVERIFY(!ui.prefs.cfg["pulsePeak"].toBool());
        ui.click("pulsePeak");
        ui.capture("pulse-pl");
        ui.click("apply");
        ui.prefs.load();
        QCOMPARE(ui.prefs.cfg["pulseBands"].toInt(), 2049);
        QCOMPARE(ui.prefs.cfg["pulseSensitivity"].toInt(), 165);
        QVERIFY(ui.prefs.cfg["pulsePeak"].toBool());
        QCOMPARE(ui.prefs.cfg["sensitivity"].toInt(), 175);
        for (auto key : {"pulseBands", "pulseSensitivity"}) {
            auto invalid = ui.prefs.cfg;
            invalid[key] = 4096;
            QVERIFY(!ui.prefs.save(invalid));
        }
    }

    void scaledLyricsControls()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto cfg = ui.prefs.cfg;
        cfg["lyrics"] = true;
        cfg["motion"] = false;
        QSignalSpy action(&ui.backend, &Backend::action);
        ui.backend.put("lyrics", QVariantMap{{"index", 0}, {"current", "Long line for font scaling and layout"}});
        for (auto scale : {75, 120, 160, 100}) {
            cfg["scale"] = scale;
            QVERIFY(ui.prefs.save(cfg));
            auto *card = ui.item("card");
            auto *controls = ui.item("controls");
            QTRY_COMPARE(card->height(), 208.0);
            QTRY_VERIFY(controls->isEnabled());
            const auto mapped = card->mapRectToScene(card->boundingRect());
            QVERIFY(qAbs(mapped.width() - 3.2 * scale) < 1);
            QVERIFY(QRectF(QPointF(), ui.window->size()).contains(mapped));
            action.clear();
            ui.click("play");
            QCOMPARE(action.count(), 1);
            QCOMPARE(action.first().first().toString(), "play");
        }
    }

    void stylesAndLyrics()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *card = ui.item("card");
        auto cfg = ui.prefs.cfg;
        cfg["lyrics"] = true;
        cfg["fontFamily"] = "Noto Sans";
        const QStringList palettes{"lagoon", "peach", "matcha", "paper", "mono", "dusk"};
        const QStringList styles{"halo", "duo", "capsule"};
        QSet<QRgb> backgrounds;
        for (int i = 0; i < palettes.size(); ++i) {
            cfg["palette"] = palettes[i];
            cfg["style"] = styles[i % 3];
            QVERIFY(ui.prefs.save(cfg));
            backgrounds.insert(card->property("base").value<QColor>().rgb());
            ui.capture(palettes[i]);
        }
        QCOMPARE(backgrounds.size(), palettes.size());
        ui.backend.put("lyrics", QVariantMap{{"index", 3}, {"previous", "Previous"}, {"current", "Line A"}, {"next", "Line B"}});
        auto *strip = ui.item("lyricsStrip");
        QVERIFY(strip);
        QTRY_VERIFY(strip->isVisible());
        QTRY_COMPARE(strip->property("activeText").toString(), "Line A");
        ui.backend.put("lyrics", QVariantMap{{"index", 4}, {"previous", "Line A"}, {"current", "Line B"}, {"next", "Line C"}});
        QTRY_COMPARE(strip->property("activeText").toString(), "Line B");
        QTRY_COMPARE(card->height(), 208.0);
        QTRY_VERIFY(ui.item("controls")->isEnabled());
        // The line goes below the controls, which stay where they are without one.
        auto *controls = ui.item("controls");
        QCOMPARE(controls->y(), 63.0);
        QTRY_VERIFY(strip->height() >= 60 && strip->y() + strip->height() <= card->height());
        QVERIFY(strip->y() >= controls->y() + controls->height());
        ui.capture("expanded-lyrics");
        ui.backend.command("expand");
        QTRY_COMPARE(card->height(), 88.0);
        ui.capture("compact-lyrics");
        ui.backend.put("lyrics", QVariantMap{});
        QTRY_VERIFY(!strip->isVisible());
    }

    void windowScaleStaysWithPreview()
    {
        Scene ui("Settings");
        QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
        auto *slider = ui.item("sizeSlider");
        auto *preview = ui.item("preview");
        auto *scroll = ui.item("settingsScroll");
        QVERIFY(slider && preview && scroll);
        ui.language("pl");
        ui.window->resize(ui.window->minimumSize());
        auto pinned = [&] {
            auto box = slider->mapRectToScene(slider->boundingRect());
            return box.top() >= preview->mapRectToScene(preview->boundingRect()).bottom()
                && box.bottom() <= scroll->mapToScene({}).y();
        };
        QTRY_VERIFY_WITH_TIMEOUT(pinned(), 500);
        ui.item("web")->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY_WITH_TIMEOUT(ui.item("web")->mapToItem(scroll, QPointF()).y() < scroll->height(), 600);
        QVERIFY(pinned());
        slider->setProperty("value", 140);
        const auto scale = preview->scale();
        slider->setProperty("value", 160);
        QTRY_VERIFY_WITH_TIMEOUT(preview->scale() > scale, 500);
        ui.capture("window-size-small");
        ui.click("apply");
        QCOMPARE(ui.prefs.cfg["scale"].toInt(), 160);
    }

    void coverColorsTheCard()
    {
        Scene ui;
        ui.populate();
        auto *card = ui.item("card");
        QVERIFY(card);
        auto color = [&](const char *name) { return card->property(name).value<QColor>(); };
        for (const QColor tint : {QColor("#be763a"), QColor("#4e49ab"), QColor("#ead031"), QColor("#5b2624")}) {
            ui.backend.put("art", QVariantMap {{"tint", tint}});
            QVERIFY(qAbs(color("base").hslHue() - tint.hslHue()) < 4);
            QVERIFY(color("base").hslSaturationF() > 0.3 && color("base").lightnessF() < 0.25);
            QVERIFY(color("accent").hslSaturationF() > 0.5 && color("accent").lightnessF() > 0.6);
        }
        ui.backend.put("art", QVariantMap {{"tint", QColor("#303032")}});
        QVERIFY(color("base").hslSaturationF() < 0.1 && color("accent").hslSaturationF() < 0.1);
    }

    void tilesUseTheWholeWindow()
    {
        Scene ui("Settings");
        QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
        auto tile = [&](const char *inside) {
            auto *i = ui.item(inside);
            while (i && !i->property("slot").isValid()) i = i->parentItem();
            return i ? i->mapRectToScene(i->boundingRect()) : QRectF();
        };
        const QStringList all {"styleBox", "glow", "sparks", "sensitivity", "follow", "web", "toggleKey", "updates", "spotifyButton"};
        ui.language("pl");
        for (int width : {1582, 1120, 760, 360}) {
            ui.window->resize(width, 856);
            QTest::qWait(60);
            QList<QRectF> seen;
            qreal left = width, right = 0;
            for (const auto &name : all) {
                const auto r = tile(name.toLatin1());
                QVERIFY(!r.isEmpty());
                for (const auto &other : seen) QVERIFY2(!other.intersects(r), qPrintable(name));
                seen << r;
                left = qMin(left, r.left());
                right = qMax(right, r.right());
            }
            QVERIFY2(left < 30 && width - right < 45, qPrintable(QString("%1: %2..%3").arg(width).arg(left).arg(right)));
            ui.capture(QString("tiles-%1").arg(width));
        }
    }

    void updateButton()
    {
        Scene ui("Settings");
        QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
        ui.window->resize(1582, 1200); // Everything fits without scrolling.
        QTest::qWait(60);
        QSignalSpy actions(&ui.backend, &Backend::action);
        auto *button = ui.item("updateButton");
        QVERIFY(button);
        QCOMPARE(button->property("text").toString(), "Check now");
        ui.capture("update-none");
        ui.click("updateButton");
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions.takeLast().first().toString(), "checkUpdate");
        ui.backend.put("update", QVariantMap {{"state", "downloading"}, {"version", "9.9.9"}});
        QVERIFY(!button->isEnabled());
        ui.backend.put("update", QVariantMap {{"state", "ready"}, {"version", "9.9.9"}});
        QCOMPARE(button->property("text").toString(), "Update");
        QVERIFY(ui.item("updateStatus")->property("text").toString().contains("9.9.9"));
        ui.capture("update-ready");
        ui.click("updateButton");
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions.takeLast().first().toString(), "update");
        ui.item("updates")->setProperty("checked", false);
        ui.click("apply");
        ui.prefs.load();
        QCOMPARE(ui.prefs.cfg["updates"].toBool(), false);
    }

    void languageSwitch()
    {
        Scene ui("Settings");
        QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
        QCOMPARE(ui.item("save")->property("text").toString(), "Save");
        ui.item("languageBox")->setProperty("currentIndex", 2);
        QCOMPARE(ui.item("save")->property("text").toString(), "Zapisz");
        QCOMPARE(ui.prefs.cfg["language"].toString(), "auto");
        ui.click("apply");
        ui.prefs.load();
        QCOMPARE(ui.prefs.cfg["language"].toString(), "pl");
        ui.item("languageBox")->setProperty("currentIndex", 0);
        QCOMPARE(ui.item("save")->property("text").toString(), "Save");
    }

    void effects()
    {
        {
            Scene ui("Settings");
            QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
            ui.item("glowBox")->setProperty("currentIndex", 1);
            ui.item("glowStrength")->setProperty("value", 220);
            ui.item("glowSize")->setProperty("value", 28);
            ui.item("glowReact")->setProperty("value", 150);
            ui.item("particleAmount")->setProperty("value", 160);
            for (auto id : {"sparks", "dust", "ripple"}) ui.item(id)->setProperty("checked", true);
            ui.capture("effects-settings");
            ui.click("apply");
            ui.prefs.load();
            const auto &c = ui.prefs.cfg;
            QCOMPARE(c["glowStyle"].toString(), "neon");
            QCOMPARE(c["glowStrength"].toInt(), 220);
            QCOMPARE(c["glowSize"].toInt(), 28);
            QCOMPARE(c["glowReact"].toInt(), 150);
            QCOMPARE(c["particleAmount"].toInt(), 160);
            QVERIFY(c["sparks"].toBool() && c["dust"].toBool() && c["ripple"].toBool());
        }
        Scene ui;
        ui.populate();
        ui.backend.command("toggle");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto cfg = ui.prefs.cfg;
        QVERIFY(ui.item("glowEffect") && !ui.item("particlesEffect") && !ui.item("dustEffect"));
        for (auto id : {"sparks", "dust", "ripple"}) cfg[id] = true;
        QVERIFY(ui.prefs.save(cfg));
        auto *field = ui.item("particlesEffect");
        QVERIFY(field && ui.item("dustEffect"));
        auto frame = ui.backend.data["frame"].toMap();
        auto pulse = [&](double p) { frame["pulse"] = p; ui.backend.put("frame", frame); };
        auto flying = [&] {
            int n = 0;
            for (auto *i : field->childItems()) n += i->isVisible() && i->width() > 0;
            return n;
        };
        pulse(1);
        QCOMPARE(field->property("beats").toInt(), 0); // Paused: nothing moves.
        pulse(0);
        auto media = ui.backend.data["media"].toMap();
        media["playing"] = true;
        ui.backend.put("media", media);
        QTRY_COMPARE(ui.item("card")->opacity(), 1.0);
        pulse(1);
        pulse(.7);
        QCOMPARE(field->property("beats").toInt(), 1); // A decay is not a beat.
        QVERIFY(flying() >= 8);
        for (auto look : {"soft", "neon", "rainbow", "breathe"}) {
            cfg["glowStyle"] = look;
            cfg["glowSize"] = 32;
            cfg["glowStrength"] = 200;
            QVERIFY(ui.prefs.save(cfg));
            pulse(0);
            pulse(1);
            QTest::qWait(130);
            if (!qEnvironmentVariableIsEmpty("HUM_UI_SHOTS"))
                QVERIFY(ui.window->grabWindow().save(qEnvironmentVariable("HUM_UI_SHOTS") + "/glow-" + look + ".png"));
        }
        pulse(0);
        QTRY_COMPARE_WITH_TIMEOUT(flying(), 0, 1500); // Every particle finishes and hides.
        cfg["motion"] = false;
        QVERIFY(ui.prefs.save(cfg));
        pulse(1);
        QCOMPARE(flying(), 0);
    }

    void personalization()
    {
        Scene ui("Settings");
        QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
        for (auto id : {"fontBox", "sizeSlider", "idleMinutes", "autoHide"})
            QVERIFY2(ui.item(id), id);
        QVERIFY(ui.item("autoHide")->property("checked").toBool());
        QVERIFY(ui.item("fontBox")->property("count").toInt() >= 1);
        ui.item("fontBox")->setProperty("currentIndex", qMin(1, ui.prefs.fonts().size() - 1));
        ui.item("sizeSlider")->setProperty("value", 115);
        ui.item("idleMinutes")->setProperty("value", 8);
        ui.item("styleBox")->setProperty("currentIndex", 5);
        ui.item("paletteBox")->setProperty("currentIndex", 3);
        ui.capture("personalization");
        ui.click("apply");
        ui.prefs.load();
        QCOMPARE(ui.prefs.cfg["fontFamily"].toString(), ui.item("fontBox")->property("displayText").toString());
        QCOMPARE(ui.prefs.cfg["scale"].toInt(), 115);
        QCOMPARE(ui.prefs.cfg["idleMinutes"].toInt(), 8);
        QCOMPARE(ui.prefs.cfg["style"].toString(), "halo");
        QCOMPARE(ui.prefs.cfg["palette"].toString(), "lagoon");
        ui.item("autoHide")->setProperty("checked", false);
        QVERIFY(!ui.item("idleMinutes")->isEnabled());
        ui.click("apply");
        QVERIFY(!ui.prefs.cfg["autoHide"].toBool());
    }

    void lyricsToggle()
    {
        Scene ui("Settings");
        QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
        auto *toggle = ui.item("lyrics");
        QVERIFY(toggle);
        QVERIFY(!toggle->property("checked").toBool());
        toggle->forceActiveFocus(Qt::TabFocusReason);
        ui.click("lyrics");
        ui.click("apply");
        ui.prefs.load();
        QVERIFY(ui.prefs.cfg.value("lyrics").toBool());
        ui.language("pl");
        toggle->forceActiveFocus(Qt::TabFocusReason);
        ui.capture("lyrics-settings");
        ui.click("lyrics");
        ui.click("save");
        QVERIFY(!ui.prefs.cfg.value("lyrics").toBool());
    }

#ifndef Q_OS_WIN // windows_tests covers the registry version.
    void loginToggle()
    {
        Scene ui("Settings");
        QVERIFY(ui.window);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        ui.language("pl");
        const auto path = ui.dir.filePath("autostart/hum.desktop");
        auto *toggle = ui.item("autostart");
        QVERIFY(toggle);
        QVERIFY(!toggle->property("checked").toBool());
        toggle->forceActiveFocus(Qt::TabFocusReason);
        ui.click("autostart");
        QVERIFY(toggle->property("checked").toBool());
        QVERIFY(!QFile::exists(path));
        ui.click("apply");
        QVERIFY(ui.prefs.property("autostart").toBool());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto text = file.readAll();
        file.close();
        QVERIFY(text.contains("Type=Application\n"));
        QVERIFY(text.contains("Exec=\"" + QCoreApplication::applicationFilePath().toUtf8() + "\" start\n"));
        const auto validate = QStandardPaths::findExecutable("desktop-file-validate");
        if (!validate.isEmpty()) QCOMPARE(QProcess::execute(validate, {path}), 0);
        ui.capture("autostart-pl");
        ui.click("autostart");
        QVERIFY(QFile::exists(path));
        ui.click("save");
        QTRY_VERIFY(!ui.window->isVisible());
        QVERIFY(!QFile::exists(path));
    }

    void loginCancelAndConflict()
    {
        Scene ui("Settings");
        QVERIFY(ui.window);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *toggle = ui.item("autostart");
        QVERIFY(toggle);
        toggle->forceActiveFocus();
        ui.click("autostart");
        QVERIFY(ui.dir.isValid());
        const auto path = ui.dir.filePath("autostart/hum.desktop");
        QVERIFY(!QFile::exists(path));
        QVERIFY(QDir().mkpath(ui.dir.filePath("autostart")));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("# custom entry\n");
        file.close();
        ui.click("apply");
        QVERIFY(ui.item("notice")->isVisible());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!ui.window->isVisible());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("# custom entry\n"));
    }
#endif

    void shortcutSettings()
    {
        Scene ui("Settings");
        QVERIFY(ui.window);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *expand = ui.item("expandKey");
        auto *toggle = ui.item("toggleKey");
        QVERIFY(expand && toggle);
        QCOMPARE(expand->property("text").toString(), Prefs::expandDefault);
        QCOMPARE(toggle->property("text").toString(), Prefs::toggleDefault);
        ui.language("pl");
        toggle->forceActiveFocus();
        ui.capture("bindings-pl");
        for (auto bad : {Prefs::expandDefault, "M", "SUPER+M;bad", "SUPER+SUPER+F1", "SUPER+F25"}) {
            toggle->setProperty("text", bad);
            ui.click("apply");
            QVERIFY(ui.item("notice")->isVisible());
            QCOMPARE(ui.prefs.cfg["toggleKey"].toString(), Prefs::toggleDefault);
        }
        ui.prefs.readBindings({QJsonObject{{"key", "m"}, {"modmask", 64}, {"description", "Minimize"}},
                               QJsonObject{{"key", "M"}, {"modmask", 65}, {"description", "HUM: menu"}}});
        toggle->setProperty("text", "Super+M");
        ui.click("apply");
        QVERIFY(ui.item("notice")->isVisible());
        QCOMPARE(ui.prefs.cfg["toggleKey"].toString(), Prefs::toggleDefault);
        QSignalSpy reload(&ui.prefs, &Prefs::shortcutsSaved);
        toggle->setProperty("text", "control + super + F9");
        ui.click("apply");
        ui.prefs.load();
        QCOMPARE(ui.prefs.cfg["toggleKey"].toString(), "SUPER+CTRL+F9");
        QCOMPARE(reload.count(), 1);
        ui.click("apply");
        QCOMPARE(reload.count(), 1);
    }
    void settingsSave()
    {
        Scene ui("Settings");
        QVERIFY(ui.window);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        ui.capture("settings");
        for (auto name : {"styleBox", "paletteBox", "bg", "fg", "accent", "radiusBox", "opacityBox",
                          "motion", "glow", "hoverBox", "web", "save", "apply", "preview", "notice"})
            QVERIFY2(ui.item(name), name);
        QVERIFY(ui.item("hoverBox")->property("checked").toBool());
        QVERIFY(ui.item("web")->property("checked").toBool());
        ui.item("web")->setProperty("checked", false);
        ui.item("styleBox")->setProperty("currentIndex", 7);
        ui.item("paletteBox")->setProperty("currentIndex", 8);
        ui.item("radiusBox")->setProperty("value", 7);
        ui.item("opacityBox")->setProperty("value", 86);
        ui.item("bg")->setProperty("text", "#151124");
        ui.item("hoverBox")->setProperty("checked", true);
        QTRY_COMPARE(ui.item("preview")->property("curve").toInt(), 7);
        QTRY_COMPARE(ui.item("preview")->property("base").value<QColor>(), QColor("#151124"));
        QCOMPARE(ui.prefs.cfg["style"].toString(), "rounded");
        ui.capture("custom");
        ui.item("bg")->setProperty("text", "#gg0000");
        ui.click("save");
        QVERIFY(ui.window->isVisible());
        QVERIFY(ui.item("notice")->isVisible());
        ui.prefs.load();
        QCOMPARE(ui.prefs.cfg["style"].toString(), "rounded");
        ui.item("bg")->setProperty("text", "#151124");
        ui.click("apply");
        QVERIFY(ui.window->isVisible());
        QCOMPARE(ui.prefs.cfg["style"].toString(), "custom");
        QCOMPARE(ui.prefs.cfg["opacity"].toInt(), 86);
        QCOMPARE(ui.prefs.cfg["radius"].toInt(), 7);
        QCOMPARE(ui.prefs.cfg["bg"].toString(), "#151124");
        QVERIFY(ui.backend.data["hover"].toBool());
        ui.item("styleBox")->setProperty("currentIndex", 3);
        ui.item("paletteBox")->setProperty("currentIndex", 1);
        QTest::keyClick(ui.window, Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(!ui.window->isVisible());
        ui.prefs.load();
        QCOMPARE(ui.prefs.cfg["style"].toString(), "glass");
        QCOMPARE(ui.prefs.cfg["palette"].toString(), "omarchy");
        QVERIFY(!ui.prefs.cfg["https"].toBool());
    }

#ifndef Q_OS_WIN
    void settingsWithoutOmarchy()
    {
        Scene ui("Settings", false);
        QVERIFY(ui.window && QTest::qWaitForWindowExposed(ui.window));
        ui.window->resize(1582, 1300);
        QTest::qWait(60);
        QVERIFY(!ui.item("paletteBox")->property("labels").toStringList().contains("Omarchy"));
        QCOMPARE(ui.item("paletteBox")->property("count").toInt(), 8);
        for (auto name : {"follow", "expandKey", "toggleKey"})
            QVERIFY2(!ui.item(name)->isVisible(), name);
        QVERIFY(ui.item("expandCommand")->property("text").toString().endsWith(" expand"));
        QVERIFY(ui.item("toggleCommand")->isVisible());
        ui.language("pl");
        ui.capture("no-omarchy-pl");
        // The list is shorter, yet each entry still saves its own value.
        ui.item("paletteBox")->setProperty("currentIndex", 1);
        ui.click("apply");
        QCOMPARE(ui.prefs.cfg["palette"].toString(), "dusk");
        QCOMPARE(ui.prefs.cfg["expandKey"].toString(), "SUPER+SHIFT+M");
        // Settings brought over from Omarchy fall back to the cover's colors.
        auto cfg = ui.prefs.cfg;
        cfg["palette"] = "omarchy";
        QVERIFY(ui.prefs.save(cfg));
        ui.prefs.load();
        QCOMPARE(ui.prefs.cfg["palette"].toString(), "cover");
    }
#endif

    void settingsCancel()
    {
        Scene ui("Settings");
        QVERIFY(ui.window);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        ui.language("da");
        ui.lightTheme();
        QVERIFY(ui.item("save"));
        QCOMPARE(ui.item("save")->property("text").toString(), "Gem");
        QCOMPARE(ui.item("styleBox")->property("currentIndex").toInt(), 2);
        ui.item("hoverBox")->forceActiveFocus(Qt::TabFocusReason);
        ui.click("hoverBox");
        QVERIFY(!ui.item("hoverBox")->property("checked").toBool());
        ui.capture("settings-da");
        ui.language("pl");
        ui.window->resize(ui.window->minimumSize());
        ui.capture("settings-small-pl");
        #ifdef Q_OS_WIN
        auto *web = ui.item("lyrics"); // The artwork switch is hidden there.
#else
        auto *web = ui.item("web");
#endif
        auto *scroll = ui.item("settingsScroll");
        QVERIFY(web && scroll);
        auto *bar = QQmlProperty(scroll, "ScrollBar.vertical", qmlContext(scroll)).read().value<QQuickItem *>();
        QVERIFY(bar);
        QTRY_VERIFY_WITH_TIMEOUT(bar->height() >= scroll->height() - 1, 500);
        QVERIFY(bar->mapToItem(scroll, QPointF()).x() >= scroll->width() - 14);
        ui.item("styleBox")->forceActiveFocus(Qt::TabFocusReason);
        for (int i = 0; i < 50 && !web->hasActiveFocus(); ++i)
            QTest::keyClick(ui.window, Qt::Key_Tab);
        QVERIFY(web->hasActiveFocus());
        QTRY_VERIFY_WITH_TIMEOUT(web->mapToItem(scroll, {0, web->height()}).y() <= scroll->height() + 1, 600);
        ui.capture("settings-bottom-pl");
        ui.language("ar");
        ui.capture("settings-rtl");
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!ui.window->isVisible());
        QVERIFY(ui.prefs.cfg["hover"].toBool());
    }

    void settingsKeyboard()
    {
        Scene ui("Settings");
        QVERIFY(ui.window);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *choice = ui.item("styleBox");
        QVERIFY(choice);
        QTest::qWait(100);
        const QImage page = ui.window->grabWindow();
        ui.click("styleBox");
        ui.capture("style-menu");
        QTest::qWait(220);
        // An opaque menu must hide the accent track of the slider underneath it.
        auto *slider = ui.item("opacityBox");
        QVERIFY(slider);
        const auto track = slider->mapToScene({30, slider->height() / 2}).toPoint();
        const QImage menu = ui.window->grabWindow();
        const auto pixel = track * ui.window->devicePixelRatio();
        QVERIFY(menu.pixelColor(pixel) != page.pixelColor(pixel));
        QTest::keyClick(ui.window, Qt::Key_End);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(choice->property("currentIndex").toInt(), 7);
        ui.language("pl");
        QCOMPARE(choice->property("currentIndex").toInt(), 7);
        ui.click("paletteBox");
        ui.capture("palette-menu");
        QTest::keyClick(ui.window, Qt::Key_End);
        QTest::keyClick(ui.window, Qt::Key_Return);
        auto *bg = ui.item("bg");
        QVERIFY(bg);
        QTRY_VERIFY(bg->isVisible());
        QTest::qWait(250);
        ui.click("bg");
        QTest::keyClick(ui.window, Qt::Key_A, Qt::ControlModifier);
        for (char c : QByteArray("#525161"))
            QTest::keyClick(ui.window, c);
        QCOMPARE(bg->property("text").toString(), "#525161");
        ui.capture("custom-pl");
        ui.click("save");
        QTRY_VERIFY(!ui.window->isVisible());
        QCOMPARE(ui.prefs.cfg["bg"].toString(), "#525161");
    }

    void hoverLabelTracksPlayback()
    {
        Scene ui;
        QVERIFY(ui.window);
        ui.populate();
        ui.backend.command("expand");
        ui.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        auto *play = ui.item("play");
        auto *artist = ui.item("artist");
        QVERIFY(play && artist);
        QTRY_VERIFY(play->isEnabled());
        QTest::mouseMove(ui.window, play->mapToScene(play->boundingRect().center()).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(artist->property("text").toString(), "Play", 900);
        ui.click("play");
        auto media = ui.backend.data["media"].toMap();
        media["playing"] = true;
        ui.backend.put("media", media);
        QTRY_COMPARE_WITH_TIMEOUT(artist->property("text").toString(), "Pause", 900);
        QTest::mouseMove(ui.window, {12, 12});
        QTRY_COMPARE(artist->property("text").toString(), "Low Tide");
    }
};

QTEST_MAIN(UiTests)
#include "ui_tests.moc"
