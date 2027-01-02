#pragma once

#include <QObject>
#include <QTimer>

class Backend;

// Publishes backend "focus" {app, screen} from the Windows foreground window,
// like Focus does from Hyprland. Hooked only while cfg.follow or cfg.gameSafe is on.
class WinFocus final : public QObject {
public:
    explicit WinFocus(Backend &owner);
    ~WinFocus() override;

private:
    void sync();
    void query();

    Backend &b;
    QTimer settle, watch;
    void *hooks[2] = {};
};
