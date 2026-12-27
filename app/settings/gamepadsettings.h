#pragma once

#include "SDL_compat.h"
#include "streaming/input/gyrofilter.h"

#include <QString>
#include <QStringList>

// Settings kept for each gamepad, stored under gamepads/<device key>/, with a group per kind of
// setting where there are several (gyro/). A gamepad that has never been set up gets the defaults.
namespace GamepadSettings
{
    // The gamepad's model name: SDL's, except (on Windows) for a pad SDL only knows as an Xbox
    // controller or an XInput one, which goes by the name Windows has for the device (a
    // Bluetooth device's name or a USB device's product string) where it can be found
    QString modelName(SDL_GameController* gamepad);

    // Identifies one physical gamepad: its serial (the Bluetooth address for a Bluetooth
    // controller) when SDL has one, otherwise its VID/PID and model name. Clones often copy a real
    // controller's VID/PID, so the serial keeps them apart from the real thing.
    QString deviceKey(SDL_GameController* gamepad);

    // The same for a gamepad SDL hasn't opened (by device index), opening it briefly if need be
    QString deviceKeyForIndex(int deviceIndex);

    // The same for a gamepad without a serial, by its VID/PID and model name, for one that
    // isn't read through SDL
    QString deviceKeyForModel(uint16_t vendor, uint16_t product, const QString& modelName);

    // The name Windows has for the device with this container ID ("{...}"), or empty if it
    // says nothing about the model. modelName() uses it for Xbox controllers.
    QString modelNameForContainer(const QString& containerId);

    // The name to show for a gamepad: the one it was given, or else SDL's name for it followed by
    // the end of its serial (for a Bluetooth controller, the last two bytes of its address), so
    // two of the same model can be told apart
    QString displayName(const QString& deviceKey, const QString& sdlName);
    QString defaultName(const QString& deviceKey, const QString& sdlName);

    // An empty name goes back to the default
    void saveCustomName(const QString& deviceKey, const QString& sdlName, const QString& name);

    // Forgets everything saved for the gamepad, including its name
    void remove(const QString& deviceKey);

    // Every gamepad with something saved, connected or not. These are keys as stored (see
    // storedKey()), which work as keys for everything here.
    QStringList savedDeviceKeys();

    // A device key as it's stored: any '/' or '\' becomes '_', since those would split it into
    // more settings groups
    QString storedKey(const QString& deviceKey);

    // The name to show for a saved gamepad, without it connected
    QString savedDisplayName(const QString& deviceKey);

    // Swap A/B and X/Y (a Nintendo-style layout). Until it's set for a gamepad, it follows what
    // was once a setting for all gamepads, so turning that on carries over.
    bool loadSwapFaceButtons(const QString& deviceKey);
    void saveSwapFaceButtons(const QString& deviceKey, const QString& name, bool swap);

    // The buttons that open the in-stream menu on this gamepad (a
    // StreamingPreferences::OverlayMenuTrigger), or -1 for the ones set for all gamepads
    int loadOverlayMenuTrigger(const QString& deviceKey);
    void saveOverlayMenuTrigger(const QString& deviceKey, const QString& name, int trigger);

    // Whether any saved gamepad has its own
    bool hasOverlayMenuTriggers();

    GyroFilterSettings loadGyro(const QString& deviceKey);

    // The name is stored with the settings so they can be recognized without the gamepad
    void saveGyro(const QString& deviceKey, const QString& name, const GyroFilterSettings& settings);
}
