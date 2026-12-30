#pragma once

#include <QDBusConnection>
#include <QDBusMessage>
#include <QVariantMap>
#include <functional>
#include <QDBusVariant>
#include <QObject>

class Backend;

class Players : public QObject {
    Q_OBJECT
public:
    explicit Players(Backend &b);
    QDBusMessage request(const QString &command) const;

private slots:
    void ownerChanged(const QString &id, const QString &oldOwner, const QString &newOwner);
    void changed(const QString &interface, QVariantMap fields, QStringList invalid, const QDBusMessage &message);

private:
    struct Player {
        QString owner;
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

    Backend &b;
    QDBusConnection bus = QDBusConnection::sessionBus();
    QMap<QString, Player> players;
    quint64 serial = 0;
    quint64 lastAction = 0;
    double pendingVolume = -1;
    bool systemAction = false;
};
