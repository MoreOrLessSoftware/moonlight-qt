#include "splitscreen.h"

#include "SDL_compat.h"

#include <QMutex>
#include <QMutexLocker>

#include <atomic>

#ifdef Q_OS_WIN32
#include <Windows.h>
#include <cfgmgr32.h>
#include <shobjidl.h>
#include <SDL_syswm.h>
#include <initguid.h>
#include <devpkey.h>
#endif

namespace
{
QMutex s_Lock;
bool s_IsChild = false;
QRect s_WindowRect;
int s_Side = 0;
QString s_PipeName;
QStringList s_Gamepads;
int s_Share = 50;
QString s_AudioDevice;
QString s_AudioOutput;
std::atomic<int> s_Volume { 100 };     // read for every audio packet
void (*s_VolumeChangeHandler)(int) = nullptr;
std::atomic<int> s_GameVolume { -1 };
void (*s_GameVolumeChangeHandler)(int) = nullptr;
void (*s_ChooserRequestHandler)() = nullptr;
void (*s_SplitRequestHandler)(int) = nullptr;
void (*s_DisconnectBothHandler)(bool) = nullptr;
}

namespace SplitScreen
{

void prepareSdlJoysticks()
{
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "1");
}

void markFullScreen(SDL_Window* window)
{
#ifdef Q_OS_WIN32
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (window == nullptr || !SDL_GetWindowWMInfo(window, &info)) {
        return;
    }
    markWindowFullScreen(info.info.win.window);
#else
    Q_UNUSED(window);
#endif
}

#ifdef Q_OS_WIN32
void markWindowFullScreen(void* window, bool fullScreen)
{
    ITaskbarList2* taskbar = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar));
    if (FAILED(hr)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "CoCreateInstance(TaskbarList) failed: 0x%08lx", hr);
        return;
    }
    if (SUCCEEDED(taskbar->HrInit())) {
        hr = taskbar->MarkFullscreenWindow((HWND)window, fullScreen);
        if (FAILED(hr)) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "MarkFullscreenWindow() failed: 0x%08lx", hr);
        }
    }
    taskbar->Release();
}

void showTaskbarButton(void* window, bool show)
{
    ITaskbarList* taskbar = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar));
    if (FAILED(hr)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "CoCreateInstance(TaskbarList) failed: 0x%08lx", hr);
        return;
    }
    if (SUCCEEDED(taskbar->HrInit())) {
        hr = show ? taskbar->AddTab((HWND)window) : taskbar->DeleteTab((HWND)window);
        if (FAILED(hr)) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Changing a taskbar button failed: 0x%08lx", hr);
        }
    }
    taskbar->Release();
}
#endif

void setChild(const QRect& windowRect, int side, const QString& pipeName, const QStringList& gamepads)
{
    QMutexLocker lock(&s_Lock);
    s_IsChild = true;
    s_WindowRect = windowRect;
    s_Side = side;
    s_PipeName = pipeName;
    s_Gamepads = gamepads;
}

bool isChild()
{
    QMutexLocker lock(&s_Lock);
    return s_IsChild;
}

QRect windowRect()
{
    QMutexLocker lock(&s_Lock);
    return s_WindowRect;
}

void setWindowRect(const QRect& rect)
{
    QMutexLocker lock(&s_Lock);
    s_WindowRect = rect;
}

int share()
{
    QMutexLocker lock(&s_Lock);
    return s_Share;
}

void setShare(int percent)
{
    QMutexLocker lock(&s_Lock);
    s_Share = percent;
}

QString audioDevice()
{
    QMutexLocker lock(&s_Lock);
    return s_AudioDevice;
}

QString audioOutput()
{
    QMutexLocker lock(&s_Lock);
    return s_AudioOutput;
}

void setAudioOutput(const QString& device, const QString& output)
{
    QMutexLocker lock(&s_Lock);
    s_AudioDevice = device;
    s_AudioOutput = output;
}

int volume()
{
    return s_Volume;
}

void setVolume(int percent)
{
    s_Volume = qBound(0, percent, 100);
}

void setVolumeChangeHandler(void (*handler)(int percent))
{
    s_VolumeChangeHandler = handler;
}

void changeVolume(int percent)
{
    setVolume(percent);
    if (s_VolumeChangeHandler != nullptr) {
        s_VolumeChangeHandler(volume());
    }
}

int gameVolume()
{
    return s_GameVolume;
}

void setGameVolume(int percent)
{
    s_GameVolume = qBound(0, percent, 100);
}

void setGameVolumeChangeHandler(void (*handler)(int percent))
{
    s_GameVolumeChangeHandler = handler;
}

void changeGameVolume(int percent)
{
    setGameVolume(percent);
    if (s_GameVolumeChangeHandler != nullptr) {
        s_GameVolumeChangeHandler(gameVolume());
    }
}

int side()
{
    QMutexLocker lock(&s_Lock);
    return s_Side;
}

QString pipeName()
{
    QMutexLocker lock(&s_Lock);
    return s_PipeName;
}

bool isGamepadAllowed(const QString& id)
{
    QMutexLocker lock(&s_Lock);
    return !s_IsChild || s_Gamepads.contains(id, Qt::CaseInsensitive);
}

void setGamepads(const QStringList& gamepads)
{
    QMutexLocker lock(&s_Lock);
    s_Gamepads = gamepads;
}

QStringList gamepads()
{
    QMutexLocker lock(&s_Lock);
    return s_Gamepads;
}

void setChooserRequestHandler(void (*handler)())
{
    s_ChooserRequestHandler = handler;
}

bool canRequestChooser()
{
    return s_ChooserRequestHandler != nullptr;
}

void requestChooser()
{
    if (s_ChooserRequestHandler != nullptr) {
        s_ChooserRequestHandler();
    }
}

void setDisconnectBothHandler(void (*handler)(bool leaveAppRunning))
{
    s_DisconnectBothHandler = handler;
}

void disconnectOtherSide(bool leaveAppRunning)
{
    if (s_DisconnectBothHandler != nullptr) {
        s_DisconnectBothHandler(leaveAppRunning);
    }
}

void setSplitRequestHandler(void (*handler)(int percent))
{
    s_SplitRequestHandler = handler;
}

bool canRequestSplit()
{
    return s_SplitRequestHandler != nullptr;
}

void requestSplit(int percent)
{
    if (s_SplitRequestHandler != nullptr) {
        s_SplitRequestHandler(percent);
    }
}

#ifdef Q_OS_WIN32
QString gamepadIdForContainer(const void* containerGuid)
{
    const GUID* guid = (const GUID*)containerGuid;
    wchar_t text[64];
    if (StringFromGUID2(*guid, text, ARRAYSIZE(text)) == 0) {
        return QString();
    }
    return QString::fromWCharArray(text).toLower();
}
#endif

QString gamepadIdForPath(const char* path)
{
    if (path == nullptr || path[0] == 0) {
        return QString();
    }

#ifdef Q_OS_WIN32
    // GameInput gives the same device another path (the USB device rather than its HID
    // interface, for a wired Xbox 360 pad), but both have the same container ID
    std::wstring widePath = QString::fromUtf8(path).toStdWString();
    GUID container = {};
    DEVPROPTYPE type;
    ULONG size = sizeof(container);
    if (CM_Get_Device_Interface_PropertyW(widePath.c_str(), &DEVPKEY_Device_ContainerId, &type,
                                          (PBYTE)&container, &size, 0) == CR_SUCCESS &&
            type == DEVPROP_TYPE_GUID) {
        QString id = gamepadIdForContainer(&container);
        if (!id.isEmpty()) {
            return id;
        }
    }
#endif

    return QString::fromUtf8(path);
}

QString gamepadIdForSdlDevice(int deviceIndex)
{
#if SDL_VERSION_ATLEAST(2, 24, 0)
    return gamepadIdForPath(SDL_JoystickPathForIndex(deviceIndex));
#else
    Q_UNUSED(deviceIndex);
    return QString();
#endif
}

QString gamepadIdForJoystick(SDL_Joystick* joystick)
{
#if SDL_VERSION_ATLEAST(2, 24, 0)
    return gamepadIdForPath(SDL_JoystickPath(joystick));
#else
    Q_UNUSED(joystick);
    return QString();
#endif
}

QStringList parseGamepadList(const QString& list)
{
    QStringList gamepads;
    for (const QString& id : list.split(';', Qt::SkipEmptyParts)) {
        gamepads.append(id.trimmed());
    }
    return gamepads;
}

QString formatGamepadList(const QStringList& gamepads)
{
    return gamepads.join(';');
}

}
