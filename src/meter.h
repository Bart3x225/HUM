#pragma once

#include <QByteArrayView>
#include <QVariantMap>
#include <array>
#include <cmath>
#include <cstring>
#include <fftw3.h>

class Meter {
    static constexpr int samples = 1024;
    float window[samples];
    float input[samples];
    fftwf_complex spectrum[samples / 2 + 1];
    fftwf_plan plan = fftwf_plan_dft_r2c_1d(samples, input, spectrum, FFTW_ESTIMATE);
    std::array<double, 12> heights {};
    double baseline = .001;
    double pulse = 0;
    int cooldown = 0;

public:
    static constexpr int frameBytes = samples * sizeof(qint16);

    Meter()
    {
        // Precompute the Hann window and conversion from native signed PCM.
        for (int i = 0; i < samples; ++i)
            window[i] = (.5 - .5 * std::cos(2 * M_PI * i / (samples - 1))) / 32768.;
    }
    Q_DISABLE_COPY_MOVE(Meter)
    ~Meter()
    {
        if (plan)
            fftwf_destroy_plan(plan);
    }

    void reset()
    {
        heights.fill(0);
        baseline = .001;
        pulse = 0;
        cooldown = 0;
    }

    QVariantMap feed(QByteArrayView pcm)
    {
        if (!plan || pcm.size() != frameBytes)
            return {};

        double power = 0;
        for (int i = 0; i < samples; ++i) {
            qint16 sample;
            std::memcpy(&sample, pcm.data() + i * sizeof(sample), sizeof(sample));
            input[i] = sample * window[i];
            power += double(sample) * sample;
        }
        const double level = qMin(1., std::sqrt(power / samples) * 3.5 / 32768.);
        fftwf_execute(plan);

        // Each bin spans 46.875 Hz. Skip DC and group peaks up to 15 kHz.
        constexpr int edges[] = { 1, 2, 3, 5, 8, 12, 19, 30, 48, 76, 121, 192, 321 };
        QVariantList bars;
        bars.reserve(12);
        double energy = .2 * level;
        for (int band = 0; band < 12; ++band) {
            double peak = 0;
            for (int k = edges[band]; k < edges[band + 1]; ++k)
                peak = qMax(peak, std::hypot(spectrum[k][0], spectrum[k][1]) / 256.);
            if (band < 3)
                energy += peak;
            const double target = qMin(1., std::log1p(30 * peak) / 2.8);
            double &height = heights[band];
            height += (target - height) * (target > height ? .8 : .22);
            if (height < .005)
                height = 0;
            bars.append(height);
        }

        // Nine frames at 48 kHz keep a single attack from flashing twice.
        if (cooldown > 0)
            --cooldown;
        if (!cooldown && energy > .025 && energy > 1.65 * baseline) {
            pulse = level;
            cooldown = 9;
        } else {
            pulse *= .82;
            if (pulse < .004)
                pulse = 0;
        }
        // Follow a held note before the cooldown expires, but release more slowly.
        baseline += (energy > baseline ? .12 : .07) * (energy - baseline);
        return { { "bars", bars }, { "pulse", pulse }, { "level", level } };
    }
};
