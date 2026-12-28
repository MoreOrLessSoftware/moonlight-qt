import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.3
import QtQuick.Window 2.2
import QtQuick.Controls.Material 2.2

import ComputerManager 1.0
import AutoUpdateChecker 1.0
import StreamHandoff 1.0
import StreamingPreferences 1.0
import SystemProperties 1.0
import SdlGamepadKeyNavigation 1.0

ApplicationWindow {
    property bool pollingActive: false

    // Set by SettingsView to force the back operation to pop all
    // pages except the initial view. This is required when doing
    // a retranslate() because AppView breaks for some reason.
    property bool clearOnBack: false

    id: window
    // The real size and position are set from the saved ones before the window is shown
    width: 1280
    height: 800

    // Material 2 (Qt before 6.5, like the distro Qt the Linux builds use) uppercases
    // the text of buttons and tabs. Keep it as written, like Material 3 does. Only
    // capitalization is set here, so every control and popup inherits just that.
    font.capitalization: Font.MixedCase

    // This function runs prior to creation of the initial StackView item
    function doEarlyInit() {
        // Override the background color to Material 2 colors for Qt 6.5+
        // in order to improve contrast between GFE's placeholder box art
        // and the background of the app grid.
        if (SystemProperties.usesMaterial3Theme) {
            Material.background = "#303030"
        }

        SdlGamepadKeyNavigation.enable()
    }

    Component.onCompleted: {
        // Before showing the window, which draws its first frame at once on Windows,
        // so that frame isn't an empty page in the wrong background color
        stackView.initialize()

        // Show the window according to the user's preferences
        if (SystemProperties.hasDesktopEnvironment) {
            // Come back where the window was last time, at the same size. A maximized
            // window keeps this as the size it goes back to when it's restored.
            var geometry = StreamingPreferences.uiWindowGeometry()
            window.x = geometry.x
            window.y = geometry.y
            window.width = geometry.width
            window.height = geometry.height

            if (StreamingPreferences.uiDisplayMode == StreamingPreferences.UI_MAXIMIZED) {
                window.showMaximized()
            }
            else if (StreamingPreferences.uiDisplayMode == StreamingPreferences.UI_FULLSCREEN) {
                window.showFullScreen()
            }
            else {
                window.show()
            }
        } else {
            window.showFullScreen()
        }

        // Display any modal dialogs for configuration warnings
        if (runConfigChecks) {
            if (SystemProperties.isWow64) {
                wow64Dialog.open()
            }

            // Hardware acceleration and unmapped gamepads are checked asynchronously
            SystemProperties.hasHardwareAccelerationChanged.connect(hasHardwareAccelerationChanged)
            SystemProperties.unmappedGamepadsChanged.connect(hasUnmappedGamepadsChanged)
            SystemProperties.startAsyncLoad()
        }
    }

    function hasHardwareAccelerationChanged() {
        if (!SystemProperties.hasHardwareAcceleration && StreamingPreferences.videoDecoderSelection !== StreamingPreferences.VDS_FORCE_SOFTWARE) {
            if (SystemProperties.isRunningXWayland) {
                xWaylandDialog.open()
            }
            else {
                noHwDecoderDialog.open()
            }
        }
    }

    function hasUnmappedGamepadsChanged() {
        if (SystemProperties.unmappedGamepads) {
            unmappedGamepadDialog.unmappedGamepads = SystemProperties.unmappedGamepads
            unmappedGamepadDialog.open()
        }
    }

    // It would be better to use TextMetrics here, but it always lays out
    // the text slightly more compactly than real Text does in ToolTip,
    // causing unexpected line breaks to be inserted
    Text {
        id: tooltipTextLayoutHelper
        visible: false
        font: ToolTip.toolTip.font
        text: ToolTip.toolTip.text
    }

    // This configures the maximum width of the singleton attached QML ToolTip. If left unconstrained,
    // it will never insert a line break and just extend on forever.
    ToolTip.toolTip.contentWidth: Math.min(tooltipTextLayoutHelper.width, 400)

    function goBack() {
        // A page can stay to ask about unsaved changes, and goes back itself then
        var page = stackView.currentItem
        if (page && typeof page.holdBack === "function" && page.holdBack()) {
            return
        }

        if (clearOnBack) {
            // Pop all items except the first one
            stackView.pop(null)
            clearOnBack = false
        }
        else {
            stackView.pop()
        }
    }

    // Same as the toolbar's back arrow, which only shows once there's somewhere to go back to
    function goBackWithMouse() {
        if (stackView.depth > 1) {
            goBack()
        }
    }

    StackView {
        id: stackView
        anchors.fill: parent
        focus: true

        property bool initialized: false

        // Whichever comes first: this or the window being shown
        Component.onCompleted: initialize()

        function initialize() {
            if (initialized) {
                return
            }
            initialized = true

            // Perform our early initialization before constructing
            // the initial view and pushing it to the StackView
            doEarlyInit()
            push(initialView)

            // In the same step, so nothing is drawn in between
            if (currentItem && currentItem.openLastComputerAtStart) {
                currentItem.openLastComputerAtStart()
            }
        }

        onCurrentItemChanged: {
            // Ensure focus travels to the next view when going back
            if (currentItem) {
                currentItem.forceActiveFocus()
            }
        }

        Keys.onEscapePressed: {
            if (depth > 1) {
                goBack()
            }
            else {
                quitConfirmationDialog.open()
            }
        }

        Keys.onBackPressed: {
            if (depth > 1) {
                goBack()
            }
            else {
                quitConfirmationDialog.open()
            }
        }

        // These are keypresses we've reserved for the SdlGamepadKeyNavigation
        // object to tell us that the gamepad's Select or Start was pressed.
        Keys.onHangupPressed: {
            toggleSettings()
        }

        Keys.onCallPressed: {
            startCurrentPage()
        }
    }

    // The mouse's back button goes back, like the toolbar's back arrow. It only
    // takes that button, so every other click, scroll and hover gets through to
    // the page underneath.
    MouseArea {
        anchors.fill: stackView
        z: 1
        acceptedButtons: Qt.BackButton
        onClicked: goBackWithMouse()
    }

    // This timer keeps us polling for 5 minutes of inactivity
    // to allow the user to work with Moonlight on a second display
    // while dealing with configuration issues. This will ensure
    // machines come online even if the input focus isn't on Moonlight.
    Timer {
        id: inactivityTimer
        interval: 5 * 60000
        onTriggered: {
            if (!active && pollingActive) {
                ComputerManager.stopPollingAsync()
                pollingActive = false
            }
        }
    }

    onVisibleChanged: {
        // When we become invisible while streaming is going on,
        // stop polling immediately.
        if (!visible) {
            inactivityTimer.stop()

            if (pollingActive) {
                ComputerManager.stopPollingAsync()
                pollingActive = false
            }
        }
        else if (active) {
            // When we become visible and active again, start polling
            inactivityTimer.stop()

            // Restart polling if it was stopped
            if (!pollingActive) {
                ComputerManager.startPolling()
                pollingActive = true
            }
        }

        // Poll for gamepad input only when the window is in focus
        SdlGamepadKeyNavigation.notifyWindowFocus(visible && active)
    }

    onActiveChanged: {
        if (active) {
            // Stop the inactivity timer
            inactivityTimer.stop()

            // Restart polling if it was stopped
            if (!pollingActive) {
                ComputerManager.startPolling()
                pollingActive = true
            }
        }
        else {
            // Start the inactivity timer to stop polling
            // if focus does not return within a few minutes.
            inactivityTimer.restart()
        }

        // Poll for gamepad input only when the window is in focus
        SdlGamepadKeyNavigation.notifyWindowFocus(visible && active)
    }

    // The gamepad's Select button: shows the settings, or goes back from them
    function toggleSettings()
    {
        if (stackView.currentItem instanceof SettingsView) {
            goBack()
        }
        else {
            settingsButton.clicked()
        }
    }

    // The gamepad's Start button, for the pages that use it
    function startCurrentPage()
    {
        if (stackView.currentItem && typeof stackView.currentItem.gamepadStart === "function") {
            stackView.currentItem.gamepadStart()
        }
    }

    // Runs a split screen with these arguments in the stream executable while we hide, like a
    // stream. Returns false if it couldn't start.
    function startSplitScreen(args)
    {
        // Let go of the gamepads for the gamepad chooser, as for a stream
        SdlGamepadKeyNavigation.disable()
        if (!StreamHandoff.launchSplit(args, window)) {
            SdlGamepadKeyNavigation.enable()
            return false
        }
        StreamHandoff.streamFinished.connect(splitScreenFinished)

        // Hiding also stops polling the hosts
        window.visible = false
        return true
    }

    function splitScreenFinished(quitAndExit)
    {
        StreamHandoff.streamFinished.disconnect(splitScreenFinished)
        if (quitAndExit) {
            Qt.quit()
            return
        }

        SdlGamepadKeyNavigation.enable()
        window.visible = true
        window.raise()
        window.requestActivate()
    }

    function navigateTo(url, objectType)
    {
        var existingItem = stackView.find(function(item, index) {
            return item instanceof objectType
        })

        if (existingItem !== null) {
            // Pop to the existing item
            stackView.pop(existingItem)
        }
        else {
            // Create a new item
            stackView.push(url)
        }
    }

    header: ToolBar {
        id: toolBar

        // The gamepad's Select and Start, as on the pages
        Keys.onHangupPressed: toggleSettings()
        Keys.onCallPressed: startCurrentPage()

        height: 60
        anchors.topMargin: 5
        anchors.bottomMargin: 5

        // On the apps screen and in settings the title sits beside the back arrow,
        // rather than centred across the toolbar
        readonly property bool titleBesideBackButton: stackView.currentItem instanceof AppView ||
                                                      stackView.currentItem instanceof SettingsView

        Label {
            id: titleLabel
            visible: toolBar.width > 700 && !toolBar.titleBesideBackButton
            anchors.fill: parent
            text: stackView.currentItem.objectName
            font.pointSize: 20
            elide: Label.ElideRight
            horizontalAlignment: Qt.AlignHCenter
            verticalAlignment: Qt.AlignVCenter
        }

        RowLayout {
            spacing: 10
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            anchors.fill: parent

            NavigableToolButton {
                // Only make the button visible if the user has navigated somewhere.
                visible: stackView.depth > 1

                iconSource: "qrc:/res/arrow_left.svg"

                onClicked: goBack()

                Keys.onDownPressed: {
                    stackView.currentItem.forceActiveFocus(Qt.TabFocus)
                }
            }

            // This label will appear when the window gets too small and
            // we need to ensure the toolbar controls don't collide
            Label {
                id: titleRowLabel
                font.pointSize: titleLabel.font.pointSize
                elide: Label.ElideRight

                horizontalAlignment: toolBar.titleBesideBackButton ? Qt.AlignLeft : Qt.AlignHCenter
                verticalAlignment: Qt.AlignVCenter
                Layout.fillWidth: true

                // We need this label to always be visible so it can occupy
                // the remaining space in the RowLayout. To "hide" it, we
                // just set the text to empty string.
                text: !titleLabel.visible ? stackView.currentItem.objectName : ""

                // Leave room for the connecting indicator, so a long name elides before it
                rightPadding: connectingRow.visible ? connectingRow.width + 15 : 0

                // Beside the PC's name while its apps show before it's found online
                Row {
                    id: connectingRow
                    readonly property var appView: stackView.currentItem instanceof AppView ? stackView.currentItem : null

                    readonly property bool connecting: appView !== null && appView.appModel.connecting

                    // Only once connecting has taken a moment, so PCs that answer quickly don't
                    // flash it, or at once if an app is waiting on it
                    visible: connecting && (connectingDelay.elapsed || appView.heldAppId !== 0) &&
                             titleRowLabel.text !== ""

                    Timer {
                        id: connectingDelay
                        property bool elapsed: false
                        interval: 750
                        running: connectingRow.connecting && !elapsed
                        onTriggered: elapsed = true
                    }

                    onConnectingChanged: {
                        if (!connecting) {
                            connectingDelay.elapsed = false
                        }
                    }
                    x: Math.min(titleRowLabel.contentWidth, titleRowLabel.width - titleRowLabel.rightPadding) + 15
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 8

                    BusyIndicator {
                        running: connectingRow.visible
                        width: 32
                        height: 32
                        anchors.verticalCenter: parent.verticalCenter
                    }

                    Label {
                        text: connectingRow.appView && connectingRow.appView.heldAppId !== 0 ?
                                  qsTr("Connecting to start %1…").arg(connectingRow.appView.heldAppName) :
                                  qsTr("Connecting…")
                        font.pointSize: 12
                        opacity: 0.7
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
            }

            Label {
                id: versionLabel
                visible: stackView.currentItem instanceof SettingsView
                text: qsTr("Version %1").arg(SystemProperties.versionString)
                font.pointSize: 12
                horizontalAlignment: Qt.AlignRight
                verticalAlignment: Qt.AlignVCenter
            }

            NavigableToolButton {
                id: splitScreenButton

                // Split screens stream in the stream executable, on Windows
                visible: StreamHandoff.splitAvailable &&
                         !(stackView.currentItem instanceof SettingsView) &&
                         !(stackView.currentItem instanceof SplitProfilesView) &&
                         !(stackView.currentItem instanceof SplitSetupView)

                iconSource: "qrc:/res/split_screen.svg"

                onClicked: navigateTo("qrc:/gui/SplitProfilesView.qml", SplitProfilesView)

                Keys.onDownPressed: {
                    stackView.currentItem.forceActiveFocus(Qt.TabFocus)
                }

                ToolTip.delay: 1000
                ToolTip.timeout: 3000
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Split Screen")
            }

            NavigableToolButton {
                id: addPcButton
                visible: stackView.currentItem instanceof PcView

                iconSource:  "qrc:/res/ic_add_to_queue_white_48px.svg"

                ToolTip.delay: 1000
                ToolTip.timeout: 3000
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Add PC manually") + (newPcShortcut.nativeText ? (" ("+newPcShortcut.nativeText+")") : "")

                Shortcut {
                    id: newPcShortcut
                    sequence: StandardKey.New
                    onActivated: addPcButton.clicked()
                }

                onClicked: {
                    addPcDialog.open()
                }

                Keys.onDownPressed: {
                    stackView.currentItem.forceActiveFocus(Qt.TabFocus)
                }
            }

            NavigableToolButton {
                id: updateButton

                iconSource: "qrc:/res/update.svg"

                ToolTip.delay: 1000
                ToolTip.timeout: 3000
                ToolTip.visible: hovered || announced
                ToolTip.text: qsTr("Update available for Moonlight: Version %1").arg(AutoUpdateChecker.latestVersion)

                // A development build only finds one when asked to look, in the settings, and
                // that says so there
                visible: AutoUpdateChecker.currentVersion !== "" && AutoUpdateChecker.state >= AutoUpdateChecker.StateAvailable

                // Shows the tooltip once it appears, but not before that has its text
                property bool announced: false
                onVisibleChanged: Qt.callLater(function() { announced = visible })

                onClicked: showUpdate()

                Keys.onDownPressed: {
                    stackView.currentItem.forceActiveFocus(Qt.TabFocus)
                }
            }

            // Video presets, shown where the help button is on the apps screen
            VideoPresetComboBox {
                id: presetSelector
                visible: stackView.currentItem instanceof AppView
                Layout.alignment: Qt.AlignVCenter

                // Keep the full width needed for the longest preset name. The computer
                // name beside the back arrow elides instead when space gets tight.
                Layout.minimumWidth: implicitWidth

                // Left and right move between toolbar controls, like the toolbar buttons
                arrowKeysMoveFocus: true

                // The apps screen doesn't use UI navigation mode, so don't leave it on after the popup closes
                uiNavModeOnClose: false

                Component.onCompleted: initialize()

                // Pick up preset or settings changes made while this was hidden
                onVisibleChanged: {
                    if (visible) {
                        reload("")
                    }
                }

                // The preset becomes the current settings, so save them like the settings page would
                onPresetApplied: StreamingPreferences.save()

                Keys.onDownPressed: {
                    // While the popup is open, Down belongs to the list of presets
                    if (popup.visible) {
                        event.accepted = false
                    }
                    else {
                        stackView.currentItem.forceActiveFocus(Qt.TabFocus)
                    }
                }
            }

            NavigableToolButton {
                id: helpButton
                visible: SystemProperties.hasBrowser &&
                         stackView.currentItem instanceof SettingsView

                iconSource: "qrc:/res/question_mark.svg"

                ToolTip.delay: 1000
                ToolTip.timeout: 3000
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Help") + (helpShortcut.nativeText ? (" ("+helpShortcut.nativeText+")") : "")

                Shortcut {
                    id: helpShortcut
                    sequence: StandardKey.HelpContents
                    onActivated: helpButton.clicked()
                }

                // TODO need to make sure browser is brought to foreground.
                onClicked: Qt.openUrlExternally("https://github.com/moonlight-stream/moonlight-docs/wiki/Setup-Guide");

                Keys.onDownPressed: {
                    stackView.currentItem.forceActiveFocus(Qt.TabFocus)
                }
            }

            NavigableToolButton {
                // TODO: Implement gamepad mapping then unhide this button
                visible: false

                ToolTip.delay: 1000
                ToolTip.timeout: 3000
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Gamepad Mapper")

                iconSource: "qrc:/res/ic_videogame_asset_white_48px.svg"

                onClicked: navigateTo("qrc:/gui/GamepadMapper.qml", GamepadMapper)

                Keys.onDownPressed: {
                    stackView.currentItem.forceActiveFocus(Qt.TabFocus)
                }
            }

            NavigableToolButton {
                id: settingsButton

                iconSource:  "qrc:/res/settings.svg"

                onClicked: navigateTo("qrc:/gui/SettingsView.qml", SettingsView)

                Keys.onDownPressed: {
                    stackView.currentItem.forceActiveFocus(Qt.TabFocus)
                }

                Shortcut {
                    id: settingsShortcut
                    sequence: StandardKey.Preferences
                    onActivated: settingsButton.clicked()
                }

                ToolTip.delay: 1000
                ToolTip.timeout: 3000
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Settings") + (settingsShortcut.nativeText ? (" ("+settingsShortcut.nativeText+")") : "")
            }
        }

        // The mouse's back button works over the toolbar too
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.BackButton
            onClicked: goBackWithMouse()
        }
    }

    // Offers the release that was found, or shows its page if we can't install it
    function showUpdate()
    {
        if (AutoUpdateChecker.canInstall) {
            updateDialog.open()
        }
        else if (SystemProperties.hasBrowser && AutoUpdateChecker.releaseUrl !== "") {
            Qt.openUrlExternally(AutoUpdateChecker.releaseUrl)
        }
    }

    // Looks for updates once we're up, then now and then, as often as the settings say. Not
    // while streaming, which hides the window.
    Timer {
        interval: 5000
        running: runConfigChecks && AutoUpdateChecker.supported
        repeat: true
        onTriggered: {
            interval = 15 * 60 * 1000
            if (window.visible) {
                AutoUpdateChecker.checkIfDue()
            }
        }
    }

    Connections {
        target: AutoUpdateChecker
        function onStateChanged() {
            switch (AutoUpdateChecker.state) {
            case AutoUpdateChecker.StateInstalled:
                // It starts again as the new version
                Qt.quit()
                break
            case AutoUpdateChecker.StateAvailable:
                if (updateProgressDialog.visible) {
                    updateProgressDialog.close()
                    if (AutoUpdateChecker.errorText !== "") {
                        updateErrorDialog.text = AutoUpdateChecker.errorText
                        updateErrorDialog.open()
                    }
                }
                break
            }
        }
    }

    NavigableMessageDialog {
        id: updateDialog
        standardButtons: Dialog.Yes | Dialog.No
        text: (AutoUpdateChecker.currentVersion !== "" ?
                   qsTr("Moonlight %1 is available. You have %2.").arg(AutoUpdateChecker.latestVersion).arg(AutoUpdateChecker.currentVersion) :
                   qsTr("The latest release is Moonlight %1. This is a development build, which can be newer.").arg(AutoUpdateChecker.latestVersion)) +
              "\n\n" + qsTr("Install it now? Moonlight restarts when it's done.")
        onAccepted: {
            updateProgressDialog.open()
            AutoUpdateChecker.install()
        }
    }

    NavigableDialog {
        id: updateProgressDialog
        closePolicy: Popup.NoAutoClose

        onOpened: cancelUpdateButton.forceActiveFocus(Qt.TabFocus)

        ColumnLayout {
            spacing: 15

            Label {
                text: AutoUpdateChecker.state === AutoUpdateChecker.StateDownloading ?
                          qsTr("Downloading Moonlight %1…").arg(AutoUpdateChecker.latestVersion) :
                          qsTr("Installing Moonlight %1…").arg(AutoUpdateChecker.latestVersion)
            }

            ProgressBar {
                Layout.preferredWidth: 350
                value: AutoUpdateChecker.progress
                indeterminate: AutoUpdateChecker.state === AutoUpdateChecker.StateInstalling
            }

            Button {
                id: cancelUpdateButton
                text: qsTr("Cancel")
                flat: true
                enabled: AutoUpdateChecker.state === AutoUpdateChecker.StateDownloading
                Layout.alignment: Qt.AlignRight
                onClicked: AutoUpdateChecker.cancelInstall()
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                Keys.onEscapePressed: clicked()
            }
        }
    }

    NavigableMessageDialog {
        id: updateErrorDialog
        standardButtons: Dialog.Ok
    }

    ErrorMessageDialog {
        id: noHwDecoderDialog
        text: qsTr("No functioning hardware accelerated video decoder was detected by Moonlight. " +
                   "Your streaming performance may be severely degraded in this configuration.")
        helpText: qsTr("Click the Help button for more information on solving this problem.")
        helpUrl: "https://github.com/moonlight-stream/moonlight-docs/wiki/Fixing-Hardware-Decoding-Problems"
    }

    ErrorMessageDialog {
        id: xWaylandDialog
        text: qsTr("Hardware acceleration doesn't work on XWayland. Continuing on XWayland may result in poor streaming performance. " +
                   "Try running with QT_QPA_PLATFORM=wayland or switch to X11.")
        helpText: qsTr("Click the Help button for more information.")
        helpUrl: "https://github.com/moonlight-stream/moonlight-docs/wiki/Fixing-Hardware-Decoding-Problems"
    }

    NavigableMessageDialog {
        id: wow64Dialog
        standardButtons: Dialog.Ok | Dialog.Cancel
        text: qsTr("This version of Moonlight isn't optimized for your PC. Please download the '%1' version of Moonlight for the best streaming performance.").arg(SystemProperties.friendlyNativeArchName)
        onAccepted: {
            Qt.openUrlExternally("https://github.com/moonlight-stream/moonlight-qt/releases");
        }
    }

    ErrorMessageDialog {
        id: unmappedGamepadDialog
        property string unmappedGamepads : ""
        text: qsTr("Moonlight detected gamepads without a mapping:") + "\n" + unmappedGamepads
        helpTextSeparator: "\n\n"
        helpText: qsTr("Click the Help button for information on how to map your gamepads.")
        helpUrl: "https://github.com/moonlight-stream/moonlight-docs/wiki/Gamepad-Mapping"
    }

    // This dialog appears when quitting via keyboard or gamepad button
    NavigableMessageDialog {
        id: quitConfirmationDialog
        standardButtons: Dialog.Yes | Dialog.No
        text: qsTr("Are you sure you want to quit?")
        // For keyboard/gamepad navigation
        onAccepted: Qt.quit()
    }

    // HACK: This belongs in StreamSegue but keeping a dialog around after the parent
    // dies can trigger bugs in Qt 5.12 that cause the app to crash. For now, we will
    // host this dialog in a QML component that is never destroyed.
    //
    // To repro: Start a stream, cut the network connection to trigger the "Connection
    // terminated" dialog, wait until the app grid times out back to the PC grid, then
    // try to dismiss the dialog.
    ErrorMessageDialog {
        id: streamSegueErrorDialog

        property bool quitAfter: false

        onClosed: {
            if (quitAfter) {
                Qt.quit()
            }

            // StreamSegue assumes its dialog will be re-created each time we
            // start streaming, so fake it by wiping out the text each time.
            text = ""
        }
    }

    NavigableDialog {
        id: addPcDialog
        property string label: qsTr("Enter the IP address of your host PC:")

        standardButtons: Dialog.Ok | Dialog.Cancel

        onOpened: {
            // Force keyboard focus on the textbox so keyboard navigation works
            editText.forceActiveFocus()
        }

        onClosed: {
            editText.clear()
        }

        onAccepted: {
            if (editText.text) {
                ComputerManager.addNewHostManually(editText.text.trim())
            }
        }

        ColumnLayout {
            Label {
                text: addPcDialog.label
                font.bold: true
            }

            TextField {
                id: editText
                Layout.fillWidth: true
                focus: true

                Keys.onReturnPressed: {
                    addPcDialog.accept()
                }

                Keys.onEnterPressed: {
                    addPcDialog.accept()
                }
            }
        }
    }
}
