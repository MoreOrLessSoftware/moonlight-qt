#pragma once

#include <QSize>
#include <QString>

// A PowerShell script to run before or after a local game (see LocalGameWindow), without a
// window. What it prints goes to a file in the log folder. Windows only.
struct GameScript
{
    QString path;
    QString arguments;      // as they'd be typed after it in PowerShell

    bool isSet() const { return !path.isEmpty(); }

    // {width} and {height} in the arguments become this size
    GameScript withSize(const QSize& size) const;

    // Starts it, returning its process (a HANDLE to close), or null if it couldn't. name: for
    // its output's file, in the log folder unless there's another.
    void* start(const QString& name, const QString& outputDir = QString()) const;

    // Has it run once every program in the game's folder has closed, however long we're around
    // ourselves: a process of our own waits for that. waitForPid: a process to wait for first,
    // or 0. starting: the game was started, but has no window yet.
    bool startAfterGame(const QString& installDir, qint64 waitForPid, bool starting) const;

    // That process ("MoonlightStream after-game ..."), returning its exit code
    static bool isAfterGameCommand(int argc, char* argv[]);
    static int runAfterGame(int argc, char* argv[]);
};
