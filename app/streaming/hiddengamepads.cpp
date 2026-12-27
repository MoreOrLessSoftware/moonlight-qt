#include "hiddengamepads.h"

#include "splitscreen.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSettings>
#include <QVariantMap>

#ifdef Q_OS_WIN32
#include <Windows.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>
#include <vector>
#endif

// What we changed: "pid" (whose it is), "devices" we hid, "app" we allowed, and "cloak" if we
// turned hiding on
#define SER_HIDDEN "splitscreen/hiddengamepads"

#define CLI_TIMEOUT_MS 5000

#ifdef Q_OS_WIN32

static QString cliPath()
{
    QString dir = QSettings("HKEY_LOCAL_MACHINE\\SOFTWARE\\Nefarius Software Solutions e.U.\\HidHide",
                            QSettings::Registry64Format).value("Path").toString();
    if (dir.isEmpty()) {
        return QString();
    }
    QString path = QDir(dir).filePath("x64/HidHideCLI.exe");
    return QFile::exists(path) ? path : QString();
}

static bool runCli(const QStringList& arguments, QStringList* output = nullptr)
{
    // It also takes commands from its standard input, and waits for it to end
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(cliPath(), arguments);
    if (!process.waitForFinished(CLI_TIMEOUT_MS)) {
        qWarning() << "HidHideCLI didn't finish:" << process.errorString();
        process.kill();
        process.waitForFinished(1000);
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        qWarning() << "HidHideCLI failed with" << process.exitCode() << process.readAllStandardError().trimmed();
        return false;
    }
    if (output != nullptr) {
        *output = QString::fromLocal8Bit(process.readAllStandardOutput()).split('\n');
        for (QString& line : *output) {
            line = line.trimmed();
        }
    }
    return true;
}

// The quoted values of one of its commands in its output
static QStringList cliValues(const QStringList& output, const QString& command)
{
    QStringList values;
    for (const QString& line : output) {
        if (line.startsWith(command + " \"") && line.endsWith('"')) {
            values.append(line.mid(command.size() + 2, line.size() - command.size() - 3));
        }
    }
    return values;
}

// Where this program really is. HidHide doesn't recognize it by a path through a junction or
// symbolic link, which is what applicationFilePath() gives when it was started by one.
static QString ownPath()
{
    wchar_t path[1024];
    DWORD length = ARRAYSIZE(path);
    if (QueryFullProcessImageNameW(GetCurrentProcess(), 0, path, &length)) {
        return QString::fromWCharArray(path, length);
    }
    return QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
}

// The HID devices that are gamepads and don't belong to one of these
static QStringList gamepadDevicesExcept(const QStringList& visibleIds)
{
    QStringList devices;
    ULONG length = 0;
    const ULONG flags = CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT;
    if (CM_Get_Device_ID_List_SizeW(&length, L"HID", flags) != CR_SUCCESS || length == 0) {
        return devices;
    }
    std::vector<wchar_t> ids(length);
    if (CM_Get_Device_ID_ListW(L"HID", ids.data(), length, flags) != CR_SUCCESS) {
        return devices;
    }

    for (wchar_t* id = ids.data(); *id != 0; id += wcslen(id) + 1) {
        DEVINST device;
        if (CM_Locate_DevNodeW(&device, id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) {
            continue;
        }

        DEVPROPTYPE type;
        ULONG size = 0;
        CM_Get_DevNode_PropertyW(device, &DEVPKEY_Device_HardwareIds, &type, nullptr, &size, 0);
        std::vector<wchar_t> hardwareIds(size / sizeof(wchar_t) + 2);
        if (size == 0 || CM_Get_DevNode_PropertyW(device, &DEVPKEY_Device_HardwareIds, &type,
                                                  (PBYTE)hardwareIds.data(), &size, 0) != CR_SUCCESS) {
            continue;
        }
        bool gamepad = false;
        for (wchar_t* hardwareId = hardwareIds.data(); *hardwareId != 0; hardwareId += wcslen(hardwareId) + 1) {
            gamepad = gamepad || _wcsicmp(hardwareId, L"HID_DEVICE_SYSTEM_GAME") == 0;
        }
        if (!gamepad) {
            continue;
        }

        GUID container;
        size = sizeof(container);
        if (CM_Get_DevNode_PropertyW(device, &DEVPKEY_Device_ContainerId, &type, (PBYTE)&container, &size, 0) == CR_SUCCESS &&
                visibleIds.contains(SplitScreen::gamepadIdForContainer(&container), Qt::CaseInsensitive)) {
            continue;
        }
        devices.append(QString::fromWCharArray(id));
    }
    return devices;
}

static bool undo(const QVariantMap& changes)
{
    QStringList arguments;
    for (const QString& device : changes.value("devices").toStringList()) {
        arguments << "--dev-unhide" << device;
    }
    QString app = changes.value("app").toString();
    if (!app.isEmpty()) {
        arguments << "--app-unreg" << app;
    }
    if (changes.value("cloak").toBool()) {
        arguments << "--cloak-off";
    }
    return arguments.isEmpty() || runCli(arguments);
}

bool HiddenGamepads::isAvailable()
{
    return !cliPath().isEmpty();
}

bool HiddenGamepads::hideAllExcept(const QStringList& visibleIds)
{
    if (!isAvailable()) {
        return false;
    }

    QStringList output;
    if (!runCli({ "--cloak-state", "--inv-state", "--app-list", "--dev-list" }, &output)) {
        return false;
    }
    if (output.contains("--inv-on")) {
        // Its list then has the programs that don't see them
        qWarning() << "HidHide's application list is inverted, so gamepads can't be hidden";
        return false;
    }

    QSettings settings;
    QVariantMap changes = settings.value(SER_HIDDEN).toMap();
    QStringList ours = changes.value("devices").toStringList();
    const QStringList hidden = cliValues(output, "--dev-hide");
    const QStringList wanted = gamepadDevicesExcept(visibleIds);

    QStringList arguments;
    QString app = ownPath();
    if (!cliValues(output, "--app-reg").contains(app, Qt::CaseInsensitive)) {
        arguments << "--app-reg" << app;
        changes["app"] = app;
    }
    for (const QString& device : wanted) {
        if (!hidden.contains(device, Qt::CaseInsensitive)) {
            arguments << "--dev-hide" << device;
            ours.append(device);
        }
    }
    const QStringList before = ours;
    for (const QString& device : before) {
        if (!wanted.contains(device, Qt::CaseInsensitive)) {
            arguments << "--dev-unhide" << device;
            ours.removeAll(device);
        }
    }
    if (!output.contains("--cloak-on")) {
        arguments << "--cloak-on";
        changes["cloak"] = true;
    }
    if (arguments.isEmpty()) {
        return true;
    }

    // Noted first (with any it's about to show), so nothing stays hidden whatever happens
    changes["pid"] = QCoreApplication::applicationPid();
    changes["devices"] = before;
    settings.setValue(SER_HIDDEN, changes);
    settings.sync();

    qInfo() << "Hiding gamepads from other programs:" << arguments;
    if (!runCli(arguments)) {
        return false;
    }
    changes["devices"] = ours;
    settings.setValue(SER_HIDDEN, changes);
    return true;
}

void HiddenGamepads::restore()
{
    QSettings settings;
    QVariantMap changes = settings.value(SER_HIDDEN).toMap();
    if (changes.isEmpty()) {
        return;
    }
    qInfo() << "Showing the hidden gamepads again:" << changes.value("devices").toStringList();
    if (undo(changes)) {
        settings.remove(SER_HIDDEN);
    }
}

void HiddenGamepads::restoreAfterCrash()
{
    QVariantMap changes = QSettings().value(SER_HIDDEN).toMap();
    if (changes.isEmpty() || !isAvailable()) {
        return;
    }

    // Still in use by a split screen that's running
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, changes.value("pid").toUInt());
    if (process != nullptr) {
        wchar_t path[1024];
        DWORD length = ARRAYSIZE(path);
        bool running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT &&
                QueryFullProcessImageNameW(process, 0, path, &length) &&
                QString::fromWCharArray(path, length).endsWith("\\MoonlightStream.exe", Qt::CaseInsensitive);
        CloseHandle(process);
        if (running) {
            return;
        }
    }
    restore();
}

#else

bool HiddenGamepads::isAvailable() { return false; }
bool HiddenGamepads::hideAllExcept(const QStringList&) { return false; }
void HiddenGamepads::restore() {}
void HiddenGamepads::restoreAfterCrash() {}

#endif
