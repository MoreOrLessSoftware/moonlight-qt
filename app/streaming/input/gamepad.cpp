#include "streaming/session.h"
#include "streaming/splitscreen.h"

#include <Limelight.h>
#include "SDL_compat.h"
#include "settings/mappingmanager.h"
#include "settings/gamepadsettings.h"
#include "utils.h"

#include <QtMath>

#include <cfloat>

#ifdef HAVE_GAMEINPUT
#include "gameinput.h"
#endif

// How long the Start button must be pressed to toggle mouse emulation
#define MOUSE_EMULATION_LONG_PRESS_TIME 750

// How long between polling the gamepad to send virtual mouse input
#define MOUSE_EMULATION_POLLING_INTERVAL 50

// Determines how fast the mouse will move each interval
#define MOUSE_EMULATION_MOTION_MULTIPLIER 4

// Determines the maximum motion amount before allowing movement
#define MOUSE_EMULATION_DEADZONE 2

// How often to look for battery changes that SDL2's battery events don't report
#define BATTERY_POLL_INTERVAL_MS 10000

// Haptic capabilities (in addition to those from SDL_HapticQuery())
#define ML_HAPTIC_GC_RUMBLE         (1U << 16)
#define ML_HAPTIC_SIMPLE_RUMBLE     (1U << 17)
#define ML_HAPTIC_GC_TRIGGER_RUMBLE (1U << 18)

const int SdlInputHandler::k_ButtonMap[] = {
    A_FLAG, B_FLAG, X_FLAG, Y_FLAG,
    BACK_FLAG, SPECIAL_FLAG, PLAY_FLAG,
    LS_CLK_FLAG, RS_CLK_FLAG,
    LB_FLAG, RB_FLAG,
    UP_FLAG, DOWN_FLAG, LEFT_FLAG, RIGHT_FLAG,
    MISC_FLAG,
    PADDLE1_FLAG, PADDLE2_FLAG, PADDLE3_FLAG, PADDLE4_FLAG,
    TOUCHPAD_FLAG,
};

GamepadState*
SdlInputHandler::findStateForGamepad(SDL_JoystickID id)
{
    int i;

    for (i = 0; i < MAX_GAMEPADS; i++) {
        if (m_GamepadState[i].jsId == id) {
            SDL_assert(!m_MultiController || m_GamepadState[i].index == i);
            return &m_GamepadState[i];
        }
    }

    // We can get a spurious removal event if the device is removed
    // before or during SDL_GameControllerOpen(). This is fine to ignore.
    return nullptr;
}

int SdlInputHandler::getHostButtons(const GamepadState* state)
{
    int buttons = state->buttons & ~state->overlayMenuSuppressedButtons;
    if (state->overlayMenuGuideWithheld) {
        buttons &= ~SPECIAL_FLAG;
    }
    if (state->overlayMenuGuideTap) {
        buttons |= SPECIAL_FLAG;
    }
    return buttons;
}

void SdlInputHandler::sendGamepadState(GamepadState* state)
{
    SDL_assert(m_GamepadMask == 0x1 || m_MultiController);

    // The host had a neutral state as the overlay menu opened, and gets nothing more until it
    // closes
    if (s_OverlayMenuOpen) {
        return;
    }

    // Handle Select+PS as the clickpad button on PS4/5 controllers without a clickpad mapping.
    // Buttons held as the overlay menu closed are left out until they're released.
    int buttons = getHostButtons(state);
    if (state->clickpadButtonEmulationEnabled) {
        if (buttons == (BACK_FLAG | SPECIAL_FLAG)) {
            buttons = MISC_FLAG;
            state->emulatedClickpadButtonDown = true;
        }
        else if (state->emulatedClickpadButtonDown) {
            buttons &= ~MISC_FLAG;
            state->emulatedClickpadButtonDown = false;
        }
    }

    unsigned char lt = state->lt;
    unsigned char rt = state->rt;
    short lsX = state->lsX;
    short lsY = state->lsY;
    short rsX = state->rsX;
    short rsY = state->rsY;

    // When in single controller mode, merge all gamepad state together
    if (!m_MultiController) {
        for (int i = 0; i < MAX_GAMEPADS; i++) {
            if (m_GamepadState[i].index == state->index) {
                buttons |= getHostButtons(&m_GamepadState[i]);
                if (lt < m_GamepadState[i].lt) {
                    lt = m_GamepadState[i].lt;
                }
                if (rt < m_GamepadState[i].rt) {
                    rt = m_GamepadState[i].rt;
                }

                // We use abs() here instead of qAbs() for get proper integer promotion to
                // correctly handle abs(-32768), which is not representable in a short.
                if (abs(lsX) < abs(m_GamepadState[i].lsX) || abs(lsY) < abs(m_GamepadState[i].lsY)) {
                    lsX = m_GamepadState[i].lsX;
                    lsY = m_GamepadState[i].lsY;
                }
                if (abs(rsX) < abs(m_GamepadState[i].rsX) || abs(rsY) < abs(m_GamepadState[i].rsY)) {
                    rsX = m_GamepadState[i].rsX;
                    rsY = m_GamepadState[i].rsY;
                }
            }
        }
    }

    LiSendMultiControllerEvent(state->index,
                               m_GamepadMask,
                               buttons,
                               lt,
                               rt,
                               lsX,
                               lsY,
                               rsX,
                               rsY);
}

namespace {

// SDL3's power API, found when SDL2 is sdl2-compat on top of SDL3. SDL2's power levels are
// four coarse steps plus "wired" (no level at all while charging); SDL3 has the percentage
// and the charging state. sdl2-compat passes joystick instance IDs through unchanged.
enum Sdl3PowerState {
    SDL3_POWERSTATE_ERROR = -1,
    SDL3_POWERSTATE_UNKNOWN,
    SDL3_POWERSTATE_ON_BATTERY,
    SDL3_POWERSTATE_NO_BATTERY,
    SDL3_POWERSTATE_CHARGING,
    SDL3_POWERSTATE_CHARGED,
};

typedef SDL_Joystick* (SDLCALL *Sdl3GetJoystickFromIdFn)(Uint32 instanceId);
typedef int (SDLCALL *Sdl3GetJoystickPowerInfoFn)(SDL_Joystick* joystick, int* percent);

struct Sdl3PowerApi {
    Sdl3GetJoystickFromIdFn getJoystickFromId;
    Sdl3GetJoystickPowerInfoFn getJoystickPowerInfo;
};

const Sdl3PowerApi& sdl3PowerApi()
{
    static const Sdl3PowerApi api = [] {
        Sdl3PowerApi found = {};

        // sdl2-compat reports patch levels from 50 up; a real SDL2 has no SDL3 underneath
        SDL_version linked;
        SDL_GetVersion(&linked);
        if (linked.major != 2 || linked.patch < 50) {
            return found;
        }

#if defined(Q_OS_WIN32)
        const char* libraryName = "SDL3.dll";
#elif defined(Q_OS_DARWIN)
        const char* libraryName = "libSDL3.0.dylib";
#else
        const char* libraryName = "libSDL3.so.0";
#endif
        // sdl2-compat has already loaded it, so this only adds a reference, kept for the
        // life of the process like sdl2-compat's own
        void* library = SDL_LoadObject(libraryName);
        if (library == nullptr) {
            return found;
        }

        found.getJoystickFromId = (Sdl3GetJoystickFromIdFn)SDL_LoadFunction(library, "SDL_GetJoystickFromID");
        found.getJoystickPowerInfo = (Sdl3GetJoystickPowerInfoFn)SDL_LoadFunction(library, "SDL_GetJoystickPowerInfo");
        if (found.getJoystickFromId == nullptr || found.getJoystickPowerInfo == nullptr) {
            found = {};
        }
        else {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Using SDL3 battery percentages for gamepads");
        }
        return found;
    }();
    return api;
}

// The DualSense player LED pattern (bits 0..4, left to right) for a Moonlight player mask
uint8_t ds5PlayerLedsFromMask(uint8_t mask)
{
    // The patterns PlayStation uses for players 1 to 4
    switch (mask & 0xF) {
    case 0x1: return 0x04;
    case 0x2: return 0x0A;
    case 0x4: return 0x15;
    case 0x8: return 0x1B;
    default:
        // Several players: the four outer LEDs
        return (mask & 0x3) | ((mask & 0xC) << 1);
    }
}

}

bool SdlInputHandler::getPreciseBatteryState(const GamepadState* state, uint8_t* batteryState, uint8_t* batteryPercentage)
{
    const Sdl3PowerApi& api = sdl3PowerApi();
    if (api.getJoystickPowerInfo == nullptr) {
        return false;
    }

    SDL_Joystick* joystick = api.getJoystickFromId((Uint32)state->jsId);
    if (joystick == nullptr) {
        return false;
    }

    int percent = -1;
    switch (api.getJoystickPowerInfo(joystick, &percent)) {
    case SDL3_POWERSTATE_ON_BATTERY:
        *batteryState = LI_BATTERY_STATE_DISCHARGING;
        break;
    case SDL3_POWERSTATE_CHARGING:
        *batteryState = LI_BATTERY_STATE_CHARGING;
        break;
    case SDL3_POWERSTATE_CHARGED:
        *batteryState = LI_BATTERY_STATE_FULL;
        break;
    case SDL3_POWERSTATE_NO_BATTERY:
        *batteryState = LI_BATTERY_STATE_NOT_PRESENT;
        break;
    default:
        *batteryState = LI_BATTERY_STATE_UNKNOWN;
        break;
    }
    *batteryPercentage = (percent >= 0 && percent <= 100) ? (uint8_t)percent : LI_BATTERY_PERCENTAGE_UNKNOWN;
    return true;
}

void SdlInputHandler::sendBatteryEvent(GamepadState* state, uint8_t batteryState, uint8_t batteryPercentage)
{
    if (batteryState == LI_BATTERY_STATE_UNKNOWN && batteryPercentage == LI_BATTERY_PERCENTAGE_UNKNOWN) {
        return;
    }
    if (state->batteryStateSent &&
            state->lastBatteryState == batteryState &&
            state->lastBatteryPercentage == batteryPercentage) {
        return;
    }

    state->batteryStateSent = true;
    state->lastBatteryState = batteryState;
    state->lastBatteryPercentage = batteryPercentage;
    LiSendControllerBatteryEvent(state->index, batteryState, batteryPercentage);
}

void SdlInputHandler::pollGamepadBatteryStates()
{
    for (int i = 0; i < MAX_GAMEPADS; i++) {
        GamepadState* state = &m_GamepadState[i];
        uint8_t batteryState, batteryPercentage;
        if (state->controller != nullptr && getPreciseBatteryState(state, &batteryState, &batteryPercentage)) {
            sendBatteryEvent(state, batteryState, batteryPercentage);
        }
    }
}

Uint32 SdlInputHandler::batteryPollTimerCallback(Uint32 interval, void*)
{
    SDL_Event event = {};
    event.type = SDL_USEREVENT;
    event.user.code = SDL_CODE_GAMECONTROLLER_POLL_BATTERY;
    SDL_PushEvent(&event);
    return interval;
}

void SdlInputHandler::sendGamepadBatteryState(GamepadState* state, SDL_JoystickPowerLevel level)
{
    uint8_t batteryPercentage;
    uint8_t batteryState;

    if (getPreciseBatteryState(state, &batteryState, &batteryPercentage)) {
        sendBatteryEvent(state, batteryState, batteryPercentage);

        // SDL2's battery events only fire on coarse level changes, so poll for the rest
        if (m_BatteryPollTimer == 0) {
            m_BatteryPollTimer = SDL_AddTimer(BATTERY_POLL_INTERVAL_MS, batteryPollTimerCallback, nullptr);
        }
        return;
    }

    // SDL's battery reporting capabilities are quite limited. Notably, we cannot
    // tell the battery level while charging (or even if a battery is present).
    // We also cannot tell the percentage of charge exactly in any case.
    switch (level)
    {
    case SDL_JOYSTICK_POWER_UNKNOWN:
        batteryState = LI_BATTERY_STATE_UNKNOWN;
        batteryPercentage = LI_BATTERY_PERCENTAGE_UNKNOWN;
        break;
    case SDL_JOYSTICK_POWER_WIRED:
        batteryState = LI_BATTERY_STATE_CHARGING;
        batteryPercentage = LI_BATTERY_PERCENTAGE_UNKNOWN;
        break;
    case SDL_JOYSTICK_POWER_EMPTY:
        batteryState = LI_BATTERY_STATE_DISCHARGING;
        batteryPercentage = 5;
        break;
    case SDL_JOYSTICK_POWER_LOW:
        batteryState = LI_BATTERY_STATE_DISCHARGING;
        batteryPercentage = 20;
        break;
    case SDL_JOYSTICK_POWER_MEDIUM:
        batteryState = LI_BATTERY_STATE_DISCHARGING;
        batteryPercentage = 50;
        break;
    case SDL_JOYSTICK_POWER_FULL:
        batteryState = LI_BATTERY_STATE_DISCHARGING;
        batteryPercentage = 90;
        break;
    default:
        return;
    }

    sendBatteryEvent(state, batteryState, batteryPercentage);
}

Uint32 SdlInputHandler::mouseEmulationTimerCallback(Uint32 interval, void *param)
{
    auto gamepad = reinterpret_cast<GamepadState*>(param);

    // The stick moves the overlay menu's selection while it's open, not the mouse
    if (s_OverlayMenuOpen) {
        return interval;
    }

    int rawX;
    int rawY;

    // Determine which analog stick is currently receiving the strongest input
    if (abs(gamepad->lsX) + abs(gamepad->lsY) > abs(gamepad->rsX) + abs(gamepad->rsY)) {
        rawX = gamepad->lsX;
        rawY = -gamepad->lsY;
    }
    else {
        rawX = gamepad->rsX;
        rawY = -gamepad->rsY;
    }

    float deltaX;
    float deltaY;

    // Produce a base vector for mouse movement with increased speed as we deviate further from center
    deltaX = qPow(rawX / 32766.0f * MOUSE_EMULATION_MOTION_MULTIPLIER, 3);
    deltaY = qPow(rawY / 32766.0f * MOUSE_EMULATION_MOTION_MULTIPLIER, 3);

    // Enforce deadzones
    deltaX = qAbs(deltaX) > MOUSE_EMULATION_DEADZONE ? deltaX - MOUSE_EMULATION_DEADZONE : 0;
    deltaY = qAbs(deltaY) > MOUSE_EMULATION_DEADZONE ? deltaY - MOUSE_EMULATION_DEADZONE : 0;

    if (deltaX != 0 || deltaY != 0) {
        LiSendMouseMoveEvent((short)deltaX, (short)deltaY);
    }

    return interval;
}

static void updateAnalogStickAxis(short& value, short newValue, bool& dirty)
{
#ifdef STEAM_LINK
    // Use a deadzone on Steam Link to reduce CPU usage from idle joysticks
    newValue = abs(newValue) < 1500 ? 0 : newValue;
#endif
    dirty |= (newValue != value);
    value = newValue;
}

static void updateTriggerAxis(unsigned char& value, unsigned char newValue, bool& dirty)
{
#ifdef STEAM_LINK
    // Use a deadzone on Steam Link to reduce CPU usage from idle joysticks
    newValue = newValue < 10 ? 0 : newValue;
#endif
    dirty |= (newValue != value);
    value = newValue;
}

void SdlInputHandler::handleControllerAxisEvent(SDL_ControllerAxisEvent* event)
{
    SDL_JoystickID gameControllerId = event->which;
    GamepadState* state = findStateForGamepad(gameControllerId);
    if (state == NULL) {
        return;
    }

    // Batch all pending axis motion events for this gamepad to save CPU time
    SDL_Event nextEvent;
    bool dirty = false;
    for (;;) {
        switch (event->axis)
        {
            case SDL_CONTROLLER_AXIS_LEFTX:
                updateAnalogStickAxis(state->lsX, event->value, dirty);
                break;
            case SDL_CONTROLLER_AXIS_LEFTY:
                // Signed values have one more negative value than
                // positive value, so inverting the sign on -32768
                // could actually cause the value to overflow and
                // wrap around to be negative again. Avoid that by
                // capping the value at 32767.
                updateAnalogStickAxis(state->lsY, -qMax(event->value, (short)-32767), dirty);
                break;
            case SDL_CONTROLLER_AXIS_RIGHTX:
                updateAnalogStickAxis(state->rsX, event->value, dirty);
                break;
            case SDL_CONTROLLER_AXIS_RIGHTY:
                updateAnalogStickAxis(state->rsY, -qMax(event->value, (short)-32767), dirty);
                break;
            case SDL_CONTROLLER_AXIS_TRIGGERLEFT:
                updateTriggerAxis(state->lt, (unsigned char)(event->value * 255UL / 32767), dirty);
                break;
            case SDL_CONTROLLER_AXIS_TRIGGERRIGHT:
                updateTriggerAxis(state->rt, (unsigned char)(event->value * 255UL / 32767), dirty);
                break;
            default:
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                            "Unhandled controller axis: %d",
                            event->axis);
                return;
        }

        // Check for another event to batch with
        if (SDL_PeepEvents(&nextEvent, 1, SDL_PEEKEVENT, SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERAXISMOTION) <= 0) {
            break;
        }

        event = &nextEvent.caxis;
        if (event->which != gameControllerId) {
            // Stop batching if a different gamepad interrupts us
            break;
        }

        // Remove the next event to batch
        SDL_PeepEvents(&nextEvent, 1, SDL_GETEVENT, SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERAXISMOTION);
    }

    // The left stick moves the overlay menu's selection while it's open
    if (s_OverlayMenuOpen) {
        int direction = getOverlayMenuStickDirection(state->lsX, state->lsY, state->overlayMenuStickDirection);
        if (direction != state->overlayMenuStickDirection) {
            state->overlayMenuStickDirection = direction;
            if (direction != 0) {
                Session::get()->handleOverlayMenuInput(direction, (int)(state - m_GamepadState));
            }
        }
        return;
    }

    // Only send the gamepad state to the host if it's not in mouse emulation mode
    if (state->mouseEmulationTimer == 0 && dirty) {
        sendGamepadState(state);
    }
}

void SdlInputHandler::handleControllerButtonEvent(SDL_ControllerButtonEvent* event)
{
    if (event->button >= SDL_arraysize(k_ButtonMap)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "No mapping for gamepad button: %u",
                    event->button);
        return;
    }

    GamepadState* state = findStateForGamepad(event->which);
    if (state == NULL) {
        return;
    }

    if (state->swapFaceButtons) {
        switch (event->button) {
        case SDL_CONTROLLER_BUTTON_A:
            event->button = SDL_CONTROLLER_BUTTON_B;
            break;
        case SDL_CONTROLLER_BUTTON_B:
            event->button = SDL_CONTROLLER_BUTTON_A;
            break;
        case SDL_CONTROLLER_BUTTON_X:
            event->button = SDL_CONTROLLER_BUTTON_Y;
            break;
        case SDL_CONTROLLER_BUTTON_Y:
            event->button = SDL_CONTROLLER_BUTTON_X;
            break;
        }
    }

    // The overlay menu takes the buttons while it's open. They're still tracked, so the ones
    // held as it closes can be kept from the host.
    if (s_OverlayMenuOpen) {
        if (event->state == SDL_PRESSED) {
            state->buttons |= k_ButtonMap[event->button];
            Session::get()->handleOverlayMenuInput(k_ButtonMap[event->button], (int)(state - m_GamepadState));
        }
        else {
            state->buttons &= ~k_ButtonMap[event->button];
        }
        updateOverlayMenuTrigger(state);
        return;
    }

    if (event->state == SDL_PRESSED) {
        state->buttons |= k_ButtonMap[event->button];

        if (event->button == SDL_CONTROLLER_BUTTON_START) {
            state->lastStartDownTime = SDL_GetTicks();
        }
        else if (state->mouseEmulationTimer != 0) {
            if (event->button == SDL_CONTROLLER_BUTTON_A) {
                LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_LEFT);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_B) {
                LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_RIGHT);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_X) {
                LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_MIDDLE);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) {
                LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_X1);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) {
                LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_X2);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_DPAD_UP) {
                LiSendScrollEvent(1);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
                LiSendScrollEvent(-1);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
                LiSendHScrollEvent(1);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) {
                LiSendHScrollEvent(-1);
            }
        }
    }
    else {
        state->buttons &= ~k_ButtonMap[event->button];

        // A button held as the overlay menu closed was pressed for the menu, so its release
        // is no long press of Start and releases no mouse button
        bool pressedForMenu = (state->overlayMenuSuppressedButtons & k_ButtonMap[event->button]) != 0;
        state->overlayMenuSuppressedButtons &= ~k_ButtonMap[event->button];

        if (pressedForMenu) {
            // Nothing more to do
        }
        else if (event->button == SDL_CONTROLLER_BUTTON_START) {
            if (SDL_GetTicks() - state->lastStartDownTime > MOUSE_EMULATION_LONG_PRESS_TIME) {
                if (state->mouseEmulationTimer != 0) {
                    SDL_RemoveTimer(state->mouseEmulationTimer);
                    state->mouseEmulationTimer = 0;

                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                                "Mouse emulation deactivated");
                    Session::get()->notifyMouseEmulationMode(false);
                }
                else if (m_GamepadMouse) {
                    // Send the start button up event to the host, since we won't do it below
                    sendGamepadState(state);

                    state->mouseEmulationTimer = SDL_AddTimer(MOUSE_EMULATION_POLLING_INTERVAL, SdlInputHandler::mouseEmulationTimerCallback, state);

                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                                "Mouse emulation active");
                    Session::get()->notifyMouseEmulationMode(true);
                }
            }
        }
        else if (state->mouseEmulationTimer != 0) {
            if (event->button == SDL_CONTROLLER_BUTTON_A) {
                LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_B) {
                LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_RIGHT);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_X) {
                LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_MIDDLE);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) {
                LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_X1);
            }
            else if (event->button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) {
                LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_X2);
            }
        }
    }

    // Holding the trigger (Select) alone opens the overlay menu
    updateOverlayMenuTrigger(state);

    // Handle Start+Select+L1+R1 as a gamepad quit combo
    if (state->buttons == (PLAY_FLAG | BACK_FLAG | LB_FLAG | RB_FLAG) && qgetenv("NO_GAMEPAD_QUIT") != "1") {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Detected quit gamepad button combo");

        // Push a quit event to the main loop
        SDL_Event event;
        event.type = SDL_QUIT;
        event.quit.timestamp = SDL_GetTicks();
        SDL_PushEvent(&event);

        // Clear buttons down on this gamepad
        LiSendMultiControllerEvent(state->index, m_GamepadMask,
                                   0, 0, 0, 0, 0, 0, 0);
        return;
    }

    // Handle Select+L1+R1+X as a gamepad overlay combo
    if (state->buttons == (BACK_FLAG | LB_FLAG | RB_FLAG | X_FLAG)) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Detected stats toggle gamepad combo");

        // Toggle the stats overlay
        Session::get()->getOverlayManager().setOverlayState(Overlay::OverlayDebug,
                                                            !Session::get()->getOverlayManager().isOverlayEnabled(Overlay::OverlayDebug));

        // Clear buttons down on this gamepad
        LiSendMultiControllerEvent(state->index, m_GamepadMask,
                                   0, 0, 0, 0, 0, 0, 0);
        return;
    }

    // Only send the gamepad state to the host if it's not in mouse emulation mode
    if (state->mouseEmulationTimer == 0) {
        sendGamepadState(state);
    }
}

#if SDL_VERSION_ATLEAST(2, 0, 14)

// GYRO_DEBUG=1 logs, once a second, what was sent to the host for each gamepad's motion sensors,
// and every request from the host to change their reporting
static bool motionDebugEnabled()
{
    static const bool enabled = qEnvironmentVariableIntValue("GYRO_DEBUG") != 0;
    return enabled;
}

static void debugMotion(GamepadState* state, uint32_t timestamp, int sensor, bool sent, const float data[3])
{
    MotionDebugState& d = state->motionDebug;

    if (d.start == 0 || SDL_TICKS_PASSED(timestamp, d.start + 1000)) {
        if (d.start != 0) {
            int n = qMax(d.gyroSent, 1);
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Gamepad %d motion sent/s: gyro %d of %d samples, mean %.2f %.2f %.2f, max |gyro| %.2f deg/s | "
                        "accel %d, range %.2f %.2f %.2f m/s2",
                        state->index, d.gyroSent, d.gyroSamples,
                        d.gyroSum[0] / n, d.gyroSum[1] / n, d.gyroSum[2] / n, d.gyroMax,
                        d.accelSent,
                        d.accelSent ? d.accelMax[0] - d.accelMin[0] : 0,
                        d.accelSent ? d.accelMax[1] - d.accelMin[1] : 0,
                        d.accelSent ? d.accelMax[2] - d.accelMin[2] : 0);
        }
        d.start = timestamp ? timestamp : 1;
        d.gyroSent = d.accelSent = d.gyroSamples = 0;
        d.gyroMax = 0;
        for (int i = 0; i < 3; i++) {
            d.gyroSum[i] = 0;
            d.accelMin[i] = FLT_MAX;
            d.accelMax[i] = -FLT_MAX;
        }
    }

    if (sensor == SDL_SENSOR_GYRO) {
        d.gyroSamples++;
        if (sent) {
            d.gyroSent++;
            d.gyroMax = qMax(d.gyroMax, SDL_sqrtf(data[0] * data[0] + data[1] * data[1] + data[2] * data[2]));
            for (int i = 0; i < 3; i++) {
                d.gyroSum[i] += data[i];
            }
        }
    }
    else if (sent) {
        d.accelSent++;
        for (int i = 0; i < 3; i++) {
            d.accelMin[i] = qMin(d.accelMin[i], data[i]);
            d.accelMax[i] = qMax(d.accelMax[i], data[i]);
        }
    }
}

void SdlInputHandler::handleControllerSensorEvent(SDL_ControllerSensorEvent* event)
{
    GamepadState* state = findStateForGamepad(event->which);
    if (state == NULL) {
        return;
    }

    // Every reading goes through the gamepad's filter, including the ones not sent: they all
    // feed its calibration and smoothing. With filtering off it only converts units.
    switch (event->sensor) {
    case SDL_SENSOR_ACCEL: {
        float accel[3];
        state->gyroFilter.processAccel(event->data, accel);

        if (state->accelReportPeriodMs &&
                SDL_TICKS_PASSED(event->timestamp, state->lastAccelEventTime + state->accelReportPeriodMs) &&
                memcmp(event->data, state->lastAccelEventData, sizeof(event->data)) != 0) {
            memcpy(state->lastAccelEventData, event->data, sizeof(event->data));
            state->lastAccelEventTime = event->timestamp;

            LiSendControllerMotionEvent((uint8_t)state->index, LI_MOTION_TYPE_ACCEL, accel[0], accel[1], accel[2]);
            if (motionDebugEnabled()) {
                debugMotion(state, event->timestamp, SDL_SENSOR_ACCEL, true, accel);
            }
        }
        break;
    }
    case SDL_SENSOR_GYRO: {
        float dps[3];
        state->gyroFilter.processGyro(event->timestamp, event->data, dps);

        bool sent = false;
        if (state->gyroReportPeriodMs &&
                SDL_TICKS_PASSED(event->timestamp, state->lastGyroEventTime + state->gyroReportPeriodMs) &&
                memcmp(event->data, state->lastGyroEventData, sizeof(event->data)) != 0) {
            memcpy(state->lastGyroEventData, event->data, sizeof(event->data));
            state->lastGyroEventTime = event->timestamp;

            LiSendControllerMotionEvent((uint8_t)state->index, LI_MOTION_TYPE_GYRO, dps[0], dps[1], dps[2]);
            sent = true;
        }
        if (motionDebugEnabled()) {
            debugMotion(state, event->timestamp, SDL_SENSOR_GYRO, sent, dps);
        }
        break;
    }
    }
}

void SdlInputHandler::handleControllerTouchpadEvent(SDL_ControllerTouchpadEvent* event)
{
    GamepadState* state = findStateForGamepad(event->which);
    if (state == NULL) {
        return;
    }

    uint8_t eventType;
    switch (event->type) {
    case SDL_CONTROLLERTOUCHPADDOWN:
        eventType = LI_TOUCH_EVENT_DOWN;
        break;
    case SDL_CONTROLLERTOUCHPADUP:
        eventType = LI_TOUCH_EVENT_UP;
        break;
    case SDL_CONTROLLERTOUCHPADMOTION:
        eventType = LI_TOUCH_EVENT_MOVE;
        break;
    default:
        return;
    }

    LiSendControllerTouchEvent2((uint8_t)state->index, eventType,
                                (uint8_t)event->touchpad, event->finger,
                                event->x, event->y, event->pressure);
}

#endif

#if SDL_VERSION_ATLEAST(2, 24, 0)

void SdlInputHandler::handleJoystickBatteryEvent(SDL_JoyBatteryEvent* event)
{
    GamepadState* state = findStateForGamepad(event->which);
    if (state == NULL) {
        return;
    }

    sendGamepadBatteryState(state, event->level);
}

#endif

void SdlInputHandler::handleControllerDeviceEvent(SDL_ControllerDeviceEvent* event)
{
    GamepadState* state;

    if (event->type == SDL_CONTROLLERDEVICEADDED) {
        int i;
        const char* name;
        SDL_GameController* controller;
        const char* mapping;
        char guidStr[33];
        uint32_t hapticCaps;

#ifdef HAVE_GAMEINPUT
        // Microsoft Xbox controllers are handled by GameInput when it is active
        if (m_GameInput && GameInputGamepads::claimsSdlDevice(event->which)) {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Leaving Xbox controller at index %d to GameInput",
                        event->which);
            return;
        }
#endif

        // The other side of a split screen's gamepad. It isn't opened at all, since opening
        // some (PlayStation and Switch pads) sets them up, which the other side does too.
        if (SplitScreen::isChild()) {
            QString id = SplitScreen::gamepadIdForSdlDevice(event->which);
            if (!SplitScreen::isGamepadAllowed(id)) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                            "Leaving gamepad %s (%s) to the other side",
                            SDL_GameControllerNameForIndex(event->which), qPrintable(id));
                return;
            }
        }

        controller = SDL_GameControllerOpen(event->which);
        if (controller == NULL) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "Failed to open gamepad: %s",
                         SDL_GetError());
            return;
        }

        // SDL_CONTROLLERDEVICEADDED can be reported multiple times for the same
        // gamepad in rare cases, because SDL doesn't fixup the device index in
        // the SDL_CONTROLLERDEVICEADDED event if an unopened gamepad disappears
        // before we've processed the add event.
        for (int i = 0; i < MAX_GAMEPADS; i++) {
            if (m_GamepadState[i].controller == controller) {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                            "Received duplicate add event for controller index: %d",
                            event->which);
                SDL_GameControllerClose(controller);
                return;
            }
        }

        // We used to use SDL_GameControllerGetPlayerIndex() here but that
        // can lead to strange issues due to bugs in Windows where an Xbox
        // controller will join as player 2, even though no player 1 controller
        // is connected at all. This pretty much screws any attempt to use
        // the gamepad in single player games, so just assign them in order from 0.
        i = 0;

        for (; i < MAX_GAMEPADS; i++) {
            SDL_assert(m_GamepadState[i].controller != controller);
            if (m_GamepadState[i].controller == NULL && m_GamepadState[i].gameInputDevice == NULL) {
                // Found an empty slot
                break;
            }
        }

        if (i == MAX_GAMEPADS) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "No open gamepad slots found!");
            SDL_GameControllerClose(controller);
            return;
        }

        SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(SDL_GameControllerGetJoystick(controller)),
                                  guidStr, sizeof(guidStr));
        if (m_IgnoreDeviceGuids.contains(guidStr, Qt::CaseInsensitive))
        {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Skipping ignored device with GUID: %s",
                        guidStr);
            SDL_GameControllerClose(controller);
            return;
        }

        state = &m_GamepadState[i];
        if (m_MultiController) {
            state->index = i;

#if SDL_VERSION_ATLEAST(2, 0, 12)
            // This will change indicators on the controller to show the assigned
            // player index. For Xbox 360 controllers, that means updating the LED
            // ring to light up the corresponding quadrant for this player.
            SDL_GameControllerSetPlayerIndex(controller, state->index);
#endif
        }
        else {
            // Always player 1 in single controller mode
            state->index = 0;
        }

        state->controller = controller;
        state->jsId = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(state->controller));

        QString deviceKey = GamepadSettings::deviceKey(controller);
        state->swapFaceButtons = m_SwapFaceButtonsOverride >= 0 ?
                    m_SwapFaceButtonsOverride != 0 : GamepadSettings::loadSwapFaceButtons(deviceKey);
        state->overlayMenuTriggerButtons = overlayMenuTriggerButtonsFor(deviceKey);

#if SDL_VERSION_ATLEAST(2, 0, 14)
        if (SDL_GameControllerHasSensor(controller, SDL_SENSOR_GYRO)) {
            GyroFilterSettings gyroSettings = GamepadSettings::loadGyro(deviceKey);
            state->gyroFilter.reset(gyroSettings);
            state->gyroFilter.setLogIndex(state->index);
            if (gyroSettings.enabled) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                            "Gamepad %d gyro filter: offset removal %s, smoothing below %d deg/s over %d samples, "
                            "soft deadzone %d deg/s, accelerometer correction %s",
                            state->index, gyroSettings.removeOffset ? "on" : "off",
                            gyroSettings.smoothBelowDps, gyroSettings.smoothSamples, gyroSettings.deadzoneDps,
                            gyroSettings.correctAccel ? "on" : "off");
            }
        }
#endif

        hapticCaps = 0;
#if SDL_VERSION_ATLEAST(2, 0, 18)
        hapticCaps |= SDL_GameControllerHasRumble(controller) ? ML_HAPTIC_GC_RUMBLE : 0;
        hapticCaps |= SDL_GameControllerHasRumbleTriggers(controller) ? ML_HAPTIC_GC_TRIGGER_RUMBLE : 0;
#elif SDL_VERSION_ATLEAST(2, 0, 9)
        // Perform a tiny rumbles to see if haptics are supported.
        // NB: We cannot use zeros for rumble intensity or SDL will not actually call the JS driver
        // and we'll get a (potentially false) success value returned.
        hapticCaps |= SDL_GameControllerRumble(controller, 1, 1, 1) == 0 ? ML_HAPTIC_GC_RUMBLE : 0;
#if SDL_VERSION_ATLEAST(2, 0, 14)
        hapticCaps |= SDL_GameControllerRumbleTriggers(controller, 1, 1, 1) == 0 ? ML_HAPTIC_GC_TRIGGER_RUMBLE : 0;
#endif
#else
        state->haptic = SDL_HapticOpenFromJoystick(SDL_GameControllerGetJoystick(state->controller));
        state->hapticEffectId = -1;
        state->hapticMethod = GAMEPAD_HAPTIC_METHOD_NONE;
        if (state->haptic != nullptr) {
            // Query for supported haptic effects
            hapticCaps = SDL_HapticQuery(state->haptic);
            hapticCaps |= SDL_HapticRumbleSupported(state->haptic) ?
                            ML_HAPTIC_SIMPLE_RUMBLE : 0;

            if ((SDL_HapticQuery(state->haptic) & SDL_HAPTIC_LEFTRIGHT) == 0) {
                if (SDL_HapticRumbleSupported(state->haptic)) {
                    if (SDL_HapticRumbleInit(state->haptic) == 0) {
                        state->hapticMethod = GAMEPAD_HAPTIC_METHOD_SIMPLERUMBLE;
                    }
                }
                if (state->hapticMethod == GAMEPAD_HAPTIC_METHOD_NONE) {
                    SDL_HapticClose(state->haptic);
                    state->haptic = nullptr;
                }
            } else {
                state->hapticMethod = GAMEPAD_HAPTIC_METHOD_LEFTRIGHT;
            }
        }
        else {
            hapticCaps = 0;
        }
#endif

        mapping = SDL_GameControllerMapping(state->controller);
        name = SDL_GameControllerName(state->controller);

        uint16_t vendorId = SDL_GameControllerGetVendor(state->controller);
        uint16_t productId = SDL_GameControllerGetProduct(state->controller);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Gamepad %d (player %d) is: %s (VID/PID: 0x%.4x/0x%.4x) (haptic capabilities: 0x%x) (mapping: %s -> %s)",
                    i,
                    state->index,
                    name != nullptr ? name : "<null>",
                    vendorId,
                    productId,
                    hapticCaps,
                    guidStr,
                    mapping != nullptr ? mapping : "<null>");
        if (mapping != nullptr) {
            SDL_free((void*)mapping);
        }

        // Add this gamepad to the gamepad mask
        if (m_MultiController) {
            // NB: Don't assert that it's unset here because we will already
            // have the mask set for initially attached gamepads to avoid confusing
            // apps running on the host.
            m_GamepadMask |= (1 << state->index);
        }
        else {
            SDL_assert(m_GamepadMask == 0x1);
        }

        SDL_JoystickPowerLevel powerLevel = SDL_JoystickCurrentPowerLevel(SDL_GameControllerGetJoystick(state->controller));

#if SDL_VERSION_ATLEAST(2, 0, 14)
        // On SDL 2.0.14 and later, we can provide enhanced controller information to the host PC
        // for it to use as a hint for the type of controller to emulate.
        uint32_t supportedButtonFlags = 0;
        for (int i = 0; i < (int)SDL_arraysize(k_ButtonMap); i++) {
            if (SDL_GameControllerHasButton(state->controller, (SDL_GameControllerButton)i)) {
                supportedButtonFlags |= k_ButtonMap[i];
            }
        }

        uint32_t capabilities = 0;
        if (SDL_GameControllerGetBindForAxis(state->controller, SDL_CONTROLLER_AXIS_TRIGGERLEFT).bindType == SDL_CONTROLLER_BINDTYPE_AXIS ||
            SDL_GameControllerGetBindForAxis(state->controller, SDL_CONTROLLER_AXIS_TRIGGERRIGHT).bindType == SDL_CONTROLLER_BINDTYPE_AXIS) {
            // We assume these are analog triggers if the binding is to an axis rather than a button
            capabilities |= LI_CCAP_ANALOG_TRIGGERS;
        }
        if (hapticCaps & ML_HAPTIC_GC_RUMBLE) {
            capabilities |= LI_CCAP_RUMBLE;
        }
        if (hapticCaps & ML_HAPTIC_GC_TRIGGER_RUMBLE) {
            capabilities |= LI_CCAP_TRIGGER_RUMBLE;
        }
        if (SDL_GameControllerGetNumTouchpads(state->controller) > 0) {
            capabilities |= LI_CCAP_TOUCHPAD;
            if (SDL_GameControllerGetNumTouchpads(state->controller) > 1) {
                capabilities |= LI_CCAP_DUAL_TOUCHPAD;
            }
        }
        if (SDL_GameControllerHasSensor(state->controller, SDL_SENSOR_ACCEL)) {
            capabilities |= LI_CCAP_ACCEL;
        }
        if (SDL_GameControllerHasSensor(state->controller, SDL_SENSOR_GYRO)) {
            capabilities |= LI_CCAP_GYRO;
        }
        if (powerLevel != SDL_JOYSTICK_POWER_UNKNOWN || SDL_VERSION_ATLEAST(2, 24, 0)) {
            capabilities |= LI_CCAP_BATTERY_STATE;
        }
        if (SDL_GameControllerHasLED(state->controller)) {
            capabilities |= LI_CCAP_RGB_LED;
        }

        uint8_t type;
        switch (SDL_GameControllerGetType(state->controller)) {
        case SDL_CONTROLLER_TYPE_XBOX360:
        case SDL_CONTROLLER_TYPE_XBOXONE:
            type = LI_CTYPE_XBOX;
            break;
        case SDL_CONTROLLER_TYPE_PS3:
        case SDL_CONTROLLER_TYPE_PS4:
        case SDL_CONTROLLER_TYPE_PS5:
            type = LI_CTYPE_PS;
            break;
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
#if SDL_VERSION_ATLEAST(2, 24, 0)
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
#endif
            type = LI_CTYPE_NINTENDO;
            break;
        default:
            // These Steam Controller VID/PID combos come from SDL's controller_list.h
            // TODO: Use SDL_GAMEPAD_TYPE_STEAM on SDL 3.6+
            if (vendorId == 0x28de) {
                switch (productId) {
                case 0x1101:
                case 0x1102:
                case 0x1105:
                case 0x1106:
                case 0x1142:
                case 0x1201:
                case 0x1202:
                case 0x1205:
                case 0x1302:
                case 0x1303:
                case 0x1304:
                case 0x1305:
                    type = LI_CTYPE_STEAM;
                    break;
                default:
                    type = LI_CTYPE_UNKNOWN;
                    break;
                }
            }
            else {
                type = LI_CTYPE_UNKNOWN;
            }
            break;
        }

        // If this is a PlayStation controller that doesn't have a touchpad button mapped,
        // we'll allow the Select+PS button combo to act as the touchpad.
        state->clickpadButtonEmulationEnabled =
#if SDL_VERSION_ATLEAST(2, 0, 14)
            SDL_GameControllerGetBindForButton(state->controller, SDL_CONTROLLER_BUTTON_TOUCHPAD).bindType == SDL_CONTROLLER_BINDTYPE_NONE &&
#endif
            type == LI_CTYPE_PS;

        LiSendControllerArrivalEvent(state->index, m_GamepadMask, type, supportedButtonFlags, capabilities);
#else

        // Send an empty event to tell the PC we've arrived
        sendGamepadState(state);
#endif

        // Send the battery state if it's known at this time (the poll catches up otherwise)
        sendGamepadBatteryState(state, powerLevel);
    }
    else if (event->type == SDL_CONTROLLERDEVICEREMOVED) {
        state = findStateForGamepad(event->which);
        if (state != NULL) {
            if (state->mouseEmulationTimer != 0) {
                Session::get()->notifyMouseEmulationMode(false);
                SDL_RemoveTimer(state->mouseEmulationTimer);
            }

            SDL_GameControllerClose(state->controller);

#if !SDL_VERSION_ATLEAST(2, 0, 9)
            if (state->haptic != nullptr) {
                SDL_HapticClose(state->haptic);
            }
#endif

            // Remove this from the gamepad mask in MC-mode
            if (m_MultiController) {
                SDL_assert(m_GamepadMask & (1 << state->index));
                m_GamepadMask &= ~(1 << state->index);
            }
            else {
                SDL_assert(m_GamepadMask == 0x1);
            }

            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Gamepad %d is gone",
                        state->index);

            // Send a final event to let the PC know this gamepad is gone
            LiSendMultiControllerEvent(state->index, m_GamepadMask,
                                       0, 0, 0, 0, 0, 0, 0);

            // Clear all remaining state from this slot
            SDL_memset(state, 0, sizeof(*state));
        }
    }
}

void SdlInputHandler::handleJoystickArrivalEvent(SDL_JoyDeviceEvent* event)
{
    SDL_assert(event->type == SDL_JOYDEVICEADDED);

    if (!SDL_IsGameController(event->which)) {
        char guidStr[33];
        SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(event->which),
                                  guidStr, sizeof(guidStr));
        const char* name = SDL_JoystickNameForIndex(event->which);
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Joystick discovered with no mapping: %s %s",
                    name ? name : "<UNKNOWN>",
                    guidStr);
        SDL_Joystick* joy = SDL_JoystickOpen(event->which);
        if (joy != nullptr) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "Number of axes: %d | Number of buttons: %d | Number of hats: %d",
                        SDL_JoystickNumAxes(joy), SDL_JoystickNumButtons(joy),
                        SDL_JoystickNumHats(joy));
            SDL_JoystickClose(joy);
        }
        else {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "Unable to open joystick for query: %s",
                        SDL_GetError());
        }
    }
}

void SdlInputHandler::rumble(unsigned short controllerNumber, unsigned short lowFreqMotor, unsigned short highFreqMotor)
{
    // Make sure the controller number is within our supported count
    if (controllerNumber >= MAX_GAMEPADS) {
        return;
    }

#ifdef HAVE_GAMEINPUT
    if (m_GameInput && m_GameInput->rumble(controllerNumber, lowFreqMotor, highFreqMotor)) {
        return;
    }
#endif

#if SDL_VERSION_ATLEAST(2, 0, 9)
    if (m_GamepadState[controllerNumber].controller != nullptr) {
        SDL_GameControllerRumble(m_GamepadState[controllerNumber].controller, lowFreqMotor, highFreqMotor, 30000);
    }
#else
    // Check if the controller supports haptics (and if the controller exists at all)
    SDL_Haptic* haptic = m_GamepadState[controllerNumber].haptic;
    if (haptic == nullptr) {
        return;
    }

    // Stop the last effect we played
    if (m_GamepadState[controllerNumber].hapticMethod == GAMEPAD_HAPTIC_METHOD_LEFTRIGHT) {
        if (m_GamepadState[controllerNumber].hapticEffectId >= 0) {
            SDL_HapticDestroyEffect(haptic, m_GamepadState[controllerNumber].hapticEffectId);
        }
    } else if (m_GamepadState[controllerNumber].hapticMethod == GAMEPAD_HAPTIC_METHOD_SIMPLERUMBLE) {
        SDL_HapticRumbleStop(haptic);
    }

    // If this callback is telling us to stop both motors, don't bother queuing a new effect
    if (lowFreqMotor == 0 && highFreqMotor == 0) {
        return;
    }

    if (m_GamepadState[controllerNumber].hapticMethod == GAMEPAD_HAPTIC_METHOD_LEFTRIGHT) {
        SDL_HapticEffect effect;
        SDL_memset(&effect, 0, sizeof(effect));
        effect.type = SDL_HAPTIC_LEFTRIGHT;

        // The effect should last until we are instructed to stop or change it
        effect.leftright.length = SDL_HAPTIC_INFINITY;

        // SDL haptics range from 0-32767 but XInput uses 0-65535, so divide by 2 to correct for SDL's scaling
        effect.leftright.large_magnitude = lowFreqMotor / 2;
        effect.leftright.small_magnitude = highFreqMotor / 2;

        // Play the new effect
        m_GamepadState[controllerNumber].hapticEffectId = SDL_HapticNewEffect(haptic, &effect);
        if (m_GamepadState[controllerNumber].hapticEffectId >= 0) {
            SDL_HapticRunEffect(haptic, m_GamepadState[controllerNumber].hapticEffectId, 1);
        }
    } else if (m_GamepadState[controllerNumber].hapticMethod == GAMEPAD_HAPTIC_METHOD_SIMPLERUMBLE) {
        SDL_HapticRumblePlay(haptic,
                             std::min(1.0, (GAMEPAD_HAPTIC_SIMPLE_HIFREQ_MOTOR_WEIGHT*highFreqMotor +
                                            GAMEPAD_HAPTIC_SIMPLE_LOWFREQ_MOTOR_WEIGHT*lowFreqMotor) / 65535.0),
                             SDL_HAPTIC_INFINITY);
    }
#endif
}

void SdlInputHandler::rumbleTriggers(uint16_t controllerNumber, uint16_t leftTrigger, uint16_t rightTrigger)
{
    // Make sure the controller number is within our supported count
    if (controllerNumber >= MAX_GAMEPADS) {
        return;
    }

#ifdef HAVE_GAMEINPUT
    if (m_GameInput && m_GameInput->rumbleTriggers(controllerNumber, leftTrigger, rightTrigger)) {
        return;
    }
#endif

#if SDL_VERSION_ATLEAST(2, 0, 14)
    if (m_GamepadState[controllerNumber].controller != nullptr) {
        SDL_GameControllerRumbleTriggers(m_GamepadState[controllerNumber].controller, leftTrigger, rightTrigger, 30000);
    }
#endif
}

void SdlInputHandler::setMotionEventState(uint16_t controllerNumber, uint8_t motionType, uint16_t reportRateHz)
{
    // Make sure the controller number is within our supported count
    if (controllerNumber >= MAX_GAMEPADS) {
        return;
    }

    uint16_t reportRateHzLimit;
    if (Utils::getEnvironmentVariableOverride("SENSOR_REPORT_RATE_LIMIT_HZ", &reportRateHzLimit) &&
        reportRateHz > reportRateHzLimit) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Sensor report rate limited to %u Hz by environment variable",
                    reportRateHzLimit);
        reportRateHz = reportRateHzLimit;
    }

#if SDL_VERSION_ATLEAST(2, 0, 14)
    if (motionDebugEnabled()) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Gamepad %u: host set %s reporting to %u Hz",
                    controllerNumber, motionType == LI_MOTION_TYPE_GYRO ? "gyro" : "accel", reportRateHz);
    }

    if (m_GamepadState[controllerNumber].controller != nullptr) {
        uint8_t reportPeriodMs = reportRateHz ? (1000 / reportRateHz) : 0;

        // Keep the filter's offset and scale, but don't let its windows and averages span the gap
        m_GamepadState[controllerNumber].gyroFilter.restart();

        switch (motionType) {
        case LI_MOTION_TYPE_ACCEL:
            m_GamepadState[controllerNumber].accelReportPeriodMs = reportPeriodMs;
            SDL_GameControllerSetSensorEnabled(m_GamepadState[controllerNumber].controller, SDL_SENSOR_ACCEL, reportRateHz ? SDL_TRUE : SDL_FALSE);
            break;

        case LI_MOTION_TYPE_GYRO:
            m_GamepadState[controllerNumber].gyroReportPeriodMs = reportPeriodMs;
            SDL_GameControllerSetSensorEnabled(m_GamepadState[controllerNumber].controller, SDL_SENSOR_GYRO, reportRateHz ? SDL_TRUE : SDL_FALSE);
            break;
        }
    }
#endif
}

void SdlInputHandler::setControllerLED(uint16_t controllerNumber, uint8_t r, uint8_t g, uint8_t b)
{
    // Make sure the controller number is within our supported count
    if (controllerNumber >= MAX_GAMEPADS) {
        return;
    }

#if SDL_VERSION_ATLEAST(2, 0, 14)
    if (m_GamepadState[controllerNumber].controller != nullptr) {
        SDL_GameControllerSetLED(m_GamepadState[controllerNumber].controller, r, g, b);
    }
#endif
}

void SdlInputHandler::setAdaptiveTriggers(uint16_t controllerNumber, DualSenseOutputReport *report){

#if SDL_VERSION_ATLEAST(2, 0, 16)
        // Make sure the controller number is within our supported count
    if (controllerNumber <= MAX_GAMEPADS &&
        // and we have a valid controller
        m_GamepadState[controllerNumber].controller != nullptr &&
        // and it's a PS5 controller
        SDL_GameControllerGetType(m_GamepadState[controllerNumber].controller) == SDL_CONTROLLER_TYPE_PS5) {
        SDL_GameControllerSendEffect(m_GamepadState[controllerNumber].controller, report, sizeof(*report));
    }
#endif

    SDL_free(report);
}

void SdlInputHandler::setControllerPlayerLEDs(uint16_t controllerNumber, uint8_t solidMask, uint8_t flashingMask, uint8_t ds5Leds)
{
    if (controllerNumber >= MAX_GAMEPADS || m_GamepadState[controllerNumber].controller == nullptr) {
        return;
    }
    SDL_GameController* controller = m_GamepadState[controllerNumber].controller;

    // The LEDs can't flash on their own, so a flashing player shows as lit
    uint8_t mask = solidMask | flashingMask;

#if SDL_VERSION_ATLEAST(2, 0, 16)
    if (SDL_GameControllerGetType(controller) == SDL_CONTROLLER_TYPE_PS5) {
        DualSenseOutputReport report = {};
        report.validFlag1 = DS_VALID_FLAG1_PLAYER_LEDS;
        report.playerLeds = (ds5Leds & LI_DS5_PLAYER_LEDS_VALID) ? (ds5Leds & 0x1F) : ds5PlayerLedsFromMask(mask);
        SDL_GameControllerSendEffect(controller, &report, sizeof(report));
        return;
    }
#else
    (void)ds5Leds;
#endif

#if SDL_VERSION_ATLEAST(2, 0, 12)
    // Other controllers can only show a single player number
    if (mask != 0 && (mask & (mask - 1)) == 0) {
        int player = 0;
        while (!(mask & (1 << player))) {
            player++;
        }
        SDL_GameControllerSetPlayerIndex(controller, player);
    }
#else
    (void)mask;
#endif
}

void SdlInputHandler::setControllerMicLED(uint16_t controllerNumber, uint8_t state)
{
#if SDL_VERSION_ATLEAST(2, 0, 16)
    if (controllerNumber < MAX_GAMEPADS &&
            m_GamepadState[controllerNumber].controller != nullptr &&
            SDL_GameControllerGetType(m_GamepadState[controllerNumber].controller) == SDL_CONTROLLER_TYPE_PS5) {
        DualSenseOutputReport report = {};
        report.validFlag1 = DS_VALID_FLAG1_MIC_MUTE_LED;
        report.muteButtonLed = state > LI_MIC_LED_PULSE ? LI_MIC_LED_PULSE : state;
        SDL_GameControllerSendEffect(m_GamepadState[controllerNumber].controller, &report, sizeof(report));
    }
#else
    (void)controllerNumber;
    (void)state;
#endif
}

bool SdlInputHandler::handleUserEvent(const SDL_UserEvent& event)
{
    switch (event.code) {
    case SDL_CODE_OVERLAY_MENU_TRIGGER: {
        // Only if the trigger is still held alone, on a gamepad that's still there
        int slot = (int)(intptr_t)event.data1;
        if (slot >= 0 && slot < MAX_GAMEPADS) {
            GamepadState* state = &m_GamepadState[slot];
            if ((state->controller != nullptr || state->gameInputDevice != nullptr) &&
                    state->overlayMenuTriggerButtons != 0 &&
                    (state->buttons & ~state->overlayMenuSuppressedButtons) == state->overlayMenuTriggerButtons) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                            "Opening the overlay menu from gamepad %d",
                            state->index);
                Session::get()->openOverlayMenu(slot);
            }
        }
        return true;
    }

    case SDL_CODE_OVERLAY_MENU_GUIDE_TAP_END: {
        int slot = (int)(intptr_t)event.data1;
        if (slot >= 0 && slot < MAX_GAMEPADS) {
#ifdef HAVE_GAMEINPUT
            if (m_GamepadState[slot].gameInputDevice != nullptr) {
                if (m_GameInput) {
                    m_GameInput->endOverlayMenuGuideTap(slot);
                }
                return true;
            }
#endif
            if (m_GamepadState[slot].controller != nullptr) {
                endOverlayMenuGuideTap(&m_GamepadState[slot]);
            }
        }
        return true;
    }

    case SDL_CODE_OVERLAY_MENU_INPUT:
        Session::get()->handleOverlayMenuInput((int)(intptr_t)event.data2, (int)(intptr_t)event.data1);
        return true;

    case SDL_CODE_GAMECONTROLLER_POLL_BATTERY:
        pollGamepadBatteryStates();
        return true;

    case SDL_CODE_KEY_SEQUENCE_PHASE_DONE:
        handleKeySequencePhaseDone(event.data1);
        return true;
    }

#ifdef HAVE_GAMEINPUT
    if (m_GameInput && m_GameInput->handleUserEvent(event)) {
        return true;
    }
#else
    (void)event;
#endif
    return false;
}

void SdlInputHandler::updateOverlayMenuTrigger(GamepadState* state)
{
    // Buttons held as the menu closed don't count until they're released and pressed again,
    // so holding Select on after closing it doesn't open it again
    bool armed = !s_OverlayMenuOpen && state->overlayMenuTriggerButtons != 0 &&
            (state->buttons & ~state->overlayMenuSuppressedButtons) == state->overlayMenuTriggerButtons;

    if (armed && state->overlayMenuTimer == 0) {
        state->overlayMenuTimer = SDL_AddTimer(m_OverlayMenuHoldMs, overlayMenuTriggerCallback,
                                               (void*)(intptr_t)(state - m_GamepadState));
    }
    else if (!armed && state->overlayMenuTimer != 0) {
        // The ID of a timer that has fired is never reused, so removing it is harmless
        SDL_RemoveTimer(state->overlayMenuTimer);
        state->overlayMenuTimer = 0;
    }

    // With Guide as the trigger, the host only gets Guide once it's clear the press isn't for
    // the menu. The caller sends the gamepad's state after this.
    if (state->overlayMenuTriggerButtons == SPECIAL_FLAG) {
        bool guideHeld = (state->buttons & ~state->overlayMenuSuppressedButtons & SPECIAL_FLAG) != 0;

        if (s_OverlayMenuOpen) {
            // The menu took the press, so the host never gets it
            state->overlayMenuGuideWithheld = false;
        }
        else if (armed && guideHeld && !state->overlayMenuGuideWasHeld) {
            // Pressed alone: held back while the hold might open the menu. A Guide that went to
            // the host with another button stays held there, even once it's alone again.
            state->overlayMenuGuideWithheld = true;
        }
        else if (!armed && state->overlayMenuGuideWithheld) {
            state->overlayMenuGuideWithheld = false;

            if (!guideHeld && state->mouseEmulationTimer == 0) {
                // Released before the menu opened: the host gets a tap of it, pressed now
                // and released from a timer
                state->overlayMenuGuideTap = true;
                SDL_AddTimer(100, overlayMenuGuideTapCallback, (void*)(intptr_t)(state - m_GamepadState));
            }
            // Otherwise another button joined it, so it goes to the host with that one (a
            // chord like Select+Guide still works)
        }

        state->overlayMenuGuideWasHeld = guideHeld;
    }
}

Uint32 SdlInputHandler::overlayMenuGuideTapCallback(Uint32, void* param)
{
    // Ended on the main thread, which owns the gamepad's state
    SDL_Event event = {};
    event.type = SDL_USEREVENT;
    event.user.code = SDL_CODE_OVERLAY_MENU_GUIDE_TAP_END;
    event.user.data1 = param;
    SDL_PushEvent(&event);
    return 0;
}

void SdlInputHandler::endOverlayMenuGuideTap(GamepadState* state)
{
    if (!state->overlayMenuGuideTap) {
        return;
    }

    state->overlayMenuGuideTap = false;
    if (state->mouseEmulationTimer == 0) {
        sendGamepadState(state);
    }
}

Uint32 SdlInputHandler::overlayMenuTriggerCallback(Uint32, void* param)
{
    // Opened on the main thread, which checks the trigger is still held
    SDL_Event event = {};
    event.type = SDL_USEREVENT;
    event.user.code = SDL_CODE_OVERLAY_MENU_TRIGGER;
    event.user.data1 = param;
    SDL_PushEvent(&event);
    return 0;
}

int SdlInputHandler::getOverlayMenuStickDirection(short x, short y, int previous)
{
    int absX = abs(x);
    int absY = abs(y);

    // Back near the middle, ready for the next push
    if (qMax(absX, absY) < 10000) {
        return 0;
    }

    // Still pushed from before
    if (previous != 0) {
        return previous;
    }

    if (qMax(absX, absY) < 20000) {
        return 0;
    }

    // The axis pushed furthest wins, so a diagonal push moves one way. Up is positive.
    if (absX >= absY) {
        return x > 0 ? RIGHT_FLAG : LEFT_FLAG;
    }
    else {
        return y > 0 ? UP_FLAG : DOWN_FLAG;
    }
}

void SdlInputHandler::notifyOverlayMenuOpened()
{
    s_OverlayMenuOpen = true;

    // The host gets neutral gamepads, and nothing more until the menu closes
    for (int i = 0; i < MAX_GAMEPADS; i++) {
        GamepadState* state = &m_GamepadState[i];
        if (state->controller != nullptr) {
            LiSendMultiControllerEvent(state->index, m_GamepadMask, 0, 0, 0, 0, 0, 0, 0);
            updateOverlayMenuTrigger(state);

            // A stick already pushed has to come back before it moves the selection
            state->overlayMenuStickDirection = getOverlayMenuStickDirection(state->lsX, state->lsY, 0);
        }
    }

#ifdef HAVE_GAMEINPUT
    if (m_GameInput) {
        m_GameInput->notifyOverlayMenuOpened();
    }
#endif

    // And no keys held, including the shortcut's modifiers
    raiseAllKeys();
}

void SdlInputHandler::notifyOverlayMenuClosed()
{
    if (!s_OverlayMenuOpen) {
        return;
    }

    // Buttons still held (like the A that picked an action) are kept from the host until
    // they're released, so the game doesn't get a press it never had
    for (int i = 0; i < MAX_GAMEPADS; i++) {
        GamepadState* state = &m_GamepadState[i];
        if (state->controller != nullptr) {
            state->overlayMenuSuppressedButtons = state->buttons;
            state->overlayMenuStickDirection = 0;
        }
    }

#ifdef HAVE_GAMEINPUT
    if (m_GameInput) {
        m_GameInput->notifyOverlayMenuClosed();
    }
#endif

    s_OverlayMenuOpen = false;
}

bool SdlInputHandler::isOverlayMenuDirectionHeld(int direction)
{
#ifdef HAVE_GAMEINPUT
    if (m_GameInput && m_GameInput->isOverlayMenuDirectionHeld(direction)) {
        return true;
    }
#endif
    for (const GamepadState& state : m_GamepadState) {
        if (state.controller != nullptr && ((state.buttons | state.overlayMenuStickDirection) & direction)) {
            return true;
        }
    }

    const Uint8* keys = SDL_GetKeyboardState(nullptr);
    return (direction == LEFT_FLAG && keys[SDL_SCANCODE_LEFT]) ||
           (direction == RIGHT_FLAG && keys[SDL_SCANCODE_RIGHT]);
}

int SdlInputHandler::getFirstGamepadSlot()
{
    for (int i = 0; i < MAX_GAMEPADS; i++) {
        if (m_GamepadState[i].controller != nullptr || m_GamepadState[i].gameInputDevice != nullptr) {
            return i;
        }
    }
    return -1;
}

void SdlInputHandler::toggleMouseEmulation(int slot)
{
    if (slot < 0) {
        slot = getFirstGamepadSlot();
        if (slot < 0) {
            return;
        }
    }

#ifdef HAVE_GAMEINPUT
    if (m_GamepadState[slot].gameInputDevice != nullptr) {
        if (m_GameInput) {
            m_GameInput->toggleMouseEmulation(slot, false);
        }
        return;
    }
#endif

    GamepadState* state = &m_GamepadState[slot];
    if (state->controller == nullptr) {
        return;
    }

    // Asked for from the menu, so not subject to the gamepad mouse setting like a long press
    // of Start is
    if (state->mouseEmulationTimer != 0) {
        SDL_RemoveTimer(state->mouseEmulationTimer);
        state->mouseEmulationTimer = 0;

        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Mouse emulation deactivated");
        Session::get()->notifyMouseEmulationMode(false);
    }
    else {
        state->mouseEmulationTimer = SDL_AddTimer(MOUSE_EMULATION_POLLING_INTERVAL, SdlInputHandler::mouseEmulationTimerCallback, state);

        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Mouse emulation active");
        Session::get()->notifyMouseEmulationMode(true);
    }
}

void SdlInputHandler::sendGuideButton(int slot)
{
    if (slot < 0) {
        slot = getFirstGamepadSlot();
        if (slot < 0) {
            return;
        }
    }

    GamepadState* state = &m_GamepadState[slot];
    if (state->controller == nullptr && state->gameInputDevice == nullptr) {
        return;
    }

    // Pressed alone, then released a moment later from a timer, which gets the gamepad's
    // number and the mask packed into its parameter
    LiSendMultiControllerEvent(state->index, m_GamepadMask, SPECIAL_FLAG, 0, 0, 0, 0, 0, 0);
    SDL_AddTimer(100, [](Uint32, void* param) -> Uint32 {
        uintptr_t packed = (uintptr_t)param;
        LiSendMultiControllerEvent((short)(packed & 0xFF), (short)(packed >> 8), 0, 0, 0, 0, 0, 0, 0);
        return 0;
    }, (void*)(((uintptr_t)(uint16_t)m_GamepadMask << 8) | (uintptr_t)(uint8_t)state->index));
}

QString SdlInputHandler::getUnmappedGamepads()
{
    QString ret;

    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) failed: %s",
                     SDL_GetError());
    }

    MappingManager mappingManager;
    mappingManager.applyMappings();

    int numJoysticks = SDL_NumJoysticks();
    for (int i = 0; i < numJoysticks; i++) {
        if (!SDL_IsGameController(i)) {
            char guidStr[33];
            SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i),
                                      guidStr, sizeof(guidStr));
            const char* name = SDL_JoystickNameForIndex(i);
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Unmapped joystick: %s %s",
                        name ? name : "<UNKNOWN>",
                        guidStr);
            SDL_Joystick* joy = SDL_JoystickOpen(i);
            if (joy != nullptr) {
                int numButtons = SDL_JoystickNumButtons(joy);
                int numHats = SDL_JoystickNumHats(joy);
                int numAxes = SDL_JoystickNumAxes(joy);

                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                            "Number of axes: %d | Number of buttons: %d | Number of hats: %d",
                            numAxes, numButtons, numHats);

                if ((numAxes >= 4 && numAxes <= 8) && numButtons >= 8 && numHats <= 1) {
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                                "Joystick likely to be an unmapped game controller");
                    if (!ret.isEmpty()) {
                        ret += ", ";
                    }

                    ret += name;
                }

                SDL_JoystickClose(joy);
            }
            else {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                            "Unable to open joystick for query: %s",
                            SDL_GetError());
            }
        }
    }

    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);

    // Flush stale events so they aren't processed by the main session event loop
    SDL_FlushEvents(SDL_JOYDEVICEADDED, SDL_JOYDEVICEREMOVED);
    SDL_FlushEvents(SDL_CONTROLLERDEVICEADDED, SDL_CONTROLLERDEVICEREMAPPED);

    return ret;
}

int SdlInputHandler::getAttachedGamepadMask()
{
    int count;
    int mask;

    if (!m_MultiController) {
        // Player 1 is always present in non-MC mode
        return 0x1;
    }

    count = mask = 0;
    int numJoysticks = SDL_NumJoysticks();
    for (int i = 0; i < numJoysticks; i++) {
        if (SDL_IsGameController(i)) {
            char guidStr[33];
            SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i),
                                      guidStr, sizeof(guidStr));

            if (!m_IgnoreDeviceGuids.contains(guidStr, Qt::CaseInsensitive) &&
                    (!SplitScreen::isChild() ||
                     SplitScreen::isGamepadAllowed(SplitScreen::gamepadIdForSdlDevice(i))))
            {
                mask |= (1 << count++);
            }
        }
    }

    return mask;
}

QList<int> SdlInputHandler::waitingOverlayMenuTriggers()
{
    QStringList deviceKeys;
#ifdef HAVE_GAMEINPUT
    if (m_GameInput != nullptr) {
        deviceKeys = m_GameInput->waitingSettingsKeys();
    }
#endif

    int numJoysticks = SDL_NumJoysticks();
    for (int i = 0; i < numJoysticks; i++) {
        if (!SDL_IsGameController(i)) {
            continue;
        }
#ifdef HAVE_GAMEINPUT
        if (m_GameInput != nullptr && GameInputGamepads::claimsSdlDevice(i)) {
            continue;
        }
#endif
        char guidStr[33];
        SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i), guidStr, sizeof(guidStr));
        if (m_IgnoreDeviceGuids.contains(guidStr, Qt::CaseInsensitive) ||
                (SplitScreen::isChild() && !SplitScreen::isGamepadAllowed(SplitScreen::gamepadIdForSdlDevice(i)))) {
            continue;
        }

        // This opens the gamepad, so only once
        SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        if (!m_WaitingDeviceKeys.contains(id)) {
            m_WaitingDeviceKeys[id] = GamepadSettings::deviceKeyForIndex(i);
        }
        deviceKeys.append(m_WaitingDeviceKeys[id]);
    }

    QList<int> triggers;
    for (const QString& key : std::as_const(deviceKeys)) {
        int trigger = GamepadSettings::loadOverlayMenuTrigger(key);
        triggers.append(trigger >= 0 ? trigger : m_OverlayMenuTrigger);
    }
    return triggers;
}

void SdlInputHandler::syncSplitScreenGamepads()
{
    // SDL gamepads that went to the other side
    for (int i = 0; i < MAX_GAMEPADS; i++) {
        GamepadState* state = &m_GamepadState[i];
        if (state->controller == nullptr) {
            continue;
        }

        QString id = SplitScreen::gamepadIdForJoystick(SDL_GameControllerGetJoystick(state->controller));
        if (!SplitScreen::isGamepadAllowed(id)) {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Gamepad %d (%s) went to the other side",
                        state->index, qPrintable(id));
            SDL_ControllerDeviceEvent event = {};
            event.type = SDL_CONTROLLERDEVICEREMOVED;
            event.which = state->jsId;
            handleControllerDeviceEvent(&event);
        }
    }

    // And ones that came to us, as if they'd just arrived
    int numJoysticks = SDL_NumJoysticks();
    for (int i = 0; i < numJoysticks; i++) {
        if (!SDL_IsGameController(i)) {
            continue;
        }

        SDL_JoystickID instanceId = SDL_JoystickGetDeviceInstanceID(i);
        bool open = false;
        for (int j = 0; j < MAX_GAMEPADS; j++) {
            if (m_GamepadState[j].controller != nullptr && m_GamepadState[j].jsId == instanceId) {
                open = true;
                break;
            }
        }
        if (!open && SplitScreen::isGamepadAllowed(SplitScreen::gamepadIdForSdlDevice(i))) {
            SDL_ControllerDeviceEvent event = {};
            event.type = SDL_CONTROLLERDEVICEADDED;
            event.which = i;
            handleControllerDeviceEvent(&event);
        }
    }

#ifdef HAVE_GAMEINPUT
    if (m_GameInput) {
        m_GameInput->syncSplitScreenGamepads();
    }
#endif
}
