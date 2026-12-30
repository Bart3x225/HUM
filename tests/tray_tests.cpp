#include <QApplication>
#include <QMenu>
#include <QtTest>
#include "backend.h"
#include "remote.h"
#include "translator.h"
#include "tray.h"

class TrayTests : public QObject {
    Q_OBJECT
private slots:
    void safeModeWhileHidden()
    {
        QTemporaryDir d;
        Translator translator(d.filePath("language"));
        Backend b;
        Remote remote(b);
        Tray tray(b, remote, translator);
        auto *safe = tray.item.contextMenu()->findChild<QAction *>("toggleSafe");
        QVERIFY(safe && safe->isCheckable());
        QVERIFY(!safe->isChecked());
        safe->trigger();
        QVERIFY(b.data["safe"].toBool());
        safe->trigger();
        QVERIFY(!b.data["safe"].toBool());
        QVERIFY(!b.data["hover"].toBool());
        QVERIFY(remote.Send("safe"));
        QVERIFY(remote.Send("safe"));
        QVERIFY(safe->isChecked());
        b.command("toggleSafe");
        QVERIFY(!safe->isChecked());
        QCOMPARE(remote.mode(), "hidden");
    }
    void actionsWhileHidden()
    {
        QTemporaryDir d;
        Translator translator(d.filePath("language"));
        Backend b;
        Remote remote(b);
        Tray tray(b, remote, translator);
        QSignalSpy actions(&b, &Backend::action);
        auto *menu = tray.item.contextMenu();
        QVERIFY(menu);
        auto *settings = menu->findChild<QAction *>("settings");
        auto *toggle = menu->findChild<QAction *>("toggle");
        auto *quit = menu->findChild<QAction *>("quit");
        QVERIFY(settings && toggle && quit);
        settings->trigger();
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions.takeFirst().first().toString(), "settings");
        QCOMPARE(b.data["mode"].toString(), "hidden");
        toggle->trigger();
        QCOMPARE(b.data["mode"].toString(), "compact");
        quit->trigger();
        QCOMPARE(b.data["mode"].toString(), "hidden");
    }
};
QTEST_MAIN(TrayTests)
#include "tray_tests.moc"
