#pragma once

#include <QObject>
#include <QUrl>
#include <QPointer>
#include <QVariantMap>

class Backend;
class QNetworkAccessManager;
class QNetworkRequest;
class QNetworkReply;

class Art : public QObject {
public:
    explicit Art(Backend &b);
    static QVariantMap decode(const QByteArray &bytes);
    static bool allowed(const QUrl &url, bool remote);

private:
    void sync();
    void loadCover();
    void retryCover();
    int retries = 0;
    void fetch(const QUrl &url);
    virtual QNetworkReply *get(const QNetworkRequest &request);
    void work(const QString &path, const QByteArray &bytes);

    Backend &b;
    QVariantMap media;
    QVariantMap config;
    quint64 generation = 0;
    QNetworkAccessManager *network = nullptr;
    QPointer<QNetworkReply> pending;
};
