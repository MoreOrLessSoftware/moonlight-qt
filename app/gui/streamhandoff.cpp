#include "streamhandoff.h"

#include "settings/streamingpreferences.h"
#include "streaming/hiddengamepads.h"
#include "streaming/audio/gameaudio.h"
#include "streaming/session.h"
#include "streaming/streamprocess.h"
#include "streaming/sessiontrace.h"

#include <QCoreApplication>
#include <QScreen>

#ifdef Q_OS_WIN32
#include <QWinEventNotifier>
#include <Windows.h>
#endif

StreamHandoff::StreamHandoff(bool allowed, QObject* parent)
    : QObject(parent),
      m_Enabled(allowed && StreamProcess::isHandoffEnabled()),
      m_ProcessHandle(nullptr),
      m_ProcessNotifier(nullptr),
      m_EndingEvent(nullptr),
      m_EndingNotifier(nullptr)
{
}

StreamHandoff::~StreamHandoff()
{
#ifdef Q_OS_WIN32
    delete m_ProcessNotifier;
    if (m_ProcessHandle != nullptr) {
        CloseHandle(m_ProcessHandle);
    }
    closeEndingEvent();
#endif
}

bool StreamHandoff::isEnabled() const
{
    return m_Enabled;
}

bool StreamHandoff::launch(Session* session, QWindow* window)
{
#ifdef Q_OS_WIN32
    if (!m_Enabled || session == nullptr || m_ProcessHandle != nullptr) {
        return false;
    }

    QPoint displayOrigin;
    if (window != nullptr && window->screen() != nullptr) {
        displayOrigin = window->screen()->geometry().topLeft();
    }

    // The stream process reads the settings from disk
    StreamingPreferences::get()->save();

    // The stream process sets this when it's about to exit (see streamEnding())
    closeEndingEvent();
    m_EndingEvent = CreateEventW(nullptr, FALSE, FALSE,
                                 (LPCWSTR)StreamProcess::streamEndingEventName(QCoreApplication::applicationPid()).utf16());
    if (m_EndingEvent != nullptr) {
        m_EndingNotifier = new QWinEventNotifier(m_EndingEvent, this);
        connect(m_EndingNotifier, &QWinEventNotifier::activated, this, [this] {
            m_EndingNotifier->setEnabled(false);
            emit streamEnding();
        });
    }

    qint64 pid = StreamProcess::launchStream(session->getComputer(), session->getApp(), displayOrigin,
                                             session->isSessionTracingRequested());
    return watchProcess(pid);
#else
    Q_UNUSED(session);
    Q_UNUSED(window);
    return false;
#endif
}

bool StreamHandoff::isSplitAvailable() const
{
    return StreamProcess::isSplitAvailable();
}

bool StreamHandoff::launchSplit(const QStringList& arguments, QWindow* window)
{
#ifdef Q_OS_WIN32
    if (m_ProcessHandle != nullptr) {
        return false;
    }

    QPoint displayOrigin;
    if (window != nullptr && window->screen() != nullptr) {
        displayOrigin = window->screen()->geometry().topLeft();
    }

    // The streams read the settings from disk
    StreamingPreferences::get()->save();

    // The split screen's streams don't tell us they're ending, so we show ourselves once
    // it exits
    closeEndingEvent();

    return watchProcess(StreamProcess::launchSplit(arguments, displayOrigin));
#else
    Q_UNUSED(arguments);
    Q_UNUSED(window);
    return false;
#endif
}

bool StreamHandoff::watchProcess(qint64 pid)
{
#ifdef Q_OS_WIN32
    if (pid == 0) {
        closeEndingEvent();
        return false;
    }

    // We wait for it with its handle rather than QProcess, which would give it our
    // standard handles (and it only logs to a file without them)
    m_ProcessHandle = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if (m_ProcessHandle == nullptr) {
        qWarning() << "Unable to watch the stream process:" << GetLastError();

        // It's running, so the GUI hides, but it has to come back on its own
        QMetaObject::invokeMethod(this, [this] { emit streamFinished(false); }, Qt::QueuedConnection);
        return true;
    }

    m_ProcessNotifier = new QWinEventNotifier(m_ProcessHandle, this);
    connect(m_ProcessNotifier, &QWinEventNotifier::activated, this, &StreamHandoff::onProcessExited);
    return true;
#else
    Q_UNUSED(pid);
    return false;
#endif
}

void StreamHandoff::closeEndingEvent()
{
#ifdef Q_OS_WIN32
    if (m_EndingNotifier != nullptr) {
        m_EndingNotifier->setEnabled(false);
        m_EndingNotifier->deleteLater();
        m_EndingNotifier = nullptr;
    }
    if (m_EndingEvent != nullptr) {
        CloseHandle(m_EndingEvent);
        m_EndingEvent = nullptr;
    }
#endif
}

void StreamHandoff::onProcessExited()
{
#ifdef Q_OS_WIN32
    DWORD exitCode = 0;
    GetExitCodeProcess(m_ProcessHandle, &exitCode);
    qInfo() << "Stream process exited with" << exitCode;

    m_ProcessNotifier->setEnabled(false);
    m_ProcessNotifier->deleteLater();
    m_ProcessNotifier = nullptr;
    CloseHandle(m_ProcessHandle);
    m_ProcessHandle = nullptr;
    closeEndingEvent();

    // If it was a split screen that crashed, before we read the gamepads again
    HiddenGamepads::restoreAfterCrash();
    GameAudio::restoreAfterCrash();

    // A traced session left its trace for us to send
    SessionTrace::uploadPending();

    // The in-stream menu can have saved settings (see saveOverlayMenuChoice()), which our
    // copy would otherwise write back over the next time it's saved
    StreamingPreferences::get()->reloadOverlayMenuChoices();

    emit streamFinished(exitCode == (DWORD)StreamProcess::k_ExitCodeQuitAndExit);
#endif
}
