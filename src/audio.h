#pragma once

#include "backend.h"
#include "meter.h"
#include <QProcess>
#include <QTimer>

class Audio : public QObject {
public:
    explicit Audio(Backend &owner);
    ~Audio() override;

    static QStringList args();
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
    QTimer idle;
    bool active = false;

    void setup(Worker &worker, const QString &program, const QStringList &arguments);
    void sync();
};
