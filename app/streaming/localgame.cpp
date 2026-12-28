#include "localgame.h"

#include "playnitelibrary.h"
#include "splitscreen.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>

#include <algorithm>

#ifdef Q_OS_WIN32
#include <Windows.h>
#include <TlHelp32.h>
#endif

#define TICK_MS 250

// How long a game has to show a window. Steam itself may have to start and update first.
#define START_TIMEOUT_MS 180000

// How long Steam has to close before the game is started anyway
#define STEAM_CLOSE_TIMEOUT_MS 30000

// How long a game can be without a window, between a launcher and the game or two of its own
// windows: with none of its processes left, and with some
#define EXIT_GRACE_MS 3000
#define WINDOWLESS_TIMEOUT_MS 15000

// How often a window is moved from the same place before we leave it there
#define MAX_ATTEMPTS 8

// And before we take its size to be the smallest the game has
#define TOO_SMALL_ATTEMPTS 4

// Smaller windows are splash screens and helpers
#define MIN_WINDOW_SIZE 200

// Executables added by hand
#define SER_ADDED_GAMES "splitscreen/addedgames"

// Tools that Steam lists like games
static const QStringList k_SteamTools = {
    "228980",   // Steamworks Common Redistributables
    "250820",   // SteamVR
    "367670",   // Controller Companion
    "993090",   // Lossless Scaling
};

static QString readTextFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

// The values with this key in Valve's text format, in order
static QStringList vdfValues(const QString& text, const QString& key)
{
    QStringList values;
    QRegularExpression pattern("\"" + QRegularExpression::escape(key) + "\"[ \\t]+\"((?:[^\"\\\\]|\\\\.)*)\"",
                               QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatchIterator it = pattern.globalMatch(text);
    while (it.hasNext()) {
        values.append(it.next().captured(1).replace("\\\\", "\\").replace("\\\"", "\""));
    }
    return values;
}

static QString steamExecutable()
{
#ifdef Q_OS_WIN32
    QString path = QSettings("HKEY_CURRENT_USER\\Software\\Valve\\Steam", QSettings::NativeFormat)
            .value("SteamExe").toString();
    return QFile::exists(path) ? path : QString();
#else
    return QString();
#endif
}

static QString nativeDir(const QString& path)
{
    return QDir::toNativeSeparators(QDir::cleanPath(path)) + QDir::separator();
}

static void sortByName(QList<LocalGame>& games)
{
    std::sort(games.begin(), games.end(), [](const LocalGame& a, const LocalGame& b) {
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
}

QList<LocalGame> LocalGame::steamGames()
{
    QList<LocalGame> games;
    QString steam = steamExecutable();
    if (steam.isEmpty()) {
        return games;
    }

    QString steamDir = QFileInfo(steam).absolutePath();
    QStringList libraries = vdfValues(readTextFile(steamDir + "/steamapps/libraryfolders.vdf"), "path");
    if (libraries.isEmpty()) {
        libraries.append(steamDir);
    }

    QStringList ids;
    for (const QString& library : std::as_const(libraries)) {
        QDir dir(library + "/steamapps");
        const QStringList manifests = dir.entryList({ "appmanifest_*.acf" }, QDir::Files);
        for (const QString& manifest : manifests) {
            QString text = readTextFile(dir.filePath(manifest));
            QString appId = vdfValues(text, "appid").value(0);
            QString name = vdfValues(text, "name").value(0);
            QString installDir = vdfValues(text, "installdir").value(0);
            bool installed = vdfValues(text, "StateFlags").value(0).toInt() & 4;
            if (!installed || appId.isEmpty() || name.isEmpty() || installDir.isEmpty() ||
                    k_SteamTools.contains(appId) || ids.contains(appId)) {
                continue;
            }
            ids.append(appId);
            games.append({ "steam:" + appId, name, nativeDir(dir.filePath("common/" + installDir)) });
        }
    }

    sortByName(games);
    return games;
}

static LocalGame executableGame(const QString& path)
{
    QFileInfo info(path);
    if (!path.endsWith(".exe", Qt::CaseInsensitive) || !info.isAbsolute() || !info.isFile()) {
        return LocalGame();
    }
    return { QDir::toNativeSeparators(info.absoluteFilePath()), info.completeBaseName(), nativeDir(info.absolutePath()) };
}

QList<LocalGame> LocalGame::all()
{
    QList<LocalGame> games = steamGames();
    const auto hasGame = [&games](const QString& id, const QString& installDir) {
        return std::any_of(games.cbegin(), games.cend(), [&](const LocalGame& game) {
            return game.id == id || game.installDir.compare(installDir, Qt::CaseInsensitive) == 0;
        });
    };

    const QList<PlayniteLibrary::Game> playniteGames = PlayniteLibrary::installedGames();
    for (const PlayniteLibrary::Game& game : playniteGames) {
        // Playnite lists Steam's games too, which we start without it
        QString installDir = nativeDir(game.installDir);
        if ((game.steamAppId.isEmpty() || !k_SteamTools.contains(game.steamAppId)) &&
                !hasGame("steam:" + game.steamAppId, installDir) && QDir(installDir).exists()) {
            games.append({ "playnite:" + game.id, game.name, installDir });
        }
    }

    const QStringList added = QSettings().value(SER_ADDED_GAMES).toStringList();
    for (const QString& path : added) {
        LocalGame game = executableGame(path);
        if (game.isValid()) {
            games.append(game);
        }
    }

    sortByName(games);
    return games;
}

LocalGame LocalGame::add(const QString& path)
{
    LocalGame game = executableGame(path);
    if (game.isValid()) {
        QSettings settings;
        QStringList added = settings.value(SER_ADDED_GAMES).toStringList();
        if (!added.contains(game.id, Qt::CaseInsensitive)) {
            added.append(game.id);
            settings.setValue(SER_ADDED_GAMES, added);
        }
    }
    return game;
}

LocalGame LocalGame::find(const QString& game)
{
    LocalGame executable = executableGame(game);
    if (executable.isValid()) {
        return executable;
    }

    const QList<LocalGame> games = all();
    for (const LocalGame& candidate : games) {
        if (candidate.id == game || candidate.id == "steam:" + game) {
            return candidate;
        }
    }
    for (const LocalGame& candidate : games) {
        if (candidate.name.compare(game, Qt::CaseInsensitive) == 0) {
            return candidate;
        }
    }
    return LocalGame();
}

#ifdef Q_OS_WIN32
// The last script that ran after a game, while it may still be running. The next one waits.
static HANDLE s_AfterScript;
#endif

LocalGameWindow::LocalGameWindow(const LocalGame& game, const QStringList& arguments, QObject* parent)
    : QObject(parent),
      m_Game(game),
      m_Arguments(arguments),
      m_Script(nullptr),
      m_ScriptIsBefore(false),
      m_AfterDue(false),
      m_Launched(false),
      m_RestartSteam(false),
      m_SteamProcess(nullptr),
      m_Window(nullptr),
      m_Placed(false),
      m_EverPlaced(false),
      m_Attempts(0),
      m_OriginalStyle(0),
      m_FocusPid(0),
      m_FocusMs(0)
{
    m_Timer.setInterval(TICK_MS);
    connect(&m_Timer, &QTimer::timeout, this, &LocalGameWindow::tick);
}

bool LocalGameWindow::start(const QRect& rect)
{
    m_Rect = rect;
    m_WindowlessTime.start();

    if (isRunning()) {
        qInfo() << m_Game.name << "is already running";
    }
    else {
#ifdef Q_OS_WIN32
        if (s_AfterScript != nullptr) {
            m_Script = s_AfterScript;
            s_AfterScript = nullptr;
            m_ScriptIsBefore = false;
            emit waiting(tr("Waiting for the last script..."));
        }
#endif
        if (m_Script == nullptr && !runBefore() && !launchOrCloseSteam()) {
            runAfter();
            return false;
        }
    }

    m_Timer.start();
    return true;
}

void LocalGameWindow::setScripts(const GameScript& before, const GameScript& after)
{
    m_Before = before;
    m_After = after;
}

// False if there's nothing to wait for
bool LocalGameWindow::runBefore()
{
    m_AfterDue = m_After.isSet();
    if (!m_Before.isSet()) {
        return false;
    }
    m_Script = m_Before.withSize(m_Rect.size()).start("before");
    m_ScriptIsBefore = true;
    if (m_Script == nullptr) {
        return false;
    }
    emit waiting(tr("Running %1...").arg(QFileInfo(m_Before.path).fileName()));
    return true;
}

bool LocalGameWindow::launchOrCloseSteam()
{
    if (m_RestartSteam && m_Game.isSteamGame() && closeSteam()) {
        emit waiting(tr("Restarting Steam..."));
        return true;
    }
    return launch();
}

void LocalGameWindow::end(bool started)
{
    m_Timer.stop();
    runAfter();
    emit ended(started);
}

bool LocalGameWindow::launch()
{
    emit waiting(tr("Starting %1...").arg(m_Game.name));

    // Through Steam rather than its executable, for the launch options set there (which is how
    // mod loaders are started)
    QString program = m_Game.id;
    QStringList gameArguments = m_Arguments;
    for (QString& argument : gameArguments) {
        argument.replace("{width}", QString::number(m_Rect.width()), Qt::CaseInsensitive);
        argument.replace("{height}", QString::number(m_Rect.height()), Qt::CaseInsensitive);
    }
    QStringList arguments = gameArguments;
    QString workingDir = m_Game.installDir;
    if (m_Game.isSteamGame()) {
        program = steamExecutable();
        arguments = QStringList { "-silent", "-applaunch", m_Game.id.mid(6) } + gameArguments;
        workingDir = QFileInfo(program).absolutePath();
    }
    else if (m_Game.id.startsWith("playnite:")) {
        program = PlayniteLibrary::executable();
        arguments = QStringList { "--uridata", "playnite://playnite/start/" + m_Game.id.mid(9) };
        workingDir = QFileInfo(program).absolutePath();
    }
    qInfo() << "Starting" << m_Game.name << ":" << program << arguments;
    if (program.isEmpty() || !QProcess::startDetached(program, arguments, workingDir)) {
        qWarning() << "Unable to start" << m_Game.name;
        return false;
    }
    m_Launched = true;
    m_WindowlessTime.start();
    return true;
}

bool LocalGame::usesSteamInput() const
{
    if (!isSteamGame()) {
        return false;
    }

    // Beside the game, or in a folder of their own there. Others have theirs only in Steam's
    // own data, which we don't read.
    static const QRegularExpression k_Layout("^(config_\\d+_controller_.+|game_actions_\\d+)\\.vdf$",
                                             QRegularExpression::CaseInsensitiveOption);
    QStringList dirs = { installDir };
    const QStringList subDirs = QDir(installDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& subDir : subDirs) {
        dirs.append(QDir(installDir).filePath(subDir));
    }
    for (const QString& dir : dirs) {
        if (!QDir(dir).entryList({ "*.vdf" }, QDir::Files).filter(k_Layout).isEmpty()) {
            return true;
        }
    }
    return false;
}

void LocalGameWindow::setRect(const QRect& rect)
{
    m_Rect = rect;
    m_RefusedRect = QRect();
    m_Attempts = 0;
    if (m_Window != nullptr) {
        fit();
    }
}

void LocalGameWindow::keepFocusFrom(qint64 pid, int durationMs)
{
    m_FocusPid = pid;
    m_FocusMs = durationMs;
    m_FocusTime.start();
}

#ifdef Q_OS_WIN32

static QRect windowRect(HWND window)
{
    RECT rect;
    return GetWindowRect(window, &rect) ?
                QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top) : QRect();
}

static bool runsFrom(DWORD pid, const QString& dir)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == nullptr) {
        return false;
    }
    wchar_t path[1024];
    DWORD length = ARRAYSIZE(path);
    bool found = QueryFullProcessImageNameW(process, 0, path, &length);
    CloseHandle(process);
    return found && QString::fromWCharArray(path, length).startsWith(dir, Qt::CaseInsensitive);
}

namespace {
struct GameWindowSearch {
    QString dir;
    QHash<DWORD, bool> pids;        // whether each process is the game's
    HWND best;
    qint64 bestArea;
};
}

static BOOL CALLBACK findGameWindow(HWND window, LPARAM param)
{
    auto search = (GameWindowSearch*)param;
    if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) != nullptr ||
            (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    auto it = search->pids.find(pid);
    if (it == search->pids.end()) {
        it = search->pids.insert(pid, runsFrom(pid, search->dir));
    }
    if (!*it) {
        return TRUE;
    }

    // A console (a mod loader's) counts as its program's window
    wchar_t className[64] = {};
    GetClassNameW(window, className, ARRAYSIZE(className));
    if (wcscmp(className, L"ConsoleWindowClass") == 0 || wcscmp(className, L"PseudoConsoleWindow") == 0) {
        return TRUE;
    }

    // Minimized ones have no size to go by
    QSize size = windowRect(window).size();
    qint64 area = (qint64)size.width() * size.height();
    if (!IsIconic(window) && (size.width() < MIN_WINDOW_SIZE || size.height() < MIN_WINDOW_SIZE)) {
        return TRUE;
    }
    if (search->best == nullptr || area > search->bestArea) {
        search->best = window;
        search->bestArea = area;
    }
    return TRUE;
}

void* LocalGameWindow::findWindow() const
{
    GameWindowSearch search = { m_Game.installDir, {}, nullptr, 0 };
    EnumWindows(findGameWindow, (LPARAM)&search);
    return search.best;
}

bool LocalGame::isRunningFrom(const QString& dir)
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool running = false;
    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !running; more = Process32NextW(snapshot, &entry)) {
        running = runsFrom(entry.th32ProcessID, dir);
    }
    CloseHandle(snapshot);
    return running;
}

bool LocalGameWindow::isRunning() const
{
    return LocalGame::isRunningFrom(m_Game.installDir);
}

// Whether the game still has to wait for a script, moving on once it has ended
bool LocalGameWindow::waitForScript()
{
    if (m_Script == nullptr) {
        return false;
    }
    if (WaitForSingleObject(m_Script, 0) != WAIT_OBJECT_0) {
        return true;
    }

    DWORD exitCode = 0;
    GetExitCodeProcess(m_Script, &exitCode);
    CloseHandle(m_Script);
    m_Script = nullptr;

    // Programs a script runs leave their exit codes behind, so one that isn't 0 doesn't have to
    // mean that it failed
    if (m_ScriptIsBefore) {
        qInfo() << "The script before the game ended with" << (int)exitCode;
    }
    else if (runBefore()) {
        return true;
    }
    if (!launchOrCloseSteam()) {
        end(false);
        return true;
    }
    return m_SteamProcess == nullptr;
}

// Now, or once the game has closed if it's still running
void LocalGameWindow::runAfter()
{
    if (!m_AfterDue) {
        return;
    }
    m_AfterDue = false;

    GameScript script = m_After.withSize(m_Rect.size());
    const bool starting = m_Launched && !m_EverPlaced;
    if (m_Script != nullptr || isRunning() || (starting && m_WindowlessTime.elapsed() < START_TIMEOUT_MS)) {
        script.startAfterGame(m_Game.installDir, m_Script != nullptr ? GetProcessId(m_Script) : 0, starting);
        return;
    }
    if (s_AfterScript != nullptr) {
        CloseHandle(s_AfterScript);
    }
    s_AfterScript = script.start("after");
}

LocalGameWindow::~LocalGameWindow()
{
    if (m_Script != nullptr) {
        CloseHandle(m_Script);
    }
    if (m_SteamProcess != nullptr) {
        CloseHandle(m_SteamProcess);
    }
}

// False if it isn't running, or has to stay
bool LocalGameWindow::closeSteam()
{
    QString steam = steamExecutable();
    QSettings settings("HKEY_CURRENT_USER\\Software\\Valve\\Steam", QSettings::NativeFormat);
    DWORD pid = settings.value("ActiveProcess/pid").toUInt();
    if (steam.isEmpty() || pid == 0 || !runsFrom(pid, nativeDir(QFileInfo(steam).absolutePath()))) {
        return false;
    }
    if (settings.value("RunningAppID").toUInt() != 0) {
        qWarning() << "Not restarting Steam, as it's running another game:" << settings.value("RunningAppID").toUInt();
        return false;
    }

    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (process == nullptr) {
        qWarning() << "Unable to watch Steam:" << GetLastError();
        return false;
    }
    qInfo() << "Restarting Steam, so it lets go of the hidden gamepads";
    if (!QProcess::startDetached(steam, { "-shutdown" }, QFileInfo(steam).absolutePath())) {
        CloseHandle(process);
        return false;
    }
    m_SteamProcess = process;
    m_SteamCloseTime.start();
    return true;
}

void LocalGameWindow::tick()
{
    if (waitForScript()) {
        return;
    }

    if (m_SteamProcess != nullptr) {
        bool closed = WaitForSingleObject(m_SteamProcess, 0) == WAIT_OBJECT_0;
        if (!closed && m_SteamCloseTime.elapsed() < STEAM_CLOSE_TIMEOUT_MS) {
            return;
        }
        if (closed) {
            qInfo() << "Steam closed after" << m_SteamCloseTime.elapsed() << "ms";
        }
        else {
            qWarning() << "Steam didn't close, so games can still get the hidden gamepads from it";
        }
        CloseHandle(m_SteamProcess);
        m_SteamProcess = nullptr;
        if (!launch()) {
            end(false);
            return;
        }
    }

    HWND window = (HWND)m_Window;
    if (window != nullptr && (!IsWindow(window) || !IsWindowVisible(window))) {
        m_Window = nullptr;
        m_WindowlessTime.start();
    }

    if (m_Window == nullptr) {
        void* found = findWindow();
        if (found != nullptr) {
            adoptWindow(found);
        }
        else {
            qint64 elapsed = m_WindowlessTime.elapsed();
            if (m_EverPlaced ? (elapsed > WINDOWLESS_TIMEOUT_MS || (elapsed > EXIT_GRACE_MS && !isRunning())) :
                               elapsed > START_TIMEOUT_MS) {
                end(m_EverPlaced);
            }
            return;
        }
    }

    fit();

    if (m_FocusPid != 0) {
        if (m_FocusTime.elapsed() > m_FocusMs) {
            m_FocusPid = 0;
        }
        else {
            takeFocusFrom(m_FocusPid);
        }
    }
}

void LocalGameWindow::takeFocusFrom(qint64 pid)
{
    DWORD foregroundPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
    if (m_Window != nullptr && foregroundPid == (DWORD)pid) {
        emit focusNeeded();
    }
}

void LocalGameWindow::adoptWindow(void* window)
{
    m_Window = window;
    m_Placed = false;
    m_RefusedRect = QRect();
    m_Attempts = 0;
    m_OriginalStyle = GetWindowLongPtrW((HWND)window, GWL_STYLE);
    m_OriginalRect = windowRect((HWND)window);

    wchar_t title[128] = {};
    InternalGetWindowText((HWND)window, title, ARRAYSIZE(title));
    qInfo() << m_Game.name << "has the window" << QString::fromWCharArray(title) << "at" << m_OriginalRect;
}

void LocalGameWindow::fit()
{
    HWND window = (HWND)m_Window;
    if (window == nullptr || IsIconic(window)) {
        return;
    }

    const LONG_PTR frame = WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    QRect rect = windowRect(window);
    bool fits = rect == m_Rect && !(style & frame) && !IsZoomed(window);

    // Some games keep their own size whatever we do
    if (!fits && rect == m_RefusedRect && m_Attempts >= MAX_ATTEMPTS) {
        fits = true;
    }

    if (!fits) {
        // Changing the style waits for the game, which may be busy loading
        DWORD_PTR result;
        if (!SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 50, &result)) {
            return;
        }

        if (rect != m_RefusedRect) {
            m_RefusedRect = rect;
            m_Attempts = 0;
        }
        if (++m_Attempts == 1) {
            qInfo() << "Moving" << m_Game.name << "from" << rect << "to" << m_Rect;
        }
        else if (m_Attempts == MAX_ATTEMPTS) {
            qWarning() << m_Game.name << "keeps its window at" << rect;
        }

        if (IsZoomed(window)) {
            ShowWindowAsync(window, SW_SHOWNOACTIVATE);
        }
        if (style & frame) {
            SetWindowLongPtrW(window, GWL_STYLE, style & ~frame);
        }
        if (!SetWindowPos(window, nullptr, m_Rect.x(), m_Rect.y(), m_Rect.width(), m_Rect.height(),
                          SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS) && m_Attempts == 1) {
            // Access denied for a game run as administrator
            qWarning() << "Unable to move" << m_Game.name << ":" << GetLastError();
        }

        // Last, since this can change where it goes
        if (m_Attempts == TOO_SMALL_ATTEMPTS &&
                (rect.width() > m_Rect.width() || rect.height() > m_Rect.height())) {
            emit tooSmall(rect.size());
        }
        return;
    }

    if (!m_Placed) {
        m_Placed = true;
        m_EverPlaced = true;
        SplitScreen::markWindowFullScreen(window);
        emit placed();
    }
}

void LocalGameWindow::focus()
{
    HWND window = (HWND)m_Window;
    if (window != nullptr && GetForegroundWindow() != window) {
        SetForegroundWindow(window);
    }
}

void LocalGameWindow::release()
{
    m_Timer.stop();
    runAfter();
    HWND window = (HWND)m_Window;
    m_Window = nullptr;
    if (window == nullptr || !IsWindow(window)) {
        return;
    }

    SplitScreen::markWindowFullScreen(window, false);
    DWORD_PTR result;
    if (SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 200, &result)) {
        SetWindowLongPtrW(window, GWL_STYLE, (LONG_PTR)m_OriginalStyle);
        SetWindowPos(window, nullptr, m_OriginalRect.x(), m_OriginalRect.y(), m_OriginalRect.width(), m_OriginalRect.height(),
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
    }
}

#else

void* LocalGameWindow::findWindow() const { return nullptr; }
bool LocalGameWindow::isRunning() const { return false; }
bool LocalGame::isRunningFrom(const QString&) { return false; }
bool LocalGameWindow::waitForScript() { return false; }
void LocalGameWindow::runAfter() {}
LocalGameWindow::~LocalGameWindow() {}
bool LocalGameWindow::closeSteam() { return false; }
void LocalGameWindow::tick() {}
void LocalGameWindow::adoptWindow(void*) {}
void LocalGameWindow::fit() {}
void LocalGameWindow::focus() {}
void LocalGameWindow::takeFocusFrom(qint64) {}
void LocalGameWindow::release() {}

#endif
