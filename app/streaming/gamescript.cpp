#include "gamescript.h"

#include "localgame.h"
#include "path.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>

#include <cstring>
#include <vector>

#ifdef Q_OS_WIN32
#include <Windows.h>
#endif

#define AFTER_GAME_COMMAND "after-game"

// How often to look whether the game is still running, and how long none of its programs can
// be before it has closed (between a launcher and the game)
#define GAME_CHECK_INTERVAL_MS 1000
#define GAME_CLOSED_MS 5000

// How long a game that was just started has to come up, as in LocalGameWindow
#define GAME_START_TIMEOUT_MS 180000

GameScript GameScript::withSize(const QSize& size) const
{
    GameScript script = *this;
    script.arguments.replace("{width}", QString::number(size.width()), Qt::CaseInsensitive);
    script.arguments.replace("{height}", QString::number(size.height()), Qt::CaseInsensitive);
    return script;
}

bool GameScript::isAfterGameCommand(int argc, char* argv[])
{
    return argc > 1 && strcmp(argv[1], AFTER_GAME_COMMAND) == 0;
}

#ifdef Q_OS_WIN32

// PowerShell 7 where it's installed, or the one in Windows
static QString powerShell()
{
    QString program = QStandardPaths::findExecutable("pwsh");
    if (program.isEmpty()) {
        program = QStandardPaths::findExecutable("pwsh", { qEnvironmentVariable("ProgramFiles") + "/PowerShell/7" });
    }
    if (program.isEmpty()) {
        program = qEnvironmentVariable("SystemRoot") + "/System32/WindowsPowerShell/v1.0/powershell.exe";
    }
    return QDir::toNativeSeparators(program);
}

void* GameScript::start(const QString& name, const QString& outputDir) const
{
    // The typographic quotes end a string in PowerShell too
    static const QRegularExpression k_Quotes("(['\\x{2018}-\\x{201B}])");
    QString quotedPath = path;
    quotedPath.replace(k_Quotes, "\\1\\1");

    // As a command rather than with -File, which takes no arrays, single quotes or variables.
    // Encoded, so nothing in it needs quoting for the command line.
    QString command = "$ProgressPreference = 'SilentlyContinue'\n"
                      "if ($PSStyle) { $PSStyle.OutputRendering = 'PlainText' }\n"
                      "[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding $false\n"
                      "& '" + quotedPath + "' " + arguments + "\n"
                      "$ok = $?\n"
                      "if ($LASTEXITCODE) { exit $LASTEXITCODE }\n"
                      "if (!$ok) { exit 1 }\n";
    QByteArray encoded = QByteArray((const char*)command.utf16(), command.size() * 2).toBase64();
    QString program = powerShell();
    QString commandLine = "\"" + program + "\" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass "
                          "-OutputFormat Text -EncodedCommand " + QString::fromLatin1(encoded);
    QString workingDir = QDir::toNativeSeparators(QFileInfo(path).absolutePath());

    QString outputPath = QDir::toNativeSeparators(QDir(outputDir.isEmpty() ? Path::getLogDir() : outputDir).filePath("GameScript-" + name + ".log"));
    SECURITY_ATTRIBUTES inheritable = { sizeof(inheritable), nullptr, TRUE };
    HANDLE output = CreateFileW((LPCWSTR)outputPath.utf16(), GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                &inheritable, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output == INVALID_HANDLE_VALUE) {
        qWarning() << "Unable to write" << outputPath << ":" << GetLastError();
    }

    // It inherits that file and nothing else of ours
    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = sizeof(startup);
    std::vector<char> attributes;
    DWORD flags = CREATE_NO_WINDOW;
    BOOL inherit = FALSE;
    if (output != INVALID_HANDLE_VALUE) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        attributes.resize(size);
        auto list = (LPPROC_THREAD_ATTRIBUTE_LIST)attributes.data();
        if (InitializeProcThreadAttributeList(list, 1, 0, &size)) {
            startup.lpAttributeList = list;
            if (UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &output, sizeof(output),
                                          nullptr, nullptr)) {
                startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
                startup.StartupInfo.hStdOutput = output;
                startup.StartupInfo.hStdError = output;
                flags |= EXTENDED_STARTUPINFO_PRESENT;
                inherit = TRUE;
            }
        }
    }

    qInfo() << "Running the script" << name << "the game:" << path << arguments << "with" << program
            << "and its output in" << outputPath;
    PROCESS_INFORMATION process = {};
    std::vector<wchar_t> commandLineBuffer(commandLine.size() + 1);
    commandLine.toWCharArray(commandLineBuffer.data());
    BOOL started = CreateProcessW((LPCWSTR)program.utf16(), commandLineBuffer.data(), nullptr, nullptr, inherit, flags,
                                  nullptr, QFileInfo::exists(workingDir) ? (LPCWSTR)workingDir.utf16() : nullptr,
                                  &startup.StartupInfo, &process);
    if (!started) {
        qWarning() << "Unable to run the script:" << GetLastError();
    }

    if (startup.lpAttributeList != nullptr) {
        DeleteProcThreadAttributeList(startup.lpAttributeList);
    }
    if (output != INVALID_HANDLE_VALUE) {
        CloseHandle(output);
    }
    if (process.hThread != nullptr) {
        CloseHandle(process.hThread);
    }
    return process.hProcess;
}

bool GameScript::startAfterGame(const QString& installDir, qint64 waitForPid, bool starting) const
{
    qInfo() << "Leaving the script after the game to a process of its own:" << path;
    return QProcess::startDetached(QCoreApplication::applicationFilePath(),
                                   { AFTER_GAME_COMMAND, installDir, QString::number(waitForPid),
                                     starting ? "1" : "0", Path::getLogDir(), path, arguments });
}

int GameScript::runAfterGame(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 8) {
        return 1;
    }
    const QString installDir = args[2];
    const DWORD waitForPid = args[3].toUInt();
    const bool starting = args[4] == "1";
    const GameScript script = { args[6], args[7] };

    HANDLE process = waitForPid != 0 ? OpenProcess(SYNCHRONIZE, FALSE, waitForPid) : nullptr;
    if (process != nullptr) {
        WaitForSingleObject(process, INFINITE);
        CloseHandle(process);
    }

    QElapsedTimer lastSeen;
    lastSeen.start();
    bool seen = !starting;
    while (lastSeen.elapsed() < (seen ? GAME_CLOSED_MS : GAME_START_TIMEOUT_MS)) {
        if (LocalGame::isRunningFrom(installDir)) {
            seen = true;
            lastSeen.start();
        }
        QThread::msleep(GAME_CHECK_INTERVAL_MS);
    }

    HANDLE running = script.start("after", args[5]);
    if (running == nullptr) {
        return 1;
    }
    CloseHandle(running);
    return 0;
}

#else

void* GameScript::start(const QString&, const QString&) const { return nullptr; }
bool GameScript::startAfterGame(const QString&, qint64, bool) const { return false; }
int GameScript::runAfterGame(int, char*[]) { return 1; }

#endif
