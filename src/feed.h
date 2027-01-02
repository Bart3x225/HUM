#pragma once

#include "backend.h"
#include "meter.h"

// Turns captured 48 kHz mono PCM into the backend's "frame". Shared by every
// platform's capture code.
class Feed {
    Backend &b;
    Meter meter;
    QByteArray buffer;

public:
    explicit Feed(Backend &owner) : b(owner) { }

    void consume(const QByteArray &chunk)
    {
        constexpr int size = Meter::frameBytes;
        buffer += chunk;
        const auto frames = buffer.size() / size;
        if (!frames)
            return;

        // Drop stale frames after a stall without losing the partial sample at the end.
        QVariantMap last;
        const auto cfg = b.data.value("cfg").toMap();
        const int mask = cfg.value("pulseBands", 3).toInt();
        const int sensitivity = cfg.value("pulseSensitivity", 150).toInt();
        const bool peaks = cfg.value("pulsePeak").toBool();
        double peak = 0;
        for (auto i = frames > 4 ? frames - 1 : 0; i < frames; ++i) {
            last = meter.feed(QByteArrayView(buffer).sliced(i * size, size), mask, sensitivity, peaks);
            peak = qMax(peak, last.value("pulse").toDouble());
        }
        if (!last.isEmpty()) last["pulse"] = peak;
        buffer.remove(0, frames * size);
        b.put("frame", last);
    }

    void reset()
    {
        buffer.clear();
        meter.reset();
        b.put("frame", QVariantMap {});
    }
};
