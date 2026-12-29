#pragma once

#include <QPoint>
#include <QString>
#include <QStringList>
#include <QtGlobal>

class NvComputer;
class NvApp;

// Running the stream in its own process: the GUI starts it, hides and waits for it to end.
namespace StreamProcess
{
    // The stream executable's path, next to us, whether or not it's there
    QString executablePath();

    // Whether the GUI should hand streams off: on Windows, when the stream executable is next
    // to us, unless MOONLIGHT_STREAM_PROCESS=1 or 0 says otherwise.
    bool isHandoffEnabled();

    // Starts the stream process for an app on a host, on the display at displayOrigin
    // (the top left corner of the GUI's screen). The GUI hides while it streams, and shows
    // again when it exits. sessionTracing asks the host to trace the session whatever the
    // settings say. Returns its process ID, or 0 if it didn't start.
    qint64 launchStream(NvComputer* computer, const NvApp& app, const QPoint& displayOrigin,
                        bool sessionTracing);

    // Whether the GUI can start split screens: on Windows, with the stream executable next
    // to us, which always streams them
    bool isSplitAvailable();

    // Starts a split screen in the stream executable: "split" and these arguments (hosts,
    // apps and options), on the display at displayOrigin. Returns its process ID, or 0.
    qint64 launchSplit(const QStringList& arguments, const QPoint& displayOrigin);

    // The stream process's exit code when the user quit Moonlight from the stream
    // (Ctrl+Alt+Shift+E), so the GUI exits too
    const int k_ExitCodeQuitAndExit = 3;

    // The event the stream process sets just before it exits, so the GUI with this process
    // ID can show itself first, while the stream process's window still covers the screen
    QString streamEndingEventName(qint64 guiPid);

    // Whether the process has shown a window yet
    bool hasVisibleWindow(qint64 pid);

    // Runs a command line stream in the stream executable, if there is one, waiting for
    // it to finish. Returns false without it.
    bool forwardStream(const QStringList& arguments, int* exitCode);
}
