#pragma once

#include <QJsonObject>
#include <QLocalServer>
#include <QMap>
#include <QObject>
#include <QProcess>
#include <QRect>
#include <QSize>
#include <QStringList>
#include <QTimer>

#include "SDL_compat.h"
#include "localgame.h"

#include <memory>

class GameAudio;
class GamepadSelector;
class SplitSideWindow;
class SplitXboxGamepads;
class QGuiApplication;
class QLocalSocket;
class SplitCommandLineParser;
class StreamingPreferences;

// "split <host1> <app1> <host2> <app2>": the coordinator of a split screen. It asks which
// gamepads go to which host (GamepadSelector), then starts a stream process for each host
// in its half of the display, with its gamepads. It stays to hand out gamepads that connect
// later, to show the chooser again when a stream's menu asks for it, and to end both streams
// for quit and exit. A stream that ends leaves the other one streaming, and its half shows a
// way to resume it (SplitSideWindow). Windows only.
//
// One side can run a game on this PC instead (LocalGameWindow), with the other side's gamepads
// hidden from it (HiddenGamepads). The game outlives the split screen.
class SplitScreenController : public QObject
{
    Q_OBJECT

public:
    ~SplitScreenController();

    // Runs the split screen for these command line arguments, returning its exit code
    static int run(QGuiApplication& app);

    // Messages between us and the streams, one JSON object a line
    static void sendMessage(QLocalSocket* socket, const QJsonObject& message);
    static QList<QJsonObject> readMessages(QLocalSocket* socket);

private:
    SplitScreenController(StreamingPreferences* preferences, const SplitCommandLineParser& parser);

    bool start();
    bool layOut(int displayIndex);
    void placeSides();
    void moveSplit(int side, int percent);
    void sendRect(int side);
    void checkResolution(int side);
    QSize streamSizeFor(int side) const;
    QStringList streamArguments(int side) const;
    int splitSendRate() const;
    void startStreams();
    void startStream(int side);
    void startLocalGame(int side);
    void onLocalGameEnded(int side, bool started);
    int localSide() const;          // the side with a local game, or -1
    void hideGamepads();
    void onLocalGameTooSmall(int side, const QSize& size);
    void focusGameForInput(const SDL_Event& event);
    void checkCovered();
    void disconnectOtherSide(int side, bool leaveAppRunning);
    void exitIfDone();

    void pumpEvents();
    void handleEvent(const SDL_Event& event);
    void pollXboxGamepads();
    void showSelector(bool forStreams);
    void onSelectorAccepted();
    void onSelectorCanceled();
    void finishSelector(bool accepted);

    void onNewConnection();
    void onMessage(QLocalSocket* socket, const QJsonObject& message);
    void onStreamFinished(int side, int exitCode, QProcess::ExitStatus status);
    void resumeStream(int side);

    void assignNewGamepad(const QString& id);
    void sendGamepads(int side);
    void loadSides();
    void saveSides();
    void loadVolume(int side);
    void saveVolume(int side);
    QString volumeKey(int side) const;

    struct Stream {
        bool local = false;         // a game on this PC, not a stream
        LocalGame localGame;
        QStringList localArguments;
        GameScript beforeScript;    // around the local game
        GameScript afterScript;
        bool restartSteam = false;  // before starting the local game
        LocalGameWindow* gameWindow = nullptr;
        GameAudio* gameAudio = nullptr;
        int minShare = 0;           // the smallest share of the display its window fits in
        QString host;
        QString hostName;           // what to show for it: its saved name, when given by UUID
        QString appName;
        QStringList options;        // the stream options, with its own launch arguments
        QRect half;                 // its half of the display, in SDL's display coordinates
        QRect windowRect;           // the stream's window in it
        QSize streamSize;           // the stream's resolution: its window's when it started
        int height = 0;             // the stream height asked for (--height1/2), or 0 for its window's
        bool supersampled = false;  // that height is above its window's at the even split
        int bitrateKbps = 0;        // its own (--bitrate1/2), or 0 for the one for both
        QString audioDevice;        // the audio device it plays on, or empty for the default one
        QString audioOutput;        // the speakers it plays on (see AudioOutput::names())
        int volume = 100;           // in percent, as last set in its menu
        QStringList gamepads;
        QProcess* process = nullptr;
        QLocalSocket* socket = nullptr;
        bool started = false;
        bool finished = false;
        bool reconnecting = false;  // disconnected to come back at its window's size
        SplitSideWindow* backdrop = nullptr;    // behind the stream's window
        bool backdropPlaced = false;
    };

    StreamingPreferences* m_Preferences;
    bool m_Horizontal;
    bool m_SkipSelector;
    int m_DisplayIndex;
    QRect m_DisplayBounds;
    int m_Share;                    // the first side's share of the display, in percent
    Stream m_Streams[2];

    // Every gamepad we've seen: 0 or 1 for a side, -1 for neither
    QMap<QString, int> m_Sides;

    // For the chooser and the backdrops, which outlive neither this nor SDL
    std::unique_ptr<SplitXboxGamepads> m_XboxGamepads;

    GamepadSelector* m_Selector;
    bool m_SelectorForStreams;      // shown again while streaming (or before they start)
    bool m_StreamsStarted;
    bool m_DisconnectingAll = false; // the disconnect shortcut on one side: the other ends too
    bool m_QuittingAll;             // quit and exit on one side: the other was told to quit too
    void quitOtherSide(int side);
    QTimer m_EventTimer;
    QTimer m_CoverTimer;            // keeps the chooser up until the streams' windows are
    int m_CoverTicks;
    QLocalServer m_Server;
};
