#include "volume.h"

#include <QList>
// clang-format off
#include <windows.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
// clang-format on

namespace {
template <class T> struct Com {
    T *p = nullptr;
    Com() = default;
    Com(Com &&other) noexcept : p(std::exchange(other.p, nullptr)) { }
    Com(const Com &) = delete;
    ~Com() { if (p) p->Release(); }
    T *operator->() const { return p; }
    void **out() { return reinterpret_cast<void **>(&p); }
};

Com<IMMDeviceEnumerator> devices()
{
    Com<IMMDeviceEnumerator> list;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), list.out());
    return list;
}
}

struct Volumes::Data {
    struct Entry { quint32 pid; bool active; ISimpleAudioVolume *volume; };
    QList<Entry> entries;
    ~Data() { for (auto &e : entries) e.volume->Release(); }
};

Volumes::Volumes() : d(std::make_unique<Data>())
{
    const auto list = devices();
    Com<IMMDeviceCollection> outputs;
    UINT count = 0;
    // Any output: a player may be sent to other headphones than the default.
    if (!list.p || FAILED(list->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &outputs.p))
        || FAILED(outputs->GetCount(&count)))
        return;
    for (UINT i = 0; i < count; ++i) {
        Com<IMMDevice> device;
        Com<IAudioSessionManager2> manager;
        Com<IAudioSessionEnumerator> sessions;
        int size = 0;
        if (FAILED(outputs->Item(i, &device.p))
            || FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, manager.out()))
            || FAILED(manager->GetSessionEnumerator(&sessions.p)) || FAILED(sessions->GetCount(&size)))
            continue;
        for (int n = 0; n < size; ++n) {
            Com<IAudioSessionControl> control;
            Com<IAudioSessionControl2> detail;
            ISimpleAudioVolume *volume = nullptr;
            DWORD pid = 0;
            AudioSessionState state = AudioSessionStateExpired;
            if (FAILED(sessions->GetSession(n, &control.p))
                || FAILED(control->QueryInterface(__uuidof(IAudioSessionControl2), detail.out()))
                || FAILED(detail->GetProcessId(&pid)) || !pid || FAILED(control->GetState(&state))
                || state == AudioSessionStateExpired
                || FAILED(control->QueryInterface(__uuidof(ISimpleAudioVolume), reinterpret_cast<void **>(&volume))))
                continue;
            d->entries << Data::Entry {quint32(pid), state == AudioSessionStateActive, volume};
        }
    }
}

Volumes::~Volumes() = default;

QSet<quint32> Volumes::audible() const
{
    QSet<quint32> pids;
    for (const auto &e : d->entries)
        pids << e.pid;
    return pids;
}

double Volumes::get(const QSet<quint32> &pids) const
{
    double found = -1;
    for (const auto &e : d->entries) {
        float value = 0;
        if (pids.contains(e.pid) && SUCCEEDED(e.volume->GetMasterVolume(&value)) && (found < 0 || e.active))
            found = qRound(value * 1000) / 1000.;
    }
    return found;
}

bool Volumes::set(const QSet<quint32> &pids, double value)
{
    bool done = false;
    for (const auto &e : d->entries)
        if (pids.contains(e.pid))
            done |= SUCCEEDED(e.volume->SetMasterVolume(float(qBound(0., value, 1.)), nullptr));
    return done;
}

bool Volumes::master(double step)
{
    const auto list = devices();
    Com<IMMDevice> device;
    Com<IAudioEndpointVolume> volume;
    float value = 0;
    return list.p && SUCCEEDED(list->GetDefaultAudioEndpoint(eRender, eMultimedia, &device.p))
        && SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, volume.out()))
        && SUCCEEDED(volume->GetMasterVolumeLevelScalar(&value))
        && SUCCEEDED(volume->SetMasterVolumeLevelScalar(float(qBound(0., value + step, 1.)), nullptr));
}
