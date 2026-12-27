#include "streamprocessmain.h"

#include "session.h"
#include "sessiontrace.h"
#include "splitscreen.h"
#include "streamprocess.h"
#include "backend/computermanager.h"
#include "cli/commandlineparser.h"
#include "cli/startstream.h"
#include "settings/gamepadsettings.h"
#include "settings/streamingpreferences.h"

#include "splitscreenmain.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QLocalSocket>
#include <QGuiApplication>
#include <QLocale>
#include <QTimer>

#ifdef Q_OS_WIN32
#include <Windows.h>
#include <dwmapi.h>
#endif

// How long our window stays up for the GUI to show its own after the stream
#define GUI_SHOW_TIMEOUT_MS 3000

// How often we look for the gamepads for the tip while connecting, and how long until we take
// it that there are none
#define HINT_INTERVAL_MS 200
#define HINT_GAMEPAD_WAIT_MS 1000

StreamProcessController* StreamProcessController::s_Instance;

int StreamProcessController::run(QGuiApplication& app)
{
    StreamingPreferences* preferences = StreamingPreferences::get();
    StreamCommandLineParser streamParser;

    // The GUI sends session traces once we exit, so the stream never waits on it
    SessionTrace::setUploadsDeferred(true);
    streamParser.parse(app.arguments(), preferences);

    QPoint displayOrigin;
    bool hasDisplayOrigin = streamParser.getDisplayOrigin(&displayOrigin);

    // One side of a split screen
    QRect splitRect;
    int splitSide;
    QString splitPipe, splitGamepads;
    if (streamParser.getSplit(&splitRect, &splitSide, &splitPipe, &splitGamepads)) {
        SplitScreen::setChild(splitRect, splitSide, splitPipe, SplitScreen::parseGamepadList(splitGamepads));
        SplitScreen::setAudioOutput(streamParser.getAudioDevice(), streamParser.getAudioOutput());
        SplitScreen::setVolume(streamParser.getAudioVolume());
        SplitScreen::prepareSdlJoysticks();
        qInfo() << "Streaming split-screen side" << splitSide << "at" << splitRect
                << "with gamepads" << SplitScreen::gamepads();
    }

    StreamProcessController controller(preferences, streamParser.getHost(), streamParser.getAppName(),
                                       streamParser.getAppId(), hasDisplayOrigin ? &displayOrigin : nullptr,
                                       streamParser.getGuiPid(), streamParser.getLaunchArgs());
    if (!controller.start()) {
        return -1;
    }

    return app.exec();
}

StreamProcessController::StreamProcessController(StreamingPreferences* preferences, const QString& host,
                                                 const QString& appName, int appId, const QPoint* displayOrigin,
                                                 qint64 guiPid, const QString& launchArgs)
    : m_Preferences(preferences),
      m_Host(host),
      m_AppName(appName),
      m_AppId(appId),
      m_HasDisplayOrigin(displayOrigin != nullptr),
      m_GuiPid(guiPid),
      m_LaunchArgs(launchArgs),
      m_ExitRequested(false),
      m_State(StateLaunching),
      m_Launcher(nullptr),
      m_Session(nullptr),
      m_Finished(false),
      m_SplitSocket(nullptr)
{
    s_Instance = this;
    if (displayOrigin != nullptr) {
        m_DisplayOrigin = *displayOrigin;
    }
}

bool StreamProcessController::start()
{
    if (!SplitScreen::pipeName().isEmpty()) {
        connectToSplitScreen();
    }

    if (!m_Window.create(m_Preferences, m_HasDisplayOrigin ? &m_DisplayOrigin : nullptr)) {
        return false;
    }

    connect(&m_Window, &LaunchWindow::canceled, this, &StreamProcessController::onCanceled);
    connect(&m_Window, &LaunchWindow::finished, this, [this](LaunchWindow::Choice choice) {
        switch (m_State) {
        case StateQuitPrompt:
            if (choice == LaunchWindow::ChoiceAccept) {
                m_State = StateQuitting;
                m_Window.showStatus(tr("Quitting %1...").arg(m_AppName));
                m_Launcher->quitRunningApp();
            }
            else {
                finish();
            }
            break;
        case StateFinishing:
            finish();
            break;
        default:
            break;
        }
    });

    m_Launcher = new CliStartStream::Launcher(m_Host, m_AppName, m_Preferences, this);
    m_Launcher->setAppId(m_AppId);
    m_Launcher->setLaunchArgs(m_LaunchArgs);
    if (m_HasDisplayOrigin) {
        m_Launcher->setDisplayOrigin(m_DisplayOrigin);
    }
    connect(m_Launcher, &CliStartStream::Launcher::searchingComputer, this, &StreamProcessController::onSearchingComputer);
    connect(m_Launcher, &CliStartStream::Launcher::searchingApp, this, &StreamProcessController::onSearchingApp);
    connect(m_Launcher, &CliStartStream::Launcher::appQuitRequired, this, &StreamProcessController::onAppQuitRequired);
    connect(m_Launcher, &CliStartStream::Launcher::failed, this, &StreamProcessController::onLaunchFailed);
    connect(m_Launcher, &CliStartStream::Launcher::sessionCreated, this, &StreamProcessController::onSessionCreated);
    m_Launcher->execute(new ComputerManager(m_Preferences));
    return true;
}

void StreamProcessController::onSearchingComputer()
{
    m_Window.showStatus(tr("Establishing connection to PC..."));
}

void StreamProcessController::onSearchingApp()
{
    m_Window.showStatus(tr("Loading app list..."));
}

void StreamProcessController::onAppQuitRequired(QString appName)
{
    m_State = StateQuitPrompt;
    m_AppName = appName;
    m_Window.showQuestion(tr("Are you sure you want to quit %1? Any unsaved progress will be lost.").arg(appName));
}

void StreamProcessController::onLaunchFailed(QString text)
{
    qWarning() << text;
    finishWithError(text);
}

void StreamProcessController::onSessionCreated(QString appName, Session* session)
{
    m_State = StateStarting;
    m_AppName = appName;
    m_Session = session;

    connect(session, &Session::stageStarting, this, &StreamProcessController::onStageStarting);
    connect(session, &Session::stageFailed, this, &StreamProcessController::onStageFailed);
    connect(session, &Session::displayLaunchError, this, &StreamProcessController::onDisplayLaunchError);
    connect(session, &Session::connectionStarted, this, &StreamProcessController::onConnectionStarted);
    connect(session, &Session::quitStarting, this, &StreamProcessController::onQuitStarting);
    connect(session, &Session::sessionFinished, this, &StreamProcessController::onSessionFinished);
    connect(session, &Session::readyForDeletion, session, &QObject::deleteLater);

    bool isResume = session->getComputer()->currentGameId == session->getApp().id;
    m_Window.showStatus(isResume ? tr("Resuming %1...").arg(appName) : tr("Starting %1...").arg(appName),
                        QStringList(), streamHint());

    // Checking the decoders keeps the main thread busy for a moment, so the card goes up first
    m_Window.paintNow();

    // The session streams in our window, and tells us before it lets go of it
    session->setWindow(m_Window.getWindow());
    session->setWindowReleaseHandler([this] { m_Window.prepareWindowRelease(); });
    if (!session->initialize(nullptr)) {
        // It emitted displayLaunchError() with the reason
        onSessionFinished(0);
        session->deleteLater();
        m_Session = nullptr;
        return;
    }

    // The warnings show in the stream once it starts, rather than holding it up for a few
    // seconds like the GUI does. They're on the card while it connects too.
    QStringList warnings = session->property("launchWarnings").toStringList();
    for (const QString& warning : std::as_const(warnings)) {
        qWarning() << warning;
    }
    if (!warnings.isEmpty()) {
        m_Window.showStatus(isResume ? tr("Resuming %1...").arg(appName) : tr("Starting %1...").arg(appName),
                            warnings, streamHint());
    }
    session->setShowLaunchWarningsInStream(true);

    QTimer::singleShot(0, this, [this, session] {
        // Canceled before it started
        if (m_State != StateStarting || m_Session != session) {
            return;
        }
        session->start();

        if (GamepadSettings::hasOverlayMenuTriggers()) {
            connect(&m_HintTimer, &QTimer::timeout, this, &StreamProcessController::updateHint);
            m_HintTimer.start(HINT_INTERVAL_MS);
        }
    });
}

void StreamProcessController::onStageStarting(QString stage)
{
    if (m_State == StateStarting) {
        m_Window.showStatus(tr("Starting %1...").arg(stage), QStringList(), streamHint());
    }
}

void StreamProcessController::onStageFailed(QString stage, int errorCode, QString failingPorts)
{
    // Shown when the session finishes
    m_ErrorText = tr("Starting %1 failed: Error %2").arg(stage).arg(errorCode);
    if (!failingPorts.isEmpty()) {
        m_ErrorText += "\n\n" + tr("Check your firewall and port forwarding rules for port(s): %1").arg(failingPorts);
    }
}

void StreamProcessController::onDisplayLaunchError(QString text)
{
    qWarning() << text;
    m_ErrorText = text;
}

void StreamProcessController::onConnectionStarted()
{
    // The session's renderer takes the window over
    m_State = StateStreaming;
    m_Window.suspend(true);
}

void StreamProcessController::onQuitStarting()
{
    m_State = StateEnding;

    // Quit and exit on a split screen's side: the other side quits now too, rather than once
    // our host has finished quitting the app
    if (m_SplitSocket != nullptr && m_SplitSocket->state() == QLocalSocket::ConnectedState &&
            m_Session != nullptr && m_Session->isExitRequested()) {
        SplitScreenController::sendMessage(m_SplitSocket, QJsonObject { { "quitting", true } });
        m_SplitSocket->flush();
    }

    // The card first, so the window shows it as soon as we have it back
    m_Window.showStatus(tr("Quitting %1...").arg(m_AppName));
    m_Window.resume();
}

void StreamProcessController::onSessionFinished(int portTestResult)
{
    // The session quits the application itself right after this, but we exit first
    if (m_Session != nullptr && m_Session->isExitRequested()) {
        m_ExitRequested = true;
        finish();
        return;
    }

    m_State = StateEnding;

    if (portTestResult != 0 && portTestResult != -1 && !m_ErrorText.isEmpty()) {
        m_ErrorText += "\n\n" + tr("This PC's Internet connection is blocking Moonlight. Streaming over the Internet may not work while connected to this network.");
    }

    finishWithError(m_ErrorText);
}

void StreamProcessController::onCanceled()
{
    switch (m_State) {
    case StateLaunching:
        finish();
        break;
    case StateStarting:
        if (m_Session != nullptr) {
            // The session finishes when the connection stops (or if it never started)
            m_Window.showStatus(tr("Canceling..."));
            m_Window.suspend();
            m_State = StateEnding;
            if (Session::get() == m_Session) {
                m_Session->interrupt();
            }
            else {
                // It hasn't started yet
                m_Session->deleteLater();
                m_Session = nullptr;
                finish();
            }
        }
        break;
    case StateQuitting:
        // The host quits the app anyway, and we're done
        finish();
        break;
    default:
        // The session ending: wait for it
        break;
    }
}

void StreamProcessController::finishWithError(const QString& text)
{
    if (text.isEmpty()) {
        finish();
        return;
    }

    m_State = StateFinishing;
    m_Window.showMessage(text);
    m_Window.resume();
}

void StreamProcessController::finish()
{
    if (m_Finished) {
        return;
    }
    m_Finished = true;

    // Quit and exit (Ctrl+Alt+Shift+E) closes the GUI too, or the split screen's other
    // stream. From the command line, it's just the end of the stream.
    int exitCode = m_ExitRequested && (m_GuiPid != 0 || SplitScreen::isChild()) ?
                StreamProcess::k_ExitCodeQuitAndExit : 0;

#ifdef Q_OS_WIN32
    if (m_GuiPid != 0 && !m_ExitRequested) {
        // The GUI is waiting to show itself again. We still have the foreground, so we
        // can give it to the GUI, and our window stays up until the GUI's is, so there's
        // no moment with neither.
        AllowSetForegroundWindow((DWORD)m_GuiPid);

        HANDLE endingEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE,
                                        (LPCWSTR)StreamProcess::streamEndingEventName(m_GuiPid).utf16());
        if (endingEvent != nullptr) {
            SetEvent(endingEvent);
            CloseHandle(endingEvent);

            auto waited = new QElapsedTimer();
            waited->start();
            auto timer = new QTimer(this);
            connect(timer, &QTimer::timeout, this, [this, timer, waited, exitCode] {
                if (StreamProcess::hasVisibleWindow(m_GuiPid) || waited->hasExpired(GUI_SHOW_TIMEOUT_MS)) {
                    timer->stop();
                    delete waited;

                    // Shown isn't on the screen until the compositor's next frame
                    DwmFlush();
                    DwmFlush();
                    QCoreApplication::exit(exitCode);
                }
            });
            timer->start(10);
            return;
        }
    }
#endif

    QCoreApplication::exit(exitCode);
}

void StreamProcessController::connectToSplitScreen()
{
    m_SplitSocket = new QLocalSocket(this);
    connect(m_SplitSocket, &QLocalSocket::connected, this, [this] {
        SplitScreenController::sendMessage(m_SplitSocket, QJsonObject { { "hello", SplitScreen::side() } });
    });
    connect(m_SplitSocket, &QLocalSocket::readyRead, this, [this] {
        for (const QJsonObject& message : SplitScreenController::readMessages(m_SplitSocket)) {
            onSplitScreenMessage(message);
        }
    });
    connect(m_SplitSocket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
        // The stream goes on without it
        qWarning() << "Split screen: lost the coordinator:" << m_SplitSocket->errorString();
    });
    m_SplitSocket->connectToServer(SplitScreen::pipeName());

    SplitScreen::setChooserRequestHandler(&StreamProcessController::requestSplitScreenChooser);
    SplitScreen::setSplitRequestHandler(&StreamProcessController::requestSplitScreenSplit);
    SplitScreen::setDisconnectBothHandler(&StreamProcessController::disconnectSplitScreenOtherSide);
    SplitScreen::setVolumeChangeHandler(&StreamProcessController::sendSplitScreenVolume);
    SplitScreen::setGameVolumeChangeHandler(&StreamProcessController::sendSplitScreenGameVolume);
}

void StreamProcessController::sendSplitScreenVolume(int percent)
{
    if (s_Instance == nullptr || s_Instance->m_SplitSocket == nullptr ||
            s_Instance->m_SplitSocket->state() != QLocalSocket::ConnectedState) {
        return;
    }

    SplitScreenController::sendMessage(s_Instance->m_SplitSocket, QJsonObject { { "volume", percent } });
}

void StreamProcessController::sendSplitScreenGameVolume(int percent)
{
    if (s_Instance == nullptr || s_Instance->m_SplitSocket == nullptr ||
            s_Instance->m_SplitSocket->state() != QLocalSocket::ConnectedState) {
        return;
    }

    SplitScreenController::sendMessage(s_Instance->m_SplitSocket, QJsonObject { { "game-volume", percent } });
}

void StreamProcessController::requestSplitScreenSplit(int percent)
{
    if (s_Instance == nullptr || s_Instance->m_SplitSocket == nullptr ||
            s_Instance->m_SplitSocket->state() != QLocalSocket::ConnectedState) {
        return;
    }

    SplitScreenController::sendMessage(s_Instance->m_SplitSocket, QJsonObject { { "split", percent } });
}

void StreamProcessController::disconnectSplitScreenOtherSide(bool leaveAppRunning)
{
    if (s_Instance == nullptr || s_Instance->m_SplitSocket == nullptr ||
            s_Instance->m_SplitSocket->state() != QLocalSocket::ConnectedState) {
        return;
    }

    SplitScreenController::sendMessage(s_Instance->m_SplitSocket, QJsonObject { { "disconnecting", true },
                                                                                { "leave-running", leaveAppRunning } });
    // Our session is about to end, so not later
    s_Instance->m_SplitSocket->flush();
}

void StreamProcessController::requestSplitScreenChooser()
{
    if (s_Instance == nullptr || s_Instance->m_SplitSocket == nullptr ||
            s_Instance->m_SplitSocket->state() != QLocalSocket::ConnectedState) {
        return;
    }

#ifdef Q_OS_WIN32
    // The chooser takes the foreground from our stream
    AllowSetForegroundWindow(ASFW_ANY);
#endif
    SplitScreenController::sendMessage(s_Instance->m_SplitSocket, QJsonObject { { "choose-gamepads", true } });
}

void StreamProcessController::onSplitScreenMessage(const QJsonObject& message)
{
#ifdef Q_OS_WIN32
    // The local game on the other side wants the foreground, which Windows only lets the
    // process that has it give away
    if (message.contains("give-focus")) {
        HWND window = (HWND)(quintptr)message.value("give-focus").toString().toULongLong();
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        if (pid == GetCurrentProcessId() && IsWindow(window)) {
            bool given = SetForegroundWindow(window);
            qInfo() << "Split screen: gave the foreground to the local game:" << given;
        }
        return;
    }
#endif

    // The local game's on the other side, for the stream menu
    if (message.contains("game-volume")) {
        SplitScreen::setGameVolume(message.value("game-volume").toInt(100));
        return;
    }

    if (message.contains("gamepads")) {
        QStringList gamepads;
        for (const QJsonValue& id : message.value("gamepads").toArray()) {
            gamepads.append(id.toString());
        }
        if (gamepads == SplitScreen::gamepads()) {
            return;
        }

        qInfo() << "Split screen: our gamepads are now" << gamepads;
        SplitScreen::setGamepads(gamepads);

        // The session's input handler opens and closes them on its thread
        SDL_Event event = {};
        event.type = SDL_USEREVENT;
        event.user.code = SDL_CODE_SPLIT_SCREEN_GAMEPADS;
        SDL_PushEvent(&event);
    }
    else if (message.contains("rect")) {
        // The split moved: our window follows, and the stream is scaled to fit it
        QJsonArray rect = message.value("rect").toArray();
        if (rect.size() == 4) {
            QRect windowRect(rect[0].toInt(), rect[1].toInt(), rect[2].toInt(), rect[3].toInt());
            SplitScreen::setShare(message.value("share").toInt(50));
            if (windowRect.isValid() && windowRect != SplitScreen::windowRect()) {
                qInfo() << "Split screen: our window is now" << windowRect;
                SplitScreen::setWindowRect(windowRect);

                SDL_Event event = {};
                event.type = SDL_USEREVENT;
                event.user.code = SDL_CODE_SPLIT_SCREEN_RECT;
                SDL_PushEvent(&event);
            }
        }
    }
    else if (message.value("reconnect").toBool()) {
        // The split moved and we're the larger side: disconnect, leaving the game running, for
        // the coordinator to start us again at our window's size
        qInfo() << "Split screen: disconnecting to reconnect at" << SplitScreen::windowRect().size();
        if (m_Session != nullptr && Session::get() == m_Session) {
            m_Session->setLeaveHostAppRunning();
            m_Session->interrupt();
        }
        else {
            onCanceled();
        }
    }
    else if (message.value("disconnect").toBool()) {
        // The other side's keyboard shortcut disconnected both
        qInfo() << "Split screen: disconnecting with the other side";
        if (m_Session != nullptr && Session::get() == m_Session) {
            if (message.value("leave-running").toBool()) {
                m_Session->setLeaveHostAppRunning();
            }
            m_Session->interrupt();
        }
        else {
            onCanceled();
        }
    }
    else if (message.value("quit").toBool()) {
        // The other stream quit and exited (Ctrl+Alt+Shift+E), so we do the same: quit the
        // app on the host, showing that we are, and exit
        m_ExitRequested = true;
        if (m_Session != nullptr && Session::get() == m_Session) {
            m_Session->setShouldExit(true);
            m_Session->interrupt();
        }
        else {
            onCanceled();
        }
    }
}

QString StreamProcessController::streamHint() const
{
    QList<int> triggers = m_MenuTriggers;
    if (triggers.isEmpty()) {
        // A gamepad may have its own, so there's no tip until we know which are connected
        if (GamepadSettings::hasOverlayMenuTriggers()) {
            return QString();
        }
        triggers.append(m_Preferences->overlayMenuTrigger);
    }
    return tr("Tip:") + " " + m_Preferences->overlayMenuHint(triggers);
}

void StreamProcessController::updateHint()
{
    if (m_State != StateStarting || m_Session == nullptr) {
        m_HintTimer.stop();
        return;
    }

    // They show up within moments of the session starting. Without any, it's the setting for
    // all gamepads.
    QList<int> triggers = m_Session->waitingOverlayMenuTriggers();
    if (triggers.isEmpty() && ++m_HintTicks * HINT_INTERVAL_MS >= HINT_GAMEPAD_WAIT_MS) {
        triggers.append(m_Preferences->overlayMenuTrigger);
    }
    if (!triggers.isEmpty() && triggers != m_MenuTriggers) {
        m_MenuTriggers = triggers;
        qInfo() << "Stream menu tip:" << streamHint();
        m_Window.setHint(streamHint());
    }
}
