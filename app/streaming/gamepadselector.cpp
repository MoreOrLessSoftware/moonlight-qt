#include "gamepadselector.h"

#include "materialsymbols.h"
#include "splitscreen.h"
#include "settings/gamepadsettings.h"

#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>

#include <SDL_syswm.h>

#ifdef Q_OS_WIN32
#include <Windows.h>
#endif

// In units of the scale, like LaunchWindow: a window this many pixels tall draws at a scale of 1
#define REFERENCE_HEIGHT 720.0
#define CARD_WIDTH 230
#define CARD_HEIGHT 52
#define CARD_GAP 12
#define CARD_CORNER_RADIUS 10
#define CARD_STROKE 2
#define CARD_ICON_SIZE 26
#define CARD_TEXT_SIZE 13
#define CARD_STATE_SIZE 10
#define LABEL_SIZE 20
#define LABEL_MARGIN 48
#define CAPTION_SIZE 11
#define STATUS_SIZE 14
#define HINT_SIZE 12
#define HINT_MARGIN 32
#define QUIT_MARGIN 16
#define QUIT_HEIGHT 32
#define QUIT_TEXT_SIZE 12
#define START_HEIGHT 44
#define START_TEXT_SIZE 16
#define START_GAP 16

// How long a card stays lit after a button press
#define FLASH_MS 250

// The stick's push along the split that moves a card, and how far back it has to come
#define STICK_PUSH 20000
#define STICK_RELEASE 8000

static const QColor k_BackgroundColor(0, 0, 0);
static const QColor k_DividerColor(0x40, 0x40, 0x40);
static const QColor k_CardColor(0x30, 0x30, 0x30);
static const QColor k_AssignedCardColor(0x1E, 0x3A, 0x5F);
static const QColor k_ReadyCardColor(0x1E, 0x5F, 0x3A);
static const QColor k_ReadyStrokeColor(0x50, 0xD0, 0x80);
static const QColor k_CaptionColor(0x90, 0x90, 0x90);

GamepadSelector::GamepadSelector(const QRect& bounds, bool horizontal, const QString& label0, const QString& label1,
                                 SplitXboxGamepads* xboxGamepads, QObject* parent)
    : QObject(parent),
      m_Bounds(bounds),
      m_Horizontal(horizontal),
      m_XboxGamepads(xboxGamepads),
      m_Window(nullptr),
      m_GamepadsOpen(false),
      m_QuitHovered(false),
      m_StartHovered(false),
      m_NeedsRender(true)
{
    m_Labels[0] = label0;
    m_Labels[1] = label1;
    m_Clock.start();
}

GamepadSelector::~GamepadSelector()
{
    closeGamepads();
    hide();
}

void GamepadSelector::setSides(const QMap<QString, int>& sides)
{
    m_SavedSides = sides;
}

bool GamepadSelector::show(bool onTop)
{
    // SDL starts text input on new windows, which can show the IME
    SDL_StopTextInput();

    m_Window = SDL_CreateWindow("Moonlight", m_Bounds.x(), m_Bounds.y(), m_Bounds.width(), m_Bounds.height(),
                                SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_BORDERLESS |
                                    (onTop ? SDL_WINDOW_ALWAYS_ON_TOP : 0));
    if (m_Window == nullptr) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "SDL_CreateWindow() failed: %s",
                     SDL_GetError());
        return false;
    }
    SDL_RaiseWindow(m_Window);

    m_GamepadsOpen = true;
    for (const SplitXboxGamepads::Gamepad& gamepad : m_XboxGamepads->gamepads()) {
        addXboxGamepad(gamepad);
    }
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        addGamepad(i);
    }

    m_NeedsRender = true;
    tick();
    return true;
}

void GamepadSelector::closeGamepads()
{
    for (Card& card : m_Cards) {
        if (card.controller != nullptr) {
            SDL_GameControllerClose(card.controller);
            card.controller = nullptr;
        }
    }
    m_GamepadsOpen = false;
}

void GamepadSelector::hide()
{
    if (m_Window != nullptr) {
#ifdef Q_OS_WIN32
        SDL_SysWMinfo info;
        SDL_VERSION(&info.version);
        if (SDL_GetWindowWMInfo(m_Window, &info)) {
            ShowWindow(info.info.win.window, SW_HIDE);
        }
#endif
        SDL_DestroyWindow(m_Window);
        m_Window = nullptr;
    }
}

bool GamepadSelector::isActive() const
{
    return m_Window != nullptr && m_GamepadsOpen;
}

QStringList GamepadSelector::gamepadsForSide(int side) const
{
    QStringList gamepads;
    for (const Card& card : m_Cards) {
        if (card.side == side && !gamepads.contains(card.id)) {
            gamepads.append(card.id);
        }
    }
    return gamepads;
}

QMap<QString, int> GamepadSelector::sides() const
{
    QMap<QString, int> sides = m_SavedSides;
    for (const Card& card : m_Cards) {
        sides[card.id] = card.side;
    }
    return sides;
}

void GamepadSelector::addGamepad(int deviceIndex)
{
    if (!m_GamepadsOpen || !SDL_IsGameController(deviceIndex) || m_XboxGamepads->claimsSdlDevice(deviceIndex)) {
        return;
    }

    SDL_JoystickID instanceId = SDL_JoystickGetDeviceInstanceID(deviceIndex);
    if (findCard(instanceId) != nullptr) {
        return;
    }

    // One card per device, even if SDL sees it twice
    QString id = SplitScreen::gamepadIdForSdlDevice(deviceIndex);
    if (id.isEmpty() || hasCard(id)) {
        return;
    }

    SDL_GameController* controller = SDL_GameControllerOpen(deviceIndex);
    if (controller == nullptr) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Failed to open gamepad: %s",
                    SDL_GetError());
        return;
    }

    // The name it was given in its settings, or else its model's
    addCard(controller, instanceId, id,
            GamepadSettings::displayName(GamepadSettings::deviceKey(controller),
                                         GamepadSettings::modelName(controller)));
}

void GamepadSelector::addXboxGamepad(const SplitXboxGamepads::Gamepad& gamepad)
{
    if (m_GamepadsOpen && !hasCard(gamepad.id)) {
        addCard(nullptr, gamepad.instanceId, gamepad.id, gamepad.name);
    }
}

bool GamepadSelector::hasCard(const QString& id) const
{
    for (const Card& card : m_Cards) {
        if (card.id == id) {
            return true;
        }
    }
    return false;
}

void GamepadSelector::addCard(SDL_GameController* controller, SDL_JoystickID instanceId, const QString& id, const QString& name)
{
    Card card;
    card.controller = controller;
    card.instanceId = instanceId;
    card.id = id;
    card.name = name;
    card.side = m_SavedSides.value(id, -1);
    card.ready = false;
    card.flashUntil = 0;
    card.stickDirection = 0;
    m_Cards.append(card);

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Split screen gamepad: %s (%s), side %d",
                qPrintable(card.name), qPrintable(id), card.side);
    m_NeedsRender = true;
}

void GamepadSelector::removeGamepad(SDL_JoystickID instanceId)
{
    for (int i = 0; i < m_Cards.size(); i++) {
        if (m_Cards[i].instanceId == instanceId) {
            if (m_Cards[i].controller != nullptr) {
                SDL_GameControllerClose(m_Cards[i].controller);
            }
            // Where it was is kept, for if it comes back
            m_SavedSides[m_Cards[i].id] = m_Cards[i].side;
            m_Cards.removeAt(i);
            m_NeedsRender = true;

            // The ones left may all be ready now
            checkAllReady();
            return;
        }
    }
}

GamepadSelector::Card* GamepadSelector::findCard(SDL_JoystickID instanceId)
{
    for (Card& card : m_Cards) {
        if (card.instanceId == instanceId) {
            return &card;
        }
    }
    return nullptr;
}

void GamepadSelector::move(Card& card, int direction)
{
    // A confirmed card stays put until B takes it back
    if (card.ready) {
        return;
    }

    // Left (or up) goes from the right to the middle and from the middle to the left
    int side = card.side;
    if (direction < 0) {
        side = side == 1 ? -1 : 0;
    }
    else {
        side = side == 0 ? -1 : 1;
    }

    if (side != card.side) {
        card.side = side;
        m_NeedsRender = true;
    }
}

void GamepadSelector::setReady(Card& card, bool ready)
{
    // Only a gamepad with a side can be ready
    if (ready && card.side < 0) {
        return;
    }
    if (card.ready != ready) {
        card.ready = ready;
        m_NeedsRender = true;
    }
}

void GamepadSelector::checkAllReady()
{
    if (!m_GamepadsOpen || m_Cards.isEmpty()) {
        return;
    }
    for (const Card& card : std::as_const(m_Cards)) {
        if (card.side < 0 || !card.ready) {
            return;
        }
    }
    emit accepted();
}

void GamepadSelector::flash(Card& card)
{
    card.flashUntil = m_Clock.elapsed() + FLASH_MS;
    m_NeedsRender = true;

    // So its player knows which card is theirs
    if (card.controller != nullptr) {
        SDL_GameControllerRumble(card.controller, 0x5000, 0x5000, 120);
    }
    else {
        m_XboxGamepads->rumble(card.instanceId, 0x5000, 0x5000, 120);
    }
}

bool GamepadSelector::handleEvent(const SDL_Event& event)
{
    if (m_Window == nullptr) {
        return false;
    }

    switch (event.type) {
    case SDL_QUIT:
        if (m_GamepadsOpen) {
            emit canceled();
        }
        return true;

    case SDL_WINDOWEVENT:
        m_NeedsRender = true;
        return true;

    case SDL_KEYDOWN:
        if (!m_GamepadsOpen || event.key.repeat) {
            return true;
        }
        switch (event.key.keysym.sym) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            emit accepted();
            break;
        case SDLK_ESCAPE:
            emit canceled();
            break;
        }
        return true;

    case SDL_MOUSEMOTION: {
        bool hovered = m_QuitRect.contains(event.motion.x, event.motion.y);
        if (hovered != m_QuitHovered) {
            m_QuitHovered = hovered;
            m_NeedsRender = true;
        }
        hovered = m_StartRect.contains(event.motion.x, event.motion.y);
        if (hovered != m_StartHovered) {
            m_StartHovered = hovered;
            m_NeedsRender = true;
        }
        return true;
    }

    case SDL_MOUSEBUTTONUP:
        if (m_GamepadsOpen && event.button.button == SDL_BUTTON_LEFT) {
            if (m_QuitRect.contains(event.button.x, event.button.y)) {
                emit canceled();
            }
            // As Enter: both start, whatever the gamepads say
            else if (m_StartRect.contains(event.button.x, event.button.y)) {
                emit accepted();
            }
        }
        return true;

    case SDL_CONTROLLERDEVICEADDED:
        addGamepad(event.cdevice.which);
        return true;

    case SDL_CONTROLLERDEVICEREMOVED:
        removeGamepad(event.cdevice.which);
        return true;

    case SDL_CONTROLLERBUTTONDOWN: {
        Card* card = findCard(event.cbutton.which);
        if (card == nullptr || !m_GamepadsOpen) {
            return true;
        }

        flash(*card);
        switch (event.cbutton.button) {
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            if (!m_Horizontal) {
                move(*card, -1);
            }
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            if (!m_Horizontal) {
                move(*card, 1);
            }
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            if (m_Horizontal) {
                move(*card, -1);
            }
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            if (m_Horizontal) {
                move(*card, 1);
            }
            break;
        case SDL_CONTROLLER_BUTTON_START:
        case SDL_CONTROLLER_BUTTON_A:
            setReady(*card, true);
            checkAllReady();
            break;
        case SDL_CONTROLLER_BUTTON_B:
            setReady(*card, false);
            break;
        case SDL_CONTROLLER_BUTTON_X:
            // As Enter: both start without waiting for gamepads that aren't playing
            emit accepted();
            break;
        case SDL_CONTROLLER_BUTTON_BACK:
            emit canceled();
            break;
        }
        return true;
    }

    case SDL_CONTROLLERAXISMOTION: {
        Card* card = findCard(event.caxis.which);
        if (card == nullptr || !m_GamepadsOpen) {
            return true;
        }
        if (event.caxis.axis != (m_Horizontal ? SDL_CONTROLLER_AXIS_LEFTY : SDL_CONTROLLER_AXIS_LEFTX)) {
            return true;
        }

        int value = event.caxis.value;
        if (card->stickDirection == 0) {
            if (value > STICK_PUSH || value < -STICK_PUSH) {
                card->stickDirection = value > 0 ? 1 : -1;
                move(*card, card->stickDirection);
                flash(*card);
            }
        }
        else if (value < STICK_RELEASE && value > -STICK_RELEASE) {
            card->stickDirection = 0;
        }
        return true;
    }

    case SDL_CONTROLLERBUTTONUP:
    case SDL_JOYAXISMOTION:
    case SDL_JOYBUTTONDOWN:
    case SDL_JOYBUTTONUP:
    case SDL_JOYHATMOTION:
    case SDL_MOUSEBUTTONDOWN:
    case SDL_KEYUP:
        return true;

    default:
        return false;
    }
}

void GamepadSelector::tick()
{
    if (m_Window == nullptr) {
        return;
    }

    // A flash ending
    qint64 now = m_Clock.elapsed();
    for (Card& card : m_Cards) {
        if (card.flashUntil != 0 && card.flashUntil <= now) {
            card.flashUntil = 0;
            m_NeedsRender = true;
        }
    }

    if (m_NeedsRender) {
        render();
        blit();
    }
}

void GamepadSelector::render()
{
    m_NeedsRender = false;

#ifdef Q_OS_WIN32
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(m_Window, &info)) {
        return;
    }
    RECT clientRect;
    if (!GetClientRect(info.info.win.window, &clientRect)) {
        return;
    }
    QSize size(clientRect.right - clientRect.left, clientRect.bottom - clientRect.top);
#else
    int w, h;
    SDL_GetWindowSize(m_Window, &w, &h);
    QSize size(w, h);
#endif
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

    // The split
    painter.setPen(QPen(k_DividerColor, qMax(1.0, 2 * s)));
    if (m_Horizontal) {
        painter.drawLine(QPointF(0, height / 2.0), QPointF(width, height / 2.0));
    }
    else {
        painter.drawLine(QPointF(width / 2.0, 0), QPointF(width / 2.0, height));
    }

    // Each side's host and app, at the top of its half
    QFont labelFont = QGuiApplication::font();
    labelFont.setPixelSize(qMax(1, qRound(LABEL_SIZE * s)));
    labelFont.setBold(true);
    painter.setFont(labelFont);
    painter.setPen(Qt::white);
    for (int side = 0; side < 2; side++) {
        QRect half = m_Horizontal ? QRect(0, side * height / 2, width, height / 2)
                                  : QRect(side * width / 2, 0, width / 2, height);
        painter.drawText(QRect(half.x(), half.y() + qRound(LABEL_MARGIN * s) - qRound(LABEL_SIZE * s),
                               half.width(), qRound(LABEL_SIZE * s * 2)),
                         Qt::AlignCenter, m_Labels[side]);
    }

    // The Quit button, in the top right corner
    QFont quitFont = QGuiApplication::font();
    quitFont.setPixelSize(qMax(1, qRound(QUIT_TEXT_SIZE * s)));
    QString quitText = tr("Quit");
    int quitHeight = qRound(QUIT_HEIGHT * s);
    int quitWidth = QFontMetrics(quitFont).horizontalAdvance(quitText) + quitHeight * 2;
    m_QuitRect = QRect(width - qRound(QUIT_MARGIN * s) - quitWidth, qRound(QUIT_MARGIN * s), quitWidth, quitHeight);
    {
        const qreal stroke = CARD_STROKE * s;
        QPainterPath path;
        path.addRoundedRect(QRectF(m_QuitRect).adjusted(stroke / 2, stroke / 2, -stroke / 2, -stroke / 2),
                            quitHeight / 2.0, quitHeight / 2.0);
        painter.fillPath(path, m_QuitHovered ? QColor(0x60, 0x20, 0x20) : k_CardColor);
        painter.strokePath(path, QPen(QColor(0x70, 0x70, 0x70), stroke));

        QFont iconFont(MaterialSymbols::family());
        iconFont.setPixelSize(qMax(1, qRound(QUIT_TEXT_SIZE * s * 1.5)));
        painter.setFont(iconFont);
        painter.setPen(Qt::white);
        painter.drawText(QRect(m_QuitRect.x() + quitHeight / 3, m_QuitRect.y(), quitHeight, quitHeight),
                         Qt::AlignCenter, MaterialSymbols::glyph("close"));
        painter.setFont(quitFont);
        painter.drawText(m_QuitRect.adjusted(quitHeight, 0, -quitHeight / 2, 0), Qt::AlignCenter, quitText);
    }

    // The cards. Each keeps its place along the split (its order), and moving it only
    // changes which column (or row, split horizontally) it's in: a side's, or the middle.
    const int cardWidth = qRound(CARD_WIDTH * s);
    const int cardHeight = qRound(CARD_HEIGHT * s);
    const int gap = qRound(CARD_GAP * s);
    const qreal stroke = CARD_STROKE * s;

    QFont cardFont = QGuiApplication::font();
    cardFont.setPixelSize(qMax(1, qRound(CARD_TEXT_SIZE * s)));
    QFont stateFont = QGuiApplication::font();
    stateFont.setPixelSize(qMax(1, qRound(CARD_STATE_SIZE * s)));
    QFont iconFont(MaterialSymbols::family());
    iconFont.setPixelSize(qMax(1, qRound(CARD_ICON_SIZE * s)));
    QFont captionFont = QGuiApplication::font();
    captionFont.setPixelSize(qMax(1, qRound(CAPTION_SIZE * s)));

    const int count = m_Cards.size();
    const qreal stackLength = m_Horizontal ? count * cardWidth + (count - 1) * gap
                                           : count * cardHeight + (count - 1) * gap;
    const qreal stackStart = ((m_Horizontal ? width : height) - stackLength) / 2;

    int readyCount = 0;
    bool anyInMiddle = false;
    for (int i = 0; i < count; i++) {
        const Card& card = m_Cards[i];
        if (card.ready) {
            readyCount++;
        }
        if (card.side < 0) {
            anyInMiddle = true;
        }

        // A quarter of the way across for the first side, the middle, three quarters for the second
        qreal across = card.side == 0 ? 0.25 : card.side == 1 ? 0.75 : 0.5;
        QRectF rect;
        if (m_Horizontal) {
            rect = QRectF(stackStart + i * (cardWidth + gap), height * across - cardHeight / 2.0, cardWidth, cardHeight);
        }
        else {
            rect = QRectF(width * across - cardWidth / 2.0, stackStart + i * (cardHeight + gap), cardWidth, cardHeight);
        }

        bool lit = card.flashUntil != 0;
        QColor fill = lit ? QColor(Qt::white) :
                      card.ready ? k_ReadyCardColor :
                      card.side >= 0 ? k_AssignedCardColor : k_CardColor;
        QColor border = lit ? QColor(Qt::white) : card.ready ? k_ReadyStrokeColor : QColor(0x70, 0x70, 0x70);
        QPainterPath path;
        path.addRoundedRect(rect.adjusted(stroke / 2, stroke / 2, -stroke / 2, -stroke / 2),
                            CARD_CORNER_RADIUS * s, CARD_CORNER_RADIUS * s);
        painter.fillPath(path, fill);
        painter.strokePath(path, QPen(border, stroke));

        QColor textColor = lit ? Qt::black : Qt::white;
        int padding = qRound(12 * s);
        int iconSize = qRound(CARD_ICON_SIZE * s);
        QRectF iconRect(rect.x() + padding, rect.y(), iconSize, rect.height());
        QString icon = MaterialSymbols::glyph(card.ready ? "check_circle" : "sports_esports");
        if (!icon.isEmpty()) {
            painter.setFont(iconFont);
            painter.setPen(textColor);
            painter.drawText(iconRect, Qt::AlignCenter, icon);
        }

        // The name, and under it what the card is waiting for
        QRectF textRect(iconRect.right() + padding, rect.y(), rect.right() - iconRect.right() - 2 * padding, rect.height());
        QString state = card.ready ? tr("Ready") :
                        card.side >= 0 ? tr("Press Start or A when ready") :
                                         (m_Horizontal ? tr("Push up or down to pick a side")
                                                       : tr("Push left or right to pick a side"));
        QFontMetrics nameMetrics(cardFont);
        QFontMetrics stateMetrics(stateFont);
        qreal textHeight = nameMetrics.height() + stateMetrics.height();
        qreal top = rect.y() + (rect.height() - textHeight) / 2;

        painter.setFont(cardFont);
        painter.setPen(textColor);
        painter.drawText(QRectF(textRect.x(), top, textRect.width(), nameMetrics.height()),
                         Qt::AlignVCenter | Qt::AlignLeft,
                         nameMetrics.elidedText(card.name, Qt::ElideRight, (int)textRect.width()));
        painter.setFont(stateFont);
        painter.setPen(lit ? QColor(Qt::black) : k_CaptionColor);
        painter.drawText(QRectF(textRect.x(), top + nameMetrics.height(), textRect.width(), stateMetrics.height()),
                         Qt::AlignVCenter | Qt::AlignLeft,
                         stateMetrics.elidedText(state, Qt::ElideRight, (int)textRect.width()));
    }

    // Over the middle's place, while any gamepad is there
    if (anyInMiddle) {
        painter.setFont(captionFont);
        painter.setPen(k_CaptionColor);
        QRectF caption = m_Horizontal ?
                    QRectF(0, height / 2.0 - cardHeight / 2.0 - CAPTION_SIZE * s * 2.5, width, CAPTION_SIZE * s * 2) :
                    QRectF(width / 2.0 - cardWidth, stackStart - CAPTION_SIZE * s * 2.5, cardWidth * 2, CAPTION_SIZE * s * 2);
        painter.drawText(caption, Qt::AlignCenter, tr("Not playing"));
    }

    // How far along everyone is, then how it works, at the bottom
    QFont statusFont = QGuiApplication::font();
    statusFont.setPixelSize(qMax(1, qRound(STATUS_SIZE * s)));
    QFont hintFont = QGuiApplication::font();
    hintFont.setPixelSize(qMax(1, qRound(HINT_SIZE * s)));

    QString status = count == 0 ? tr("No gamepads are connected. Click Start or press Enter.") :
                                  tr("%1 of %2 gamepads ready. Both sides start once every gamepad is ready.")
                                      .arg(readyCount).arg(count);
    QString hint = m_Horizontal ?
                tr("Up or down: pick a side    Start or A: ready    B: change    X: start now    Back or Esc: quit") :
                tr("Left or right: pick a side    Start or A: ready    B: change    X: start now    Back or Esc: quit");

    int hintHeight = qRound(HINT_SIZE * s * 2);
    int hintTop = height - qRound(HINT_MARGIN * s) - hintHeight;
    int statusHeight = qRound(STATUS_SIZE * s * 2);
    painter.setFont(statusFont);
    painter.setPen(Qt::white);
    painter.drawText(QRect(0, hintTop - statusHeight, width, statusHeight), Qt::AlignCenter, status);
    painter.setFont(hintFont);
    painter.setPen(k_CaptionColor);
    painter.drawText(QRect(0, hintTop, width, hintHeight), Qt::AlignCenter, hint);

    // The Start button, centered above them
    QFont startFont = QGuiApplication::font();
    startFont.setPixelSize(qMax(1, qRound(START_TEXT_SIZE * s)));
    startFont.setBold(true);
    QString startText = tr("Start");
    int startHeight = qRound(START_HEIGHT * s);
    int startWidth = QFontMetrics(startFont).horizontalAdvance(startText) + startHeight * 2;
    m_StartRect = QRect((width - startWidth) / 2, hintTop - statusHeight - qRound(START_GAP * s) - startHeight,
                        startWidth, startHeight);
    {
        QPainterPath path;
        path.addRoundedRect(QRectF(m_StartRect), startHeight / 2.0, startHeight / 2.0);
        painter.fillPath(path, m_StartHovered ? QColor(0x43, 0xa0, 0x47) : QColor(0x38, 0x8e, 0x3c));

        QFont iconFont(MaterialSymbols::family());
        iconFont.setPixelSize(qMax(1, qRound(START_TEXT_SIZE * s * 1.6)));
        painter.setFont(iconFont);
        painter.setPen(Qt::white);
        painter.drawText(QRect(m_StartRect.x() + startHeight / 3, m_StartRect.y(), startHeight, startHeight),
                         Qt::AlignCenter, MaterialSymbols::glyph("play_arrow"));
        painter.setFont(startFont);
        painter.drawText(m_StartRect.adjusted(startHeight, 0, -startHeight / 2, 0), Qt::AlignCenter, startText);
    }
}

void GamepadSelector::blit()
{
#ifdef Q_OS_WIN32
    if (m_Image.isNull()) {
        return;
    }

    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(m_Window, &info)) {
        return;
    }

    HWND hwnd = info.info.win.window;
    HDC dc = GetDC(hwnd);
    if (dc == nullptr) {
        return;
    }

    // A top-down DIB (Format_RGB32 is BGRX in memory)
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
