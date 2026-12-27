#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QMap>
#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QVector>

#include "SDL_compat.h"
#include "splitxboxgamepads.h"

// The split screen's full-screen gamepad chooser: each connected gamepad is a card, which
// its player moves to the host on their side of the split (left or right, or top or bottom)
// and confirms with Start or A (B takes it back). A card keeps its place along the split, so
// cards don't move about when another one changes side. Once every gamepad has a side and
// is confirmed, accepted() starts both streams together. X, Enter or the Start button starts
// them whatever the gamepads say; Back, Escape or the Quit button cancels. Drawn with GDI like LaunchWindow.
// Windows only.
//
// It doesn't pump SDL's events: its owner passes them to handleEvent().
class GamepadSelector : public QObject
{
    Q_OBJECT

public:
    // labels: what each side streams, such as "NR200: Desktop"
    GamepadSelector(const QRect& bounds, bool horizontal, const QString& label0, const QString& label1,
                    SplitXboxGamepads* xboxGamepads, QObject* parent = nullptr);
    ~GamepadSelector();

    // Where each gamepad started out last time (by SplitScreen ID: 0, 1, or -1 for neither)
    void setSides(const QMap<QString, int>& sides);

    // Creates the window (over everything, onTop) and opens the gamepads. SDL's game
    // controller support must be initialized.
    bool show(bool onTop);

    // Lets go of the gamepads (for the streams to open), keeping the window up
    void closeGamepads();

    // Takes the window down
    void hide();

    bool isActive() const;

    // An Xbox controller arrived (SDL's gamepads arrive as events)
    void addXboxGamepad(const SplitXboxGamepads::Gamepad& gamepad);

    // An SDL event. Returns whether it was ours.
    bool handleEvent(const SDL_Event& event);

    // Draws again if anything changed (call regularly)
    void tick();

    QStringList gamepadsForSide(int side) const;
    QMap<QString, int> sides() const;

signals:
    void accepted();
    void canceled();

private:
    struct Card {
        SDL_GameController* controller;     // null for an Xbox controller, which isn't SDL's
        SDL_JoystickID instanceId;
        QString id;
        QString name;
        int side;                   // -1 for the middle
        bool ready;                 // confirmed its side
        qint64 flashUntil;          // ms on m_Clock
        int stickDirection;         // the stick's last push along the split (-1, 0, 1)
    };

    void addGamepad(int deviceIndex);
    void addCard(SDL_GameController* controller, SDL_JoystickID instanceId, const QString& id, const QString& name);
    bool hasCard(const QString& id) const;
    void removeGamepad(SDL_JoystickID instanceId);
    Card* findCard(SDL_JoystickID instanceId);
    void move(Card& card, int direction);
    void setReady(Card& card, bool ready);
    void flash(Card& card);
    void checkAllReady();

    void render();
    void blit();

    QRect m_Bounds;
    bool m_Horizontal;
    QString m_Labels[2];
    QMap<QString, int> m_SavedSides;
    SplitXboxGamepads* m_XboxGamepads;

    SDL_Window* m_Window;
    QVector<Card> m_Cards;
    bool m_GamepadsOpen;
    QImage m_Image;
    QRect m_QuitRect;               // the Quit button, in the image's pixels
    bool m_QuitHovered;
    QRect m_StartRect;              // the Start button, in the image's pixels
    bool m_StartHovered;
    bool m_NeedsRender;
    QElapsedTimer m_Clock;
};
