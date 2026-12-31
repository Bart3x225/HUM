#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>

class Backend;
class QNetworkAccessManager;
class QNetworkReply;

class Lyrics : public QObject {
public:
    explicit Lyrics(Backend &b, QNetworkAccessManager *network = nullptr);

private:
    void sync();
    void fetch(const QVariantMap &media);
    qint64 estimatedPosition() const;
    void publish();

    Backend &b;
    QNetworkAccessManager *network;
    QPointer<QNetworkReply> pending;
    QVariantList track;
    QList<QPair<qint64, QString>> lines;
    QTimer boundary;
    QElapsedTimer clock;
    quint64 revision = 0;
    qint64 sample = -1, anchor = -1;
    int displayed = -1;
};
