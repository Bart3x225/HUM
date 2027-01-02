#pragma once

#include <QByteArrayView>
#include <QVariantMap>
#include <array>
#include <cmath>
#include <complex>
#include <cstring>

class Meter {
    static constexpr int samples = 1024;
    float window[samples];
    std::complex<float> spectrum[samples];
    std::complex<float> turn[samples / 2]; // Unit circle steps for transform().

    // In-place radix-2 FFT. Input must already be in bit-reversed order.
    void transform()
    {
        for (int half = 1; half < samples; half *= 2)
            for (int start = 0; start < samples; start += 2 * half)
                for (int k = 0; k < half; ++k) {
                    const auto w = turn[k * (samples / 2 / half)], v = spectrum[start + half + k];
                    const std::complex<float> odd(v.real() * w.real() - v.imag() * w.imag(),
                                                  v.real() * w.imag() + v.imag() * w.real());
                    spectrum[start + half + k] = spectrum[start + k] - odd;
                    spectrum[start + k] += odd;
                }
    }
    static int reversed(int i)
    {
        int r = 0;
        for (int bit = 1; bit < samples; bit *= 2, i /= 2)
            r = 2 * r + i % 2;
        return r;
    }

    std::array<double, 12> heights {};
    std::array<double, 12> previous {}, avgRise {};
    int lastMask = 0;
    double pulse = 0;
    int cooldown = 0;

    // Peak mode: only a hit that stands out from the last moments counts, so a
    // trembling bass holds still. The pulse then falls in a straight line that ends
    // about when the next beat is due.
    static constexpr double step = samples / 48000.;
    std::array<double, 12> held {}, kept {}; // The last high of each band, and how long ago.
    double beat = .5, since = 10;
    bool lastPeak = false;

    void hit(double strength)
    {
        if (strength > pulse)
            pulse = strength;
        if (since < .25)
            return; // Still the same hit.
        if (since < 2) {
            double gap = since;
            while (gap > .9)
                gap /= 2;
            beat += .25 * (qMax(.3, gap) - beat);
        }
        since = 0;
    }

public:
    static constexpr int frameBytes = samples * sizeof(qint16);

    Meter()
    {
        // Precompute the Hann window and conversion from native signed PCM.
        for (int i = 0; i < samples; ++i)
            window[i] = (.5 - .5 * std::cos(2 * M_PI * i / (samples - 1))) / 32768.;
        for (int i = 0; i < samples / 2; ++i)
            turn[i] = std::polar(1.f, float(-2 * M_PI * i / samples));
    }
    Q_DISABLE_COPY_MOVE(Meter)

    void reset()
    {
        heights.fill(0);
        previous.fill(0);
        avgRise.fill(0);
        lastMask = 0;
        pulse = 0;
        cooldown = 0;
        held.fill(0);
        kept.fill(0);
        beat = .5;
        since = 10;
    }

    QVariantMap feed(QByteArrayView pcm, int mask = 4095, int sensitivity = 100, bool peakMode = false)
    {
        if (pcm.size() != frameBytes)
            return {};

        double power = 0;
        for (int i = 0; i < samples; ++i) {
            qint16 sample;
            std::memcpy(&sample, pcm.data() + i * sizeof(sample), sizeof(sample));
            spectrum[reversed(i)] = sample * window[i];
            power += double(sample) * sample;
        }
        const double level = qMin(1., std::sqrt(power / samples) * 3.5 / 32768.);
        transform();

        // Each bin spans 46.875 Hz. Skip DC and group peaks up to 15 kHz.
        constexpr int edges[] = { 1, 2, 3, 5, 8, 12, 19, 30, 48, 76, 121, 192, 321 };
        QVariantList bars;
        bars.reserve(12);
        if (mask != lastMask || peakMode != lastPeak) {
            pulse = 0;
            cooldown = 0;
            lastMask = mask;
            lastPeak = peakMode;
        }
        const double gain = qBound(50, sensitivity, 300) / 100.;
        double attack = 0, punch = 0;
        // A Hann window spreads a narrow tone into adjacent bins. Only a local
        // maximum can trigger a pulse; the displayed bars still use all bins.
        std::array<double, 322> amplitude {};
        for (int k = 1; k <= 321; ++k)
            amplitude[k] = std::abs(spectrum[k]) / 256.;
        for (int band = 0; band < 12; ++band) {
            double peak = 0, local = 0;
            for (int k = edges[band]; k < edges[band + 1]; ++k) {
                peak = qMax(peak, amplitude[k]);
                if (amplitude[k] > amplitude[k - 1] && amplitude[k] >= amplitude[k + 1])
                    local = qMax(local, amplitude[k]);
            }
            // Track even muted bands so enabling one on a held note is quiet.
            const double rise = qMax(0., peak - previous[band]);
            const double threshold = qMax(.009, 1.65 * avgRise[band] + .075 * previous[band]);
            if ((mask & (1 << band)) && local * gain > .009 && rise * gain > threshold) {
                const double volume = std::sqrt(qMin(1., 2.475 * local));
                const double strength = .8 + .35 * qMin(1., rise / (.04 + .28 * peak));
                attack = qMax(attack, volume * strength * std::sqrt(gain));
            }
            if ((mask & (1 << band)) && local * gain > .009 && peak > 1.35 * held[band] + .008 / gain)
                punch = qMax(punch, std::sqrt(qMin(1., 2.475 * local) * gain));
            // Trembling comes back within this time; beats do not.
            kept[band] += step;
            if (peak >= held[band]) {
                held[band] = peak;
                kept[band] = 0;
            } else if (kept[band] > .12) {
                held[band] = qMax(peak, held[band] * std::exp(-step / .3));
            }
            avgRise[band] += .09 * (rise - avgRise[band]);
            previous[band] = peak;
            const double target = qMin(1., std::log1p(30 * peak) / 2.8);
            double &height = heights[band];
            height += (target - height) * (target > height ? .9 : .37);
            if (height < .005)
                height = 0;
            bars.append(height);
        }

        if (cooldown > 0)
            --cooldown;
        if (peakMode) {
            since += step;
            pulse = qMax(0., pulse - step / (.9 * beat));
            if (punch > 0)
                hit(qMin(1., punch));
        } else if (!cooldown && attack > 0) {
            pulse = qMin(1., attack);
            cooldown = 4; // About 85 ms at 48 kHz, allowing dense repeated attacks.
        } else {
            pulse *= .68;
            if (pulse < .004)
                pulse = 0;
        }
        return { { "bars", bars }, { "pulse", pulse }, { "level", level } };
    }
};
