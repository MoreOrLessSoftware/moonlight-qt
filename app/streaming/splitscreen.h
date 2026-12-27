#pragma once

#include <QRect>
#include <QString>
#include <QStringList>

struct _SDL_Joystick;
struct SDL_Window;

// Posted when a split screen's gamepads change, for the session to call
// SdlInputHandler::syncSplitScreenGamepads()
#define SDL_CODE_SPLIT_SCREEN_GAMEPADS 150

// Posted when the coordinator moves the split, for the session to move its window to
// SplitScreen::windowRect()
#define SDL_CODE_SPLIT_SCREEN_RECT 151

// Split-screen streaming: a coordinator ("split") starts one stream process per host, each
// streaming in its own part of the display with the gamepads it was given. This is the
// state a stream process has as one of those children. It's process-wide since a process
// streams one session.
namespace SplitScreen
{
    // Before SDL's joystick support starts, in the coordinator and the streams: Xbox pads
    // come through RawInput then, whose device paths lead to their container IDs (XInput
    // only gives a slot number)
    void prepareSdlJoysticks();

    // Tells the taskbar to stay out of the way of a window that covers only part of the
    // display, as it does for a full-screen one
    void markFullScreen(SDL_Window* window);
#ifdef Q_OS_WIN32
    // The same for any window (an HWND), or back again
    void markWindowFullScreen(void* window, bool fullScreen = true);

    // Gives a visible window (an HWND) a taskbar button, or takes it away
    void showTaskbarButton(void* window, bool show);
#endif

    // Set from the command line before the stream starts
    void setChild(const QRect& windowRect, int side, const QString& pipeName, const QStringList& gamepads);

    // Whether we're streaming one side of a split screen
    bool isChild();

    // Where our window goes, in SDL's display coordinates. The coordinator changes it when
    // the split moves; the stream keeps its resolution and is scaled to fit.
    QRect windowRect();
    void setWindowRect(const QRect& rect);

    // Our share of the display (along the split), in percent
    int share();
    void setShare(int percent);

    // The audio device we play on (one of AudioOutput::devices(), or empty for the default one),
    // the speakers of it (one of AudioOutput::names()), and our volume in percent.
    // Set from the command line before the stream starts, and the volume by the stream menu too.
    QString audioDevice();
    QString audioOutput();
    void setAudioOutput(const QString& device, const QString& output);
    int volume();
    void setVolume(int percent);

    // Tells the coordinator our new volume, for when it starts our side again
    void setVolumeChangeHandler(void (*handler)(int percent));
    void changeVolume(int percent);

    // The same for the local game on the other side, or -1 without one: the coordinator tells
    // us its volume, and takes changes to it
    int gameVolume();
    void setGameVolume(int percent);
    void setGameVolumeChangeHandler(void (*handler)(int percent));
    void changeGameVolume(int percent);

    // 0 for the left (or top) side, 1 for the right (or bottom)
    int side();

    // The coordinator's local socket, or empty
    QString pipeName();

    // Whether the gamepad with this ID is ours. Always true when we're not a child.
    // Safe to call from any thread (GameInput calls back on its own).
    bool isGamepadAllowed(const QString& id);

    // Replaces our gamepads. The input handler picks the change up through
    // SdlInputHandler::syncSplitScreenGamepads().
    void setGamepads(const QStringList& gamepads);
    QStringList gamepads();

    // Asks the coordinator to show its gamepad chooser again (for the stream menu)
    void setChooserRequestHandler(void (*handler)());
    bool canRequestChooser();
    void requestChooser();

    // Has the coordinator end the other side's stream too, as the keyboard's disconnect
    // shortcuts do (the stream menu and gamepads only end their own). leaveAppRunning
    // overrides the setting to quit the app on the host. Does nothing without a split.
    void setDisconnectBothHandler(void (*handler)(bool leaveAppRunning));
    void disconnectOtherSide(bool leaveAppRunning);

    // Asks the coordinator to move the split, giving us this share of the display in
    // percent (for the stream menu)
    void setSplitRequestHandler(void (*handler)(int percent));
    bool canRequestSplit();
    void requestSplit(int percent);

    // A gamepad's ID, the same in every process and in SDL and GameInput: the device's
    // container ID on Windows, or its path where there's none
    QString gamepadIdForSdlDevice(int deviceIndex);
    QString gamepadIdForJoystick(_SDL_Joystick* joystick);
    QString gamepadIdForPath(const char* path);
#ifdef Q_OS_WIN32
    QString gamepadIdForContainer(const void* containerGuid);
#endif

    // The command line's list of IDs (separated with ';')
    QStringList parseGamepadList(const QString& list);
    QString formatGamepadList(const QStringList& gamepads);
}
