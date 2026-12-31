#pragma once

#include "../feed.h"
#include <QTimer>
#include <atomic>
#include <memory>
#include <thread>

// Captures only the player's own process tree (Windows 10 2004 and later),
// never the system mix or a microphone.
class WinAudio final : public QObject {
public:
    explicit WinAudio(Backend &owner);
    ~WinAudio() override;

private:
    void sync();
    void stop();
    void start();

    Backend &b;
    Feed feed;
    QTimer idle, retry;
    quint32 source = 0;
    std::shared_ptr<std::atomic<bool>> running;
    std::thread thread;
};
