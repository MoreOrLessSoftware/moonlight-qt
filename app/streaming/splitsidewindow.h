#pragma once

#include <QImage>
#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QVector>

#include "SDL_compat.h"

class SplitXboxGamepads;

// A split screen side's backdrop: a black window just behind its stream's window, so the
// half shows it rather than the desktop when the stream ends. Then it says so, with a Resume
// button for the side's own gamepads (A or Start), the keyboard and the mouse. Drawn with
// GDI like LaunchWindow. Windows only.
//
// It doesn't pump SDL's events: its owner passes them to handleEvent().
class SplitSideWindow : public QObject
{
    Q_OBJECT

public:
    SplitSideWindow(const QRect& bounds, const QString& label, SplitXboxGamepads* xboxGamepads,
                    QObject* parent = nullptr);
    ~SplitSideWindow();

    // Puts the (blank) window just behind the stream process's window
    bool placeBehind(qint64 streamPid);

    // The stream ended: shows Resume, answering to these gamepads
    void showEnded(const QStringList& gamepads);

    // Blank again, letting go of the gamepads (for a stream to open)
    void showBlank();

    // Moves the window to a new part of the display, as when the split moves
    void setBounds(const QRect& bounds);

    bool isAsking() const;

    // An SDL gamepad arrived: opened if it's one of ours
    void addGamepad(int deviceIndex);

    // An SDL event. Returns whether it was ours.
    bool handleEvent(const SDL_Event& event);

signals:
    void resumeRequested();

private:
    void openGamepads();
    void closeGamepads();
    bool isOurGamepad(SDL_JoystickID instanceId) const;
    bool isOurWindow(Uint32 windowId) const;
    void activate();
    void render();

    QRect m_Bounds;
    QString m_Label;
    SDL_Window* m_Window;
    bool m_Asking;
    QStringList m_GamepadIds;
    SplitXboxGamepads* m_XboxGamepads;
    QVector<SDL_GameController*> m_Gamepads;
    QRect m_ButtonRect;
    QImage m_Image;
};
