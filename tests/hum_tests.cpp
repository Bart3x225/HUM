#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "games.h"
#include "prefs.h"
#include "remote.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

[[maybe_unused]] int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
[[maybe_unused]] QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class HUMTests : public QObject {
    Q_OBJECT

private slots:

    void defaultsAndIdle()
    {
        QTemporaryDir d;
        Backend b;
        Prefs p(b, d.filePath("config.json"));
        QCOMPARE(p.cfg.value("opacity").toInt(), 80);
        QCOMPARE(p.cfg.value("pulseSensitivity").toInt(), 150);
        QCOMPARE(p.cfg.value("pulseBands").toInt(), 3);
        QVERIFY(b.data["hover"].toBool());
        QVERIFY(!p.cfg.value("lyrics").toBool());
        QVERIFY(p.cfg.value("autoHide").toBool());
        QCOMPARE(p.cfg.value("idleMinutes").toInt(), 5);
        QCOMPARE(p.cfg.value("scale").toInt(), 100);
        QVERIFY(!p.cfg.value("fontFamily").toString().isEmpty());
        for (auto k : {"scale", "idleMinutes", "fontFamily", "lyrics", "autoHide"}) {
            auto c = p.cfg;
            c[k] = -1;
            QVERIFY(!p.valid(c));
        }
        b.command("toggle");
        auto *timer = b.findChild<QTimer *>("idleDeadline");
        QVERIFY(timer && timer->isActive());
        QCOMPARE(timer->interval(), 300000);
        timer->start(35);
        b.put("frame", QVariantMap{{"pulse", 1}});
        QTRY_COMPARE_WITH_TIMEOUT(b.data["mode"].toString(), "hidden", 300);
        const QVariantMap playing{{"playing",true}};
        b.put("media", playing);
        QCOMPARE(b.data["mode"].toString(), "compact");
        QVERIFY(!timer->isActive());
        b.command("toggle");
        b.put("media", QVariantMap{});
        b.put("media", playing);
        QCOMPARE(b.data["mode"].toString(), "hidden");
        b.command("expand");
        b.put("media", QVariantMap{});
        QVERIFY(timer->isActive());
        auto cfg = p.cfg;
        cfg["idleMinutes"] = 2;
        QVERIFY(p.save(cfg));
        QCOMPARE(timer->interval(), 120000);
        timer->start(25);
        QTRY_COMPARE_WITH_TIMEOUT(b.data["mode"].toString(), "hidden", 300);
        cfg["autoHide"] = false;
        QVERIFY(p.save(cfg));
        QCOMPARE(b.data["mode"].toString(), "compact");
        QVERIFY(!timer->isActive());
    }

    void startsHiddenUntilSomethingPlays()
    {
        const QVariantMap playing {{"playing", true}}, paused {{"playing", false}, {"title", "Song"}};
        for (bool autoHide : {true, false}) {
            Backend b;
            b.put("cfg", QVariantMap {{"autoHide", autoHide}});
            b.awaitMedia();
            b.put("media", paused);
            QCOMPARE(b.data["mode"].toString(), "hidden");
            b.put("media", playing);
            QCOMPARE(b.data["mode"].toString(), "compact");
            b.command("toggle"); // Hidden by hand stays hidden.
            b.put("media", paused);
            b.put("media", playing);
            QCOMPARE(b.data["mode"].toString(), "hidden");
        }
        Backend b;
        b.put("media", playing);
        b.awaitMedia();
        QCOMPARE(b.data["mode"].toString(), "compact");
        Backend shown;
        shown.awaitMedia();
        shown.command("toggle");
        QCOMPARE(shown.data["mode"].toString(), "compact");
    }

    void newOptions()
    {
        QTemporaryDir d;
        Backend b;
        Prefs p(b, d.filePath("config.json"));
        QCOMPARE(p.cfg["language"].toString(), "auto");
        QVERIFY(!p.cfg["follow"].toBool());
        for (const auto &[key, bad] : QList<QPair<QString, QVariant>> {{"glowStyle", "fire"}, {"glowStrength", 24},
                 {"glowSize", 33}, {"glowReact", 201}, {"particleAmount", 1.5}, {"sparks", 1}, {"follow", "yes"}, {"language", "xx"}}) {
            auto c = p.cfg;
            c[key] = bad;
            QVERIFY2(!p.valid(c), qPrintable(key));
        }
        // A file from before these options keeps working.
        auto old = p.cfg;
        for (auto k : {"glowStyle", "glowStrength", "glowSize", "glowReact", "sparks", "dust", "ripple",
                       "particleAmount", "follow", "language", "updates"}) old.remove(k);
        old["radius"] = 9;
        QFile f(p.path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument::fromVariant(old).toJson());
        f.close();
        p.load();
        QCOMPARE(p.cfg["radius"].toInt(), 9);
        QCOMPARE(p.cfg["glowStyle"].toString(), "soft");
        QVERIFY(!b.data["configError"].toBool());
    }

    void artworkDefaultAndOptOut()
    {
        QTemporaryDir d;
        QVERIFY(d.isValid());
        const QString file = d.filePath("config.json");
        {
            Backend b;
            Prefs fresh(b, file);
            fresh.load();
            QVERIFY(fresh.cfg.value("https").toBool());
            auto settings = fresh.cfg;
            settings["https"] = false;
            QVERIFY(fresh.save(settings));
        }
        Backend b;
        Prefs reopened(b, file);
        QVERIFY(!reopened.cfg.value("https").toBool());
    }

    void invalidExistingConfigDoesNotEnableDownloads()
    {
        QTemporaryDir d;
        Backend b;
        const auto file = d.filePath("config.json");
        QVERIFY(write(file, R"({"https":false,"style":"invalid"})"));
        Prefs prefs(b, file);
        QVERIFY(b.data["configError"].toBool());
        QVERIFY(!b.data["cfg"].toMap().value("https").toBool());
    }

    void legacySpectrumSettings()
    {
        QTemporaryDir d;
        Backend b;
        Prefs prefs(b, d.filePath("config.json"));
        auto legacy = prefs.cfg;
        legacy.remove("lyrics");
        legacy.remove("sensitivity");
        legacy.remove("pulseBands");
        legacy.remove("pulseSensitivity");
        legacy.remove("expandKey");
        legacy.remove("toggleKey");
        legacy["opacity"] = 80;
        legacy["https"] = true;
        QVERIFY(write(prefs.path, QJsonDocument::fromVariant(legacy).toJson()));
        prefs.load();
        QCOMPARE(prefs.cfg["sensitivity"].toInt(), 175);
        QCOMPARE(prefs.cfg.value("lyrics").typeId(), int(QMetaType::Bool));
        QVERIFY(!prefs.cfg.value("lyrics").toBool());
        QCOMPARE(prefs.cfg["pulseBands"].toInt(), 3);
        QCOMPARE(prefs.cfg["pulseSensitivity"].toInt(), 150);
        QCOMPARE(prefs.cfg["expandKey"].toString(), Prefs::expandDefault);
        QCOMPARE(prefs.cfg["toggleKey"].toString(), Prefs::toggleDefault);
        QCOMPARE(prefs.cfg["opacity"].toInt(), 80);
        QVERIFY(prefs.cfg["https"].toBool());
        auto next = prefs.cfg;
        next["sensitivity"] = 301;
        QVERIFY(!prefs.save(next));
    }

    void fileUpdatesPreserveGameMode()
    {
        QTemporaryDir d;
        Backend b;
        Prefs p(b, d.filePath("config.json"));
        auto c = p.cfg;
        c["hover"] = true;
        QVERIFY(p.save(c));
        b.command("safe");
        c["style"] = "glass";
        QSaveFile f(p.path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QVERIFY(f.write(QJsonDocument::fromVariant(c).toJson()) > 0);
        QVERIFY(f.commit());
        QTRY_COMPARE(p.cfg["style"].toString(), "glass");
        QVERIFY(!b.data["hover"].toBool());
        c["accent"] = "#112233\n";
        QVERIFY(!p.save(c));
    }
#ifndef Q_OS_WIN // Windows shortcuts are not symlinks.
    void configRejectsNonRegularFile()
    {
        QTemporaryDir d;
        Backend b;
        Prefs p(b, d.filePath("config.json"));
        QVERIFY(QFile::link(p.path, d.filePath("link")));
        // A symlink to a normal config is readable; never replace the symlink on save.
        Prefs linked(b, d.filePath("link"));
        auto c = linked.cfg;
        c["style"] = "sharp";
        QVERIFY(!linked.save(c));
        QVERIFY(QFileInfo(linked.path).isSymLink());
    }
#endif
    void ipcCommands()
    {
        Backend b;
        Remote r(b);
        QVERIFY(!r.Send("launch-shell"));
        QCOMPARE(b.data["mode"].toString(), "hidden");
        QVERIFY(r.Send("toggle"));
        QVERIFY(r.Send("expand"));
        QCOMPARE(b.data["mode"].toString(), "pinned");
        QVERIFY(r.Send("safe"));
        QCOMPARE(b.data["mode"].toString(), "compact");
    }
    void atomicPrefs()
    {
        QTemporaryDir d;
        Backend b;
        Prefs p(b, d.filePath("config.json"));
        QCOMPARE(p.cfg["style"].toString(), "rounded");
        auto c = p.cfg;
        c["hover"] = true;
        QVERIFY(p.save(c));
        b.command("toggle");
        b.command("enter");
        QCOMPARE(b.data["mode"].toString(), "hover");
        b.command("leave");
        QCOMPARE(b.data["mode"].toString(), "compact");
        c["style"] = "unknown";
        QVERIFY(!p.save(c));
        QVERIFY(write(p.path, "{"));
        QTRY_VERIFY(b.data["configError"].toBool());
        QCOMPARE(p.cfg["style"].toString(), "rounded");
    }
    void safeModePerApp()
    {
        QTemporaryDir dir;
        const auto file = dir.filePath("games.ini");
        Backend b;
        b.put("cfg", QVariantMap {{"hover", true}, {"gameSafe", true}});
        auto focus = [&](const QString &app) { b.put("focus", QVariantMap {{"app", app}, {"screen", "A"}}); };
        auto safe = [&] { return b.data["safe"].toBool(); };
        {
            Games games(b, file);
            b.command("toggle");
            focus("league/of");
            b.command("toggleSafe");
            QVERIFY(safe() && !b.data["hover"].toBool());
            focus("cs2");
            QVERIFY(!safe() && b.data["hover"].toBool());
            focus("league/of");
            QVERIFY(safe());
            focus(""); // An empty workspace.
            QVERIFY(!safe());
        }
        Games games(b, file); // Kept after a restart.
        focus("league/of");
        QVERIFY(safe());
        b.command("toggleSafe");
        focus("cs2");
        focus("league/of");
        QVERIFY(!safe());
        // `hum safe` from a launcher comes before the game has focus and covers everything.
        b.command("safe");
        focus("cs2");
        focus("mail");
        QVERIFY(safe());
        b.command("toggleSafe");
        focus("cs2");
        QVERIFY(!safe());
        // Turned off, safe mode stays as it is everywhere.
        b.put("cfg", QVariantMap {{"hover", true}, {"gameSafe", false}});
        b.command("toggleSafe");
        focus("mail");
        QVERIFY(safe());
    }

    void sharesALook()
    {
        QTemporaryDir dir;
        Backend b;
        Prefs prefs(b, dir.filePath("hum/config.json"), dir.filePath("hum.desktop"));
        auto mine = prefs.cfg;
        mine["style"] = "halo";
        mine["palette"] = "manual";
        mine["accent"] = "#12ab9f";
        mine["glowSize"] = 20;
        mine["dust"] = true;
        const auto code = prefs.shareLook(mine);
        QVERIFY(code.startsWith("HUM1-") && code.size() < 400);
        auto theirs = prefs.cfg;
        theirs["expandKey"] = "CTRL+ALT+F9";
        theirs["lyrics"] = true;
        theirs["sparks"] = true;
        const auto got = prefs.readLook("  " + code.left(20) + '\n' + code.mid(20) + " ", theirs); // Chats break lines.
        QCOMPARE(got["accent"].toString(), "#12ab9f");
        QCOMPARE(got["glowSize"].toInt(), 20);
        QVERIFY(got["dust"].toBool() && !got["sparks"].toBool());
        QCOMPARE(got["expandKey"].toString(), "CTRL+ALT+F9"); // Only the look travels.
        QVERIFY(got["lyrics"].toBool());
        QVERIFY(prefs.save(got));
        auto encode = [](const QByteArray &json) {
            return "HUM1-" + QString::fromLatin1(json.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        };
        for (const auto &bad : {QString(), QString("HUM1-"), code.left(30), code + '!', "HUM2-" + code.mid(5), encode("[]"),
                                encode(R"({"style":"evil"})"), encode(R"({"radius":999})"), encode(R"({"accent":"red"})")})
            QVERIFY2(prefs.readLook(bad, theirs).isEmpty(), qPrintable(bad));
        const auto odd = prefs.readLook(encode(R"({"style":"halo","fontFamily":"Not Installed","expandKey":"CTRL+Q"})"), theirs);
        QCOMPARE(odd["fontFamily"], theirs["fontFamily"]);
        QCOMPARE(odd["expandKey"].toString(), "CTRL+ALT+F9");
    }

    void unlockedStylesStay()
    {
        QTemporaryDir dir;
        Backend b;
        const auto file = dir.filePath("hum/config.json");
        {
            Prefs prefs(b, file, dir.filePath("hum.desktop"));
            QVERIFY(prefs.unlocked().isEmpty());
            b.discover("nonsense");
            b.discover("terminal");
            b.discover("terminal");
            b.discover("soul");
            QCOMPARE(prefs.unlocked(), QStringList({"terminal", "soul"}));
        }
        QVERIFY(QFile::remove(file)); // Even when the settings are reset.
        Backend other;
        Prefs prefs(other, file, dir.filePath("hum.desktop"));
        QCOMPARE(prefs.unlocked(), QStringList({"terminal", "soul"}));
        QFile f(dir.filePath("hum/unlocked.json"));
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write("broken") == 6);
        f.close();
        prefs.readUnlocked();
        QCOMPARE(prefs.unlocked().size(), 2);
        other.discover("fire"); // Repairs the file.
        Prefs again(other, file, dir.filePath("hum.desktop"));
        QCOMPARE(again.unlocked().size(), 3);
    }

    void likeShortcut()
    {
        QTemporaryDir dir;
        Backend b;
        Prefs prefs(b, dir.filePath("hum/config.json"), dir.filePath("hum.desktop"));
        auto cfg = prefs.cfg;
        cfg["likeKey"] = "";
        QVERIFY(prefs.save(cfg));
        cfg["likeKey"] = cfg["toggleKey"];
        QVERIFY(!prefs.save(cfg));
        // Settings from before, where the new default already expands the card.
        cfg["expandKey"] = Prefs::likeDefault;
        cfg.remove("likeKey");
        QFile f(prefs.path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument::fromVariant(cfg).toJson());
        f.close();
        prefs.load();
        QVERIFY(!b.data["configError"].toBool());
        QCOMPARE(prefs.cfg["expandKey"].toString(), Prefs::likeDefault);
        QVERIFY(prefs.cfg["likeKey"].toString().isEmpty());
    }

    void safeMode()
    {
        Backend b;
        QVERIFY(b.metaObject()->indexOfMethod("command(QString)") >= 0);
        auto send = [&](QString c) { QMetaObject::invokeMethod(&b, "command", Q_ARG(QString, c)); };
        auto state = [&] { return b.property("s").toMap(); };
        send("toggle");
        send("enter");
        QCOMPARE(state()["mode"].toString(), "compact");
        send("expand");
        QCOMPARE(state()["mode"].toString(), "pinned");
        send("safe");
        QCOMPARE(state()["mode"].toString(), "compact");
        QVERIFY(!state()["hover"].toBool());
        send("toggle");
        QCOMPARE(state()["mode"].toString(), "hidden");
    }
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#a78bfa"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

#ifndef Q_OS_WIN
    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

#endif
    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }
};

QTEST_MAIN(HUMTests)
#include "hum_tests.moc"
