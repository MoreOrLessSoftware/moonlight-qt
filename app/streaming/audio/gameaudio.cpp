#include "gameaudio.h"

#include "audiomixer.h"
#include "audiooutput.h"
#include "renderers/sdl.h"

#include <QCoreApplication>
#include <QDebug>
#include <QRegularExpression>
#include <QSettings>
#include <QVariantMap>

#ifdef Q_OS_WIN32
#include <Windows.h>
#include <TlHelp32.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <vector>

using Microsoft::WRL::ComPtr;
#endif

// The programs whose volume we changed: "pid" (who did) and "programs" (their paths)
#define SER_CHANGED "splitscreen/changedvolumes"

// How often to look for new sounds of the game
#define UPDATE_INTERVAL_MS 250

// How often to look for programs to undo a crash for
#define RESTORE_INTERVAL_MS 3000

// How far down the game's own sound goes while we play it: 80 dB
#define LOWERED_VOLUME 0.0001f

// How long what we capture can still be from before it was turned down
#define LOWERED_DELAY_MS 60

// Louder than this once turned up again, a sound wasn't turned down in the first place: a new one
// the game started since we last looked. It's heard from the game itself then, and would be
// painfully loud from us. We stay silent for a moment, since not every packet of it is as loud.
#define MAX_PEAK 2.0f
#define TOO_LOUD_PACKETS 40

#define SAMPLE_RATE 48000
#define CHANNELS 2
#define PACKET_FRAMES 240

GameAudio::GameAudio(const QString& device, const QString& output, QObject* parent)
    : QObject(parent),
      m_Device(device),
      m_Output(output),
      m_Replays(!device.isEmpty() || !AudioOutput::isAll(output)),
      m_Pid(0),
      m_Volume(100),
      m_Stopping(false),
      m_CanReplay(false),
      m_LoweredTime(0),
      m_LoggedFailure(false)
{
    m_Timer.setInterval(UPDATE_INTERVAL_MS);
    connect(&m_Timer, &QTimer::timeout, this, &GameAudio::update);
}

GameAudio::~GameAudio()
{
    stop();
}

#ifdef Q_OS_WIN32

namespace {
// COM on this thread, for as long as this is around
struct ComScope {
    // Fails harmlessly where Qt already did it
    ComScope() : result(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComScope()
    {
        if (SUCCEEDED(result)) {
            CoUninitialize();
        }
    }
    const HRESULT result;
};
}

struct GameAudio::Sessions
{
    ComScope com;       // outlives the sessions

    struct Session {
        ComPtr<IChannelAudioVolume> volume;
        QString program;
    };

    // By session instance ID. Kept once the game has closed, for putting their volume back.
    std::map<QString, Session> sessions;
};

static qint64 nowMs()
{
    return (qint64)GetTickCount64();
}

static QString programPath(DWORD pid)
{
    QString program;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process != nullptr) {
        wchar_t path[1024];
        DWORD length = ARRAYSIZE(path);
        if (QueryFullProcessImageNameW(process, 0, path, &length)) {
            program = QString::fromWCharArray(path, length);
        }
        CloseHandle(process);
    }
    return program;
}

static quint64 startTime(DWORD pid)
{
    quint64 time = 0;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process != nullptr) {
        FILETIME created, exited, kernel, user;
        if (GetProcessTimes(process, &created, &exited, &kernel, &user)) {
            time = ((quint64)created.dwHighDateTime << 32) | created.dwLowDateTime;
        }
        CloseHandle(process);
    }
    return time;
}

// A process and the ones it started, which is also what's captured
static std::set<DWORD> processTree(DWORD root)
{
    std::multimap<DWORD, DWORD> children;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry = {};
        entry.dwSize = sizeof(entry);
        for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
            children.insert({ entry.th32ParentProcessID, entry.th32ProcessID });
        }
        CloseHandle(snapshot);
    }

    std::set<DWORD> tree = { root };
    std::vector<DWORD> open = { root };
    while (!open.empty()) {
        DWORD parent = open.back();
        open.pop_back();
        auto range = children.equal_range(parent);
        for (auto it = range.first; it != range.second; ++it) {
            // IDs are used again, so an older process is another parent's
            if (startTime(it->second) >= startTime(parent) && tree.insert(it->second).second) {
                open.push_back(it->second);
            }
        }
    }
    return tree;
}

// Calls back with each audio session, on every device
template<typename F>
static void forEachSession(F callback)
{
    ComScope com;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> devices;
    UINT deviceCount = 0;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) &&
            SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices))) {
        devices->GetCount(&deviceCount);
    }

    for (UINT i = 0; i < deviceCount; i++) {
        ComPtr<IMMDevice> device;
        ComPtr<IAudioSessionManager2> manager;
        ComPtr<IAudioSessionEnumerator> sessions;
        int count = 0;
        if (FAILED(devices->Item(i, &device)) ||
                FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &manager)) ||
                FAILED(manager->GetSessionEnumerator(&sessions)) ||
                FAILED(sessions->GetCount(&count))) {
            continue;
        }
        for (int j = 0; j < count; j++) {
            ComPtr<IAudioSessionControl> control;
            ComPtr<IAudioSessionControl2> control2;
            ComPtr<IChannelAudioVolume> volume;
            DWORD pid = 0;
            if (SUCCEEDED(sessions->GetSession(j, &control)) &&
                    SUCCEEDED(control.As(&control2)) &&
                    SUCCEEDED(control.As(&volume)) &&
                    SUCCEEDED(control2->GetProcessId(&pid)) && pid != 0) {
                callback(control2.Get(), volume, pid);
            }
        }
    }
}

// Sets every channel's volume. This is apart from the program's volume in Windows' mixer, which
// stays the user's.
static bool setChannelVolumes(IChannelAudioVolume* volume, float level)
{
    UINT32 count = 0;
    if (FAILED(volume->GetChannelCount(&count)) || count == 0) {
        return false;
    }
    std::vector<float> levels(count);
    if (SUCCEEDED(volume->GetAllVolumes(count, levels.data())) &&
            std::all_of(levels.begin(), levels.end(), [level](float l) { return l == level; })) {
        return true;
    }
    std::fill(levels.begin(), levels.end(), level);
    return SUCCEEDED(volume->SetAllVolumes(count, levels.data(), nullptr));
}

static void noteChanged(const QString& program)
{
    QSettings settings;
    QVariantMap changed = settings.value(SER_CHANGED).toMap();
    QStringList programs = changed.value("programs").toStringList();
    qint64 pid = QCoreApplication::applicationPid();
    if (programs.contains(program, Qt::CaseInsensitive) && changed.value("pid").toLongLong() == pid) {
        return;
    }
    if (!programs.contains(program, Qt::CaseInsensitive)) {
        programs.append(program);
    }
    changed["pid"] = pid;
    changed["programs"] = programs;
    settings.setValue(SER_CHANGED, changed);
    settings.sync();
}

static void noteRestored(const std::set<QString>& restored)
{
    QSettings settings;
    QVariantMap changed = settings.value(SER_CHANGED).toMap();
    QStringList programs = changed.value("programs").toStringList();
    for (const QString& program : restored) {
        programs.removeAll(program);
    }
    if (programs.isEmpty()) {
        settings.remove(SER_CHANGED);
    }
    else {
        changed["programs"] = programs;
        settings.setValue(SER_CHANGED, changed);
    }
}

void GameAudio::restoreAfterCrash()
{
    QVariantMap changed = QSettings().value(SER_CHANGED).toMap();
    if (changed.isEmpty()) {
        return;
    }

    // Still in use by a split screen that's running, which may be us
    qint64 pid = changed.value("pid").toLongLong();
    if (pid == QCoreApplication::applicationPid() ||
            programPath((DWORD)pid).endsWith("\\MoonlightStream.exe", Qt::CaseInsensitive)) {
        return;
    }

    QStringList programs = changed.value("programs").toStringList();
    std::set<QString> restored;
    forEachSession([&](IAudioSessionControl2*, const ComPtr<IChannelAudioVolume>& volume, DWORD pid) {
        int index = programs.indexOf(QRegularExpression(QRegularExpression::anchoredPattern(
                QRegularExpression::escape(programPath(pid))), QRegularExpression::CaseInsensitiveOption));
        if (index >= 0 && setChannelVolumes(volume.Get(), 1.0f)) {
            restored.insert(programs[index]);
        }
    });
    if (!restored.empty()) {
        qInfo() << "Put the volume back for" << QStringList(restored.begin(), restored.end());
        noteRestored(restored);
    }
    if ((qsizetype)restored.size() < programs.size()) {
        QTimer::singleShot(RESTORE_INTERVAL_MS, qApp, &GameAudio::restoreAfterCrash);
    }
}

void GameAudio::start(void* window)
{
    DWORD pid = 0;
    GetWindowThreadProcessId((HWND)window, &pid);
    if (pid == 0 || pid == m_Pid) {
        return;
    }

    stop();
    m_Pid = pid;
    m_Sessions = std::make_unique<Sessions>();
    if (m_Replays) {
        qInfo() << "Playing the game's sound on" << (m_Device.isEmpty() ? "the default device" : m_Device)
                << "speakers" << (m_Output.isEmpty() ? "all" : m_Output);
        m_Stopping = false;
        m_Thread = std::thread(&GameAudio::run, this, pid);
    }
    m_Timer.start();
    update();
}

void GameAudio::stop()
{
    m_Timer.stop();
    m_Stopping = true;
    if (m_Thread.joinable()) {
        m_Thread.join();
    }
    m_CanReplay = false;
    m_LoweredTime = 0;
    m_Pid = 0;

    if (m_Sessions) {
        std::set<QString> restored;
        for (const auto& [id, session] : m_Sessions->sessions) {
            if (setChannelVolumes(session.volume.Get(), 1.0f)) {
                restored.insert(session.program);
            }
            else {
                qWarning() << "Unable to put the volume back for" << session.program;
            }
        }
        if (!restored.empty()) {
            noteRestored(restored);
        }
        m_Sessions.reset();
    }
}

void GameAudio::setVolume(int percent)
{
    m_Volume = qBound(0, percent, 100);
    if (m_Pid != 0) {
        update();
    }
}

// Sets the volume the game plays at itself
void GameAudio::update()
{
    const bool replay = m_CanReplay;
    if (!replay) {
        m_LoweredTime = 0;
    }
    const float level = replay ? LOWERED_VOLUME : AudioMixer::gainFor(m_Volume);

    std::set<DWORD> pids = processTree(m_Pid);
    forEachSession([&](IAudioSessionControl2* control, const ComPtr<IChannelAudioVolume>& volume, DWORD pid) {
        LPWSTR instance = nullptr;
        if (pids.find(pid) == pids.end() || FAILED(control->GetSessionInstanceIdentifier(&instance))) {
            return;
        }
        QString id = QString::fromWCharArray(instance);
        CoTaskMemFree(instance);
        if (m_Sessions->sessions.find(id) == m_Sessions->sessions.end()) {
            QString program = programPath(pid);
            if (program.isEmpty()) {
                return;
            }
            // Before it's changed, so it's undone whatever happens
            noteChanged(program);
            m_Sessions->sessions[id] = { volume, program };
        }
    });
    for (const auto& [id, session] : m_Sessions->sessions) {
        setChannelVolumes(session.volume.Get(), level);
    }

    if (replay && m_LoweredTime == 0) {
        m_LoweredTime = nowMs();
    }
}

namespace {
class ActivationHandler : public Microsoft::WRL::RuntimeClass<
        Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
        Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler>
{
public:
    ActivationHandler() : m_Event(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~ActivationHandler() { CloseHandle(m_Event); }

    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation*) override
    {
        SetEvent(m_Event);
        return S_OK;
    }

    bool wait() { return WaitForSingleObject(m_Event, 5000) == WAIT_OBJECT_0; }

private:
    HANDLE m_Event;
};
}

// What a process and the ones it started play, on any device
static HRESULT openCapture(DWORD pid, HANDLE event, ComPtr<IAudioClient>& client, ComPtr<IAudioCaptureClient>& capture)
{
    AUDIOCLIENT_ACTIVATION_PARAMS params = {};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = pid;
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT variant = {};
    variant.vt = VT_BLOB;
    variant.blob.cbSize = sizeof(params);
    variant.blob.pBlobData = (BYTE*)&params;

    auto handler = Microsoft::WRL::Make<ActivationHandler>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
                                             &variant, handler.Get(), &operation);
    if (FAILED(hr)) {
        return hr;
    }
    if (!handler->wait()) {
        return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    }
    HRESULT result = E_FAIL;
    ComPtr<IUnknown> unknown;
    hr = operation->GetActivateResult(&result, &unknown);
    if (FAILED(hr) || FAILED(result)) {
        return FAILED(hr) ? hr : result;
    }
    hr = unknown.As(&client);
    if (FAILED(hr)) {
        return hr;
    }

    WAVEFORMATEX format = {};
    format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    format.nChannels = CHANNELS;
    format.nSamplesPerSec = SAMPLE_RATE;
    format.wBitsPerSample = 32;
    format.nBlockAlign = CHANNELS * sizeof(float);
    format.nAvgBytesPerSec = SAMPLE_RATE * format.nBlockAlign;
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                            0, 0, &format, nullptr);
    if (SUCCEEDED(hr)) {
        hr = client->SetEventHandle(event);
    }
    if (SUCCEEDED(hr)) {
        hr = client->GetService(IID_PPV_ARGS(&capture));
    }
    if (SUCCEEDED(hr)) {
        hr = client->Start();
    }
    return hr;
}

// Returns false once we're stopping
bool GameAudio::waitToRetry()
{
    for (int i = 0; i < 20 && !m_Stopping; i++) {
        SDL_Delay(50);
    }
    return !m_Stopping;
}

void GameAudio::run(unsigned long pid)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);

    // The game's own sound is heard for as long as this can't play it
    while (!capture(pid)) {
        m_CanReplay = false;
        if (!waitToRetry()) {
            break;
        }
    }

    CoUninitialize();
}

// Plays the game's sound until we're stopping. Returns false if something failed before that.
bool GameAudio::capture(unsigned long pid)
{
    OPUS_MULTISTREAM_CONFIGURATION config = {};
    config.sampleRate = SAMPLE_RATE;
    config.channelCount = CHANNELS;
    config.samplesPerFrame = PACKET_FRAMES;
    SdlAudioRenderer renderer(true, m_Device, m_Output);
    if (!renderer.prepareForPlayback(&config)) {
        return false;
    }

    struct Event {
        HANDLE handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        ~Event() { CloseHandle(handle); }
    } event;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    HRESULT hr = openCapture(pid, event.handle, client, capture);
    if (FAILED(hr)) {
        if (!m_LoggedFailure) {
            m_LoggedFailure = true;
            qWarning() << "Unable to capture the game's sound, so it stays where the game plays it:"
                       << QString::number((quint32)hr, 16);
        }
        return false;
    }
    m_CanReplay = true;

    std::vector<float> samples;     // captured and not played yet
    int silentPackets = 0;
    while (!m_Stopping) {
        WaitForSingleObject(event.handle, 100);

        UINT32 frames = 0;
        while (SUCCEEDED(hr = capture->GetNextPacketSize(&frames)) && frames > 0) {
            BYTE* data;
            DWORD flags;
            hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
            if (FAILED(hr)) {
                break;
            }
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                samples.insert(samples.end(), frames * CHANNELS, 0.0f);
            }
            else {
                samples.insert(samples.end(), (const float*)data, (const float*)data + frames * CHANNELS);
            }
            capture->ReleaseBuffer(frames);
        }
        if (FAILED(hr)) {
            qWarning() << "Lost the game's sound:" << QString::number((quint32)hr, 16);
            return false;
        }

        size_t played = 0;
        const size_t packetSamples = PACKET_FRAMES * CHANNELS;
        for (; samples.size() - played >= packetSamples; played += packetSamples) {
            int size = packetSamples * sizeof(float);
            float* buffer = (float*)renderer.getAudioBuffer(&size);

            float peak = 0;
            for (size_t i = 0; i < packetSamples; i++) {
                buffer[i] = samples[played + i] / LOWERED_VOLUME;
                peak = SDL_max(peak, std::fabs(buffer[i]));
            }
            if (peak > MAX_PEAK) {
                silentPackets = TOO_LOUD_PACKETS;
            }

            const qint64 loweredTime = m_LoweredTime;
            if (silentPackets > 0 || loweredTime == 0 || nowMs() - loweredTime < LOWERED_DELAY_MS) {
                std::fill(buffer, buffer + packetSamples, 0.0f);
                silentPackets = SDL_max(0, silentPackets - 1);
            }

            renderer.setVolume(m_Volume);
            if (!renderer.submitAudio(size)) {
                qInfo() << "Opening the audio device again for the game's sound";
                return false;
            }
        }
        samples.erase(samples.begin(), samples.begin() + played);
    }
    return true;
}

#else

struct GameAudio::Sessions {};
void GameAudio::start(void*) {}
void GameAudio::stop() {}
void GameAudio::setVolume(int) {}
void GameAudio::update() {}
void GameAudio::restoreAfterCrash() {}

#endif
