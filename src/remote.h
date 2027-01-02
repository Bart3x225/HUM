#pragma once
#include "backend.h"
#include <QTimer>
#ifndef Q_OS_WIN
#include <QtDBus>
#endif
#include <QCoreApplication>
#include <QStringList>
class Remote : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "eu.bartserver.HUM")
public:
    Q_PROPERTY(QString Mode READ mode)
    QString mode() const { return b.data.value("mode").toString(); }
    Backend& b;
    explicit Remote(Backend& owner)
        : b(owner)
    {
    }
    static QStringList commands() { return { "toggle", "expand", "safe", "screen", "like", "prev", "play", "next", "quieter", "louder", "sys+", "sys-", "update", "checkUpdate", "quit" }; }
public slots:
    bool Send(QString cmd)
    {
        if (!commands().contains(cmd))
            return false;
        if (cmd == "quit") {
            if (b.data.value("mode") != "hidden")
                b.command("toggle");
            // Return the IPC reply and let async audio pipes close before destroying them.
            QTimer::singleShot(180, qApp, &QCoreApplication::quit);
        } else
            b.command(cmd);
        return true;
    }
};
