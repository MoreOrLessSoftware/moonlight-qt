#pragma once

#include "settings/streamingpreferences.h"
#include "backend/computermanager.h"

#include <QMap>

#include "SDL_compat.h"

#include <atomic>
#include <memory>

// SDL user events for the overlay menu, from timer and GameInput threads to the main loop
#define SDL_CODE_OVERLAY_MENU_TRIGGER 130   // data1: gamepad slot that held the trigger
#define SDL_CODE_OVERLAY_MENU_INPUT   131   // data1: gamepad slot, data2: menu buttons pressed
#define SDL_CODE_OVERLAY_MENU_GUIDE_TAP_END 132   // data1: gamepad slot whose Guide tap ends

// From the battery poll timer to the main loop: check the gamepads' battery state
#define SDL_CODE_GAMECONTROLLER_POLL_BATTERY 133

// A local or multi-phase custom command key sequence phase finished (data1: phase state)
#define SDL_CODE_KEY_SEQUENCE_PHASE_DONE 134

#ifdef HAVE_GAMEINPUT
class GameInputGamepads;
#endif

#include "gyrofilter.h"

// GYRO_DEBUG=1: what was sent to the host over the last second (see debugMotion() in gamepad.cpp)
struct MotionDebugState {
    uint32_t start;
    int gyroSent, accelSent, gyroSamples;
    float gyroMax, gyroSum[3];
    float accelMin[3], accelMax[3];
};

struct GamepadState {
    SDL_GameController* controller;
    SDL_JoystickID jsId;
    short index;

    // Non-null when this slot is driven by GameInput instead of SDL (IGameInputDevice*)
    void* gameInputDevice;

#if !SDL_VERSION_ATLEAST(2, 0, 9)
    SDL_Haptic* haptic;
    int hapticMethod;
    int hapticEffectId;
#endif

    SDL_TimerID mouseEmulationTimer;
    uint32_t lastStartDownTime;

    // A/B and X/Y swapped (the gamepad's own setting, or the command line's for all of them)
    bool swapFaceButtons;

    bool clickpadButtonEmulationEnabled;
    bool emulatedClickpadButtonDown;

#if SDL_VERSION_ATLEAST(2, 0, 14)
    uint8_t gyroReportPeriodMs;
    float lastGyroEventData[SDL_arraysize(SDL_ControllerSensorEvent::data)];
    uint32_t lastGyroEventTime;

    uint8_t accelReportPeriodMs;
    float lastAccelEventData[SDL_arraysize(SDL_ControllerSensorEvent::data)];
    uint32_t lastAccelEventTime;

    GyroFilter gyroFilter;       // set up from the gamepad's settings when it arrives
    MotionDebugState motionDebug;
#endif

    int buttons;
    short lsX, lsY;
    short rsX, rsY;
    unsigned char lt, rt;

    // The overlay menu: the timer for holding its trigger, buttons held as it closed (kept from
    // the host until they're released), and which way the left stick last moved the selection
    SDL_TimerID overlayMenuTimer;
    int overlayMenuTriggerButtons;      // held alone to open it, or 0 for none
    int overlayMenuSuppressedButtons;
    int overlayMenuStickDirection;

    // With Guide as the trigger, a press of it alone is kept from the host until the hold
    // either opens the menu or ends early (then the host gets a short tap of it), so the host
    // doesn't see Guide for a hold that opens the menu
    bool overlayMenuGuideWasHeld;
    bool overlayMenuGuideWithheld;
    bool overlayMenuGuideTap;

    // The last battery state sent to the host, so a poll only sends changes
    bool batteryStateSent;
    uint8_t lastBatteryState;
    uint8_t lastBatteryPercentage;
};

// DualSenseOutputReport valid flags for the LEDs
#define DS_VALID_FLAG1_MIC_MUTE_LED 0x01
#define DS_VALID_FLAG1_PLAYER_LEDS 0x10


struct DualSenseOutputReport{
    uint8_t validFlag0;
    uint8_t validFlag1;

    /* For DualShock 4 compatibility mode. */
    uint8_t motorRight;
    uint8_t motorLeft;

    /* Audio controls */
    uint8_t reserved[4];
    uint8_t muteButtonLed;

    uint8_t powerSaveControl;
    uint8_t rightTriggerEffectType;
    uint8_t rightTriggerEffect[DS_EFFECT_PAYLOAD_SIZE];
    uint8_t leftTriggerEffectType;
    uint8_t leftTriggerEffect[DS_EFFECT_PAYLOAD_SIZE];
    uint8_t reserved2[6];

    /* LEDs and lightbar */
    uint8_t validFlag2;
    uint8_t reserved3[2];
    uint8_t lightbarSetup;
    uint8_t ledBrightness;
    uint8_t playerLeds;
    uint8_t lightbarRed;
    uint8_t lightbarGreen;
    uint8_t lightbarBlue;
};

// activeGamepadMask is a short, so we're bounded by the number of mask bits
#define MAX_GAMEPADS 16

#define MAX_FINGERS 2

#define GAMEPAD_HAPTIC_METHOD_NONE 0
#define GAMEPAD_HAPTIC_METHOD_LEFTRIGHT 1
#define GAMEPAD_HAPTIC_METHOD_SIMPLERUMBLE 2

#define GAMEPAD_HAPTIC_SIMPLE_HIFREQ_MOTOR_WEIGHT 0.33
#define GAMEPAD_HAPTIC_SIMPLE_LOWFREQ_MOTOR_WEIGHT 0.8

class SdlInputHandler
{
public:
    // The menu button for the left stick's position: a D-pad flag once it's pushed far enough
    // one way, then the same until it's back near the middle (so a push moves the selection once)
    static
    int getOverlayMenuStickDirection(short x, short y, int previous);

    explicit SdlInputHandler(StreamingPreferences& prefs, int streamWidth, int streamHeight);

    ~SdlInputHandler();

    void setWindow(SDL_Window* window);

    void handleKeyEvent(SDL_KeyboardEvent* event);

    void handleMouseButtonEvent(SDL_MouseButtonEvent* event);

    void handleMouseMotionEvent(SDL_MouseMotionEvent* event);

    void handleMouseWheelEvent(SDL_MouseWheelEvent* event);

    void handleControllerAxisEvent(SDL_ControllerAxisEvent* event);

    void handleControllerButtonEvent(SDL_ControllerButtonEvent* event);

    void handleControllerDeviceEvent(SDL_ControllerDeviceEvent* event);

#if SDL_VERSION_ATLEAST(2, 0, 14)
    void handleControllerSensorEvent(SDL_ControllerSensorEvent* event);

    void handleControllerTouchpadEvent(SDL_ControllerTouchpadEvent* event);
#endif

#if SDL_VERSION_ATLEAST(2, 24, 0)
    void handleJoystickBatteryEvent(SDL_JoyBatteryEvent* event);
#endif

    void handleJoystickArrivalEvent(SDL_JoyDeviceEvent* event);

    void sendText(QString& string);

    void rumble(uint16_t controllerNumber, uint16_t lowFreqMotor, uint16_t highFreqMotor);

    void rumbleTriggers(uint16_t controllerNumber, uint16_t leftTrigger, uint16_t rightTrigger);

    void setMotionEventState(uint16_t controllerNumber, uint8_t motionType, uint16_t reportRateHz);

    void setControllerLED(uint16_t controllerNumber, uint8_t r, uint8_t g, uint8_t b);

    void setAdaptiveTriggers(uint16_t controllerNumber, DualSenseOutputReport *report);

    // ds5Leds: the exact DualSense pattern with LI_DS5_PLAYER_LEDS_VALID, or 0
    void setControllerPlayerLEDs(uint16_t controllerNumber, uint8_t solidMask, uint8_t flashingMask, uint8_t ds5Leds);

    void setControllerMicLED(uint16_t controllerNumber, uint8_t state);

    // Handles input-related SDL user events (GameInput device arrival/removal and actions).
    // Returns false if the event code is not an input event.
    bool handleUserEvent(const SDL_UserEvent& event);

    void handleTouchFingerEvent(SDL_TouchFingerEvent* event);

    int getAttachedGamepadMask();

    // What opens the overlay menu (StreamingPreferences::OverlayMenuTrigger) on each gamepad
    // the stream will use, for the tip while it's connecting. Main thread, before the
    // stream's event loop runs.
    QList<int> waitingOverlayMenuTriggers();

    // A split screen's gamepads changed (see SplitScreen)
    void syncSplitScreenGamepads();

    void raiseAllKeys();

    void notifyMouseLeave();

    void notifyFocusLost();

    void notifyFocusGained();

    bool isCaptureActive();

    bool isSystemKeyCaptureActive();

    void setCaptureActive(bool active);

    bool isMouseInVideoRegion(int mouseX, int mouseY, int windowWidth = -1, int windowHeight = -1);

    void updateKeyboardGrabState();

    void updatePointerRegionLock();

    // The overlay menu (Session::openOverlayMenu()). While it's open, gamepad and keyboard input
    // goes to it rather than the host.
    void notifyOverlayMenuOpened();
    void notifyOverlayMenuClosed();

    // Whether a direction (like LEFT_FLAG) is held on any gamepad or the keyboard, for
    // repeating it while the menu is open
    bool isOverlayMenuDirectionHeld(int direction);
    // A gamepad slot, or -1 for the first gamepad there is
    void toggleMouseEmulation(int slot);
    void sendGuideButton(int slot);
    int getFirstGamepadSlot();

    enum KeySequenceTarget {
        KeySequenceHostOnly,
        KeySequenceClientOnly,
        KeySequenceClientThenHost,
        KeySequenceHostThenClient,
    };

    // Presses chords of keys (Windows virtual key codes) on the host and/or locally on the
    // client one after another, each pressed in order and released in reverse, then posts an
    // SDL user event with the given code and data once they're all released. Main thread.
    void sendKeySequence(const QVector<QVector<int>>& steps, KeySequenceTarget target,
                         int targetDelayMs, Sint32 doneCode, void* doneData1, void* doneData2);

    static
    QString getUnmappedGamepads();

private:
#ifdef HAVE_GAMEINPUT
    // Shares the gamepad slots, mask and gamepad helpers below
    friend class GameInputGamepads;
#endif

    enum KeyCombo {
        KeyComboQuit,
        KeyComboUngrabInput,
        KeyComboToggleFullScreen,
        KeyComboToggleStatsOverlay,
        KeyComboToggleMouseMode,
        KeyComboToggleCursorHide,
        KeyComboToggleMinimize,
        KeyComboPasteText,
        KeyComboTogglePointerRegionLock,
        KeyComboQuitAndExit,
        KeyComboToggleKeyboardGrab,
        KeyComboDisconnectOnly,
        KeyComboOverlayMenu,
        KeyComboMax
    };

    GamepadState*
    findStateForGamepad(SDL_JoystickID id);

    void sendGamepadState(GamepadState* state);

    // The buttons the host sees held on a gamepad: less those held as the overlay menu closed
    // and a withheld Guide, plus Guide during a tap of it
    static
    int getHostButtons(const GamepadState* state);

    // Main thread: a Guide tap's time is up, so the host gets its release
    void endOverlayMenuGuideTap(GamepadState* state);

    void sendGamepadBatteryState(GamepadState* state, SDL_JoystickPowerLevel level);

    // The exact battery state from SDL3 (under sdl2-compat); false when it isn't available
    static
    bool getPreciseBatteryState(const GamepadState* state, uint8_t* batteryState, uint8_t* batteryPercentage);

    // Sends a battery state unless it's unknown or the host already has it
    void sendBatteryEvent(GamepadState* state, uint8_t batteryState, uint8_t batteryPercentage);

    // Main thread: send battery changes that SDL2's coarse battery events miss
    void pollGamepadBatteryStates();

    static
    Uint32 batteryPollTimerCallback(Uint32 interval, void* param);

    void handleAbsoluteFingerEvent(SDL_TouchFingerEvent* event);

    void emulateAbsoluteFingerEvent(SDL_TouchFingerEvent* event);

    void disableTouchFeedback();

    void handleRelativeFingerEvent(SDL_TouchFingerEvent* event);

    void performSpecialKeyCombo(KeyCombo combo);

    void startKeySequencePhase(const QVector<QVector<int>>& steps, bool local, const SDL_Event& done);
    void handleKeySequencePhaseDone(void* data);

    // Starts or stops the timer for holding the overlay menu's trigger, for a change to the
    // gamepad's buttons. Main thread, or the GameInput thread for its gamepads.
    void updateOverlayMenuTrigger(GamepadState* state);

    // The buttons that open the overlay menu on the gamepad with this device key
    int overlayMenuTriggerButtonsFor(const QString& deviceKey) const;


    static
    Uint32 overlayMenuTriggerCallback(Uint32 interval, void* param);

    static
    Uint32 overlayMenuGuideTapCallback(Uint32 interval, void* param);

    static
    Uint32 longPressTimerCallback(Uint32 interval, void* param);

    static
    Uint32 mouseEmulationTimerCallback(Uint32 interval, void* param);

    static
    Uint32 releaseLeftButtonTimerCallback(Uint32 interval, void* param);

    static
    Uint32 releaseRightButtonTimerCallback(Uint32 interval, void* param);

    static
    Uint32 dragTimerCallback(Uint32 interval, void* param);

    SDL_Window* m_Window;
    bool m_MultiController;
    bool m_GamepadMouse;
    bool m_SwapMouseButtons;
    bool m_ReverseScrollDirection;
    int m_SwapFaceButtonsOverride;     // StreamingPreferences::swapFaceButtonsOverride

    bool m_NeedsManualCaptureOnLeave;
    bool m_MouseWasInVideoRegion;
    bool m_PendingMouseButtonsAllUpOnVideoRegionLeave;
    bool m_PointerRegionLockActive;
    bool m_PointerRegionLockToggledByUser;

    int m_GamepadMask;
    GamepadState m_GamepadState[MAX_GAMEPADS];
    QSet<uint32_t> m_KeysDown;
    bool m_FakeMouseCaptureActive;
    bool m_KeyboardCaptureActive;
    int m_LocalKeySequenceCount;
    QString m_OldIgnoreDevices;
    QString m_OldIgnoreDevicesExcept;
    QStringList m_IgnoreDeviceGuids;
    StreamingPreferences::CaptureSysKeysMode m_CaptureSystemKeysMode;
    int m_MouseCursorCapturedVisibilityState;

    struct {
        KeyCombo keyCombo;
        SDL_Keycode keyCode;
        SDL_Scancode scanCode;
        bool enabled;
    } m_SpecialKeyCombos[KeyComboMax];

    SDL_TouchFingerEvent m_LastTouchDownEvent;
    SDL_TouchFingerEvent m_LastTouchUpEvent;
    SDL_TimerID m_LongPressTimer;
    int m_StreamWidth;
    int m_StreamHeight;
    bool m_AbsoluteMouseMode;
    bool m_AbsoluteTouchMode;
    bool m_DisabledTouchFeedback;

    SDL_TouchFingerEvent m_TouchDownEvent[MAX_FINGERS];
    SDL_TimerID m_LeftButtonReleaseTimer;
    SDL_TimerID m_RightButtonReleaseTimer;
    SDL_TimerID m_DragTimer;
    SDL_TimerID m_BatteryPollTimer;
    char m_DragButton;
    int m_NumFingersDown;

    // Whether the overlay menu is open, read from the timer and GameInput threads too
    static std::atomic<bool> s_OverlayMenuOpen;
    // The gamepad buttons held alone to open the overlay menu, for gamepads without their own,
    // and for how long
    int m_OverlayMenuTriggerButtons;
    int m_OverlayMenuTrigger;           // the setting for all gamepads
    QMap<SDL_JoystickID, QString> m_WaitingDeviceKeys; // for waitingOverlayMenuTriggers()
    Uint32 m_OverlayMenuHoldMs;

    static const int k_ButtonMap[];

#ifdef HAVE_GAMEINPUT
    // Xbox controllers via GameInput (Windows), when enabled and available
    std::unique_ptr<GameInputGamepads> m_GameInput;
#endif
};
