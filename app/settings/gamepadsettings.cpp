#include "gamepadsettings.h"
#include "streamingpreferences.h"

#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <QRegularExpression>
#include <QSettings>

#ifdef Q_OS_WIN32
#include <Windows.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>
#include <vector>
#endif

#define SER_GAMEPADS        "gamepads"
#define SER_NAME            "name"          // SDL's name for it, to recognize the entry by
#define SER_CUSTOMNAME      "customName"    // the name it was given, if any
#define SER_SWAPFACEBUTTONS "swapFaceButtons"
// The setting for all gamepads that swapping A/B and X/Y used to be (in StreamingPreferences)
#define SER_LEGACY_SWAPFACEBUTTONS "swapfacebuttons"
#define SER_OVERLAYMENUTRIGGER "overlayMenuTrigger"
#define SER_GYRO            "gyro"
#define SER_ENABLED         "enabled"
#define SER_REMOVEOFFSET    "removeOffset"
#define SER_SMOOTHSAMPLES   "smoothSamples"
#define SER_SMOOTHBELOWDPS  "smoothBelowDps"
#define SER_DEADZONEDPS     "deadzoneDps"
#define SER_CORRECTACCEL    "correctAccel"

namespace {

// The QSettings group for the device
QString deviceGroup(const QString& deviceKey)
{
    return QStringLiteral(SER_GAMEPADS "/") + GamepadSettings::storedKey(deviceKey);
}

}

#ifdef Q_OS_WIN32
namespace {

QString devNodeString(DEVINST devInst, const DEVPROPKEY& key)
{
    DEVPROPTYPE type;
    ULONG size = 0;
    if (CM_Get_DevNode_PropertyW(devInst, &key, &type, nullptr, &size, 0) != CR_BUFFER_SMALL ||
            type != DEVPROP_TYPE_STRING || size == 0) {
        return QString();
    }
    std::vector<wchar_t> buffer(size / sizeof(wchar_t) + 1);
    if (CM_Get_DevNode_PropertyW(devInst, &key, &type, (PBYTE)buffer.data(), &size, 0) != CR_SUCCESS) {
        return QString();
    }
    return QString::fromWCharArray(buffer.data()).trimmed();
}

// Every present device's instance ID
std::vector<wchar_t> presentDeviceIds()
{
    std::vector<wchar_t> ids;
    ULONG length = 0;
    if (CM_Get_Device_ID_List_SizeW(&length, nullptr, CM_GETIDLIST_FILTER_PRESENT) != CR_SUCCESS || length == 0) {
        return ids;
    }
    ids.resize(length);
    if (CM_Get_Device_ID_ListW(nullptr, ids.data(), length, CM_GETIDLIST_FILTER_PRESENT) != CR_SUCCESS) {
        ids.clear();
    }
    return ids;
}

bool devNodeContainer(DEVINST devInst, GUID* container)
{
    DEVPROPTYPE type;
    ULONG size = sizeof(*container);
    return CM_Get_DevNode_PropertyW(devInst, &DEVPKEY_Device_ContainerId, &type,
                                    (PBYTE)container, &size, 0) == CR_SUCCESS &&
            type == DEVPROP_TYPE_GUID;
}

// Windows' own names for a game controller's HID function, which say nothing about the model
bool isGenericName(const QString& name)
{
    static const QStringList generic = {
        QStringLiteral("HID-compliant game controller"),
        QStringLiteral("Bluetooth XINPUT compatible input device"),
        QStringLiteral("USB Input Device"),
        QStringLiteral("Controller"),
        QStringLiteral("Xbox Gaming Device"),
    };
    return name.isEmpty() || generic.contains(name, Qt::CaseInsensitive);
}

// The gamepad's device container: from its device path, or else (XInput gives no path)
// the only container with a HID device of its VID/PID, if there is just one
bool findContainer(SDL_GameController* gamepad, GUID* container)
{
    SDL_Joystick* joystick = SDL_GameControllerGetJoystick(gamepad);
    const char* path = SDL_JoystickPath(joystick);
    if (path != nullptr && path[0] == '\\') {
        std::wstring widePath = QString::fromUtf8(path).toStdWString();
        DEVPROPTYPE type;
        ULONG size = sizeof(*container);
        if (CM_Get_Device_Interface_PropertyW(widePath.c_str(), &DEVPKEY_Device_ContainerId, &type,
                                              (PBYTE)container, &size, 0) == CR_SUCCESS &&
                type == DEVPROP_TYPE_GUID) {
            return true;
        }
    }

    uint16_t vendor = SDL_GameControllerGetVendor(gamepad);
    uint16_t product = SDL_GameControllerGetProduct(gamepad);
    if (vendor == 0) {
        return false;
    }
    QString match = QStringLiteral("VID_%1&PID_%2")
            .arg(vendor, 4, 16, QChar('0')).arg(product, 4, 16, QChar('0')).toUpper();

    std::vector<wchar_t> ids = presentDeviceIds();
    bool found = false;
    for (const wchar_t* id = ids.data(); !ids.empty() && *id != 0; id += wcslen(id) + 1) {
        QString instanceId = QString::fromWCharArray(id).toUpper();
        if (!instanceId.startsWith(QStringLiteral("HID\\")) || !instanceId.contains(match)) {
            continue;
        }
        DEVINST devInst;
        GUID candidate;
        if (CM_Locate_DevNodeW(&devInst, (DEVINSTID_W)id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS ||
                !devNodeContainer(devInst, &candidate)) {
            continue;
        }
        if (found && !IsEqualGUID(candidate, *container)) {
            // Two of them: we can't tell which this is
            return false;
        }
        *container = candidate;
        found = true;
    }
    return found;
}

// The name Windows shows for the device in the container: a Bluetooth device's name, or a USB
// device's product string
QString containerName(const GUID& container)
{
    QString usbName;
    std::vector<wchar_t> ids = presentDeviceIds();
    for (const wchar_t* id = ids.data(); !ids.empty() && *id != 0; id += wcslen(id) + 1) {
        QString instanceId = QString::fromWCharArray(id).toUpper();
        bool bluetooth = instanceId.startsWith(QStringLiteral("BTHENUM\\DEV_")) ||
                instanceId.startsWith(QStringLiteral("BTHLE\\DEV_"));
        bool usb = instanceId.startsWith(QStringLiteral("USB\\VID_")) && !instanceId.contains(QStringLiteral("&MI_"));
        if (!bluetooth && !usb) {
            continue;
        }
        DEVINST devInst;
        GUID candidate;
        if (CM_Locate_DevNodeW(&devInst, (DEVINSTID_W)id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS ||
                !devNodeContainer(devInst, &candidate) || !IsEqualGUID(candidate, container)) {
            continue;
        }
        if (bluetooth) {
            QString name = devNodeString(devInst, DEVPKEY_Device_FriendlyName);
            if (!isGenericName(name)) {
                return name;
            }
        }
        else if (usbName.isEmpty()) {
            QString name = devNodeString(devInst, DEVPKEY_Device_BusReportedDeviceDesc);
            if (!isGenericName(name)) {
                usbName = name;
            }
        }
    }
    return usbName;
}

QString systemName(SDL_GameController* gamepad)
{
    GUID container;
    if (!findContainer(gamepad, &container)) {
        return QString();
    }
    return containerName(container);
}

}
#endif

QString GamepadSettings::modelName(SDL_GameController* gamepad)
{
    const char* sdlName = SDL_GameControllerName(gamepad);
    QString name = sdlName != nullptr ? QString::fromUtf8(sdlName) : QObject::tr("Gamepad");

#ifdef Q_OS_WIN32
    // Pads that work as Xbox controllers often say they are one (by VID/PID), which is all SDL
    // names them by, or SDL's XInput driver calls them "XInput Controller". Windows knows them
    // by the name the device gives itself. Looked up once per connection.
    if (SDL_GameControllerGetVendor(gamepad) != 0x045e && !name.startsWith(QStringLiteral("XInput"))) {
        return name;
    }

    static QMutex lock;
    static QHash<SDL_JoystickID, QString> names;
    SDL_JoystickID instanceId = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gamepad));
    {
        QMutexLocker locker(&lock);
        auto it = names.constFind(instanceId);
        if (it != names.constEnd()) {
            return it->isEmpty() ? name : *it;
        }
    }

    QString windowsName = systemName(gamepad);
    {
        QMutexLocker locker(&lock);
        names.insert(instanceId, windowsName);
    }
    if (!windowsName.isEmpty()) {
        return windowsName;
    }
#endif

    return name;
}

QString GamepadSettings::deviceKey(SDL_GameController* gamepad)
{
#if SDL_VERSION_ATLEAST(2, 0, 14)
    const char* serial = SDL_GameControllerGetSerial(gamepad);
    if (serial != nullptr && serial[0] != 0) {
        return QStringLiteral("serial:") + QString::fromUtf8(serial);
    }
#endif

    // The model name rather than SDL's, which depends on the SDL driver that has it (a
    // split screen's raw input names an XInput pad differently)
    return deviceKeyForModel(SDL_GameControllerGetVendor(gamepad), SDL_GameControllerGetProduct(gamepad),
                             modelName(gamepad));
}

QString GamepadSettings::deviceKeyForModel(uint16_t vendor, uint16_t product, const QString& modelName)
{
    return QStringLiteral("id:%1:%2:%3")
            .arg(vendor, 4, 16, QChar('0'))
            .arg(product, 4, 16, QChar('0'))
            .arg(modelName);
}

QString GamepadSettings::modelNameForContainer(const QString& containerId)
{
#ifdef Q_OS_WIN32
    GUID container;
    if (SUCCEEDED(CLSIDFromString(containerId.toStdWString().c_str(), &container))) {
        return containerName(container);
    }
#else
    Q_UNUSED(containerId);
#endif
    return QString();
}

QString GamepadSettings::deviceKeyForIndex(int deviceIndex)
{
    // SDL counts opens, so this doesn't disturb anyone who already has it open
    SDL_GameController* gamepad = SDL_GameControllerOpen(deviceIndex);
    if (gamepad == nullptr) {
        return QString();
    }
    QString key = deviceKey(gamepad);
    SDL_GameControllerClose(gamepad);
    return key;
}

QString GamepadSettings::defaultName(const QString& deviceKey, const QString& sdlName)
{
    if (!deviceKey.startsWith(QStringLiteral("serial:"))) {
        return sdlName;
    }

    // A Bluetooth address (12 hex digits, however they're separated) ends up as "0F:1F";
    // any other serial contributes its last 4 characters
    QString serial = deviceKey.mid(7);
    QString digits = serial;
    digits.remove('-').remove(':');
    static const QRegularExpression hexAddress(QStringLiteral("^[0-9A-Fa-f]{12}$"));
    QString suffix;
    if (hexAddress.match(digits).hasMatch()) {
        suffix = digits.right(4).toUpper();
        suffix.insert(2, ':');
    }
    else {
        suffix = serial.right(4);
    }

    return QStringLiteral("%1 (%2)").arg(sdlName, suffix);
}

QString GamepadSettings::displayName(const QString& deviceKey, const QString& sdlName)
{
    QSettings store;
    QString name = store.value(deviceGroup(deviceKey) + "/" SER_CUSTOMNAME).toString();
    return name.isEmpty() ? defaultName(deviceKey, sdlName) : name;
}

void GamepadSettings::saveCustomName(const QString& deviceKey, const QString& sdlName, const QString& name)
{
    QSettings store;
    store.beginGroup(deviceGroup(deviceKey));
    store.setValue(SER_NAME, sdlName);
    if (name.trimmed().isEmpty()) {
        store.remove(SER_CUSTOMNAME);
    }
    else {
        store.setValue(SER_CUSTOMNAME, name.trimmed());
    }
    store.endGroup();
}

QString GamepadSettings::storedKey(const QString& deviceKey)
{
    QString key = deviceKey;
    key.replace('/', '_').replace('\\', '_');
    return key;
}

QStringList GamepadSettings::savedDeviceKeys()
{
    QSettings store;
    store.beginGroup(SER_GAMEPADS);
    return store.childGroups();
}

QString GamepadSettings::savedDisplayName(const QString& deviceKey)
{
    QSettings store;
    QString sdlName = store.value(deviceGroup(deviceKey) + "/" SER_NAME).toString();
    if (sdlName.isEmpty()) {
        sdlName = QObject::tr("Gamepad");
    }
    return displayName(deviceKey, sdlName);
}

void GamepadSettings::remove(const QString& deviceKey)
{
    QSettings store;
    store.remove(deviceGroup(deviceKey));
}

bool GamepadSettings::loadSwapFaceButtons(const QString& deviceKey)
{
    QSettings store;
    bool legacy = store.value(SER_LEGACY_SWAPFACEBUTTONS, false).toBool();
    return store.value(deviceGroup(deviceKey) + "/" SER_SWAPFACEBUTTONS, legacy).toBool();
}

void GamepadSettings::saveSwapFaceButtons(const QString& deviceKey, const QString& name, bool swap)
{
    QSettings store;
    store.beginGroup(deviceGroup(deviceKey));
    store.setValue(SER_NAME, name);
    store.setValue(SER_SWAPFACEBUTTONS, swap);
    store.endGroup();
}

int GamepadSettings::loadOverlayMenuTrigger(const QString& deviceKey)
{
    bool ok;
    int trigger = QSettings().value(deviceGroup(deviceKey) + "/" SER_OVERLAYMENUTRIGGER).toInt(&ok);
    return ok && trigger >= StreamingPreferences::OMT_SELECT && trigger <= StreamingPreferences::OMT_OFF ? trigger : -1;
}

void GamepadSettings::saveOverlayMenuTrigger(const QString& deviceKey, const QString& name, int trigger)
{
    QSettings store;
    store.beginGroup(deviceGroup(deviceKey));
    store.setValue(SER_NAME, name);
    if (trigger < 0) {
        store.remove(SER_OVERLAYMENUTRIGGER);
    }
    else {
        store.setValue(SER_OVERLAYMENUTRIGGER, trigger);
    }
    store.endGroup();
}

bool GamepadSettings::hasOverlayMenuTriggers()
{
    const QStringList keys = savedDeviceKeys();
    for (const QString& key : keys) {
        if (loadOverlayMenuTrigger(key) >= 0) {
            return true;
        }
    }
    return false;
}

GyroFilterSettings GamepadSettings::loadGyro(const QString& deviceKey)
{
    GyroFilterSettings defaults = GyroFilterSettings::defaults();
    GyroFilterSettings settings;

    QSettings store;
    store.beginGroup(deviceGroup(deviceKey) + "/" SER_GYRO);
    settings.enabled = store.value(SER_ENABLED, defaults.enabled).toBool();
    settings.removeOffset = store.value(SER_REMOVEOFFSET, defaults.removeOffset).toBool();
    settings.smoothSamples = store.value(SER_SMOOTHSAMPLES, defaults.smoothSamples).toInt();
    settings.smoothBelowDps = store.value(SER_SMOOTHBELOWDPS, defaults.smoothBelowDps).toInt();
    settings.deadzoneDps = store.value(SER_DEADZONEDPS, defaults.deadzoneDps).toInt();
    settings.correctAccel = store.value(SER_CORRECTACCEL, defaults.correctAccel).toBool();
    store.endGroup();

    return settings;
}

void GamepadSettings::saveGyro(const QString& deviceKey, const QString& name, const GyroFilterSettings& settings)
{
    QSettings store;
    store.beginGroup(deviceGroup(deviceKey));
    store.setValue(SER_NAME, name);
    store.beginGroup(SER_GYRO);
    store.setValue(SER_ENABLED, settings.enabled);
    store.setValue(SER_REMOVEOFFSET, settings.removeOffset);
    store.setValue(SER_SMOOTHSAMPLES, settings.smoothSamples);
    store.setValue(SER_SMOOTHBELOWDPS, settings.smoothBelowDps);
    store.setValue(SER_DEADZONEDPS, settings.deadzoneDps);
    store.setValue(SER_CORRECTACCEL, settings.correctAccel);
    store.endGroup();
    store.endGroup();
}
