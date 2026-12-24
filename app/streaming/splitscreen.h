#pragma once

#include <QRect>
#include <QString>
#include <QStringList>

struct _SDL_Joystick;
struct SDL_Window;

// Posted when a split screen's gamepads change, for the session to call
// SdlInputHandler::syncSplitScreenGamepads()
#define SDL_CODE_SPLIT_SCREEN_GAMEPADS 150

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

    // Set from the command line before the stream starts
    void setChild(const QRect& windowRect, int side, const QString& pipeName, const QStringList& gamepads);

    // Whether we're streaming one side of a split screen
    bool isChild();

    // Where our window goes, in SDL's display coordinates
    QRect windowRect();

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
