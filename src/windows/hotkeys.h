#pragma once

#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QStringList>
#include <functional>
#include <windows.h>

// System-wide shortcuts, written the way Prefs::chord() normalizes them.
class Hotkeys : public QAbstractNativeEventFilter {
    std::function<void(int)> pressed;
    QStringList active;

    static bool add(int id, const QString &combo)
    {
        auto parts = combo.split('+');
        const auto key = parts.takeLast();
        UINT mods = MOD_NOREPEAT;
        for (const auto &part : parts)
            mods |= part == "SUPER" ? MOD_WIN : part == "SHIFT" ? MOD_SHIFT : part == "CTRL" ? MOD_CONTROL : MOD_ALT;
        const UINT code = key.size() == 1 ? key.at(0).unicode() : VK_F1 + key.mid(1).toInt() - 1;
        return RegisterHotKey(nullptr, id, mods, code);
    }

public:
    explicit Hotkeys(std::function<void(int)> done) : pressed(done) { qApp->installNativeEventFilter(this); }
    ~Hotkeys() override
    {
        set({});
        if (qApp)
            qApp->removeNativeEventFilter(this);
    }

    // Returns the combinations another program already holds.
    QStringList set(const QStringList &combos)
    {
        if (combos == active)
            return {};
        for (int i = 0; i < active.size(); ++i)
            UnregisterHotKey(nullptr, i + 1);
        active = combos;
        QStringList failed;
        for (int i = 0; i < combos.size(); ++i)
            if (!combos.at(i).isEmpty() && !add(i + 1, combos.at(i)))
                failed << combos.at(i);
        return failed;
    }

    // Windows can't list shortcuts, so try each one that HUM would accept.
    static QStringList occupied(const QStringList &own)
    {
        QStringList keys, taken;
        for (char c = 'A'; c <= 'Z'; ++c) keys << QString(QChar(c));
        for (char c = '0'; c <= '9'; ++c) keys << QString(QChar(c));
        for (int i = 1; i <= 24; ++i) keys << "F" + QString::number(i);
        const QStringList names {"SUPER", "SHIFT", "CTRL", "ALT"};
        for (int mask = 1; mask < 16; ++mask) {
            if (mask == 2)
                continue; // Shift alone is not a shortcut.
            QString mods;
            for (int i = 0; i < 4; ++i)
                if (mask & 1 << i) mods += names.at(i) + '+';
            for (const auto &key : keys) {
                if (own.contains(mods + key))
                    continue;
                if (add(99, mods + key))
                    UnregisterHotKey(nullptr, 99);
                else
                    taken << mods + key;
            }
        }
        return taken;
    }

    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override
    {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->message != WM_HOTKEY || msg->hwnd)
            return false;
        pressed(int(msg->wParam) - 1);
        return true;
    }
};
