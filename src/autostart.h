#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryFile>

#ifdef Q_OS_WIN
#include <QSettings>

// The per-user Run key is the setting, so turning HUM off in Task Manager's
// list or deleting the value elsewhere is respected. Tests pass an INI file.
class Autostart {
    QString path, entry;
    QSettings store() const
    {
        return QSettings(path, path.startsWith("HKEY_") ? QSettings::NativeFormat : QSettings::IniFormat);
    }

public:
    explicit Autostart(QString key)
        : path(key), entry('"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" start")
    {
    }
    bool enabled() const { return !path.isEmpty() && store().value("HUM").toString() == entry; }
    bool setEnabled(bool on) const
    {
        if (path.isEmpty())
            return false;
        auto run = store();
        if (on)
            run.setValue("HUM", entry);
        else
            run.remove("HUM");
        run.sync();
        return run.status() == QSettings::NoError && enabled() == on;
    }
};
#else

// The XDG entry is the setting: deleting it outside HUM must also disable login.
class Autostart {
    QString path;
    QByteArray entry;

public:
    explicit Autostart(QString file)
        : path(file)
    {
        auto exe = QCoreApplication::applicationFilePath();
        if (!QDir::isAbsolutePath(exe) || exe.contains('\n') || exe.contains('\r'))
            return;
        // Desktop Entry escaping happens before Exec argument quoting.
        exe.replace("\\", "\\\\\\\\").replace("\"", "\\\\\"").replace("$", "\\\\$")
            .replace("`", "\\\\`").replace("%", "%%");
        entry = "[Desktop Entry]\nType=Application\nName=HUM\nIcon=hum\nTerminal=false\n"
                "X-HUM-Managed=true\nExec=\"" + exe.toUtf8() + "\" start\n";
    }

    bool enabled() const
    {
        const QFileInfo info(path);
        if (path.isEmpty() || entry.isEmpty() || info.isSymLink() || !info.isFile() || info.size() != entry.size())
            return false;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return false;
        const auto actual = file.read(entry.size() + 1);
        // Previous managed entries are still ours. Keep the executable path exact.
        auto legacy = entry;
        legacy.replace("Name=HUM\n", "Name=HuM\n");
        legacy.replace("X-HUM-Managed=", "X-HuM-Managed=");
        return actual == entry || actual == legacy;
    }

    bool setEnabled(bool on) const
    {
        if (path.isEmpty() || entry.isEmpty()) return false;
        if (!on) return enabled() && QFile::remove(path);
        const QFileInfo info(path);
        if (info.exists() || info.isSymLink() || !QDir().mkpath(info.absolutePath())) return false;
        // Rename in the same directory: never truncate or overwrite a user's entry.
        QTemporaryFile file(path + ".XXXXXX");
        if (!file.open() || file.write(entry) != entry.size() || !file.flush()) return false;
        file.close();
        if (!file.rename(path)) return false;
        file.setAutoRemove(false);
        return true;
    }
};
#endif
