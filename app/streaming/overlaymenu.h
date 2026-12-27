#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

#include "SDL_compat.h"
#include "video/overlaymanager.h"

class QPainter;
class QRectF;

// The in-stream menu, ported from the Android client's OverlayMenuView: a column of buttons
// going up from the bottom left corner, and a row of custom commands and Close running right
// along the bottom.
//
// It's drawn as an image overlay (Overlay::OverlayMenu), only on renderers that support one.
// It takes no input of its own: the input handler moves the selection and runs the selected
// action. Main thread only.
class OverlayMenu
{
public:
    enum Action {
        ActionNone,
        ActionGuide,
        ActionMouseEmulation,
        ActionStats,
        ActionJitterTolerance,
        ActionLateFrames,
        ActionQuit,
        ActionDisconnect,
        ActionClose,
        // Back from another page to the main buttons
        ActionBack,
        // Opens the page with Quit Session and Disconnect (the button is Quit Session when
        // quitting is the default, see setQuitIsDefault())
        ActionDisconnectPage,
        // The split screen's divider: options for this side's share of the display
        ActionScreenSplit,
        // This side of a split screen's volume: opens a page with a slider
        ActionVolume,
        // The same for the local game on the other side
        ActionGameVolume,
        // The slider on its page
        ActionSlider,
        // Custom command n is ActionCustomBase + n
        ActionCustomBase = 100,
        // Option n of the options showing is ActionOptionBase + n
        ActionOptionBase = 200,
        // The host's command n is ActionHostCommandBase + n, the button of the host's group n
        // is ActionHostGroupBase + n, and command n of the group showing is
        // ActionGroupCommandBase + n
        ActionHostCommandBase = 1000,
        ActionHostGroupBase = 2000,
        ActionGroupCommandBase = 3000,
    };

    // A group of the host's commands: its button, and the commands on its page
    struct HostGroup {
        QString icon;
        QString label;
        QVector<QPair<QString, QString>> commands;
    };

    enum Direction {
        DirectionUp,
        DirectionDown,
        DirectionLeft,
        DirectionRight,
    };

    explicit OverlayMenu(Overlay::OverlayManager& overlays);

    // Called after each change to the menu, to have the renderer draw it even if the host
    // sends no new frames
    void setRedrawHandler(std::function<void()> handler);

    // Called once the menu has closed, however it closed
    void setClosedHandler(std::function<void()> handler);

    // Whether the Guide and Mouse buttons are shown, which need a gamepad. Takes effect the
    // next time the menu opens.
    void setShowGamepadButtons(bool show);

    // The custom commands along the row, as icons (see OverlayMenuCommand::icon) and labels.
    // Takes effect the next time the menu opens.
    void setCustomCommands(const QVector<QPair<QString, QString>>& commands);

    // Whether the Jitter Tolerance button is shown (only with frame pacing). Takes effect the
    // next time the menu opens.
    void setShowJitterTolerance(bool show);

    // Whether the Late Frames button is shown (only with PyroWave). Takes effect the next time
    // the menu opens.
    void setShowLateFrames(bool show);

    // Whether the Screen Split button is shown (only on a side of a split screen). Takes
    // effect the next time the menu opens.
    void setShowScreenSplit(bool show);

    // Whether the Volume button is shown (only on a side of a split screen). Takes effect the
    // next time the menu opens.
    void setShowVolume(bool show);

    // Whether the Game Volume button is shown (only with a local game on the other side). Takes
    // effect the next time the menu opens.
    void setShowGameVolume(bool show);

    // Whether ending the stream quits the app on the host anyway (the quit app after the
    // stream setting, or --quit-after). Quit Session then takes Disconnect's place: it's the
    // main button, and the last on the page it opens, where the selection starts. Takes effect
    // the next time the menu opens.
    void setQuitIsDefault(bool quitIsDefault);

    // The host's commands, along the row after the custom commands, and its groups, as
    // buttons after those that open a page of their commands. An open menu shows them at once,
    // keeping the selected button where it can.
    void setHostCommands(const QVector<QPair<QString, QString>>& commands, const QVector<HostGroup>& groups);

    bool isOpen() const { return m_Open; }

    // Opens with Disconnect selected, as on Android. Does nothing (returning false) if the
    // renderer can't draw the menu.
    bool open(SDL_Window* window);
    void close();

    // Draws the menu again for the window's current size, as after a resize or a new
    // renderer. Closes it if the renderer can't draw it.
    void refresh();

    void navigate(Direction direction);

    // Selects the button at a point in the window (in window coordinates, as SDL's mouse
    // events have them), returning whether there's one there
    bool selectAt(int x, int y);

    // Shows options in place of the main buttons, for the main button with the given action
    // (like ActionStats), with the checked one marked and selected. Picking one is
    // ActionOptionBase plus its index, and Back returns to the main buttons.
    void showOptions(int action, const QStringList& labels, int checked);
    void showMainButtons();

    // Shows a slider in place of the main buttons, for the main button with the given action,
    // at a value in percent. Back returns to the main buttons. While it's selected (see
    // isOnSlider()), left and right are for changing its value, and up and down go between it
    // and Back.
    void showSlider(int action, int percent);
    void setSliderValue(int percent);
    int getSliderValue() const { return m_SliderValue; }
    // The main button whose slider is showing, or ActionNone
    int getSliderAction() const { return m_SliderAction; }
    bool isOnSlider() const { return m_SliderAction != ActionNone && selectedAction() == ActionSlider; }
    // The value at a point in the window, as far as the slider's ends however far the point is
    // beyond them, or -1 with no slider drawn
    int sliderValueAt(int x) const;

    // The main button whose options are showing, or ActionNone
    int getOptionsAction() const { return m_OptionsAction; }

    // Shows a host group's commands in place of the main buttons, with the first selected.
    // Back returns to the main buttons.
    void showGroup(int group);
    // The host group whose commands are showing, or -1
    int getGroup() const { return m_Group; }

    // Shows Quit Session and Disconnect in place of the main buttons, with the last selected
    // (Disconnect, or Quit Session if quitting is the default).
    // Back returns to the main buttons.
    void showDisconnectPage();

    // Whether the main buttons are showing (not options, a slider, a group's commands or the
    // disconnect page)
    bool isOnMainButtons() const
    {
        return m_OptionsAction == ActionNone && m_SliderAction == ActionNone && m_Group < 0 && !m_DisconnectPage;
    }

    // Shows a short message in place of a button's label, as for a command that failed, until
    // it's cleared (with an empty message) or the selection moves
    void setMessage(int action, const QString& message);

    // How long a button is busy before its spinner shows, so a command that's done at once
    // doesn't flicker
    static constexpr int BusySpinnerDelayMs = 150;
    // How often a busy button's spinner should be redrawn (with refresh()) to turn
    static constexpr int BusySpinnerFrameMs = 33;

    // Marks a button busy while its command runs: from BusySpinnerDelayMs on, a spinner shows
    // in place of its icon, turning as the menu is redrawn. ActionNone clears it.
    void setBusy(int action);

    // The selected button's action, or ActionNone if the menu is closed
    int selectedAction() const;

private:
    struct Item {
        int action;
        // A Material Symbols icon name, another icon (see OverlayMenuCommand::icon), or empty
        QString icon;
        QString label;
    };

    enum Region {
        RegionColumn,
        RegionRow,
    };

    void buildItems();
    // Puts the message in place of its button's label
    void applyMessage();
    void setColumnIndex(int index);
    void setRowIndex(int index);
    void draw();
    void drawSlider(QPainter& painter, const QRectF& contentRect, const QColor& color, qreal scale);
    // From window coordinates to the pixels the menu is drawn in, or false without a window
    bool toPixels(int x, int y, QPointF* point) const;
    void drawButton(QPainter& painter, const QRectF& rect, const Item& item, bool selected,
                    qreal scale, qreal verticalPadding);

    Overlay::OverlayManager& m_Overlays;
    std::function<void()> m_RedrawHandler;
    std::function<void()> m_ClosedHandler;
    SDL_Window* m_Window;
    bool m_Open;
    bool m_ShowJitterTolerance;
    bool m_ShowLateFrames;
    bool m_ShowScreenSplit;
    bool m_ShowVolume;
    bool m_ShowGameVolume;
    bool m_QuitIsDefault;
    bool m_ShowGamepadButtons;
    // Quit Session and Disconnect are showing in place of the main buttons. Quitting closes the
    // game on the host, losing anything unsaved, so getting to it takes this extra step.
    bool m_DisconnectPage;

    int m_OptionsAction;
    QStringList m_OptionLabels;
    int m_OptionChecked;

    int m_SliderAction;
    int m_SliderValue;
    // Where the slider's track was last drawn, in the window's pixels
    qreal m_SliderLeft;
    qreal m_SliderRight;

    QVector<QPair<QString, QString>> m_CustomCommands;
    QVector<QPair<QString, QString>> m_HostCommands;
    QVector<HostGroup> m_HostGroups;
    int m_Group;

    int m_MessageAction;
    QString m_Message;

    // The busy button (see setBusy()), and how long it has been busy
    int m_BusyAction;
    QElapsedTimer m_BusyTimer;
    // Whether a button shows the busy spinner now
    bool showsSpinner(const Item& item) const;

    // Icons as drawn, by icon, size and color. Cleared as the menu opens.
    QHash<QString, QImage> m_IconCache;

    QVector<Item> m_Column;
    QVector<Item> m_Row;
    Region m_Region;
    int m_ColumnIndex;
    int m_RowIndex;
    // How far the row is scrolled left (pixels) where it's wider than the window
    qreal m_RowScroll;
    // How far the column is moved down (pixels) to show buttons above the window's top, where
    // it's taller than the window
    qreal m_ColumnScroll;

    // Where each button was last drawn, in the window's pixels
    struct HitTarget {
        Region region;
        int index;
        QRectF rect;
    };
    QVector<HitTarget> m_HitTargets;
};
