#pragma once

#include "library.h"
#include <QByteArray>
#include <QObject>
#include <QTimer>
#include <QStringList>
#include <QVariantMap>

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap s READ state NOTIFY changed)
    Q_PROPERTY(Library *library READ songs CONSTANT)
public:
    explicit Backend(QObject *parent = nullptr);
    QVariantMap data { { "mode", "hidden" }, { "safe", false }, { "hover", false }, { "cfg", QVariantMap { } },
        { "frame", QVariantMap { } }, { "media", QVariantMap { } }, { "art", QVariantMap { } },
        { "audioError", false }, { "configError", false }, { "controlError", false }, { "offset", 0 }, { "logo", QString() } };
    Library library;
    Library *songs() { return &library; }
    // Cover bytes for a "memory:" art URL. Kept out of the state sent to QML.
    QByteArray cover;
    QVariantMap state() const { return data; }
    void put(QString key, QVariant value);
    // HUM has just started: stay hidden until something plays or a command shows it.
    void awaitMedia();
    void setSafe(bool safe);
    Q_INVOKABLE void adjust(QString control, double value) {
        if ((control == "volume" || control == "position") && value >= 0 && value <= 1)
            emit adjusted(control, value);
    }
    Q_INVOKABLE void command(QString command);
    Q_INVOKABLE void discover(QString style) { emit discovered(style); }
    Q_INVOKABLE void moveBy(int x, int y, bool end) { emit moved(x, y, end); }
private:
    void syncIdle();
    QTimer idle{this};
    bool automatic = false, pending = false;
signals:
    void changed();
    void safeChanged(bool enabled);
    // Someone asked for it. Held means everywhere, as `hum safe` from a game launcher.
    void safeAsked(bool safe, bool held);
    void action(QString name);
    void discovered(QString style); // A song with a look of its own plays.
    void adjusted(QString control, double value);
    void moved(int x, int y, bool end);
};
