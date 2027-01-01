#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>

class Backend;
class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

// Asks GitHub for a newer release once a day, downloads and verifies it, and
// installs it only on the "update" command. Publishes backend "update"
// {state, version, url}; the settings window reads the same from stored().
class Updater final : public QObject {
    Q_OBJECT
public:
    // Exit code asking main() to start the replaced program.
    static constexpr int restartCode = 77;

    struct Target {
        QString program; // What gets replaced; empty when HUM must not do that.
        QString asset;   // Name of the release file for this system.
        QString installer = {}; // Script that unpacks the file, if it is an archive.
    };
    static Target target();

    Updater(Backend &owner, const QString &directory, const Target &target, QNetworkAccessManager *network = nullptr);
    void check();
    static QVariantMap stored(const QString &directory);

signals:
    void available(const QString &version);
    void restart();

private:
    void sync();
    void announce();
    void publish(const QString &state, const QString &version = {}, const QString &url = {});
    void parse(const QByteArray &json);
    void download(const QUrl &url, qint64 size);
    void install();
    bool verified(const QString &path) const;
    QString file() const;
    QNetworkReply *get(QNetworkRequest request);

    Backend &b;
    const QString dir;
    const Target goal;
    QNetworkAccessManager *network;
    QPointer<QNetworkReply> pending;
    QTimer daily{this};
    QString version, page, state;
    QByteArray digest;
};
