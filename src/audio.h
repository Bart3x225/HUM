#pragma once

#include "backend.h"
#include "meter.h"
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
    Meter meter;
    QByteArray buffer;
    Worker recorder, events;
    QProcess lookup;
    QTimer idle, probe, deadline;
    QStringList source, requested;
    qint64 stream = -1;
    void select(qint64 index);
    void discover();
    bool active = false;

    void setup(Worker &worker, const QString &program, const QStringList &arguments);
    void sync();
};
