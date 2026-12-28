#pragma once

#include "gamescript.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QTimer>

// A game installed on this PC, for a split screen side that runs one rather than streaming
struct LocalGame
{
    QString id;             // "steam:<appid>", "playnite:<its ID>", or the executable's path
    QString name;
    QString installDir;     // native, with a trailing separator: its processes run from here

    bool isValid() const { return !id.isEmpty(); }

    // The installed Steam games (from every library folder), by name
    static QList<LocalGame> steamGames();

    // Every game we know of, by name: the ones in Steam, the others in Playnite's library, and
    // the executables that were added
    static QList<LocalGame> all();

    // Adds an executable to the list of games
    static LocalGame add(const QString& path);

    // Whether it can be given command line arguments (Playnite has its own for its games)
    bool takesArguments() const { return !id.startsWith("playnite:"); }

    // Whether Steam starts it
    bool isSteamGame() const { return id.startsWith("steam:"); }

    // Whether it comes with controller layouts for Steam Input, so it gets its gamepads from
    // Steam
    bool usesSteamInput() const;

    // A game by ID, Steam app ID, name (in any case) or executable path. Invalid if there's
    // none.
    static LocalGame find(const QString& game);

    // Whether any program in this folder (as in installDir) is running
    static bool isRunningFrom(const QString& dir);
};

// Runs a local game in part of the display: starts it (or takes it over if it's already
// running), finds its window, takes off its frame and keeps it where it belongs, since games
// put their windows back at their own size when they load. Windows only.
class LocalGameWindow : public QObject
{
    Q_OBJECT

public:
    // {width} and {height} in the arguments become the size of the game's part of the display as
    // it starts
    LocalGameWindow(const LocalGame& game, const QStringList& arguments, QObject* parent = nullptr);
    ~LocalGameWindow();

    // Has start() close Steam first, for a Steam game: it keeps the gamepads it has open, even
    // ones that were hidden since, and passes them on to games that use Steam Input. It's left
    // open while another of its games runs.
    void setRestartSteam(bool restart) { m_RestartSteam = restart; }

    // Scripts to run before start() starts the game, which waits for that one to end, and once
    // the game has closed, even if that's after we're gone. Neither runs for a game that's
    // already running.
    void setScripts(const GameScript& before, const GameScript& after);

    // rect: where its window goes, in pixels
    bool start(const QRect& rect);
    void setRect(const QRect& rect);

    // Its window (an HWND), or null while it has none
    void* window() const { return m_Window; }

    // Gives it the foreground, which many games need to read gamepads. Windows only lets us
    // while we have it ourselves.
    void focus();

    // For this long, takes the foreground back whenever this process's windows take it (a
    // stream's do as they come up)
    void keepFocusFrom(qint64 pid, int durationMs);

    // Gives it the foreground if this process has it, or asks for that with focusNeeded()
    void takeFocusFrom(qint64 pid);

    // Leaves it running on its own, with its window as it was
    void release();

signals:
    // What's going on until the game has a window, to show
    void waiting(const QString& text);

    // A window of its is in place (again, if the game made a new one)
    void placed();

    // It keeps its window larger than asked, at this size
    void tooSmall(const QSize& size);

    // The process that has the foreground has to give it to window()
    void focusNeeded();

    // It exited, or never showed a window
    void ended(bool started);

private:
    bool runBefore();
    bool launchOrCloseSteam();
    bool launch();
    bool closeSteam();
    bool waitForScript();
    void runAfter();
    void end(bool started);
    void tick();
    void adoptWindow(void* window);
    void fit();
    void* findWindow() const;
    bool isRunning() const;

    LocalGame m_Game;
    QStringList m_Arguments;
    QRect m_Rect;
    QTimer m_Timer;

    GameScript m_Before;
    GameScript m_After;
    void* m_Script;                 // the script the game waits for, or null
    bool m_ScriptIsBefore;          // it's this game's m_Before, not the last one's m_After
    bool m_AfterDue;                // m_After has to run, since we started the game
    bool m_Launched;

    bool m_RestartSteam;
    void* m_SteamProcess;           // the Steam that's closing, or null
    QElapsedTimer m_SteamCloseTime;

    void* m_Window;
    bool m_Placed;                  // placed() was sent for m_Window
    bool m_EverPlaced;
    QRect m_RefusedRect;            // where the window stays however often it's moved
    int m_Attempts;                 // how often it was moved from there
    QElapsedTimer m_WindowlessTime; // since it last had a window

    qint64 m_OriginalStyle;
    QRect m_OriginalRect;

    qint64 m_FocusPid;
    int m_FocusMs;
    QElapsedTimer m_FocusTime;
};
