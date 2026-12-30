#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryFile>

// The XDG entry is the setting: deleting it outside HuM must also disable login.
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
        entry = "[Desktop Entry]\nType=Application\nName=HuM\nIcon=hum\nTerminal=false\n"
                "X-HuM-Managed=true\nExec=\"" + exe.toUtf8() + "\" start\n";
    }

    bool enabled() const
    {
        const QFileInfo info(path);
        if (path.isEmpty() || entry.isEmpty() || info.isSymLink() || !info.isFile() || info.size() != entry.size())
            return false;
        QFile file(path);
        return file.open(QIODevice::ReadOnly) && file.read(entry.size() + 1) == entry;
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
