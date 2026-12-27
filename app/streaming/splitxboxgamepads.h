#pragma once

#include <QString>
#include <QVector>

#include "SDL_compat.h"

#include <memory>

// The Xbox controllers for a split screen's own windows (the gamepad chooser and an ended
// side's Resume), read through GameInput as the streams read them. SDL can't be relied on for
// these: finding their IDs takes its raw input driver, and Windows drops a gamepad from raw
// input until it reconnects once a program uses raw input while the gamepad is hidden from it
// (HidHide). Other gamepads stay with SDL.
//
// The settings page lists them through this too, since SDL can't tell apart two with the same
// hardware ID, as clones of an Xbox controller often have.
//
// Their input comes as SDL game controller events, with instance IDs SDL doesn't use, so the
// windows handle both kinds alike. Main thread only. Without GameInput there are none.
class SplitXboxGamepads
{
public:
    struct Gamepad {
        SDL_JoystickID instanceId;
        QString id;                 // its SplitScreen ID
        QString name;               // what to show for it
        QString settingsKey;        // its GamepadSettings key
        QString modelName;
    };

    SplitXboxGamepads();
    ~SplitXboxGamepads();

    // Whether the GameInput runtime is installed, in a version we can use. Looks at its files
    // rather than loading it, so installing it shows without a restart.
    static bool isInstalled();

    // Whether an SDL device (by device index) is one of these, to be left to us
    bool claimsSdlDevice(int deviceIndex) const;

    // Catches up with GameInput: returns the gamepads that arrived since the last call, and
    // adds the button, left stick and removal events since then to events
    QVector<Gamepad> poll(QVector<SDL_Event>& events);

    // Gives GameInput time to report the gamepads that are already connected, which it does
    // from its own thread (poll() still returns them)
    void waitForConnected();

    // The ones connected as of the last poll()
    QVector<Gamepad> gamepads() const;

    // The SplitScreen ID of a gamepad, or empty if it's not one of ours
    QString gamepadId(SDL_JoystickID instanceId) const;

    void rumble(SDL_JoystickID instanceId, Uint16 lowFrequency, Uint16 highFrequency, int durationMs);

private:
    struct Private;
    std::unique_ptr<Private> d;
};
