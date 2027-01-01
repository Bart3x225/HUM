#include "update.h"
#include "backend.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QVersionNumber>
#include <memory>

namespace {
const QString repository = "https://github.com/Bart3x225/HUM/releases/";
constexpr qint64 day = 24 * 60 * 60, limit = 200 * 1024 * 1024;

QString ini(const QString &directory) { return directory + "/update.ini"; }
}

Updater::Target Updater::target()
{
    const auto program = QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
    const QDir folder = QFileInfo(program).dir();
#ifdef Q_OS_WIN
    // The portable version has no installer to replace it while it runs.
    const bool own = folder.exists("uninstall.exe") && !folder.exists("portable.txt");
    return {own ? program : QString(), "HUM-setup.exe"};
#else
    // Leave packages to their manager and developer builds to their developer.
    const bool own = program.startsWith(QDir::homePath() + '/') && QFileInfo(folder.path()).isWritable()
        && !folder.exists("CMakeCache.txt");
    // The download for every distribution brings its libraries and its installer.
    const auto installer = folder.filePath("install.sh");
    if (QFile::exists(installer))
        return {own ? program : QString(), "HUM-linux-x86_64.tar.gz", installer};
    return {own ? program : QString(), "HUM-linux-x86_64"};
#endif
}

Updater::Updater(Backend &owner, const QString &directory, const Target &target, QNetworkAccessManager *manager)
    : b(owner), dir(directory), goal(target), network(manager)
{
    // The files of an update that is now running are no longer needed.
    const auto last = stored(dir).value("version").toString();
    if (QVersionNumber::fromString(last) <= QVersionNumber::fromString(HUM_VERSION)) {
        QDir(dir + "/update").removeRecursively();
        if (!goal.installer.isEmpty() && !goal.program.isEmpty())
            QDir(QFileInfo(goal.program).path() + ".old").removeRecursively();
    } else // Ask again instead of trusting an old download.
        QSettings(ini(dir), QSettings::IniFormat).remove("checked");
    publish("none");
    daily.setObjectName("updateDeadline");
    daily.setSingleShot(true);
    connect(&daily, &QTimer::timeout, this, &Updater::check);
    connect(&b, &Backend::changed, this, &Updater::sync);
    connect(&b, &Backend::action, this, [this](const QString &command) {
        if (command == "checkUpdate")
            check();
        else if (command == "update")
            install();
    });
    sync();
}

QVariantMap Updater::stored(const QString &directory)
{
    QSettings file(ini(directory), QSettings::IniFormat);
    return {{"state", file.value("state", "none").toString()}, {"version", file.value("version").toString()},
            {"url", file.value("url").toString()}};
}

void Updater::sync()
{
    if (!b.data.value("cfg").toMap().value("updates").toBool()) {
        daily.stop();
        return;
    }
    // publish() leads here too, so a check in progress must not schedule another.
    if (daily.isActive() || state == "checking" || state == "downloading")
        return;
    const auto checked = QSettings(ini(dir), QSettings::IniFormat).value("checked", 0).toLongLong();
    const auto now = QDateTime::currentSecsSinceEpoch();
    // Never at the very start: signing in is busy enough.
    const auto wait = checked > now ? 0 : checked + day - now;
    daily.start(int(1000 * qBound<qint64>(30, wait, day)));
}

void Updater::publish(const QString &next, const QString &number, const QString &url)
{
    state = next;
    const QVariantMap value {{"state", next}, {"version", number}, {"url", url}};
    QSettings file(ini(dir), QSettings::IniFormat);
    for (auto i = value.cbegin(); i != value.cend(); ++i)
        file.setValue(i.key(), i.value());
    file.sync();
    b.put("update", value);
}

void Updater::announce()
{
    // One notification per version, not one per login.
    QSettings file(ini(dir), QSettings::IniFormat);
    if (file.value("told").toString() == version)
        return;
    file.setValue("told", version);
    emit available(version);
}

QString Updater::file() const
{
    return dir + "/update/" + version + '-' + goal.asset;
}

QNetworkReply *Updater::get(QNetworkRequest request)
{
    if (!network)
        network = new QNetworkAccessManager(this);
    request.setRawHeader("User-Agent", "HUM/" HUM_VERSION " (https://github.com/Bart3x225/HUM)");
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    pending = network->get(request);
    return pending;
}

void Updater::check()
{
    if (pending || state == "ready")
        return;
    daily.stop();
    publish("checking");
    QNetworkRequest request(QUrl("https://api.github.com/repos/Bart3x225/HUM/releases/latest"));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(10000);
    auto *reply = get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        pending.clear();
        // Also after a failure, so an outage does not turn into a stream of requests.
        QSettings(ini(dir), QSettings::IniFormat).setValue("checked", QDateTime::currentSecsSinceEpoch());
        if (reply->error() != QNetworkReply::NoError
            || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
            publish("failed");
        else
            parse(reply->read(1024 * 1024));
        sync();
    });
}

void Updater::parse(const QByteArray &json)
{
    const auto release = QJsonDocument::fromJson(json).object();
    static const QRegularExpression tag("\\Av(\\d{1,4}\\.\\d{1,4}\\.\\d{1,4})\\z");
    const auto match = tag.match(release["tag_name"].toString());
    if (!match.hasMatch()) {
        publish("failed");
        return;
    }
    version = match.captured(1);
    page = repository + "tag/v" + version;
    if (QVersionNumber::fromString(version) <= QVersionNumber::fromString(HUM_VERSION)) {
        publish("none");
        return;
    }
    for (const auto &item : release["assets"].toArray()) {
        const auto asset = item.toObject();
        const auto sum = asset["digest"].toString();
        const auto size = qint64(asset["size"].toDouble());
        if (goal.program.isEmpty() || asset["name"] != goal.asset || !sum.startsWith("sha256:") || size <= 0 || size > limit)
            continue;
        digest = QByteArray::fromHex(sum.mid(7).toLatin1());
        if (digest.size() != 32)
            continue;
        if (verified(file())) {
            publish("ready", version, page);
            announce();
        } else {
            download(QUrl(repository + "download/v" + version + '/' + goal.asset), size);
        }
        return;
    }
    // Nothing HUM may install by itself: point to the release instead.
    publish("page", version, page);
    announce();
}

void Updater::download(const QUrl &url, qint64 size)
{
    QDir(dir + "/update").removeRecursively();
    QDir().mkpath(dir + "/update");
    auto part = std::make_shared<QFile>(file() + ".part");
    if (!part->open(QIODevice::WriteOnly)) {
        publish("page", version, page);
        return;
    }
    publish("downloading", version, page);
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    auto *reply = get(request);
    auto save = [reply, part, size] {
        if (part->write(reply->readAll()) < 0 || part->size() > size)
            reply->abort();
    };
    connect(reply, &QNetworkReply::readyRead, this, save);
    connect(reply, &QNetworkReply::finished, this, [this, reply, part, save] {
        reply->deleteLater();
        pending.clear();
        if (reply->error() == QNetworkReply::NoError)
            save();
        part->close();
        if (reply->error() == QNetworkReply::NoError && verified(part->fileName()) && part->rename(file())) {
            publish("ready", version, page);
            announce();
        } else {
            part->remove();
            publish("failed");
        }
        sync();
    });
}

bool Updater::verified(const QString &path) const
{
    QFile data(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return digest.size() == 32 && data.open(QIODevice::ReadOnly) && hash.addData(&data) && hash.result() == digest;
}

void Updater::install()
{
    if (state == "page") {
        QDesktopServices::openUrl(QUrl(page));
        return;
    }
    if (state != "ready")
        return;
    if (!verified(file())) {
        publish("failed");
        return;
    }
#ifdef Q_OS_WIN
    // The installer closes HUM, replaces it and starts it again.
    QProcess setup;
    setup.setProgram(file());
    setup.setNativeArguments("/S /UPDATE /D=" + QDir::toNativeSeparators(QFileInfo(goal.program).path()));
    if (!setup.startDetached())
        publish("page", version, page);
#else
    if (!goal.installer.isEmpty()) {
        // It tries the new version first and keeps the old one if that does not start.
        QProcess setup;
        setup.start("/bin/sh", {goal.installer, "--update", file()});
        if (setup.waitForFinished(60000) && setup.exitStatus() == QProcess::NormalExit && !setup.exitCode()) {
            emit restart();
        } else {
            setup.kill();
            setup.waitForFinished(1000);
            publish("page", version, page);
        }
        return;
    }
    QFile::setPermissions(file(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    // A build for newer system libraries does not even start. Keep the old one then.
    QProcess trial;
    trial.start(file(), {"--version"});
    if (!trial.waitForFinished(5000) || trial.exitStatus() != QProcess::NormalExit || trial.exitCode()
        || trial.readAllStandardOutput().trimmed() != "HUM " + version.toLatin1()) {
        trial.kill();
        trial.waitForFinished(1000);
        publish("page", version, page);
        return;
    }
    const auto next = goal.program + ".new", backup = dir + "/previous";
    QFile::remove(next);
    QFile::remove(backup);
    // Renaming swaps the file in one step; the running program keeps the old one.
    const bool copied = QFile::copy(goal.program, backup) && QFile::copy(file(), next)
        && QFile::setPermissions(next, QFile::permissions(goal.program));
    if (!copied || ::rename(QFile::encodeName(next).constData(), QFile::encodeName(goal.program).constData())) {
        QFile::remove(next);
        publish("page", version, page);
        return;
    }
    emit restart();
#endif
}
