#pragma once

#include "backend.h"
#include "feed.h"
#include <QProcess>
#include <QTimer>

class Audio : public QObject {
public:
    explicit Audio(Backend &owner);
    ~Audio() override;

    static QStringList args(qint64 index);
    void consume(const QByteArray &chunk);
    void reset();

private:
    struct Worker : QProcess {
        QTimer retry;
        bool stopping = false;
        void stop();
    };
    Backend &b;
    Feed feed;
    // One per stream of the player; a browser has one for every tab with sound.
    struct Recorder : Worker {
        qint64 index = -1;
        QByteArray pcm;
    };
    Recorder recorders[4];
    Worker events;
    QProcess lookup;
    QTimer idle, probe, deadline;
    QStringList source, requested;
    QList<qint64> streams;
    void select(QList<qint64> next);
    void mix();
    void discover();
    bool active = false;

    void setup(Worker &worker, const QString &program, const QStringList &arguments, Recorder *recorder = nullptr);
    void sync();
};
