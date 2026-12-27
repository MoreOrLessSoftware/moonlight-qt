#include "splitxboxgamepads.h"

#ifdef HAVE_GAMEINPUT

#include "streaming/input/gameinput.h"
#include "settings/gamepadsettings.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>

#include <atomic>
#include <mutex>
#include <vector>

using namespace GameInput::v4;

// Clear of SDL's own instance IDs, which count up from 0
#define FIRST_INSTANCE_ID 0x40000000

// How long waitForConnected() waits: at least the first, and up to the second for as many
// gamepads as SDL sees
#define CONNECTED_MIN_WAIT_MS 300
#define CONNECTED_MAX_WAIT_MS 1000

static const struct {
    GameInputGamepadButtons from;
    SDL_GameControllerButton to;
} k_Buttons[] = {
    { GameInputGamepadA, SDL_CONTROLLER_BUTTON_A },
    { GameInputGamepadB, SDL_CONTROLLER_BUTTON_B },
    { GameInputGamepadX, SDL_CONTROLLER_BUTTON_X },
    { GameInputGamepadY, SDL_CONTROLLER_BUTTON_Y },
    { GameInputGamepadView, SDL_CONTROLLER_BUTTON_BACK },
    { GameInputGamepadMenu, SDL_CONTROLLER_BUTTON_START },
    { GameInputGamepadLeftThumbstick, SDL_CONTROLLER_BUTTON_LEFTSTICK },
    { GameInputGamepadRightThumbstick, SDL_CONTROLLER_BUTTON_RIGHTSTICK },
    { GameInputGamepadLeftShoulder, SDL_CONTROLLER_BUTTON_LEFTSHOULDER },
    { GameInputGamepadRightShoulder, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER },
    { GameInputGamepadDPadUp, SDL_CONTROLLER_BUTTON_DPAD_UP },
    { GameInputGamepadDPadDown, SDL_CONTROLLER_BUTTON_DPAD_DOWN },
    { GameInputGamepadDPadLeft, SDL_CONTROLLER_BUTTON_DPAD_LEFT },
    { GameInputGamepadDPadRight, SDL_CONTROLLER_BUTTON_DPAD_RIGHT },
};

struct SplitXboxGamepads::Private
{
    struct Pad {
        Gamepad gamepad;
        IGameInputDevice* device;
        bool read = false;          // had a reading, which later ones are compared with
        uint32_t buttons = 0;
        Sint16 stickX = 0;
        Sint16 stickY = 0;
        qint64 rumbleUntil = 0;     // ms on clock, or 0 when it's not rumbling
    };

    struct DeviceChange {
        IGameInputDevice* device;   // holds a reference
        bool connected;
    };

    static void CALLBACK onDevice(GameInputCallbackToken, void* context,
                                  GameInputDeviceEvent deviceEvent, IGameInputDevice* device)
    {
        auto self = static_cast<Private*>(context);
        self->callbacksInFlight++;
        if (!self->shuttingDown &&
                (deviceEvent == GameInputDeviceEventConnected || deviceEvent == GameInputDeviceEventDisconnected) &&
                GameInputGamepads::isClaimedDevice(device)) {
            device->AddRef();
            std::lock_guard<std::mutex> lock(self->mutex);
            self->changes.push_back({ device, deviceEvent == GameInputDeviceEventConnected });
        }
        self->callbacksInFlight--;
    }

    static Sint16 toAxis(float value)
    {
        return (Sint16)(qBound(-1.0f, value, 1.0f) * 32767.0f);
    }

    static void setRumble(Pad& pad, float low, float high)
    {
        GameInputRumbleParams params {};
        params.lowFrequency = low;
        params.highFrequency = high;
        pad.device->SetRumbleState(&params);
    }

    IGameInput* gameInput = nullptr;
    GameInputCallbackToken deviceToken = 0;
    std::atomic<bool> shuttingDown { false };
    std::atomic<int> callbacksInFlight { 0 };

    std::mutex mutex;               // guards changes
    std::vector<DeviceChange> changes;

    QVector<Pad> pads;
    SDL_JoystickID nextInstanceId = FIRST_INSTANCE_ID;
    QElapsedTimer clock;
};

SplitXboxGamepads::SplitXboxGamepads()
    : d(std::make_unique<Private>())
{
    d->clock.start();

    HRESULT hr = GameInputCreate(&d->gameInput);
    if (FAILED(hr)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "GameInput is unavailable (0x%08lx); the split screen's Xbox controllers will use SDL",
                    hr);
        d->gameInput = nullptr;
        return;
    }

    // The chooser keeps reading gamepads while a stream's window has the foreground
    d->gameInput->EnableBackgroundInput(true);

    hr = d->gameInput->RegisterDeviceCallback(nullptr, GameInputKindGamepad, d.get(), Private::onDevice, &d->deviceToken);
    if (FAILED(hr)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "GameInput RegisterDeviceCallback() failed (0x%08lx); the split screen's Xbox controllers will use SDL",
                    hr);
        d->gameInput->Release();
        d->gameInput = nullptr;
    }
}

bool SplitXboxGamepads::isInstalled()
{
    // Where GameInputLoader.cpp looks for it. The GameInput.dll that comes with Windows counts
    // if it's new enough, but so far those only have the first version's API.
    QStringList paths;
    wchar_t systemDir[MAX_PATH];
    UINT length = GetSystemDirectoryW(systemDir, ARRAYSIZE(systemDir));
    if (length > 0 && length < ARRAYSIZE(systemDir)) {
        QString dir = QString::fromWCharArray(systemDir, length);
        paths << dir + "\\GameInputRedist.dll" << dir + "\\GameInput.dll";
    }
    paths << QDir::toNativeSeparators(QCoreApplication::applicationDirPath()) + "\\GameInputRedist.dll";

    for (const QString& path : std::as_const(paths)) {
        const std::wstring file = path.toStdWString();
        DWORD unused = 0;
        DWORD size = GetFileVersionInfoSizeW(file.c_str(), &unused);
        if (size == 0) {
            continue;
        }
        std::vector<BYTE> info(size);
        VS_FIXEDFILEINFO* version = nullptr;
        UINT versionSize = 0;
        if (GetFileVersionInfoW(file.c_str(), 0, size, info.data()) &&
                VerQueryValueW(info.data(), L"\\", (void**)&version, &versionSize) &&
                HIWORD(version->dwFileVersionMS) >= GAMEINPUT_API_VERSION) {
            return true;
        }
    }
    return false;
}

SplitXboxGamepads::~SplitXboxGamepads()
{
    if (d->gameInput == nullptr) {
        return;
    }

    d->shuttingDown = true;
    d->gameInput->UnregisterCallback(d->deviceToken);
    while (d->callbacksInFlight.load() > 0) {
        SDL_Delay(1);
    }

    for (const Private::DeviceChange& change : d->changes) {
        change.device->Release();
    }
    for (Private::Pad& pad : d->pads) {
        if (pad.rumbleUntil != 0) {
            Private::setRumble(pad, 0, 0);
        }
        pad.device->Release();
    }
    d->gameInput->Release();
}

bool SplitXboxGamepads::claimsSdlDevice(int deviceIndex) const
{
    return d->gameInput != nullptr && GameInputGamepads::claimsSdlDevice(deviceIndex);
}

QVector<SplitXboxGamepads::Gamepad> SplitXboxGamepads::poll(QVector<SDL_Event>& events)
{
    QVector<Gamepad> arrived;
    if (d->gameInput == nullptr) {
        return arrived;
    }

    std::vector<Private::DeviceChange> changes;
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        changes.swap(d->changes);
    }
    for (const Private::DeviceChange& change : changes) {
        int index = -1;
        for (int i = 0; i < d->pads.size(); i++) {
            if (d->pads[i].device == change.device) {
                index = i;
            }
        }

        if (change.connected && index < 0) {
            Private::Pad pad;
            pad.device = change.device;
            pad.device->AddRef();
            pad.gamepad.instanceId = d->nextInstanceId++;
            pad.gamepad.id = GameInputGamepads::gamepadId(change.device);
            pad.gamepad.name = GameInputGamepads::displayName(change.device);
            pad.gamepad.settingsKey = GameInputGamepads::settingsKey(change.device);
            pad.gamepad.modelName = GameInputGamepads::modelName(change.device);
            d->pads.append(pad);
            arrived.append(pad.gamepad);
        }
        else if (!change.connected && index >= 0) {
            SDL_Event event = {};
            event.type = SDL_CONTROLLERDEVICEREMOVED;
            event.cdevice.which = d->pads[index].gamepad.instanceId;
            events.append(event);
            d->pads[index].device->Release();
            d->pads.removeAt(index);
        }
        change.device->Release();
    }

    for (Private::Pad& pad : d->pads) {
        if (pad.rumbleUntil != 0 && pad.rumbleUntil <= d->clock.elapsed()) {
            pad.rumbleUntil = 0;
            Private::setRumble(pad, 0, 0);
        }

        IGameInputReading* reading = nullptr;
        if (FAILED(d->gameInput->GetCurrentReading(GameInputKindGamepad, pad.device, &reading)) || reading == nullptr) {
            continue;
        }
        GameInputGamepadState state = {};
        bool valid = reading->GetGamepadState(&state);
        reading->Release();
        if (!valid) {
            continue;
        }

        uint32_t buttons = (uint32_t)state.buttons;
        Sint16 stickX = Private::toAxis(state.leftThumbstickX);
        Sint16 stickY = Private::toAxis(-state.leftThumbstickY);    // SDL's points down

        // A button already held when the gamepad arrives isn't a press
        if (pad.read) {
            for (const auto& button : k_Buttons) {
                if ((buttons ^ pad.buttons) & (uint32_t)button.from) {
                    bool down = (buttons & (uint32_t)button.from) != 0;
                    SDL_Event event = {};
                    event.type = down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
                    event.cbutton.which = pad.gamepad.instanceId;
                    event.cbutton.button = (Uint8)button.to;
                    event.cbutton.state = down ? SDL_PRESSED : SDL_RELEASED;
                    events.append(event);
                }
            }
        }

        const struct { SDL_GameControllerAxis axis; Sint16 value; Sint16 last; } axes[] = {
            { SDL_CONTROLLER_AXIS_LEFTX, stickX, pad.stickX },
            { SDL_CONTROLLER_AXIS_LEFTY, stickY, pad.stickY },
        };
        for (const auto& axis : axes) {
            if (axis.value != axis.last) {
                SDL_Event event = {};
                event.type = SDL_CONTROLLERAXISMOTION;
                event.caxis.which = pad.gamepad.instanceId;
                event.caxis.axis = (Uint8)axis.axis;
                event.caxis.value = axis.value;
                events.append(event);
            }
        }

        pad.read = true;
        pad.buttons = buttons;
        pad.stickX = stickX;
        pad.stickY = stickY;
    }

    return arrived;
}

void SplitXboxGamepads::waitForConnected()
{
    if (d->gameInput == nullptr) {
        return;
    }

    size_t expected = 0;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (claimsSdlDevice(i)) {
            expected++;
        }
    }

    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < CONNECTED_MAX_WAIT_MS) {
        {
            std::lock_guard<std::mutex> lock(d->mutex);
            if (timer.elapsed() >= CONNECTED_MIN_WAIT_MS && d->pads.size() + d->changes.size() >= expected) {
                break;
            }
        }
        SDL_Delay(10);
    }
}

QVector<SplitXboxGamepads::Gamepad> SplitXboxGamepads::gamepads() const
{
    QVector<Gamepad> gamepads;
    for (const Private::Pad& pad : std::as_const(d->pads)) {
        gamepads.append(pad.gamepad);
    }
    return gamepads;
}

QString SplitXboxGamepads::gamepadId(SDL_JoystickID instanceId) const
{
    for (const Private::Pad& pad : std::as_const(d->pads)) {
        if (pad.gamepad.instanceId == instanceId) {
            return pad.gamepad.id;
        }
    }
    return QString();
}

void SplitXboxGamepads::rumble(SDL_JoystickID instanceId, Uint16 lowFrequency, Uint16 highFrequency, int durationMs)
{
    for (Private::Pad& pad : d->pads) {
        if (pad.gamepad.instanceId == instanceId) {
            Private::setRumble(pad, lowFrequency / 65535.0f, highFrequency / 65535.0f);
            pad.rumbleUntil = d->clock.elapsed() + durationMs;
        }
    }
}

#else

struct SplitXboxGamepads::Private {};

SplitXboxGamepads::SplitXboxGamepads() {}
SplitXboxGamepads::~SplitXboxGamepads() {}
bool SplitXboxGamepads::isInstalled() { return false; }
bool SplitXboxGamepads::claimsSdlDevice(int) const { return false; }
QVector<SplitXboxGamepads::Gamepad> SplitXboxGamepads::poll(QVector<SDL_Event>&) { return {}; }
void SplitXboxGamepads::waitForConnected() {}
QVector<SplitXboxGamepads::Gamepad> SplitXboxGamepads::gamepads() const { return {}; }
QString SplitXboxGamepads::gamepadId(SDL_JoystickID) const { return QString(); }
void SplitXboxGamepads::rumble(SDL_JoystickID, Uint16, Uint16, int) {}

#endif
