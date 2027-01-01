#include "backend.h"
#include "update.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSettings>
#include <QtTest>

namespace {
class Reply : public QNetworkReply {
public:
    QByteArray body;
    Reply(const QNetworkRequest &request, QObject *parent) : QNetworkReply(parent)
    {
        setRequest(request);
        open(QIODevice::ReadOnly);
    }
    void abort() override { }
    qint64 bytesAvailable() const override { return body.size() + QNetworkReply::bytesAvailable(); }
    qint64 readData(char *data, qint64 max) override
    {
        const auto size = qMin(max, qint64(body.size()));
        memcpy(data, body.constData(), size);
        body.remove(0, size);
        return size ? size : -1;
    }
    void done(const QByteArray &bytes, int status = 200)
    {
        body = bytes;
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        if (status != 200)
            setError(ContentNotFoundError, "Test failure");
        setFinished(true);
        emit finished();
    }
};

class Network : public QNetworkAccessManager {
public:
    QList<Reply *> replies;
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *) override
    {
        replies << new Reply(request, this);
        return replies.last();
    }
};

QByteArray release(const QString &version, const QByteArray &file, const QByteArray &digestOf)
{
    const auto sum = QCryptographicHash::hash(digestOf, QCryptographicHash::Sha256).toHex();
    return QString(R"({"tag_name":"v%1","assets":[{"name":"other","size":1,"digest":"sha256:00"},
        {"name":"asset","size":%2,"digest":"sha256:%3"}]})").arg(version).arg(file.size()).arg(QString(sum)).toUtf8();
}

struct Setup {
    QTemporaryDir dir;
    Backend b;
    Network net;
    QString program = dir.filePath("bin/hum");
    std::unique_ptr<Updater> updater;
    Setup()
    {
        QDir().mkpath(dir.filePath("bin"));
        write(program, "old");
        start();
    }
    void start(bool own = true) { updater = std::make_unique<Updater>(b, dir.path(), Updater::Target {own ? program : QString(), "asset"}, &net); }
    QString state() const { return b.data["update"].toMap()["state"].toString(); }
    static void write(const QString &path, const QByteArray &bytes)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(bytes);
        f.close();
        f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
    static QByteArray read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
};
}

class UpdateTests : public QObject {
    Q_OBJECT
private slots:
    void asksOnlyWhenAllowed()
    {
        Setup t;
        auto *timer = t.updater->findChild<QTimer *>("updateDeadline");
        QVERIFY(!timer->isActive());
        t.b.put("cfg", QVariantMap {{"updates", true}});
        QVERIFY(timer->isActive() && timer->interval() >= 30000);
        t.b.put("cfg", QVariantMap {{"updates", false}});
        QVERIFY(!timer->isActive() && t.net.replies.isEmpty());
        t.b.put("cfg", QVariantMap {{"updates", true}});
        t.updater->check();
        QCOMPARE(t.net.replies.size(), 1);
        QCOMPARE(t.net.replies[0]->request().url(), QUrl("https://api.github.com/repos/Bart3x225/HUM/releases/latest"));
        t.net.replies[0]->done({}, 503);
        QCOMPARE(t.state(), "failed");
        QVERIFY(timer->interval() > 23 * 3600 * 1000); // Also after a failure: tomorrow.
    }

    void ignoresCurrentOldAndStrangeVersions()
    {
        Setup t;
        for (auto version : {HUM_VERSION, "0.0.1"}) {
            t.updater->check();
            t.net.replies.last()->done(release(version, "x", "x"));
            QCOMPARE(t.state(), "none");
        }
        for (auto version : {"99.0", "99.0.0/../../evil", "99.0.0-beta"}) {
            t.updater->check();
            t.net.replies.last()->done(release(version, "x", "x"));
            QCOMPARE(t.state(), "failed");
        }
        QCOMPARE(t.net.replies.size(), 5); // Nothing was downloaded.
    }

    void rejectsADifferentFile()
    {
        Setup t;
        QSignalSpy told(t.updater.get(), &Updater::available);
        t.updater->check();
        t.net.replies.last()->done(release("99.0.0", "evil", "good"));
        QCOMPARE(t.state(), "downloading");
        QCOMPARE(t.net.replies.last()->request().url(), QUrl("https://github.com/Bart3x225/HUM/releases/download/v99.0.0/asset"));
        t.net.replies.last()->done("evil");
        QCOMPARE(t.state(), "failed");
        QVERIFY(told.isEmpty());
        QVERIFY(QDir(t.dir.filePath("update")).isEmpty());
        t.b.command("update");
        QCOMPARE(Setup::read(t.program), QByteArray("old"));
    }

    void onlyPointsToTheReleaseWhenNotOurs()
    {
        Setup t;
        t.start(false); // For example installed by a package manager.
        t.updater->check();
        t.net.replies.last()->done(release("99.0.0", "x", "x"));
        QCOMPARE(t.net.replies.size(), 1);
        QCOMPARE(t.state(), "page");
        QCOMPARE(t.b.data["update"].toMap()["url"].toString(), "https://github.com/Bart3x225/HUM/releases/tag/v99.0.0");
    }

    void tellsOnceAndKeepsTheDownload()
    {
        Setup t;
        const QByteArray file = "new";
        {
            QSignalSpy told(t.updater.get(), &Updater::available);
            t.updater->check();
            t.net.replies.last()->done(release("99.0.0", file, file));
            t.net.replies.last()->done(file);
            QCOMPARE(t.state(), "ready");
            QCOMPARE(told.size(), 1);
            QCOMPARE(Setup::read(t.program), QByteArray("old")); // Waits for the click.
            QCOMPARE(Updater::stored(t.dir.path())["version"].toString(), "99.0.0");
        }
        t.start();
        QCOMPARE(t.state(), "none");
        QSignalSpy told(t.updater.get(), &Updater::available);
        t.updater->check();
        t.net.replies.last()->done(release("99.0.0", file, file));
        QCOMPARE(t.state(), "ready");
        QCOMPARE(t.net.replies.size(), 3); // Not downloaded again.
        QVERIFY(told.isEmpty());
    }

#ifndef Q_OS_WIN // tests/windows-live.ps1 runs the real installer instead.
    void installs()
    {
        Setup t;
        QSignalSpy restart(t.updater.get(), &Updater::restart);
        const QByteArray file = "#!/bin/sh\necho HUM 99.0.0\n";
        t.updater->check();
        t.net.replies.last()->done(release("99.0.0", file, file));
        t.net.replies.last()->done(file);
        t.b.command("update");
        QCOMPARE(restart.size(), 1);
        QCOMPARE(Setup::read(t.program), file);
        QVERIFY(QFileInfo(t.program).isExecutable());
        QCOMPARE(Setup::read(t.dir.filePath("previous")), QByteArray("old"));
        QVERIFY(!QFile::exists(t.program + ".new"));
    }

    void keepsTheOldProgramWhenTheNewOneDoesNotStart()
    {
        for (const QByteArray file : {"#!/bin/sh\nexit 127\n", "#!/bin/sh\necho HUM 98.0.0\n", "not a program"}) {
            Setup t;
            QSignalSpy restart(t.updater.get(), &Updater::restart);
            t.updater->check();
            t.net.replies.last()->done(release("99.0.0", file, file));
            t.net.replies.last()->done(file);
            QCOMPARE(t.state(), "ready");
            t.b.command("update");
            QVERIFY(restart.isEmpty());
            QCOMPARE(Setup::read(t.program), QByteArray("old"));
            QCOMPARE(t.state(), "page");
        }
    }

    void letsTheInstallerUnpackAnArchive()
    {
        for (const QByteArray result : {"0", "1"}) {
            Setup t;
            const auto script = t.dir.filePath("bin/install.sh");
            Setup::write(script, "[ \"$1\" = --update ] && cp \"$2\" \"$(dirname \"$0\")/got\"; exit " + result + "\n");
            t.updater = std::make_unique<Updater>(t.b, t.dir.path(), Updater::Target {t.program, "asset", script}, &t.net);
            QSignalSpy restart(t.updater.get(), &Updater::restart);
            t.updater->check();
            t.net.replies.last()->done(release("99.0.0", "archive", "archive"));
            t.net.replies.last()->done("archive");
            t.b.command("update");
            QCOMPARE(Setup::read(t.dir.filePath("bin/got")), QByteArray("archive"));
            QCOMPARE(restart.size(), result == "0" ? 1 : 0);
            QCOMPARE(t.state(), result == "0" ? "ready" : "page");
        }
    }

    void changedAfterTheDownload()
    {
        Setup t;
        const QByteArray file = "#!/bin/sh\necho HUM 99.0.0\n";
        t.updater->check();
        t.net.replies.last()->done(release("99.0.0", file, file));
        t.net.replies.last()->done(file);
        Setup::write(t.dir.filePath("update/99.0.0-asset"), "#!/bin/sh\necho HUM 99.0.0; echo evil\n");
        t.b.command("update");
        QCOMPARE(t.state(), "failed");
        QCOMPARE(Setup::read(t.program), QByteArray("old"));
    }
#endif
};

QTEST_GUILESS_MAIN(UpdateTests)
#include "update_tests.moc"
