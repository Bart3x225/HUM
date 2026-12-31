#pragma once

#include <QSet>
#include <memory>

// Per-app volumes from the Windows mixer. Needs COM on the calling thread.
class Volumes {
    struct Data;
    std::unique_ptr<Data> d;

public:
    Volumes();
    ~Volumes();
    QSet<quint32> audible() const;            // Processes with an audio session.
    double get(const QSet<quint32> &pids) const; // 0..1, or -1 without a session.
    bool set(const QSet<quint32> &pids, double value);
    static bool master(double step);
};
