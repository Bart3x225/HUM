#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantMap>

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap s READ state NOTIFY changed)
public:
    using QObject::QObject;
    QVariantMap data { { "mode", "hidden" }, { "safe", false }, { "hover", false }, { "cfg", QVariantMap { } },
        { "frame", QVariantMap { } }, { "media", QVariantMap { } }, { "art", QVariantMap { } },
        { "audioError", false }, { "configError", false }, { "controlError", false }, { "offset", 0 }, { "logo", QString() } };
    QVariantMap state() const { return data; }
    void put(QString key, QVariant value);
    Q_INVOKABLE void adjust(QString control, double value) {
        if ((control == "volume" || control == "position") && value >= 0 && value <= 1)
            emit adjusted(control, value);
    }
    Q_INVOKABLE void command(QString command);
    Q_INVOKABLE void moveBy(int x, int y, bool end) { emit moved(x, y, end); }
signals:
    void changed();
    void safeChanged(bool enabled);
    void action(QString name);
    void adjusted(QString control, double value);
    void moved(int x, int y, bool end);
};
