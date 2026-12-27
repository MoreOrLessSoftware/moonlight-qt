// The overlay menu's input and actions (see OverlayMenu for how it's drawn)

#include "session.h"

#include <Limelight.h>
#include "SDL_compat.h"

#include <QCoreApplication>

#include "splitscreen.h"

// How long a message (like why a host command failed) shows on its button
#define OVERLAY_MENU_MESSAGE_MS 4000

// A host group's button without an icon of its own, by where the group comes from
static QString defaultGroupIcon(const QString& kind)
{
    if (kind == "app") {
        return "videogame_asset";
    }
    else if (kind == "program") {
        return "web_asset";
    }
    else if (kind == "plugin") {
        return "extension";
    }
    return "folder";
}

// The stats overlay's choices, as in the settings. The option's index is the mode.
static const char* const k_PerfOverlayModeNames[] = {
    QT_TRANSLATE_NOOP("OverlayMenu", "Off"),
    QT_TRANSLATE_NOOP("OverlayMenu", "Minimal"),
    QT_TRANSLATE_NOOP("OverlayMenu", "Minimal (with total latency)"),
    QT_TRANSLATE_NOOP("OverlayMenu", "Compact"),
    QT_TRANSLATE_NOOP("OverlayMenu", "Compact (with total latency)"),
    QT_TRANSLATE_NOOP("OverlayMenu", "Basic"),
    QT_TRANSLATE_NOOP("OverlayMenu", "Detailed"),
    QT_TRANSLATE_NOOP("OverlayMenu", "Detailed (offset from top)"),
};
static_assert(SDL_arraysize(k_PerfOverlayModeNames) == StreamingPreferences::POM_DETAILED_OFFSET + 1,
              "A name for each stats overlay mode");

// Network jitter tolerance's choices, as in the settings
static const int k_JitterTolerancePercentiles[] = { 90, 97, 99 };

// Screen Split's choices: this side's share of the display, in percent
static const int k_ScreenSplitShares[] = { 30, 40, 50, 60, 70 };

// The volume slider's step in percent, how long left or right is held before it goes on by
// itself, and how often it steps then
#define VOLUME_STEP 5
#define VOLUME_REPEAT_DELAY_MS 400
#define VOLUME_REPEAT_MS 70

void Session::openOverlayMenu(int slot)
{
    if (m_OverlayMenu.isOpen()) {
        return;
    }

    // Guide and Mouse need a gamepad to act for
    m_OverlayMenu.setShowGamepadButtons(m_InputHandler->getFirstGamepadSlot() >= 0);
    m_OverlayMenu.setShowScreenSplit(SplitScreen::canRequestSplit());
    m_OverlayMenu.setShowGameVolume(SplitScreen::gameVolume() >= 0);
    if (!m_OverlayMenu.open(m_Window)) {
        return;
    }

    m_OverlayMenuSlot = slot;
    m_VolumeDirection = 0;
    m_InputHandler->notifyOverlayMenuOpened();

    // The host's gamepads work the menu too while it's open, rather than the game
    LiSendOverlayMenuState(true);

    // The host's commands can depend on what's running there now
    fetchHostCommands();

    // The pointer is shown for clicking the menu's buttons, and captured again as it closes
    m_OverlayMenuPressedButton = false;
    m_OverlayMenuDraggingSlider = false;
    m_OverlayMenuReleasedMouse = m_InputHandler->isCaptureActive();
    if (m_OverlayMenuReleasedMouse) {
        m_InputHandler->setCaptureActive(false);
    }
}

void Session::handleOverlayMenuMouseButton(int x, int y, int button, bool pressed)
{
    if (!m_OverlayMenu.isOpen()) {
        return;
    }

    if (button == SDL_BUTTON_LEFT) {
        // The slider follows the mouse from the press, until it's released anywhere
        if (!pressed && m_OverlayMenuDraggingSlider) {
            m_OverlayMenuDraggingSlider = false;
            return;
        }

        bool onButton = m_OverlayMenu.selectAt(x, y);
        if (pressed && onButton && m_OverlayMenu.isOnSlider()) {
            m_OverlayMenuDraggingSlider = true;
            m_VolumeDirection = 0;
            setVolumeFromMenu(m_OverlayMenu.sliderValueAt(x));
            return;
        }

        // Acting on the release, as Moonlight captures the mouse on a release, so the host
        // doesn't get a release without a press once the mouse is captured again
        if (pressed) {
            m_OverlayMenuPressedButton = onButton;
        }
        else if (onButton && m_OverlayMenuPressedButton) {
            activateOverlayMenuAction(m_OverlayMenu.selectedAction());
        }
        else if (!onButton && !m_OverlayMenuPressedButton) {
            // A click outside the menu closes it, like a popup
            closeOverlayMenu();
        }
    }
    else if (button == SDL_BUTTON_RIGHT && !pressed) {
        // Back, like B
        handleOverlayMenuInput(B_FLAG, -1);
    }
}

void Session::handleOverlayMenuMouseMotion(int x, int y)
{
    if (!m_OverlayMenu.isOpen()) {
        return;
    }

    if (m_OverlayMenuDraggingSlider) {
        setVolumeFromMenu(m_OverlayMenu.sliderValueAt(x));
    }
    else {
        m_OverlayMenu.selectAt(x, y);
    }
}

void Session::closeOverlayMenu()
{
    // The menu's closed handler gives the input back to the host
    m_OverlayMenu.close();
}

void Session::handleOverlayMenuInput(int buttons, int slot)
{
    // A gamepad's buttons act for that gamepad, and the keyboard's for the one that opened
    // the menu (or the first one)
    if (slot >= 0) {
        m_OverlayMenuSlot = slot;
    }

    // Several at once can come from one GameInput reading. Once one closes the menu, the
    // rest are dropped.
    static const int k_MenuButtons[] = {
        UP_FLAG, DOWN_FLAG, LEFT_FLAG, RIGHT_FLAG,
        A_FLAG, B_FLAG, BACK_FLAG, X_FLAG, PLAY_FLAG, RB_FLAG,
    };
    for (int button : k_MenuButtons) {
        if (!(buttons & button) || !m_OverlayMenu.isOpen()) {
            continue;
        }

        bool mainButtons = m_OverlayMenu.isOnMainButtons();

        switch (button) {
        case UP_FLAG:
            m_OverlayMenu.navigate(OverlayMenu::DirectionUp);
            break;
        case DOWN_FLAG:
            m_OverlayMenu.navigate(OverlayMenu::DirectionDown);
            break;
        case LEFT_FLAG:
            if (m_OverlayMenu.isOnSlider()) {
                stepVolume(LEFT_FLAG);
            }
            else {
                m_OverlayMenu.navigate(OverlayMenu::DirectionLeft);
            }
            break;
        case RIGHT_FLAG:
            if (m_OverlayMenu.isOnSlider()) {
                stepVolume(RIGHT_FLAG);
            }
            else {
                m_OverlayMenu.navigate(OverlayMenu::DirectionRight);
            }
            break;

        case A_FLAG:
            activateOverlayMenuAction(m_OverlayMenu.selectedAction());
            break;

        // B (or Select, like Android's back button) goes back from a page, or closes
        case B_FLAG:
        case BACK_FLAG:
            if (mainButtons) {
                closeOverlayMenu();
            }
            else {
                m_OverlayMenu.showMainButtons();
            }
            break;

        // Shortcuts to the main buttons, as on the Android client
        case X_FLAG:
            if (mainButtons) {
                activateOverlayMenuAction(OverlayMenu::ActionMouseEmulation);
            }
            break;
        case PLAY_FLAG:
            if (mainButtons) {
                activateOverlayMenuAction(OverlayMenu::ActionGuide);
            }
            break;
        case RB_FLAG:
            if (mainButtons) {
                activateOverlayMenuAction(OverlayMenu::ActionStats);
            }
            break;
        }
    }
}

void Session::handleRemoteOverlayMenu(int action, int buttons, short leftStickX, short leftStickY)
{
    switch (action) {
    case LI_REMOTE_MENU_TOGGLE:
        if (m_OverlayMenu.isOpen()) {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Closing the overlay menu from a gamepad on the host");
            closeOverlayMenu();
        }
        else {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Opening the overlay menu from a gamepad on the host");
            openOverlayMenu(-1);

            // What's already held isn't a press, and a stick already pushed has to come back
            // before it moves the selection
            m_RemoteMenuButtons = buttons;
            m_RemoteMenuStickDirection = SdlInputHandler::getOverlayMenuStickDirection(leftStickX, leftStickY, 0);
        }
        break;

    case LI_REMOTE_MENU_CLOSE:
        if (m_OverlayMenu.isOpen()) {
            closeOverlayMenu();
        }
        break;

    case LI_REMOTE_MENU_INPUT: {
        int pressed = buttons & ~m_RemoteMenuButtons;
        m_RemoteMenuButtons = buttons;

        int direction = SdlInputHandler::getOverlayMenuStickDirection(leftStickX, leftStickY, m_RemoteMenuStickDirection);
        if (direction != m_RemoteMenuStickDirection) {
            m_RemoteMenuStickDirection = direction;
            pressed |= direction;
        }

        // The host only sends input while it knows the menu is open, but it may have just closed
        if (pressed != 0 && m_OverlayMenu.isOpen()) {
            handleOverlayMenuInput(pressed, -1);
        }
        break;
    }

    default:
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Unknown remote overlay menu action: %d",
                    action);
        break;
    }
}

void Session::activateOverlayMenuAction(int action)
{
    switch (action) {
    case OverlayMenu::ActionGuide:
        closeOverlayMenu();
        m_InputHandler->sendGuideButton(m_OverlayMenuSlot);
        break;

    case OverlayMenu::ActionMouseEmulation:
        closeOverlayMenu();
        m_InputHandler->toggleMouseEmulation(m_OverlayMenuSlot);
        break;

    case OverlayMenu::ActionStats: {
        // For the rest of this session, as on the Android client, and saved as the setting too
        // if so set (see saveOverlayMenuChoice())
        int mode = m_OverlayManager.isOverlayEnabled(Overlay::OverlayDebug) ?
                    m_OverlayManager.getDebugOverlayMode() : (int)StreamingPreferences::POM_OFF;
        QStringList labels;
        for (const char* name : k_PerfOverlayModeNames) {
            labels.append(QCoreApplication::translate("OverlayMenu", name));
        }
        m_OverlayMenu.showOptions(action, labels, mode);
        break;
    }

    case OverlayMenu::ActionJitterTolerance: {
        int percentile = m_PacingArrivalPercentileOverride != 0 ?
                    m_PacingArrivalPercentileOverride : StreamingPreferences::get()->pacingArrivalPercentile;
        int checked = -1;
        for (int i = 0; i < (int)SDL_arraysize(k_JitterTolerancePercentiles); i++) {
            if (k_JitterTolerancePercentiles[i] == percentile) {
                checked = i;
            }
        }
        m_OverlayMenu.showOptions(action,
                                  { QCoreApplication::translate("OverlayMenu", "Lowest Latency"),
                                    QCoreApplication::translate("OverlayMenu", "Balanced"),
                                    QCoreApplication::translate("OverlayMenu", "Smoothest") },
                                  checked);
        break;
    }

    case OverlayMenu::ActionLateFrames: {
        int lateFrames = m_PyrowaveLateFramesOverride >= 0 ?
                    m_PyrowaveLateFramesOverride : (int)StreamingPreferences::get()->pyrowaveLateFrames;
        // In the order of StreamingPreferences::PyrowaveLateFrames, as in the settings
        m_OverlayMenu.showOptions(action,
                                  { QCoreApplication::translate("OverlayMenu", "Off (no blur)"),
                                    QCoreApplication::translate("OverlayMenu", "Balanced"),
                                    QCoreApplication::translate("OverlayMenu", "Smoother (more blur)") },
                                  lateFrames);
        break;
    }

    case OverlayMenu::ActionScreenSplit: {
        int share = SplitScreen::share();
        QStringList labels;
        int checked = -1;
        for (int i = 0; i < (int)SDL_arraysize(k_ScreenSplitShares); i++) {
            labels.append(k_ScreenSplitShares[i] == 50 ?
                              QCoreApplication::translate("OverlayMenu", "Even (50%)") :
                              QCoreApplication::translate("OverlayMenu", "This side %1%").arg(k_ScreenSplitShares[i]));
            if (k_ScreenSplitShares[i] == share) {
                checked = i;
            }
        }
        m_OverlayMenu.showOptions(action, labels, checked);
        break;
    }

    case OverlayMenu::ActionVolume:
        m_OverlayMenu.showSlider(action, SplitScreen::volume());
        break;

    case OverlayMenu::ActionGameVolume:
        m_OverlayMenu.showSlider(action, SplitScreen::gameVolume());
        break;

    case OverlayMenu::ActionSlider:
        // It's already set, so this is done with it
        m_OverlayMenu.showMainButtons();
        break;

    case OverlayMenu::ActionDisconnectPage:
        m_OverlayMenu.showDisconnectPage();
        break;

    case OverlayMenu::ActionQuit: {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Quitting the session from the overlay menu");
        closeOverlayMenu();

        // The host app is quit whatever the settings say
        m_QuitHostApp = true;

        SDL_Event event = {};
        event.type = SDL_QUIT;
        event.quit.timestamp = SDL_GetTicks();
        SDL_PushEvent(&event);
        break;
    }

    case OverlayMenu::ActionDisconnect: {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Disconnecting from the overlay menu");
        closeOverlayMenu();

        // The host app keeps running whatever the settings say
        setLeaveHostAppRunning();

        SDL_Event event = {};
        event.type = SDL_QUIT;
        event.quit.timestamp = SDL_GetTicks();
        SDL_PushEvent(&event);
        break;
    }

    case OverlayMenu::ActionClose:
        closeOverlayMenu();
        break;

    case OverlayMenu::ActionBack:
        m_OverlayMenu.showMainButtons();
        break;

    default:
        if (action >= OverlayMenu::ActionGroupCommandBase) {
            int group = m_OverlayMenu.getGroup();
            int index = action - OverlayMenu::ActionGroupCommandBase;
            if (group >= 0 && group < m_HostCommands.groups.size() &&
                    index < m_HostCommands.groups[group].commands.size()) {
                runHostCommand(m_HostCommands.groups[group].commands[index], action);
            }
        }
        else if (action >= OverlayMenu::ActionHostGroupBase) {
            m_OverlayMenu.showGroup(action - OverlayMenu::ActionHostGroupBase);
        }
        else if (action >= OverlayMenu::ActionHostCommandBase) {
            int index = action - OverlayMenu::ActionHostCommandBase;
            if (index < m_HostCommands.commands.size()) {
                runHostCommand(m_HostCommands.commands[index], action);
            }
        }
        else if (action >= OverlayMenu::ActionOptionBase) {
            pickOverlayMenuOption(action - OverlayMenu::ActionOptionBase);
        }
        else if (action >= OverlayMenu::ActionCustomBase &&
                 action - OverlayMenu::ActionCustomBase < m_OverlayMenuCommands.size()) {
            const OverlayMenuCommand& command = m_OverlayMenuCommands[action - OverlayMenu::ActionCustomBase];

            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Sending the overlay menu's custom command: %s",
                        qPrintable(OverlayMenuCommand::describeKeys(command.steps)));

            // Closing first gives the game its focus back before the keys arrive. Otherwise the
            // menu stays open for more, unless the session is ending once they're sent.
            if (command.postAction == OverlayMenuCommand::PostActionCloseMenu) {
                closeOverlayMenu();
            }

            SdlInputHandler::KeySequenceTarget target = SdlInputHandler::KeySequenceHostOnly;
            switch (command.target) {
            case OverlayMenuCommand::TargetHost:
                target = SdlInputHandler::KeySequenceHostOnly;
                break;
            case OverlayMenuCommand::TargetClient:
                target = SdlInputHandler::KeySequenceClientOnly;
                break;
            case OverlayMenuCommand::TargetClientThenHost:
                target = SdlInputHandler::KeySequenceClientThenHost;
                break;
            case OverlayMenuCommand::TargetHostThenClient:
                target = SdlInputHandler::KeySequenceHostThenClient;
                break;
            }

            m_InputHandler->sendKeySequence(command.steps, target, command.targetDelayMs,
                                            SDL_CODE_OVERLAY_MENU_COMMAND_DONE,
                                            (void*)(intptr_t)command.postAction,
                                            (void*)(intptr_t)m_OverlayMenuCommandToken);
        }
        break;
    }
}

void Session::setVolumeFromMenu(int percent)
{
    if (percent < 0 || percent == m_OverlayMenu.getSliderValue()) {
        return;
    }

    if (m_OverlayMenu.getSliderAction() == OverlayMenu::ActionGameVolume) {
        SplitScreen::changeGameVolume(percent);
    }
    else {
        // The audio thread takes it with its next packet
        SplitScreen::changeVolume(percent);
    }
    m_OverlayMenu.setSliderValue(percent);
}

void Session::stepVolume(int direction)
{
    // To the next multiple of the step, as the mouse can leave it between two
    int volume = m_OverlayMenu.getSliderValue();
    setVolumeFromMenu(direction == RIGHT_FLAG ? qMin(100, (volume / VOLUME_STEP + 1) * VOLUME_STEP) :
                                                qMax(0, (volume - 1) / VOLUME_STEP * VOLUME_STEP));

    m_VolumeDirection = direction;
    m_VolumeHold++;
    scheduleVolumeRepeat(VOLUME_REPEAT_DELAY_MS);
}

void Session::scheduleVolumeRepeat(int delayMs)
{
    SDL_AddTimer(delayMs, [](Uint32, void* param) -> Uint32 {
        SDL_Event event = {};
        event.type = SDL_USEREVENT;
        event.user.code = SDL_CODE_OVERLAY_MENU_VOLUME_REPEAT;
        event.user.data1 = param;
        SDL_PushEvent(&event);
        return 0;
    }, (void*)(intptr_t)m_VolumeHold);
}

void Session::handleVolumeRepeat(const SDL_UserEvent& event)
{
    // Only for the last press, while it's still held on this PC or a gamepad on the host
    if ((int)(intptr_t)event.data1 != m_VolumeHold || m_VolumeDirection == 0 || !m_OverlayMenu.isOnSlider()) {
        return;
    }
    if (!((m_RemoteMenuButtons | m_RemoteMenuStickDirection) & m_VolumeDirection) &&
            !m_InputHandler->isOverlayMenuDirectionHeld(m_VolumeDirection)) {
        m_VolumeDirection = 0;
        return;
    }

    int volume = m_OverlayMenu.getSliderValue();
    setVolumeFromMenu(qBound(0, volume + (m_VolumeDirection == RIGHT_FLAG ? VOLUME_STEP : -VOLUME_STEP), 100));
    scheduleVolumeRepeat(VOLUME_REPEAT_MS);
}

void Session::finishOverlayMenuCommand(const SDL_UserEvent& event)
{
    // One from an earlier session has nothing to do with this one
    if ((int)(intptr_t)event.data2 != m_OverlayMenuCommandToken) {
        return;
    }

    switch ((int)(intptr_t)event.data1) {
    case OverlayMenuCommand::PostActionDisconnect: {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Disconnecting after the overlay menu's custom command");
        closeOverlayMenu();
        setLeaveHostAppRunning();

        SDL_Event quitEvent = {};
        quitEvent.type = SDL_QUIT;
        quitEvent.quit.timestamp = SDL_GetTicks();
        SDL_PushEvent(&quitEvent);
        break;
    }

    case OverlayMenuCommand::PostActionQuit: {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Quitting the session after the overlay menu's custom command");
        closeOverlayMenu();
        m_QuitHostApp = true;

        SDL_Event quitEvent = {};
        quitEvent.type = SDL_QUIT;
        quitEvent.quit.timestamp = SDL_GetTicks();
        SDL_PushEvent(&quitEvent);
        break;
    }

    default:
        break;
    }
}

void Session::fetchHostCommands()
{
    if (!m_HostCommandsSupported || m_HostCommandsFetching) {
        return;
    }

    m_HostCommandsFetching = true;
    HostCommandsClient::fetch(m_HostCommandsTarget, m_OverlayMenuCommandToken);
}

void Session::handleHostCommandsFetched(const SDL_UserEvent& event)
{
    QScopedPointer<HostCommandsFetchResult> result((HostCommandsFetchResult*)event.data1);
    if ((int)(intptr_t)event.data2 != m_OverlayMenuCommandToken) {
        return;
    }

    m_HostCommandsFetching = false;
    // The reload after a command that keeps the menu open is in, however it went: its spinner stops
    if (m_HostCommandAwaitingReload) {
        m_HostCommandAwaitingReload = false;
        m_OverlayMenu.setBusy(OverlayMenu::ActionNone);
    }
    if (result->unsupported) {
        m_HostCommandsSupported = false;
        m_HostCommands = {};
    }
    else if (result->ok) {
        m_HostCommands = result->commands;
    }
    else {
        // A failed request keeps what the menu has
        return;
    }

    QVector<QPair<QString, QString>> commands;
    for (const HostCommand& command : std::as_const(m_HostCommands.commands)) {
        commands.append({ command.icon, command.label });
    }

    QVector<OverlayMenu::HostGroup> groups;
    for (const HostCommandGroup& group : std::as_const(m_HostCommands.groups)) {
        OverlayMenu::HostGroup item;
        item.icon = group.icon.isEmpty() ? defaultGroupIcon(group.kind) : group.icon;
        item.label = group.label;
        for (const HostCommand& command : group.commands) {
            item.commands.append({ command.icon, command.label });
        }
        groups.append(item);
    }

    m_OverlayMenu.setHostCommands(commands, groups);
}

void Session::runHostCommand(const HostCommand& command, int action)
{
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Running the host's command: %s",
                qPrintable(command.label));

    // The menu stays open until the host answers, so a failure can show on the button. Until
    // then, its button shows a spinner.
    m_HostCommandRunningId = command.id;
    m_HostCommandRunningAction = action;
    m_HostCommandRunningCloses = command.closeMenu;
    m_HostCommandAwaitingReload = false;
    m_HostCommandRuns++;
    m_OverlayMenu.setBusy(action);
    scheduleHostCommandSpinner(OverlayMenu::BusySpinnerDelayMs);
    HostCommandsClient::run(m_HostCommandsTarget, command.id, m_OverlayMenuCommandToken);
}

void Session::handleHostCommandRan(const SDL_UserEvent& event)
{
    QScopedPointer<HostCommandRunResult> result((HostCommandRunResult*)event.data1);
    if ((int)(intptr_t)event.data2 != m_OverlayMenuCommandToken || result->id != m_HostCommandRunningId) {
        return;
    }

    m_HostCommandRunningId.clear();
    if (result->ok) {
        if (m_HostCommandRunningCloses) {
            m_OverlayMenu.setBusy(OverlayMenu::ActionNone);
            closeOverlayMenu();
        }
        else {
            // The menu stays open, so reload its commands: one may now show what it does next,
            // such as Resume after Suspend. The host answers once that has changed. The spinner
            // keeps turning until they arrive, so the old label doesn't flash back first.
            fetchHostCommands();
            if (m_HostCommandsFetching) {
                m_HostCommandAwaitingReload = true;
            }
            else {
                m_OverlayMenu.setBusy(OverlayMenu::ActionNone);
            }
        }
    }
    else {
        m_OverlayMenu.setBusy(OverlayMenu::ActionNone);
        showOverlayMenuMessage(m_HostCommandRunningAction, result->message);
    }
}

void Session::scheduleHostCommandSpinner(int delayMs)
{
    struct Tick {
        int token;
        int run;
    };
    SDL_AddTimer(delayMs, [](Uint32, void* param) -> Uint32 {
        auto tick = (Tick*)param;
        SDL_Event event = {};
        event.type = SDL_USEREVENT;
        event.user.code = SDL_CODE_OVERLAY_MENU_SPINNER;
        event.user.data1 = (void*)(intptr_t)tick->token;
        event.user.data2 = (void*)(intptr_t)tick->run;
        SDL_PushEvent(&event);
        delete tick;
        return 0;
    }, new Tick { m_OverlayMenuCommandToken, m_HostCommandRuns });
}

void Session::handleHostCommandSpinner(const SDL_UserEvent& event)
{
    // Only while the run it's for is still waiting on the host, and the menu is open
    if ((int)(intptr_t)event.data1 != m_OverlayMenuCommandToken || (int)(intptr_t)event.data2 != m_HostCommandRuns ||
        (m_HostCommandRunningId.isEmpty() && !m_HostCommandAwaitingReload) || !m_OverlayMenu.isOpen()) {
        return;
    }

    m_OverlayMenu.refresh();
    scheduleHostCommandSpinner(OverlayMenu::BusySpinnerFrameMs);
}

void Session::showOverlayMenuMessage(int action, const QString& message)
{
    if (!m_OverlayMenu.isOpen()) {
        return;
    }

    m_OverlayMenu.setMessage(action, message);

    struct Timeout {
        int message;
        int action;
    };
    SDL_AddTimer(OVERLAY_MENU_MESSAGE_MS, [](Uint32, void* param) -> Uint32 {
        auto timeout = (Timeout*)param;
        SDL_Event event = {};
        event.type = SDL_USEREVENT;
        event.user.code = SDL_CODE_OVERLAY_MENU_MESSAGE_TIMEOUT;
        event.user.data1 = (void*)(intptr_t)timeout->message;
        event.user.data2 = (void*)(intptr_t)timeout->action;
        SDL_PushEvent(&event);
        delete timeout;
        return 0;
    }, new Timeout { ++m_OverlayMenuMessages, action });
}

// With "Video settings changes apply to current session only" off, a choice from the menu
// is saved as the setting too, for the sessions after this one. Only that one is saved, since
// the others can be from the command line.
static void saveOverlayMenuChoice(void (*apply)(StreamingPreferences*, int), int value)
{
    StreamingPreferences* prefs = StreamingPreferences::get();
    if (prefs->overlayMenuSessionOnly) {
        return;
    }

    apply(prefs, value);
}

void Session::pickOverlayMenuOption(int option)
{
    int optionsAction = m_OverlayMenu.getOptionsAction();
    closeOverlayMenu();

    switch (optionsAction) {
    case OverlayMenu::ActionStats:
        if (option > StreamingPreferences::POM_OFF && option <= StreamingPreferences::POM_DETAILED_OFFSET) {
            m_OverlayManager.setDebugOverlayMode(option);
        }
        m_OverlayManager.setOverlayState(Overlay::OverlayDebug, option > StreamingPreferences::POM_OFF);
        if (option >= StreamingPreferences::POM_OFF && option <= StreamingPreferences::POM_DETAILED_OFFSET) {
            saveOverlayMenuChoice([](StreamingPreferences* prefs, int value) {
                prefs->perfOverlayMode = (StreamingPreferences::PerfOverlayMode)value;
                prefs->savePerfOverlayMode();
            }, option);
        }
        break;

    case OverlayMenu::ActionJitterTolerance:
        if (option >= 0 && option < (int)SDL_arraysize(k_JitterTolerancePercentiles)) {
            // For the rest of this session, as on the Android client, and saved as the setting
            // too if so set (see saveOverlayMenuChoice()). Kept here for a decoder made later in
            // the session too (see chooseDecoder()).
            m_PacingArrivalPercentileOverride = k_JitterTolerancePercentiles[option];

            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Network jitter tolerance set to the %dth percentile from the overlay menu",
                        m_PacingArrivalPercentileOverride);

            SDL_LockMutex(m_DecoderLock);
            if (m_VideoDecoder != nullptr) {
                m_VideoDecoder->setPacingArrivalPercentile(m_PacingArrivalPercentileOverride);
            }
            SDL_UnlockMutex(m_DecoderLock);

            saveOverlayMenuChoice([](StreamingPreferences* prefs, int value) {
                prefs->pacingArrivalPercentile = value;
                prefs->savePacingArrivalPercentile();
            }, m_PacingArrivalPercentileOverride);
        }
        break;

    case OverlayMenu::ActionScreenSplit:
        if (option >= 0 && option < (int)SDL_arraysize(k_ScreenSplitShares)) {
            // The coordinator moves both sides' windows. The larger side reconnects at its
            // new size, and the smaller one is scaled down to fit.
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Asking for %d%% of the split screen from the overlay menu",
                        k_ScreenSplitShares[option]);
            SplitScreen::requestSplit(k_ScreenSplitShares[option]);
        }
        break;

    case OverlayMenu::ActionLateFrames:
        if (option >= StreamingPreferences::PLF_OFF && option <= StreamingPreferences::PLF_SMOOTHER) {
            // For the rest of this session, like Jitter Tolerance. Kept here for a decoder
            // made later in the session too (see chooseDecoder()).
            m_PyrowaveLateFramesOverride = option;

            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "PyroWave late frames set to %s from the overlay menu",
                        option == StreamingPreferences::PLF_OFF ? "Off" :
                        option == StreamingPreferences::PLF_SMOOTHER ? "Smoother" : "Balanced");

            SDL_LockMutex(m_DecoderLock);
            if (m_VideoDecoder != nullptr) {
                m_VideoDecoder->setPyrowaveLateFrames(m_PyrowaveLateFramesOverride);
            }
            SDL_UnlockMutex(m_DecoderLock);

            saveOverlayMenuChoice([](StreamingPreferences* prefs, int value) {
                prefs->pyrowaveLateFrames = (StreamingPreferences::PyrowaveLateFrames)value;
                prefs->savePyrowaveLateFrames();
            }, m_PyrowaveLateFramesOverride);
        }
        break;
    }
}
