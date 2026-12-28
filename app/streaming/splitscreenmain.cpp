#include "splitscreenmain.h"

#include "audio/gameaudio.h"
#include "gamepadselector.h"
#include "hiddengamepads.h"
#include "session.h"
#include "splitscreen.h"
#include "splitsidewindow.h"
#include "splitxboxgamepads.h"
#include "streamprocess.h"
#include "cli/commandlineparser.h"
#include "settings/streamingpreferences.h"

#include "SDL_compat.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QSettings>

#ifdef Q_OS_WIN32
#include <Windows.h>
#endif

#define SER_GAMEPAD_SIDES "splitscreen/gamepadsides"
#define SER_VOLUMES "splitscreen/volumes"

// How long the chooser waits for the streams' windows to cover it before it goes anyway
#define COVER_TIMEOUT_MS 10000
#define COVER_INTERVAL_MS 50

// Stream sizes are multiples of this, which encoders handle best
#define STREAM_SIZE_ALIGNMENT 8

// How long a local game keeps the foreground from a stream that starts beside it
#define GAME_FOCUS_MS 15000

// The shares of the display the stream menu offers, in percent: this far apart, up to this
#define SHARE_STEP 10
#define MAX_SHARE 70

// How far the left stick goes for a local game's gamepad to bring the game back
#define STICK_PUSH 20000

// The saved name of a host given by its UUID (as the GUI gives them), or what was given
static QString hostDisplayName(const QString& host)
{
    QSettings settings;
    int count = settings.beginReadArray("hosts");
    for (int i = 0; i < count; i++) {
        settings.setArrayIndex(i);
        if (settings.value("uuid").toString().compare(host, Qt::CaseInsensitive) == 0) {
            QString name = settings.value("hostname").toString();
            if (!name.isEmpty()) {
                return name;
            }
        }
    }
    settings.endArray();
    return host;
}

int SplitScreenController::run(QGuiApplication& app)
{
    StreamingPreferences* preferences = StreamingPreferences::get();
    SplitCommandLineParser parser;
    parser.parse(app.arguments(), preferences);

    SplitScreenController controller(preferences, parser);
    if (!controller.start()) {
        return -1;
    }

    return app.exec();
}

SplitScreenController::SplitScreenController(StreamingPreferences* preferences, const SplitCommandLineParser& parser)
    : m_Preferences(preferences),
      m_Horizontal(parser.isHorizontal()),
      m_SkipSelector(parser.skipGamepadSelector()),
      m_DisplayIndex(0),
      m_Share(50),
      m_Selector(nullptr),
      m_SelectorForStreams(false),
      m_StreamsStarted(false),
      m_QuittingAll(false),
      m_CoverTicks(0)
{
    for (int side = 0; side < 2; side++) {
        m_Streams[side].host = parser.getHost(side);
        m_Streams[side].hostName = hostDisplayName(m_Streams[side].host);
        m_Streams[side].appName = parser.getAppName(side);
        if (parser.isLocal(side)) {
            m_Streams[side].local = true;
            m_Streams[side].hostName = tr("This PC");
            m_Streams[side].localGame = LocalGame::find(m_Streams[side].appName);
            m_Streams[side].localArguments = parser.getLocalArguments();
            m_Streams[side].beforeScript = parser.getBeforeScript();
            m_Streams[side].afterScript = parser.getAfterScript();
            m_Streams[side].restartSteam = parser.restartSteam();
            if (m_Streams[side].localGame.isValid()) {
                m_Streams[side].appName = m_Streams[side].localGame.name;
            }
        }
        m_Streams[side].options = parser.getStreamOptions(side);
        m_Streams[side].gamepads = SplitScreen::parseGamepadList(parser.getGamepads(side));
        m_Streams[side].height = parser.getHeight(side);
        m_Streams[side].bitrateKbps = parser.getBitrate(side);
        m_Streams[side].audioDevice = parser.getAudioDevice(side);
        m_Streams[side].audioOutput = parser.getAudioOutput(side);
        loadVolume(side);
    }

    QPoint origin;
    if (parser.getDisplayOrigin(&origin)) {
        m_DisplayIndex = Session::findDisplayIndex(origin);
    }

    // Gamepads given on the command line need no chooser
    if (!m_Streams[0].gamepads.isEmpty() || !m_Streams[1].gamepads.isEmpty()) {
        m_SkipSelector = true;
    }

    m_EventTimer.setInterval(16);
    connect(&m_EventTimer, &QTimer::timeout, this, &SplitScreenController::pumpEvents);

    m_CoverTimer.setInterval(COVER_INTERVAL_MS);
    connect(&m_CoverTimer, &QTimer::timeout, this, &SplitScreenController::checkCovered);

    connect(&m_Server, &QLocalServer::newConnection, this, &SplitScreenController::onNewConnection);
}

SplitScreenController::~SplitScreenController()
{
    // The windows that use m_XboxGamepads go first, not with our other children
    delete m_Selector;
    for (Stream& stream : m_Streams) {
        delete stream.backdrop;
    }

    // The game plays on with every gamepad
    if (localSide() >= 0) {
        delete m_Streams[localSide()].gameAudio;
        if (m_Streams[localSide()].gameWindow != nullptr) {
            m_Streams[localSide()].gameWindow->release();
        }
        HiddenGamepads::restore();
    }
}

bool SplitScreenController::start()
{
    if (localSide() >= 0 && !m_Streams[localSide()].localGame.isValid()) {
        qWarning() << "Split screen: no installed game is called" << m_Streams[localSide()].appName;
        return false;
    }
    HiddenGamepads::restoreAfterCrash();
    GameAudio::restoreAfterCrash();

    if (!layOut(m_DisplayIndex)) {
        return false;
    }

    // Before anything that could reach a stream
    QString serverName = QString("MoonlightSplitScreen-%1").arg(QCoreApplication::applicationPid());
    if (!m_Server.listen(serverName)) {
        qWarning() << "Split screen: unable to listen on" << serverName << ":" << m_Server.errorString();
        return false;
    }

    // For the chooser, and to hand out gamepads that connect later. The chooser keeps
    // reading gamepads while a stream's window has the foreground.
    SplitScreen::prepareSdlJoysticks();

    // The click that focuses our window counts too, or the first one on Resume does nothing
    // while the other side has the focus
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) failed: %s",
                    SDL_GetError());
    }
    m_XboxGamepads = std::make_unique<SplitXboxGamepads>();

    loadSides();
    for (int side = 0; side < 2; side++) {
        for (const QString& id : std::as_const(m_Streams[side].gamepads)) {
            m_Sides[id] = side;
        }
    }

    m_EventTimer.start();

    if (m_SkipSelector) {
        if (m_Streams[0].gamepads.isEmpty() && m_Streams[1].gamepads.isEmpty()) {
            // Every gamepad plays on the first host, as when streaming one
            SDL_PumpEvents();
            m_XboxGamepads->waitForConnected();
            pollXboxGamepads();
            QStringList ids;
            for (const SplitXboxGamepads::Gamepad& gamepad : m_XboxGamepads->gamepads()) {
                ids.append(gamepad.id);
            }
            for (int i = 0; i < SDL_NumJoysticks(); i++) {
                if (SDL_IsGameController(i) && !m_XboxGamepads->claimsSdlDevice(i)) {
                    ids.append(SplitScreen::gamepadIdForSdlDevice(i));
                }
            }
            for (const QString& id : std::as_const(ids)) {
                if (!id.isEmpty() && !m_Streams[0].gamepads.contains(id)) {
                    m_Streams[0].gamepads.append(id);
                    m_Sides[id] = 0;
                }
            }
        }
        startStreams();
    }
    else {
        showSelector(false);
    }

    return true;
}

bool SplitScreenController::layOut(int displayIndex)
{
    SDL_Rect bounds;
    if (SDL_GetDisplayBounds(displayIndex, &bounds) != 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "SDL_GetDisplayBounds(%d) failed: %s",
                     displayIndex, SDL_GetError());
        return false;
    }
    m_DisplayBounds = QRect(bounds.x, bounds.y, bounds.w, bounds.h);
    placeSides();

    // Each stream's resolution is its window's at the even split it starts with (or the
    // height asked for, in its window's shape). Moving the split later scales the streams
    // rather than changing it, until one is resumed.
    for (int side = 0; side < 2; side++) {
        Stream& stream = m_Streams[side];
        stream.supersampled = stream.height > stream.windowRect.height();
        stream.streamSize = streamSizeFor(side);
        if (stream.streamSize != stream.windowRect.size()) {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Split screen side %d streams at %dx%d, scaled to its window",
                        side, stream.streamSize.width(), stream.streamSize.height());
        }
    }

    return true;
}

void SplitScreenController::placeSides()
{
    const QRect& bounds = m_DisplayBounds;
    for (int side = 0; side < 2; side++) {
        QRect half;
        if (m_Horizontal) {
            int top = bounds.height() * m_Share / 100;
            half = side == 0 ? QRect(bounds.x(), bounds.y(), bounds.width(), top)
                             : QRect(bounds.x(), bounds.y() + top, bounds.width(), bounds.height() - top);
        }
        else {
            int left = bounds.width() * m_Share / 100;
            half = side == 0 ? QRect(bounds.x(), bounds.y(), left, bounds.height())
                             : QRect(bounds.x() + left, bounds.y(), bounds.width() - left, bounds.height());
        }

        // At the even split, the stream is the size of its window, so it's never scaled. Any
        // pixels left over from the alignment are split around it.
        QSize size(half.width() & ~(STREAM_SIZE_ALIGNMENT - 1), half.height() & ~(STREAM_SIZE_ALIGNMENT - 1));
        m_Streams[side].half = half;
        m_Streams[side].windowRect = QRect(half.x() + (half.width() - size.width()) / 2,
                                           half.y() + (half.height() - size.height()) / 2,
                                           size.width(), size.height());

        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Split screen side %d: %s %s at %d,%d (%dx%d)",
                    side, qPrintable(m_Streams[side].hostName), qPrintable(m_Streams[side].appName),
                    m_Streams[side].windowRect.x(), m_Streams[side].windowRect.y(),
                    size.width(), size.height());
    }
}

void SplitScreenController::moveSplit(int side, int percent)
{
    if (side < 0 || side > 1 || percent < 10 || percent > 90) {
        return;
    }

    int share = side == 0 ? percent : 100 - percent;

    // A local game gets no less than its window needs, or it would cover the stream
    int local = localSide();
    if (local == 0) {
        share = qMax(share, m_Streams[0].minShare);
    }
    else if (local == 1) {
        share = qMin(share, 100 - m_Streams[1].minShare);
    }
    if (share == m_Share) {
        return;
    }

    qInfo() << "Split screen: side" << side << "asked for" << percent << "% of the display";
    m_Share = share;
    placeSides();

    // Both windows move, and each stream is scaled to fit its new one. An ended side's
    // backdrop follows its half.
    for (int i = 0; i < 2; i++) {
        sendRect(i);
        if (m_Streams[i].gameWindow != nullptr) {
            m_Streams[i].gameWindow->setRect(m_Streams[i].half);
        }
        if (m_Streams[i].backdrop != nullptr) {
            m_Streams[i].backdrop->setBounds(m_Streams[i].half);
        }
    }

    // The side that grew comes back at its new size
    for (int i = 0; i < 2; i++) {
        checkResolution(i);
    }
}

QSize SplitScreenController::streamSizeFor(int side) const
{
    // Its window's size, or the height asked for in its window's shape. A height below the
    // window's stays at most the window's when the split moves, and one above it (to
    // supersample) stays as asked.
    const Stream& stream = m_Streams[side];
    QSize window = stream.windowRect.size();
    if (stream.height <= 0 || window.isEmpty()) {
        return window;
    }

    int height = stream.supersampled ? stream.height : qMin(stream.height, window.height());
    height &= ~(STREAM_SIZE_ALIGNMENT - 1);
    int width = (int)((qint64)window.width() * height / window.height()) & ~(STREAM_SIZE_ALIGNMENT - 1);
    if (height <= 0 || width <= 0) {
        return window;
    }
    return QSize(width, height);
}

void SplitScreenController::checkResolution(int side)
{
    // The larger side (or both, at an even split) streams at its window's size: it
    // disconnects, leaving the game running, and connects again at that resolution (the host's
    // virtual display follows). The smaller side keeps its resolution and is scaled down.
    Stream& stream = m_Streams[side];
    int share = side == 0 ? m_Share : 100 - m_Share;
    if (share < 50 || !stream.started || stream.finished || stream.reconnecting ||
            stream.socket == nullptr || stream.streamSize == streamSizeFor(side)) {
        return;
    }

    qInfo() << "Split screen side" << side << "reconnecting at" << streamSizeFor(side)
            << "from" << stream.streamSize;
    stream.reconnecting = true;
    sendMessage(stream.socket, QJsonObject { { "reconnect", true } });
}

void SplitScreenController::sendRect(int side)
{
    const Stream& stream = m_Streams[side];
    if (stream.socket == nullptr) {
        return;
    }

    const QRect& rect = stream.windowRect;
    sendMessage(stream.socket, QJsonObject {
        { "rect", QJsonArray { rect.x(), rect.y(), rect.width(), rect.height() } },
        { "share", side == 0 ? m_Share : 100 - m_Share },
    });
}

int SplitScreenController::splitSendRate() const
{
    // The send rate is what this client's network takes in bursts from a host. Both hosts
    // send at once, so each gets half. Without one, each host sends at its own rate.
    int rate = m_Preferences->videoSendRateMbps;
    if (rate <= 0) {
        return 0;
    }
    if (localSide() >= 0) {
        return rate;
    }
    return qMax(MIN_VIDEO_SEND_RATE_MBPS, rate / 2);
}

QStringList SplitScreenController::streamArguments(int side) const
{
    const Stream& stream = m_Streams[side];
    const QRect& rect = stream.windowRect;

    QStringList args = { "stream", stream.host, stream.appName };
    args.append(stream.options);

    // What makes it one side of the split. The bitrate is the one the settings and options
    // chose for the full display, since it would otherwise follow the smaller resolution.
    args << "--resolution" << QString("%1x%2").arg(stream.streamSize.width()).arg(stream.streamSize.height())
         << "--bitrate" << QString::number(stream.bitrateKbps > 0 ? stream.bitrateKbps : m_Preferences->bitrateKbps)
         << "--video-send-rate" << QString::number(splitSendRate())
         << "--display-mode" << "windowed"
         << "--background-gamepad"
         << "--no-mute-on-focus-loss"
         << "--split-rect" << QString("%1,%2,%3,%4").arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height())
         << "--split-side" << QString::number(side)
         << "--split-pipe" << m_Server.serverName()
         << "--split-gamepads" << SplitScreen::formatGamepadList(stream.gamepads)
         << "--split-volume" << QString::number(stream.volume);
    if (!stream.audioDevice.isEmpty()) {
        args << "--split-audio-device" << stream.audioDevice;
    }
    if (!stream.audioOutput.isEmpty()) {
        args << "--split-audio-output" << stream.audioOutput;
    }
    return args;
}

void SplitScreenController::startStreams()
{
    for (int side = 0; side < 2; side++) {
        startStream(side);
    }
}

void SplitScreenController::startStream(int side)
{
    Stream& stream = m_Streams[side];
    if (stream.started) {
        return;
    }
    stream.started = true;
    m_StreamsStarted = true;
    saveSides();

    if (stream.local) {
        startLocalGame(side);
        return;
    }

    QString program = QCoreApplication::applicationFilePath();
    stream.process = new QProcess(this);
    stream.process->setProgram(program);
    stream.process->setArguments(streamArguments(side));
    stream.process->setProcessChannelMode(QProcess::ForwardedChannels);
    connect(stream.process, &QProcess::finished, this, [this, side](int exitCode, QProcess::ExitStatus status) {
        onStreamFinished(side, exitCode, status);
    });

    qInfo() << "Split screen side" << side << "starting:" << program << stream.process->arguments();
    stream.process->start();
    if (!stream.process->waitForStarted(-1)) {
        qWarning() << "Unable to start" << program << ":" << stream.process->errorString();
        stream.finished = true;
        exitIfDone();
        return;
    }

#ifdef Q_OS_WIN32
    // Its window takes the foreground from ours
    AllowSetForegroundWindow((DWORD)stream.process->processId());
#endif

    // A local game keeps the foreground, or it may not read its gamepad
    if (localSide() >= 0 && m_Streams[localSide()].gameWindow != nullptr) {
        m_Streams[localSide()].gameWindow->keepFocusFrom(stream.process->processId(), GAME_FOCUS_MS);
    }

    // The chooser stays where the stream will be until its window is up, and the backdrop
    // goes behind it then
    m_CoverTicks = 0;
    m_CoverTimer.start();
}

int SplitScreenController::localSide() const
{
    return m_Streams[0].local ? 0 : m_Streams[1].local ? 1 : -1;
}

void SplitScreenController::hideGamepads()
{
    int side = localSide();
    if (side < 0 || !m_Streams[side].started || m_Streams[side].finished) {
        return;
    }
    if (!HiddenGamepads::hideAllExcept(m_Streams[side].gamepads)) {
        qWarning() << "Split screen: the local game sees every gamepad (is HidHide installed?)";
    }
}

void SplitScreenController::onLocalGameTooSmall(int side, const QSize& size)
{
    int needed = m_Horizontal ? size.height() : size.width();
    int total = m_Horizontal ? m_DisplayBounds.height() : m_DisplayBounds.width();
    int current = m_Horizontal ? m_Streams[side].half.height() : m_Streams[side].half.width();
    if (needed <= current || total <= 0) {
        return;
    }

    // The menu's next share up that it fits in, or the most there is
    int share = (int)(((qint64)needed * 100 + total - 1) / total);
    share = (share + SHARE_STEP - 1) / SHARE_STEP * SHARE_STEP;
    share = qMin(share, MAX_SHARE);
    qInfo() << "Split screen side" << side << "needs" << share << "% of the display for its game's" << size;
    m_Streams[side].minShare = share;
    moveSplit(side, qMax(share, side == 0 ? m_Share : 100 - m_Share));
}

void SplitScreenController::focusGameForInput(const SDL_Event& event)
{
    bool pressed = event.type == SDL_CONTROLLERBUTTONDOWN;
    if (event.type == SDL_CONTROLLERAXISMOTION) {
        pressed = event.caxis.value > STICK_PUSH || event.caxis.value < -STICK_PUSH;
    }
    int side = localSide();
    if (!pressed || side < 0 || m_Streams[side].gameWindow == nullptr || m_Streams[side].finished) {
        return;
    }

    // Many games ignore gamepads in the background, as when the stream was clicked. Without a
    // gamepad of its own, the stream is played with the keyboard and mouse, which need its
    // window to have the foreground, so it's left alone.
    const Stream& other = m_Streams[1 - side];
    if (other.process == nullptr || other.finished || other.gamepads.isEmpty()) {
        return;
    }
    SDL_JoystickID instanceId = event.type == SDL_CONTROLLERBUTTONDOWN ? event.cbutton.which : event.caxis.which;
    if (m_Streams[side].gamepads.contains(m_XboxGamepads->gamepadId(instanceId))) {
        m_Streams[side].gameWindow->takeFocusFrom(other.process->processId());
    }
}

void SplitScreenController::startLocalGame(int side)
{
    Stream& stream = m_Streams[side];

    // Before it starts, since a game that has a gamepad open keeps it
    hideGamepads();

    if (stream.backdrop == nullptr) {
        stream.backdrop = new SplitSideWindow(stream.half, QString("%1: %2").arg(stream.hostName, stream.appName),
                                              m_XboxGamepads.get(), this);
        connect(stream.backdrop, &SplitSideWindow::resumeRequested, this, [this, side] { resumeStream(side); });
    }
    stream.backdrop->showWaiting(tr("Starting %1...").arg(stream.appName));

    delete stream.gameAudio;
    stream.gameAudio = new GameAudio(stream.audioDevice, stream.audioOutput, this);
    stream.gameAudio->setVolume(stream.volume);

    delete stream.gameWindow;
    stream.gameWindow = new LocalGameWindow(stream.localGame, stream.localArguments, this);
    stream.gameWindow->setRestartSteam(stream.restartSteam);
    stream.gameWindow->setScripts(stream.beforeScript, stream.afterScript);
    connect(stream.gameWindow, &LocalGameWindow::waiting, this, [this, side](const QString& text) {
        m_Streams[side].backdrop->showWaiting(text);
    });
    connect(stream.gameWindow, &LocalGameWindow::placed, this, [this, side] {
        Stream& stream = m_Streams[side];
        stream.backdrop->placeBehindWindow(stream.gameWindow->window());
        stream.gameWindow->focus();
        stream.gameAudio->start(stream.gameWindow->window());
        const Stream& other = m_Streams[1 - side];
        if (other.process != nullptr && !other.finished) {
            stream.gameWindow->keepFocusFrom(other.process->processId(), GAME_FOCUS_MS);
        }
    });
    connect(stream.gameWindow, &LocalGameWindow::focusNeeded, this, [this, side] {
        // Only the stream, which has the foreground, can give it away
        QLocalSocket* socket = m_Streams[1 - side].socket;
        if (socket != nullptr) {
            sendMessage(socket, QJsonObject {
                { "give-focus", QString::number((quintptr)m_Streams[side].gameWindow->window()) },
            });
        }
    });
    connect(stream.gameWindow, &LocalGameWindow::tooSmall, this, [this, side](const QSize& size) {
        onLocalGameTooSmall(side, size);
    });
    connect(stream.gameWindow, &LocalGameWindow::ended, this, [this, side](bool started) {
        onLocalGameEnded(side, started);
    });
    if (!stream.gameWindow->start(stream.half)) {
        onLocalGameEnded(side, false);
        return;
    }

    m_CoverTicks = 0;
    m_CoverTimer.start();
}

void SplitScreenController::onLocalGameEnded(int side, bool started)
{
    Stream& stream = m_Streams[side];
    qInfo() << "Split screen side" << side << (started ? "closed its game" : "couldn't start its game");
    stream.finished = true;
    HiddenGamepads::restore();
    delete stream.gameAudio;
    stream.gameAudio = nullptr;

    const Stream& other = m_Streams[1 - side];
    if (!other.started || !other.finished) {
        stream.backdrop->setEndedText(started ? tr("The game closed.") : tr("The game didn't start."),
                                      started ? tr("Play again") : tr("Try again"),
                                      tr("Press Start or A to play"));
        stream.backdrop->showEnded(stream.gamepads);
    }
    exitIfDone();
}

void SplitScreenController::checkCovered()
{
    // Waiting for every started stream's window, so the desktop never shows
    bool covered = true;
    for (int side = 0; side < 2; side++) {
        Stream& stream = m_Streams[side];
        if (!stream.started || stream.finished || stream.process == nullptr) {
            continue;
        }
        if (!StreamProcess::hasVisibleWindow(stream.process->processId())) {
            covered = false;
            continue;
        }

        // What its half shows if the stream ends
        if (!stream.backdropPlaced) {
            if (stream.backdrop == nullptr) {
                stream.backdrop = new SplitSideWindow(stream.half, QString("%1: %2").arg(stream.hostName, stream.appName),
                                                      m_XboxGamepads.get(), this);
                connect(stream.backdrop, &SplitSideWindow::resumeRequested, this, [this, side] { resumeStream(side); });
            }
            stream.backdropPlaced = stream.backdrop->placeBehind(stream.process->processId());
            if (!stream.backdropPlaced) {
                covered = false;
            }
        }
    }
    if (!covered && ++m_CoverTicks * COVER_INTERVAL_MS < COVER_TIMEOUT_MS) {
        return;
    }
    m_CoverTimer.stop();

    if (m_Selector == nullptr) {
        return;
    }

    if (!m_Selector->isActive()) {
        m_Selector->deleteLater();
        m_Selector = nullptr;
        exitIfDone();
    }
}

void SplitScreenController::exitIfDone()
{
    // Done when no stream is left and the chooser isn't waiting for one
    if (m_Selector != nullptr && m_Selector->isActive()) {
        return;
    }
    for (const Stream& stream : m_Streams) {
        if (stream.started && !stream.finished) {
            return;
        }
    }

    saveSides();
    if (m_Selector != nullptr) {
        m_Selector->closeGamepads();
        m_Selector->hide();
    }

    // The GUI that started us exits too after quit and exit
    QCoreApplication::exit(m_QuittingAll ? StreamProcess::k_ExitCodeQuitAndExit : 0);
}

void SplitScreenController::pumpEvents()
{
    if (m_Selector != nullptr) {
        m_Selector->tick();
    }

    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        handleEvent(event);
    }
    pollXboxGamepads();
}

void SplitScreenController::pollXboxGamepads()
{
    QVector<SDL_Event> events;
    const QVector<SplitXboxGamepads::Gamepad> arrived = m_XboxGamepads->poll(events);
    for (const SplitXboxGamepads::Gamepad& gamepad : arrived) {
        if (m_Selector != nullptr && m_Selector->isActive()) {
            m_Selector->addXboxGamepad(gamepad);
        }
        else {
            assignNewGamepad(gamepad.id);
        }
    }
    for (const SDL_Event& event : std::as_const(events)) {
        handleEvent(event);
    }
}

void SplitScreenController::handleEvent(const SDL_Event& event)
{
    if (m_Selector != nullptr && m_Selector->isActive() && m_Selector->handleEvent(event)) {
        return;
    }
    for (Stream& stream : m_Streams) {
        if (stream.backdrop != nullptr && stream.backdrop->handleEvent(event)) {
            return;
        }
    }

    switch (event.type) {
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERAXISMOTION:
        focusGameForInput(event);
        break;
    case SDL_CONTROLLERDEVICEADDED:
        // Xbox controllers arrive through GameInput instead
        if (m_XboxGamepads->claimsSdlDevice(event.cdevice.which)) {
            break;
        }

        // We don't open gamepads while streaming, just see them arrive (unless a side
        // that ended is asking whether to resume)
        for (Stream& stream : m_Streams) {
            if (stream.backdrop != nullptr) {
                stream.backdrop->addGamepad(event.cdevice.which);
            }
        }
        assignNewGamepad(SplitScreen::gamepadIdForSdlDevice(event.cdevice.which));
        break;
    case SDL_QUIT:
        // Our own window only exists for the chooser
        break;
    }
}

void SplitScreenController::showSelector(bool forStreams)
{
    if (m_Selector != nullptr && m_Selector->isActive()) {
        return;
    }
    if (m_Selector != nullptr) {
        m_CoverTimer.stop();
        delete m_Selector;
        m_Selector = nullptr;
    }

    m_SelectorForStreams = forStreams;
    m_Selector = new GamepadSelector(m_DisplayBounds, m_Horizontal,
                                     QString("%1: %2").arg(m_Streams[0].hostName, m_Streams[0].appName),
                                     QString("%1: %2").arg(m_Streams[1].hostName, m_Streams[1].appName),
                                     m_XboxGamepads.get(), this);
    m_Selector->setSides(m_Sides);
    connect(m_Selector, &GamepadSelector::accepted, this, &SplitScreenController::onSelectorAccepted);
    connect(m_Selector, &GamepadSelector::canceled, this, &SplitScreenController::onSelectorCanceled);

    // Arrivals queued before now are the gamepads it opens itself
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_CONTROLLERDEVICEADDED, SDL_CONTROLLERDEVICEREMOVED);

    // Over the streams, if they're up
    if (!m_Selector->show(forStreams)) {
        delete m_Selector;
        m_Selector = nullptr;
        if (!m_StreamsStarted) {
            startStreams();
        }
        return;
    }
}

void SplitScreenController::onSelectorAccepted()
{
    finishSelector(true);
}

void SplitScreenController::onSelectorCanceled()
{
    finishSelector(false);
}

void SplitScreenController::finishSelector(bool accepted)
{
    if (m_Selector == nullptr || !m_Selector->isActive()) {
        return;
    }

    if (!m_SelectorForStreams) {
        // Before streaming: both sides start together, with their gamepads
        if (accepted) {
            for (int side = 0; side < 2; side++) {
                if (!m_Streams[side].started) {
                    m_Streams[side].gamepads = m_Selector->gamepadsForSide(side);
                }
            }
            m_Sides = m_Selector->sides();
        }
        m_Selector->closeGamepads();

        if (accepted) {
            startStreams();
        }
        else {
            m_CoverTimer.stop();
            m_Selector->hide();
            m_Selector->deleteLater();
            m_Selector = nullptr;
            exitIfDone();
        }
        return;
    }

    // Shown again while streaming: the streams get their gamepads back, maybe changed
    if (accepted) {
        for (int side = 0; side < 2; side++) {
            m_Streams[side].gamepads = m_Selector->gamepadsForSide(side);
        }
        m_Sides = m_Selector->sides();
    }
    m_Selector->closeGamepads();
    m_Selector->hide();
    m_Selector->deleteLater();
    m_Selector = nullptr;
    saveSides();
    for (int side = 0; side < 2; side++) {
        sendGamepads(side);
    }
    hideGamepads();
}

void SplitScreenController::onNewConnection()
{
    while (QLocalSocket* socket = m_Server.nextPendingConnection()) {
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
            for (const QJsonObject& message : readMessages(socket)) {
                onMessage(socket, message);
            }
        });
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    }
}

void SplitScreenController::onMessage(QLocalSocket* socket, const QJsonObject& message)
{
    if (message.contains("hello")) {
        int side = message.value("hello").toInt(-1);
        if (side == 0 || side == 1) {
            m_Streams[side].socket = socket;
            connect(socket, &QObject::destroyed, this, [this, side, socket] {
                if (m_Streams[side].socket == socket) {
                    m_Streams[side].socket = nullptr;
                }
            });

            // Gamepads may have arrived since it started
            sendGamepads(side);

            // And the split may have moved: its share, for the stream menu, and its size if it
            // started before the move
            sendRect(side);
            checkResolution(side);

            if (m_Streams[1 - side].local) {
                sendMessage(socket, QJsonObject { { "game-volume", m_Streams[1 - side].volume } });
            }
        }
        return;
    }

    // Quit and exit started on one side: the other quits at the same time, not once this
    // side's host has finished quitting its app
    if (message.value("quitting").toBool()) {
        for (int side = 0; side < 2; side++) {
            if (m_Streams[side].socket == socket) {
                quitOtherSide(side);
            }
        }
        return;
    }

    // The keyboard's disconnect shortcut on one side ends both
    if (message.value("disconnecting").toBool()) {
        for (int side = 0; side < 2; side++) {
            if (m_Streams[side].socket == socket) {
                disconnectOtherSide(side, message.value("leave-running").toBool());
            }
        }
        return;
    }

    // A stream's menu moves the split
    if (message.contains("split")) {
        for (int side = 0; side < 2; side++) {
            if (m_Streams[side].socket == socket) {
                moveSplit(side, message.value("split").toInt());
            }
        }
        return;
    }

    // A stream's menu changed its volume, for when we start that side again
    if (message.contains("volume")) {
        for (int side = 0; side < 2; side++) {
            if (m_Streams[side].socket == socket) {
                m_Streams[side].volume = qBound(0, message.value("volume").toInt(100), 100);
                saveVolume(side);
            }
        }
        return;
    }

    // Or the local game's
    if (message.contains("game-volume")) {
        int side = localSide();
        if (side >= 0) {
            m_Streams[side].volume = qBound(0, message.value("game-volume").toInt(100), 100);
            saveVolume(side);
            if (m_Streams[side].gameAudio != nullptr) {
                m_Streams[side].gameAudio->setVolume(m_Streams[side].volume);
            }
        }
        return;
    }

    // A stream's menu asks to choose gamepads again
    if (message.value("choose-gamepads").toBool()) {
        for (int side = 0; side < 2; side++) {
            if (m_Streams[side].socket != nullptr) {
                sendMessage(m_Streams[side].socket, QJsonObject { { "gamepads", QJsonArray() } });
            }
        }
        showSelector(true);
    }
}

void SplitScreenController::quitOtherSide(int side)
{
    if (m_QuittingAll) {
        return;
    }
    m_QuittingAll = true;

    Stream& other = m_Streams[1 - side];
    if (other.local) {
        // The game plays on without us
        other.finished = true;
        return;
    }
    if (!other.finished && other.socket != nullptr) {
        qInfo() << "Split screen side" << side << "quit and exited: quitting side" << 1 - side;
        sendMessage(other.socket, QJsonObject { { "quit", true } });
    }
}

void SplitScreenController::disconnectOtherSide(int side, bool leaveAppRunning)
{
    if (m_QuittingAll || m_DisconnectingAll) {
        return;
    }
    m_DisconnectingAll = true;

    Stream& other = m_Streams[1 - side];
    if (other.local) {
        // The game plays on without us
        other.finished = true;
        return;
    }
    if (!other.finished && other.socket != nullptr) {
        qInfo() << "Split screen side" << side << "disconnected both: disconnecting side" << 1 - side;
        sendMessage(other.socket, QJsonObject { { "disconnect", true }, { "leave-running", leaveAppRunning } });
    }
}

void SplitScreenController::onStreamFinished(int side, int exitCode, QProcess::ExitStatus status)
{
    qInfo() << "Split screen side" << side << "ended with" << exitCode << status;
    m_Streams[side].finished = true;

    // Disconnected to come back at its new size (resuming starts it at its window's size)
    if (m_Streams[side].reconnecting) {
        m_Streams[side].reconnecting = false;
        if (status == QProcess::NormalExit && exitCode != StreamProcess::k_ExitCodeQuitAndExit &&
                !m_DisconnectingAll) {
            resumeStream(side);
            return;
        }
    }

    // Quit and exit (Ctrl+Alt+Shift+E) ends both
    int other = 1 - side;
    if (status == QProcess::NormalExit && exitCode == StreamProcess::k_ExitCodeQuitAndExit) {
        quitOtherSide(side);
    }
    // Otherwise, while the other side streams, this half offers to resume
    else if (!m_DisconnectingAll && m_Streams[other].started && !m_Streams[other].finished && m_Streams[side].backdrop != nullptr) {
        m_Streams[side].backdrop->showEnded(m_Streams[side].gamepads);
    }

    exitIfDone();
}

void SplitScreenController::resumeStream(int side)
{
    Stream& stream = m_Streams[side];
    if (!stream.finished) {
        return;
    }

    qInfo() << "Split screen side" << side << "resuming";

    // The stream opens the gamepads, so the backdrop lets go of them first. It goes behind
    // the new stream's window once that's up.
    if (stream.backdrop != nullptr) {
        stream.backdrop->showBlank();
    }
    stream.backdropPlaced = false;
    if (stream.process != nullptr) {
        stream.process->deleteLater();
        stream.process = nullptr;
    }
    stream.started = false;
    stream.finished = false;

    // The split may have moved since the stream started, so it comes back at its window's size
    stream.streamSize = streamSizeFor(side);
    startStream(side);
}

void SplitScreenController::assignNewGamepad(const QString& id)
{
    if (id.isEmpty() || !m_StreamsStarted) {
        return;
    }

    // One we know goes where it went before (each stream picks it up itself)
    if (m_Sides.contains(id)) {
        int side = m_Sides.value(id);
        if (side >= 0 && !m_Streams[side].gamepads.contains(id)) {
            m_Streams[side].gamepads.append(id);
            sendGamepads(side);
        }
        hideGamepads();
        return;
    }

    // A new one goes to the streaming side with fewer, or the first
    bool streaming[2];
    for (int i = 0; i < 2; i++) {
        streaming[i] = m_Streams[i].started && !m_Streams[i].finished;
    }
    if (!streaming[0] && !streaming[1]) {
        return;
    }
    int side = 0;
    if (!streaming[0] || (streaming[1] && m_Streams[1].gamepads.size() < m_Streams[0].gamepads.size())) {
        side = 1;
    }
    qInfo() << "Split screen: new gamepad" << id << "goes to side" << side;
    m_Sides[id] = side;
    m_Streams[side].gamepads.append(id);
    sendGamepads(side);
    hideGamepads();
    saveSides();
}

void SplitScreenController::sendGamepads(int side)
{
    if (m_Streams[side].socket == nullptr) {
        return;
    }

    QJsonArray gamepads;
    for (const QString& id : std::as_const(m_Streams[side].gamepads)) {
        gamepads.append(id);
    }
    sendMessage(m_Streams[side].socket, QJsonObject { { "gamepads", gamepads } });
}

void SplitScreenController::loadSides()
{
    QSettings settings;
    QVariantMap sides = settings.value(SER_GAMEPAD_SIDES).toMap();
    for (auto it = sides.constBegin(); it != sides.constEnd(); ++it) {
        m_Sides[it.key()] = it.value().toInt();
    }
}

void SplitScreenController::saveSides()
{
    QVariantMap sides;
    for (auto it = m_Sides.constBegin(); it != m_Sides.constEnd(); ++it) {
        sides[it.key()] = it.value();
    }
    QSettings settings;
    settings.setValue(SER_GAMEPAD_SIDES, sides);
}

// Each host and local game keeps its volume, whichever side it's on
QString SplitScreenController::volumeKey(int side) const
{
    const Stream& stream = m_Streams[side];
    return stream.local ? "game:" + stream.localGame.id : stream.hostName.toLower();
}

void SplitScreenController::loadVolume(int side)
{
    QVariantMap volumes = QSettings().value(SER_VOLUMES).toMap();
    m_Streams[side].volume = qBound(0, volumes.value(volumeKey(side), 100).toInt(), 100);
}

void SplitScreenController::saveVolume(int side)
{
    QSettings settings;
    QVariantMap volumes = settings.value(SER_VOLUMES).toMap();
    volumes[volumeKey(side)] = m_Streams[side].volume;
    settings.setValue(SER_VOLUMES, volumes);
}

void SplitScreenController::sendMessage(QLocalSocket* socket, const QJsonObject& message)
{
    socket->write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
    socket->flush();
}

QList<QJsonObject> SplitScreenController::readMessages(QLocalSocket* socket)
{
    QList<QJsonObject> messages;
    while (socket->canReadLine()) {
        QByteArray line = socket->readLine().trimmed();
        if (line.isEmpty()) {
            continue;
        }
        QJsonDocument document = QJsonDocument::fromJson(line);
        if (document.isObject()) {
            messages.append(document.object());
        }
    }
    return messages;
}
