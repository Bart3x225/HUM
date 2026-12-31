#pragma once

#include <QDeadlineTimer>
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
    void retryLater(int seconds);
    qint64 estimatedPosition() const;
    void publish();

    Backend &b;
    QNetworkAccessManager *network;
    QPointer<QNetworkReply> pending;
    QVariantList track;
    QList<QPair<qint64, QString>> lines;
    QTimer boundary;
    QTimer retry{this};
    QDeadlineTimer quiet; // Retry-After covers the whole service, not one track.
    int retries = 0;
    enum { Exact, Search, Recheck } step = Exact;
    QElapsedTimer clock;
    quint64 revision = 0;
    qint64 sample = -1, anchor = -1;
    int displayed = -1;
};
