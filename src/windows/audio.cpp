#include "audio.h"

// clang-format off
#include <unknwn.h>
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <winrt/base.h>
// clang-format on

namespace {
// From audioclientactivationparams.h, which mingw-w64 doesn't ship.
struct LoopbackParams {
    int activationType = 1; // AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK
    DWORD targetProcessId = 0;
    int mode = 0;           // Include the target's whole process tree.
};

struct Ready : winrt::implements<Ready, IActivateAudioInterfaceCompletionHandler, IAgileObject> {
    winrt::handle done {CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation *) noexcept override
    {
        SetEvent(done.get());
        return S_OK;
    }
};

// Runs until stopped. Throws when Windows can't capture this process.
template <class Send> void capture(quint32 pid, const std::atomic<bool> &running, Send send)
{
    LoopbackParams params;
    params.targetProcessId = pid;
    PROPVARIANT value {};
    value.vt = VT_BLOB;
    value.blob.cbSize = sizeof(params);
    value.blob.pBlobData = reinterpret_cast<BYTE *>(&params);
    const auto ready = winrt::make_self<Ready>();
    winrt::com_ptr<IActivateAudioInterfaceAsyncOperation> operation;
    winrt::check_hresult(ActivateAudioInterfaceAsync(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &value,
                                                     ready.get(), operation.put()));
    if (WaitForSingleObject(ready->done.get(), 4000) != WAIT_OBJECT_0)
        winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
    HRESULT result = E_FAIL;
    winrt::com_ptr<IUnknown> unknown;
    winrt::check_hresult(operation->GetActivateResult(&result, unknown.put()));
    winrt::check_hresult(result);
    const auto client = unknown.as<IAudioClient>();

    WAVEFORMATEX format {WAVE_FORMAT_PCM, 2, 48000, 48000 * 4, 4, 16, 0};
    winrt::check_hresult(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK | 0x80000000 /* AUTOCONVERTPCM */,
        200000, 0, &format, nullptr));
    winrt::com_ptr<IAudioCaptureClient> reader;
    winrt::check_hresult(client->GetService(__uuidof(IAudioCaptureClient), reader.put_void()));
    const winrt::handle filled {CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    winrt::check_hresult(client->SetEventHandle(filled.get()));
    winrt::check_hresult(client->Start());
    while (running) {
        WaitForSingleObject(filled.get(), 100);
        UINT32 frames = 0;
        QByteArray mono;
        while (SUCCEEDED(reader->GetNextPacketSize(&frames)) && frames) {
            BYTE *data = nullptr;
            DWORD flags = 0;
            winrt::check_hresult(reader->GetBuffer(&data, &frames, &flags, nullptr, nullptr));
            const auto start = mono.size();
            mono.resize(start + frames * sizeof(qint16));
            auto *out = reinterpret_cast<qint16 *>(mono.data() + start);
            const auto *in = reinterpret_cast<const qint16 *>(data);
            for (UINT32 i = 0; i < frames; ++i)
                out[i] = flags & AUDCLNT_BUFFERFLAGS_SILENT ? 0 : qint16((in[2 * i] + in[2 * i + 1]) / 2);
            reader->ReleaseBuffer(frames);
        }
        if (!mono.isEmpty())
            send(mono);
    }
    client->Stop();
}
}

WinAudio::WinAudio(Backend &owner) : b(owner), feed(owner)
{
    idle.setSingleShot(true);
    connect(&idle, &QTimer::timeout, this, [this] { feed.reset(); });
    retry.setSingleShot(true);
    retry.setInterval(2500);
    connect(&retry, &QTimer::timeout, this, [this] {
        stop();
        if (source)
            start();
    });
    connect(&b, &Backend::changed, this, &WinAudio::sync);
    sync();
}

WinAudio::~WinAudio()
{
    b.disconnect(this);
    stop();
}

void WinAudio::stop()
{
    if (running)
        *running = false;
    running.reset();
    if (thread.joinable())
        thread.join();
}

void WinAudio::sync()
{
    const auto media = b.data.value("media").toMap();
    const quint32 next = b.data.value("mode") != "hidden" && media.value("playing").toBool() ? media.value("pid").toUInt() : 0;
    if (next == source)
        return;
    source = next;
    retry.stop();
    stop();
    idle.stop();
    feed.reset();
    b.put("audioError", false);
    if (source)
        start();
}

void WinAudio::start()
{
    running = std::make_shared<std::atomic<bool>>(true);
    thread = std::thread([this, pid = source, live = running] {
        winrt::init_apartment();
        try {
            capture(pid, *live, [this, live](const QByteArray &pcm) {
                QMetaObject::invokeMethod(this, [this, live, pcm] {
                    if (!*live)
                        return;
                    idle.start(350);
                    feed.consume(pcm);
                    b.put("audioError", false);
                }, Qt::QueuedConnection);
            });
        } catch (const winrt::hresult_error &error) {
            QMetaObject::invokeMethod(this, [this, live, code = quint32(error.code().value)] {
                if (!*live)
                    return;
                qWarning("HUM: cannot capture the player, 0x%08x", code);
                feed.reset();
                b.put("audioError", true);
                retry.start();
            }, Qt::QueuedConnection);
        }
        winrt::uninit_apartment();
    });
}
