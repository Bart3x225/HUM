#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <memory>

class Backend;

// Follows the system's media sessions (the ones in Windows' own volume flyout)
// and feeds them to the same selection code as MPRIS players on Linux.
class WinPlayers final : public QObject {
public:
    explicit WinPlayers(Backend &owner);
    ~WinPlayers() override;

    // Times are in microseconds.
    struct Timeline {
        qint64 position = 0;
        qint64 at = 0; // When it was measured, in UTC milliseconds.
        double rate = 1;
    };
    struct Session {
        QVariantMap fields; // Named like MPRIS properties.
        QByteArray cover;
        Timeline time;
        quint32 pid = 0;
    };
    using Sessions = QMap<QString, Session>;
    void publish(const Sessions &next);
    static qint64 estimate(const Timeline &time, bool playing, qint64 length, qint64 now);

private:
    void act(const QString &command);
    void adjust(const QString &control, double value);
    void syncTimeline();
    void readPosition();
    void order(const QString &command, double value = 0);

    Backend &b;
    Sessions sessions;
    QTimer positionTimer;
    QVariantList timeline;
    qint64 switched = 0;
    bool tracking = false, playing = false;
    quint64 lastAction = 0;
    struct Worker;
    std::unique_ptr<Worker> worker;
};

// Desktop Spotify pads its cover to a 300 px square with its own branding.
QImage withoutPadding(const QImage &image);
