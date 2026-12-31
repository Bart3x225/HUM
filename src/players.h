#pragma once

#include <QDBusConnection>
#include <QDBusMessage>
#include <QVariantMap>
#include <functional>
#include <QDBusVariant>
#include <QObject>
#include <QTimer>

class Backend;

class Players : public QObject {
    Q_OBJECT
public:
    explicit Players(Backend &b);
    QDBusMessage request(const QString &command) const;

private slots:
    void seeked(qlonglong position, const QDBusMessage &message);
    void ownerChanged(const QString &id, const QString &oldOwner, const QString &newOwner);
    void changed(const QString &interface, QVariantMap fields, QStringList invalid, const QDBusMessage &message);

private:
    struct Player {
        QString owner;
        uint pid = 0;
        bool initial = false;
        QVariantMap fields;
        QString desktop;
        quint64 revision = 0;
        quint64 desktopRevision = 0;
        QVariantMap newer;
    };
    void ask(QDBusMessage message, std::function<void(const QDBusMessage &)> done);
    void add(const QString &id, const QString &owner);
    void refresh(const QString &id);
    void refreshDesktop(const QString &id);
    void publish(bool initial = false);
    void act(const QString &command);
    void adjust(const QString &control, double value);
    void sendAction(const QDBusMessage &message);
    void syncTimeline();
    void readPosition();
    void samplePosition(qint64 value);
    QTimer positionTimer;
    QTimer handoff; // A phone must keep playing this long to replace a local player.
    bool handedOff = false;
    quint64 positionToken = 0;
    bool reading = false, tracking = false, playing = false;
    QVariantList timeline;

    Backend &b;
    QDBusConnection bus = QDBusConnection::sessionBus();
    QMap<QString, Player> players;
    quint64 serial = 0;
    quint64 lastAction = 0;
    double pendingVolume = -1;
    bool systemAction = false;
};
