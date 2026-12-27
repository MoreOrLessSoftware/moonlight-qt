#include "splitsidewindow.h"

#include "splitscreen.h"
#include "splitxboxgamepads.h"

#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>

#include <SDL_syswm.h>

#ifdef Q_OS_WIN32
#include <Windows.h>
#endif

// In units of the scale, like LaunchWindow: a window this many pixels tall draws at a scale of 1
#define REFERENCE_HEIGHT 720.0
#define LABEL_SIZE 20
#define TEXT_SIZE 14
#define TEXT_GAP 12
#define HINT_SIZE 11
#define HINT_MARGIN 28
#define BUTTON_TEXT_SIZE 12
#define BUTTON_HEIGHT 36
#define BUTTON_MIN_WIDTH 110
#define BUTTON_PADDING 16
#define BUTTON_CORNER_RADIUS 8
#define BUTTON_STROKE 2
#define BUTTONS_GAP 28

static const QColor k_BackgroundColor(0, 0, 0);
static const QColor k_LineColor(0xC8, 0xC8, 0xC8);
static const QColor k_HintColor(0x90, 0x90, 0x90);

#ifdef Q_OS_WIN32
struct StreamWindowSearch {
    DWORD pid;
    HWND found;
};

static BOOL CALLBACK findStreamWindow(HWND hwnd, LPARAM param)
{
    auto search = (StreamWindowSearch*)param;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == search->pid && IsWindowVisible(hwnd)) {
        search->found = hwnd;
        return FALSE;
    }
    return TRUE;
}

static HWND getHwnd(SDL_Window* window)
{
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    return window != nullptr && SDL_GetWindowWMInfo(window, &info) ? info.info.win.window : nullptr;
}
#endif

SplitSideWindow::SplitSideWindow(const QRect& bounds, const QString& label, SplitXboxGamepads* xboxGamepads,
                                 QObject* parent)
    : QObject(parent),
      m_Bounds(bounds),
      m_Label(label),
      m_EndedText(tr("The stream ended.")),
      m_ButtonText(tr("Resume")),
      m_HintText(tr("Press Start or A to resume")),
      m_Window(nullptr),
      m_Asking(false),
      m_XboxGamepads(xboxGamepads)
{
}

SplitSideWindow::~SplitSideWindow()
{
    closeGamepads();
    if (m_Window != nullptr) {
#ifdef Q_OS_WIN32
        HWND hwnd = getHwnd(m_Window);
        if (hwnd != nullptr) {
            ShowWindow(hwnd, SW_HIDE);
        }
#endif
        SDL_DestroyWindow(m_Window);
    }
}

bool SplitSideWindow::placeBehind(qint64 streamPid)
{
#ifdef Q_OS_WIN32
    StreamWindowSearch search = { (DWORD)streamPid, nullptr };
    EnumWindows(findStreamWindow, (LPARAM)&search);
    return search.found != nullptr && placeBehindWindow(search.found);
#else
    Q_UNUSED(streamPid);
    return false;
#endif
}

bool SplitSideWindow::createWindow()
{
    if (m_Window == nullptr) {
        // Hidden until it's behind the stream, which it never covers
        SDL_StopTextInput();
        m_Window = SDL_CreateWindow("Moonlight", m_Bounds.x(), m_Bounds.y(), m_Bounds.width(), m_Bounds.height(),
                                    SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIDDEN);
        if (m_Window == nullptr) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "SDL_CreateWindow() failed: %s",
                         SDL_GetError());
            return false;
        }
        SplitScreen::markFullScreen(m_Window);
    }
    return true;
}

// Only in the taskbar while it's what its half shows. Behind a stream or a game, which has
// its own button, one for this would only bring up a black window.
void SplitSideWindow::updateTaskbarButton()
{
#ifdef Q_OS_WIN32
    // Not WS_EX_TOOLWINDOW, since Windows would then pass over it for the focus when the
    // stream's window goes, and the keyboard couldn't resume it
    HWND hwnd = getHwnd(m_Window);
    if (hwnd != nullptr) {
        SplitScreen::showTaskbarButton(hwnd, m_Asking || !m_WaitingText.isEmpty());
        // The taskbar forgets this with the button, and would come up over the window
        SplitScreen::markFullScreen(m_Window);
    }
#endif
}

bool SplitSideWindow::placeBehindWindow(void* window)
{
#ifdef Q_OS_WIN32
    if (!createWindow()) {
        return false;
    }
    HWND hwnd = getHwnd(m_Window);
    if (hwnd == nullptr) {
        return false;
    }
    m_WaitingText.clear();
    SetWindowPos(hwnd, (HWND)window, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    updateTaskbarButton();
    render();
    return true;
#else
    Q_UNUSED(window);
    return false;
#endif
}

bool SplitSideWindow::showWaiting(const QString& text)
{
#ifdef Q_OS_WIN32
    if (!createWindow()) {
        return false;
    }
    HWND hwnd = getHwnd(m_Window);
    if (hwnd == nullptr) {
        return false;
    }
    m_WaitingText = text;
    SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    updateTaskbarButton();
    render();
    return true;
#else
    Q_UNUSED(text);
    return false;
#endif
}

void SplitSideWindow::setEndedText(const QString& text, const QString& button, const QString& hint)
{
    m_EndedText = text;
    m_ButtonText = button;
    m_HintText = hint;
}

void SplitSideWindow::showEnded(const QStringList& gamepads)
{
    m_Asking = true;
    m_WaitingText.clear();
    m_GamepadIds = gamepads;
    openGamepads();
    updateTaskbarButton();
    render();
}

void SplitSideWindow::showBlank()
{
    // It keeps its taskbar button until the stream is in front of it, since taking that away
    // while it has the foreground brings up the taskbar
    m_Asking = false;
    closeGamepads();
    render();
}

bool SplitSideWindow::isAsking() const
{
    return m_Asking;
}

void SplitSideWindow::openGamepads()
{
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        addGamepad(i);
    }
}

void SplitSideWindow::addGamepad(int deviceIndex)
{
    if (!m_Asking || !SDL_IsGameController(deviceIndex) || m_XboxGamepads->claimsSdlDevice(deviceIndex)) {
        return;
    }

    QString id = SplitScreen::gamepadIdForSdlDevice(deviceIndex);
    if (!m_GamepadIds.contains(id)) {
        return;
    }

    SDL_JoystickID instanceId = SDL_JoystickGetDeviceInstanceID(deviceIndex);
    for (SDL_GameController* gamepad : std::as_const(m_Gamepads)) {
        if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gamepad)) == instanceId ||
                SplitScreen::gamepadIdForJoystick(SDL_GameControllerGetJoystick(gamepad)) == id) {
            return;
        }
    }

    SDL_GameController* gamepad = SDL_GameControllerOpen(deviceIndex);
    if (gamepad != nullptr) {
        m_Gamepads.append(gamepad);
    }
}

void SplitSideWindow::closeGamepads()
{
    for (SDL_GameController* gamepad : std::as_const(m_Gamepads)) {
        SDL_GameControllerClose(gamepad);
    }
    m_Gamepads.clear();
}

bool SplitSideWindow::isOurGamepad(SDL_JoystickID instanceId) const
{
    for (SDL_GameController* gamepad : m_Gamepads) {
        if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gamepad)) == instanceId) {
            return true;
        }
    }

    // Xbox controllers aren't opened, just listened to while we're asking
    return m_Asking && m_GamepadIds.contains(m_XboxGamepads->gamepadId(instanceId));
}

bool SplitSideWindow::isOurWindow(Uint32 windowId) const
{
    return m_Window != nullptr && SDL_GetWindowID(m_Window) == windowId;
}

void SplitSideWindow::activate()
{
    if (m_Asking) {
        emit resumeRequested();
    }
}

bool SplitSideWindow::handleEvent(const SDL_Event& event)
{
    if (m_Window == nullptr) {
        return false;
    }

    switch (event.type) {
    case SDL_WINDOWEVENT:
        if (!isOurWindow(event.window.windowID)) {
            return false;
        }
        if (event.window.event != SDL_WINDOWEVENT_CLOSE) {
            render();
        }
        return true;

    case SDL_KEYDOWN:
        if (!isOurWindow(event.key.windowID)) {
            return false;
        }
        if (m_Asking && !event.key.repeat) {
            switch (event.key.keysym.sym) {
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
            case SDLK_SPACE:
                activate();
                break;
            }
        }
        return true;

    case SDL_KEYUP:
    case SDL_TEXTINPUT:
        return isOurWindow(event.key.windowID);

    case SDL_MOUSEMOTION:
    case SDL_MOUSEBUTTONUP:
    case SDL_MOUSEBUTTONDOWN: {
        Uint32 windowId = event.type == SDL_MOUSEMOTION ? event.motion.windowID : event.button.windowID;
        if (!isOurWindow(windowId)) {
            return false;
        }
        if (m_Asking && event.type == SDL_MOUSEBUTTONUP && event.button.button == SDL_BUTTON_LEFT &&
                m_ButtonRect.contains(event.button.x, event.button.y)) {
            activate();
        }
        return true;
    }

    case SDL_CONTROLLERBUTTONDOWN:
        if (!isOurGamepad(event.cbutton.which)) {
            return false;
        }
        if (event.cbutton.button == SDL_CONTROLLER_BUTTON_A || event.cbutton.button == SDL_CONTROLLER_BUTTON_START) {
            activate();
        }
        return true;

    case SDL_CONTROLLERBUTTONUP:
    case SDL_CONTROLLERAXISMOTION:
        return isOurGamepad(event.type == SDL_CONTROLLERAXISMOTION ? event.caxis.which : event.cbutton.which);

    case SDL_CONTROLLERDEVICEREMOVED:
        for (int i = 0; i < m_Gamepads.size(); i++) {
            if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(m_Gamepads[i])) == event.cdevice.which) {
                SDL_GameControllerClose(m_Gamepads[i]);
                m_Gamepads.removeAt(i);
                return true;
            }
        }
        return false;

    default:
        return false;
    }
}

void SplitSideWindow::setBounds(const QRect& bounds)
{
    if (bounds == m_Bounds) {
        return;
    }

    m_Bounds = bounds;
    if (m_Window != nullptr) {
        SDL_SetWindowPosition(m_Window, bounds.x(), bounds.y());
        SDL_SetWindowSize(m_Window, bounds.width(), bounds.height());
        render();
    }
}

void SplitSideWindow::render()
{
#ifdef Q_OS_WIN32
    HWND hwnd = getHwnd(m_Window);
    if (hwnd == nullptr) {
        return;
    }
    RECT clientRect;
    if (!GetClientRect(hwnd, &clientRect)) {
        return;
    }
    QSize size(clientRect.right - clientRect.left, clientRect.bottom - clientRect.top);
    if (size.isEmpty()) {
        return;
    }
    if (m_Image.size() != size) {
        m_Image = QImage(size, QImage::Format_RGB32);
    }

    const int width = size.width();
    const int height = size.height();
    const qreal s = height / REFERENCE_HEIGHT;

    QPainter painter(&m_Image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    painter.fillRect(m_Image.rect(), k_BackgroundColor);

    if (m_Asking || !m_WaitingText.isEmpty()) {
        QFont labelFont = QGuiApplication::font();
        labelFont.setPixelSize(qMax(1, qRound(LABEL_SIZE * s)));
        labelFont.setBold(true);
        QFont textFont = QGuiApplication::font();
        textFont.setPixelSize(qMax(1, qRound(TEXT_SIZE * s)));
        QFont buttonFont = QGuiApplication::font();
        buttonFont.setPixelSize(qMax(1, qRound(BUTTON_TEXT_SIZE * s)));
        QFontMetrics buttonMetrics(buttonFont);

        int labelHeight = QFontMetrics(labelFont).height();
        int textHeight = QFontMetrics(textFont).height();
        int buttonHeight = qRound(BUTTON_HEIGHT * s);
        int blockHeight = labelHeight + qRound(TEXT_GAP * s) + textHeight + qRound(BUTTONS_GAP * s) + buttonHeight;
        int y = (height - blockHeight) / 2;

        painter.setFont(labelFont);
        painter.setPen(Qt::white);
        painter.drawText(QRect(0, y, width, labelHeight), Qt::AlignCenter, m_Label);
        y += labelHeight + qRound(TEXT_GAP * s);

        painter.setFont(textFont);
        painter.setPen(k_LineColor);
        painter.drawText(QRect(0, y, width, textHeight), Qt::AlignCenter, m_Asking ? m_EndedText : m_WaitingText);
        y += textHeight + qRound(BUTTONS_GAP * s);

        m_ButtonRect = QRect();
        if (m_Asking) {
            // The overlay menu's selected button, as on LaunchWindow's cards
            QString label = m_ButtonText;
            int buttonWidth = qMax(qRound(BUTTON_MIN_WIDTH * s),
                                   buttonMetrics.horizontalAdvance(label) + qRound(2 * BUTTON_PADDING * s));
            m_ButtonRect = QRect((width - buttonWidth) / 2, y, buttonWidth, buttonHeight);
            qreal stroke = BUTTON_STROKE * s;
            QPainterPath path;
            path.addRoundedRect(QRectF(m_ButtonRect).adjusted(stroke / 2, stroke / 2, -stroke / 2, -stroke / 2),
                                BUTTON_CORNER_RADIUS * s, BUTTON_CORNER_RADIUS * s);
            painter.fillPath(path, QColor(0xFF, 0xFF, 0xFF, 0xC0));
            painter.strokePath(path, QPen(Qt::white, stroke));
            painter.setFont(buttonFont);
            painter.setPen(Qt::black);
            painter.drawText(m_ButtonRect, Qt::AlignCenter, label);

            QFont hintFont = QGuiApplication::font();
            hintFont.setPixelSize(qMax(1, qRound(HINT_SIZE * s)));
            painter.setFont(hintFont);
            painter.setPen(k_HintColor);
            int hintHeight = qRound(HINT_SIZE * s * 2);
            painter.drawText(QRect(0, height - qRound(HINT_MARGIN * s) - hintHeight, width, hintHeight),
                             Qt::AlignCenter, m_HintText);
        }
    }
    else {
        m_ButtonRect = QRect();
    }
    painter.end();

    HDC dc = GetDC(hwnd);
    if (dc == nullptr) {
        return;
    }
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
    bmi.bmiHeader.biWidth = m_Image.width();
    bmi.bmiHeader.biHeight = -m_Image.height();
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    StretchDIBits(dc, 0, 0, m_Image.width(), m_Image.height(),
                  0, 0, m_Image.width(), m_Image.height(),
                  m_Image.constBits(), &bmi, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(hwnd, dc);
#endif
}
