#include "streamprocess.h"

#include "backend/nvapp.h"
#include "backend/nvcomputer.h"
#include "utils.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QProcess>

#ifdef Q_OS_WIN32
#include <Windows.h>
#endif

namespace StreamProcess
{

static QString siblingExecutable(const QString& baseName)
{
#ifdef Q_OS_WIN32
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(baseName + ".exe");
#else
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(baseName);
#endif
}

QString executablePath()
{
    return siblingExecutable("MoonlightStream");
}

static qint64 startDetached(const QString& program, const QStringList& args)
{
    // The working directory is ours, which is where portable.dat is looked for
    qint64 pid = 0;
    if (!QProcess::startDetached(program, args, QDir::currentPath(), &pid)) {
        qWarning() << "Unable to start" << program << args;
        return 0;
    }

    qInfo() << "Started" << program << args << "as process" << pid;

#ifdef Q_OS_WIN32
    // Our window is about to go, so let the new process take the foreground from us
    AllowSetForegroundWindow((DWORD)pid);
#endif

    return pid;
}

bool isHandoffEnabled()
{
#ifdef Q_OS_WIN32
    bool enabled;
    if (Utils::getEnvironmentVariableOverride("MOONLIGHT_STREAM_PROCESS", &enabled)) {
        return enabled;
    }

    return QFile::exists(siblingExecutable("MoonlightStream"));
#else
    return false;
#endif
}

qint64 launchStream(NvComputer* computer, const NvApp& app, const QPoint& displayOrigin,
                    bool sessionTracing)
{
    QString program = siblingExecutable("MoonlightStream");
    QStringList args;

    // Without the stream executable (MOONLIGHT_STREAM_PROCESS=1 in a build tree),
    // we run the stream mode of this one
    if (!QFile::exists(program)) {
        program = QCoreApplication::applicationFilePath();
        args << "--stream-process";
    }

    QString uuid;
    {
        QReadLocker lock(&computer->lock);
        uuid = computer->uuid;
    }

    args << "stream" << uuid << app.name
         << "--app-id" << QString::number(app.id)
         << "--display-origin" << QString("%1,%2").arg(displayOrigin.x()).arg(displayOrigin.y())
         << "--gui-pid" << QString::number(QCoreApplication::applicationPid());
    if (sessionTracing) {
        args << "--session-tracing";
    }

    return startDetached(program, args);
}

bool isSplitAvailable()
{
#ifdef Q_OS_WIN32
    return QFile::exists(siblingExecutable("MoonlightStream"));
#else
    return false;
#endif
}

qint64 launchSplit(const QStringList& arguments, const QPoint& displayOrigin)
{
    QString program = siblingExecutable("MoonlightStream");
    if (!QFile::exists(program)) {
        return 0;
    }

    QStringList args = { "split" };
    args.append(arguments);
    args << "--display-origin" << QString("%1,%2").arg(displayOrigin.x()).arg(displayOrigin.y());
    return startDetached(program, args);
}

QString streamEndingEventName(qint64 guiPid)
{
    return QString("Local\\MoonlightStreamEnding-%1").arg(guiPid);
}

#ifdef Q_OS_WIN32
struct WindowSearch {
    DWORD pid;
    bool found;
};

static BOOL CALLBACK findVisibleWindow(HWND hwnd, LPARAM param)
{
    auto search = (WindowSearch*)param;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == search->pid && IsWindowVisible(hwnd)) {
        search->found = true;
        return FALSE;
    }
    return TRUE;
}
#endif

bool hasVisibleWindow(qint64 pid)
{
#ifdef Q_OS_WIN32
    WindowSearch search = { (DWORD)pid, false };
    EnumWindows(findVisibleWindow, (LPARAM)&search);
    return search.found;
#else
    Q_UNUSED(pid);
    return true;
#endif
}

bool forwardStream(const QStringList& arguments, int* exitCode)
{
#ifdef Q_OS_WIN32
    QString program = siblingExecutable("MoonlightStream");
    if (!QFile::exists(program)) {
        return false;
    }

    // The arguments are ours without the program, and its output is ours too
    QProcess process;
    process.setProgram(program);
    process.setArguments(arguments.mid(1));
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start();
    if (!process.waitForStarted(-1)) {
        qWarning() << "Unable to start" << program << ":" << process.errorString();
        return false;
    }

    qInfo() << "Streaming in" << program << "as process" << process.processId();
    AllowSetForegroundWindow((DWORD)process.processId());

    // Launchers watch our process, so we stay until the stream does
    process.waitForFinished(-1);
    *exitCode = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    return true;
#else
    Q_UNUSED(arguments);
    Q_UNUSED(exitCode);
    return false;
#endif
}

}
