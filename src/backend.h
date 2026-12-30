#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantMap>

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap s READ state NOTIFY changed)
public:
    using QObject::QObject;
    QVariantMap data { { "mode", "hidden" }, { "hover", false }, { "cfg", QVariantMap { } },
        { "frame", QVariantMap { } }, { "media", QVariantMap { } }, { "art", QVariantMap { } },
        { "audioError", false }, { "configError", false }, { "controlError", false }, { "offset", 0 }, { "logo", QString() } };
    QVariantMap state() const { return data; }
    void put(QString key, QVariant value);
    Q_INVOKABLE void command(QString command);
    Q_INVOKABLE void moveBy(int x, int y, bool end) { emit moved(x, y, end); }
signals:
    void changed();
    void action(QString name);
    void moved(int x, int y, bool end);
};
