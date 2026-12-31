import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Controls.Material 2.2
import QtQuick.Layouts 1.3

import ComputerModel 1.0

import ComputerManager 1.0
import StreamingPreferences 1.0
import SystemProperties 1.0
import SdlGamepadKeyNavigation 1.0

// The PCs, to open, pair and manage, with a button to add one below them
ListView {
    property ComputerModel computerModel : createModel()

    id: pcList
    focus: true
    activeFocusOnTab: true
    topMargin: 20
    bottomMargin: 20
    spacing: 8
    boundsBehavior: Flickable.OvershootBounds

    // The list places its rows at the left, so narrower ones are drawn in the middle
    readonly property real rowMargin: Math.max(20, (width - 900) / 2)

    objectName: qsTr("Computers")

    Component.onCompleted: {
        // Don't show any highlighted item until interacting with them.
        // We do this here instead of onActivated to avoid losing the user's
        // selection when backing out of a different page of the app.
        currentIndex = -1
    }

    // Called by main.qml right after pushing us at app start, before the window is first
    // drawn, so the PC list isn't seen when the last used PC's apps open instead. They show
    // the saved app list until the PC is found online, and come back here if it isn't.
    function openLastComputerAtStart()
    {
        if (StreamingPreferences.openLastPc) {
            var lastComputerIndex = computerModel.getLastComputerIndex()
            if (lastComputerIndex >= 0) {
                openAppView(lastComputerIndex, computerModel.getComputerName(lastComputerIndex), false, true)
            }
        }
    }

    // Shows why an app list that opened by itself went back here
    function showError(text)
    {
        errorDialog.text = text
        errorDialog.helpText = ""
        errorDialog.open()
    }

    // The button below the PCs isn't one of the list's items, so it's reached and left by hand
    function focusAddPc()
    {
        footerItem.button.forceActiveFocus(Qt.TabFocus)
        positionViewAtEnd()
    }

    // Without a PC selected, which is how it starts for the mouse and keyboard
    Keys.onDownPressed: {
        if (count === 0) {
            focusAddPc()
        }
        else {
            currentIndex = 0
            currentItem.forceActiveFocus()
        }
    }

    Shortcut {
        id: addPcShortcut
        sequence: StandardKey.New
        enabled: pcList.StackView.status === StackView.Active
        onActivated: addPcDialog.open()
    }

    function openAppView(computerIndex, computerName, showHiddenGames, immediate)
    {
        var component = Qt.createComponent("AppView.qml")
        var appView = component.createObject(stackView, {"computerIndex": computerIndex, "objectName": computerName, "showHiddenGames": showHiddenGames})
        if (immediate) {
            stackView.push(appView, {}, StackView.Immediate)
        }
        else {
            stackView.push(appView)
        }
    }

    // Note: Any initialization done here that is critical for streaming must
    // also be done in CliStartStreamSegue.qml, since this code does not run
    // for command-line initiated streams.
    StackView.onActivated: {
        // Setup signals on CM
        ComputerManager.computerAddCompleted.connect(addComplete)

        // Highlight the first item if a gamepad is connected
        if (currentIndex === -1 && StreamingPreferences.uiGamepadNavigation && SdlGamepadKeyNavigation.getConnectedGamepads() > 0) {
            currentIndex = 0
        }
    }

    StackView.onDeactivating: {
        ComputerManager.computerAddCompleted.disconnect(addComplete)
    }

    function pairingComplete(error)
    {
        // Close the PIN dialog
        pairDialog.close()

        // Display a failed dialog if we got an error
        if (error !== undefined) {
            errorDialog.text = error
            errorDialog.helpText = ""
            errorDialog.open()
        }
    }

    function addComplete(success, detectedPortBlocking)
    {
        if (!success) {
            errorDialog.text = qsTr("Unable to connect to the specified PC.")

            if (detectedPortBlocking) {
                errorDialog.text += "\n\n" + qsTr("This PC's Internet connection is blocking Moonlight. Streaming over the Internet may not work while connected to this network.")
            }
            else {
                errorDialog.helpText = qsTr("Click the Help button for possible solutions.")
            }

            errorDialog.open()
        }
    }

    function createModel()
    {
        var model = Qt.createQmlObject('import ComputerModel 1.0; ComputerModel {}', parent, '')
        model.initialize(ComputerManager)
        model.pairingCompleted.connect(pairingComplete)
        model.connectionTestCompleted.connect(testConnectionDialog.connectionTestComplete)
        return model
    }

    Row {
        anchors.centerIn: parent
        spacing: 5
        visible: pcList.count === 0

        BusyIndicator {
            id: searchSpinner
            visible: StreamingPreferences.enableMdns
            running: visible
        }

        Label {
            height: searchSpinner.height
            elide: Label.ElideRight
            text: StreamingPreferences.enableMdns ? qsTr("Searching for compatible hosts on your local network...")
                                                  : qsTr("Automatic PC discovery is disabled. Add your PC manually.")
            font.pointSize: 20
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
        }
    }

    model: computerModel

    footer: Item {
        property alias button: addPcButton
        width: pcList.width
        height: addPcButton.height + (pcList.count > 0 ? 12 : 0)

        Button {
            id: addPcButton
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Add PC manually...")
            font.pointSize: 12

            ToolTip.delay: 1000
            ToolTip.timeout: 3000
            ToolTip.visible: hovered && addPcShortcut.nativeText !== ""
            ToolTip.text: addPcShortcut.nativeText

            onClicked: addPcDialog.open()

            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            // Nothing's below it
            Keys.onDownPressed: {}
            Keys.onUpPressed: {
                if (pcList.count > 0) {
                    pcList.currentIndex = pcList.count - 1
                    pcList.positionViewAtIndex(pcList.currentIndex, ListView.Contain)
                    pcList.currentItem.forceActiveFocus()
                }
                else {
                    // The toolbar
                    pcList.nextItemInFocusChain(false).forceActiveFocus(Qt.TabFocus)
                }
            }
        }
    }

    delegate: ItemDelegate {
        id: row

        property alias pcContextMenu : pcContextMenuLoader.item

        readonly property bool offline: !model.online && !model.statusUnknown
        readonly property bool unpaired: model.online && !model.paired
        readonly property color warningColor: "#ffb74d"
        // Opening the PC starts or resumes an app. With another one running, it shows the apps.
        readonly property bool startsApp: model.online && model.paired && model.directLaunchApp !== "" &&
                                          (model.directLaunchRunning || model.runningApp === "")

        width: pcList.width
        height: 88
        leftInset: pcList.rowMargin
        rightInset: pcList.rowMargin
        leftPadding: pcList.rowMargin + 20
        rightPadding: pcList.rowMargin + 12
        highlighted: activeFocus
        // Clicks and hovering only count where it's drawn
        containmentMask: background

        function openMenu(atPointer)
        {
            if (!pcContextMenu) {
                return
            }
            pcList.currentIndex = index
            if (atPointer) {
                pcContextMenu.popup()
            }
            else {
                // On the row, and not where the mouse cursor is
                pcContextMenu.open()
            }
        }

        contentItem: RowLayout {
            spacing: 10

            // Has its room for every PC, so the names line up
            Item {
                Layout.preferredWidth: 12
                Layout.fillHeight: true

                FontMetrics {
                    id: nameMetrics
                    font: nameLabel.font
                }

                Rectangle {
                    visible: model.online
                    width: 12
                    height: 12
                    radius: 6
                    // Level with the middle of the name's small letters, which puts it on the line
                    // they stand on. The middle of the label is higher up.
                    y: Math.round(nameColumn.y + nameLabel.y + nameLabel.baselineOffset -
                                  (nameMetrics.xHeight + height) / 2 - parent.y)
                    color: row.unpaired ? row.warningColor : Material.color(Material.Green)
                    Accessible.role: Accessible.Indicator
                    Accessible.name: row.unpaired ? qsTr("Online, not paired") : qsTr("Online")
                }
            }

            ColumnLayout {
                id: nameColumn
                Layout.fillWidth: true
                spacing: 2

                Label {
                    id: nameLabel
                    Layout.fillWidth: true
                    text: model.name
                    textFormat: Text.PlainText
                    font.pointSize: 18
                    font.bold: true
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: model.info
                    textFormat: Text.PlainText
                    font.pointSize: 12
                    opacity: 0.7
                    elide: Text.ElideRight
                }
            }

            BusyIndicator {
                visible: model.statusUnknown
                running: visible
                Layout.preferredWidth: 32
                Layout.preferredHeight: 32
            }

            Label {
                visible: text !== ""
                Layout.maximumWidth: row.availableWidth * 0.35
                text: row.offline ? qsTr("Offline")
                                  : row.unpaired ? qsTr("Not paired")
                                                 : model.runningApp !== "" ? qsTr("Running %1").arg(model.runningApp)
                                                                           : row.startsApp ? qsTr("Starts %1").arg(model.directLaunchApp) : ""
                textFormat: Text.PlainText
                font.pointSize: 12
                color: row.offline || row.unpaired ? row.warningColor : Material.foreground
                elide: Text.ElideRight
            }

            // For the mouse. The keyboard and gamepads use the row itself, and open its menu with a
            // key of their own.
            Button {
                visible: model.online || (row.offline && model.wakeable)
                text: !model.online ? qsTr("Wake")
                                    : !model.paired ? qsTr("Pair")
                                                    : !row.startsApp ? qsTr("Open")
                                                                     : model.directLaunchRunning ? qsTr("Resume") : qsTr("Start")
                highlighted: row.startsApp
                // As in the split screen list
                Material.accent: Material.color(Material.Green, Material.Shade700)
                icon.source: row.startsApp ? "qrc:/res/play_arrow_FILL1_wght700_GRAD200_opsz48.svg" : ""
                icon.width: 20
                icon.height: 20
                focusPolicy: Qt.NoFocus
                onClicked: {
                    pcList.currentIndex = index
                    if (model.online) {
                        row.clicked()
                    }
                    else {
                        computerModel.wakeComputer(index)
                    }
                }
            }
            ToolButton {
                icon.source: "qrc:/res/more_vert.svg"
                Accessible.name: qsTr("Menu")
                focusPolicy: Qt.NoFocus
                onClicked: row.openMenu(true)
            }
        }

        Loader {
            id: pcContextMenuLoader
            asynchronous: true
            sourceComponent: NavigableMenu {
                id: pcContextMenu
                initiator: row
                x: pcList.rowMargin
                NavigableMenuItem {
                    text: qsTr("View All Apps")
                    onTriggered: openAppView(index, model.name, true)
                    visible: model.online && model.paired
                }
                NavigableMenuItem {
                    text: qsTr("Open Web Console")
                    onTriggered: Qt.openUrlExternally(model.webConsoleUrl)
                    visible: model.webConsoleUrl !== "" && SystemProperties.hasBrowser
                }
                NavigableMenuItem {
                    text: qsTr("Wake PC")
                    onTriggered: computerModel.wakeComputer(index)
                    visible: !model.online && model.wakeable
                }
                NavigableMenuItem {
                    text: qsTr("Test Network")
                    onTriggered: {
                        computerModel.testConnectionForComputer(index)
                        testConnectionDialog.open()
                    }
                }

                NavigableMenuItem {
                    text: qsTr("Rename PC")
                    onTriggered: {
                        renamePcDialog.pcIndex = index
                        renamePcDialog.originalName = model.name
                        renamePcDialog.open()
                    }
                }
                NavigableMenuItem {
                    text: qsTr("Delete PC")
                    onTriggered: {
                        deletePcDialog.pcIndex = index
                        deletePcDialog.pcName = model.name
                        deletePcDialog.open()
                    }
                }
                NavigableMenuItem {
                    text: qsTr("View Details")
                    onTriggered: {
                        showPcDetailsDialog.pcDetails = model.details
                        showPcDetailsDialog.open()
                    }
                }
            }
        }

        onClicked: {
            pcList.currentIndex = index
            if (model.online) {
                if (!model.serverSupported) {
                    errorDialog.text = qsTr("The version of GeForce Experience on %1 is not supported by this build of Moonlight. You must update Moonlight to stream from %1.").arg(model.name)
                    errorDialog.helpText = ""
                    errorDialog.open()
                }
                else if (model.paired) {
                    // go to game view
                    openAppView(index, model.name, false)
                }
                else {
                    var pin = computerModel.generatePinString()

                    // Kick off pairing in the background
                    computerModel.pairComputer(index, pin)

                    // Display the pairing dialog
                    pairDialog.pin = pin
                    pairDialog.open()
                }
            } else if (!model.online) {
                // Not at the pointer, because it may be activated by keyboard
                openMenu(false)
            }
        }

        onPressAndHold: openMenu(true)

        MouseArea {
            anchors.fill: parent
            anchors.leftMargin: pcList.rowMargin
            anchors.rightMargin: pcList.rowMargin
            acceptedButtons: Qt.RightButton
            onClicked: row.openMenu(true)
        }

        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()
        Keys.onMenuPressed: openMenu(false)
        Keys.onDownPressed: {
            if (index < pcList.count - 1) {
                pcList.incrementCurrentIndex()
            }
            else {
                pcList.focusAddPc()
            }
        }
        Keys.onUpPressed: {
            if (index > 0) {
                pcList.decrementCurrentIndex()
            }
            else {
                // The toolbar
                pcList.nextItemInFocusChain(false).forceActiveFocus(Qt.TabFocus)
            }
        }
        Keys.onDeletePressed: {
            deletePcDialog.pcIndex = index
            deletePcDialog.pcName = model.name
            deletePcDialog.open()
        }
    }

    ErrorMessageDialog {
        id: errorDialog

        // Using Setup-Guide here instead of Troubleshooting because it's likely that users
        // will arrive here by forgetting to enable GameStream or not forwarding ports.
        helpUrl: "https://github.com/moonlight-stream/moonlight-docs/wiki/Setup-Guide"
    }

    NavigableMessageDialog {
        id: pairDialog
        closePolicy: Popup.CloseOnEscape

        // don't allow edits to the rest of the window while open
        property string pin : "0000"
        text:qsTr("Please enter %1 on your host PC. This dialog will close when pairing is completed.").arg(pin)+"\n\n"+
             qsTr("If your host PC is running Sunshine, navigate to the Sunshine web UI to enter the PIN.")
        standardButtons: Dialog.Cancel
        onRejected: {
            // FIXME: We should interrupt pairing here
        }
    }

    NavigableMessageDialog {
        id: deletePcDialog
        // don't allow edits to the rest of the window while open
        property int pcIndex : -1
        property string pcName : ""
        text: qsTr("Are you sure you want to remove '%1'?").arg(pcName)
        standardButtons: Dialog.Yes | Dialog.No

        onAccepted: {
            computerModel.deleteComputer(pcIndex)
        }
    }

    NavigableMessageDialog {
        id: testConnectionDialog
        closePolicy: Popup.CloseOnEscape
        standardButtons: Dialog.Ok

        onAboutToShow: {
            testConnectionDialog.text = qsTr("Moonlight is testing your network connection to determine if any required ports are blocked.") + "\n\n" + qsTr("This may take a few seconds…")
            showSpinner = true
        }

        function connectionTestComplete(result, blockedPorts)
        {
            if (result === -1) {
                text = qsTr("The network test could not be performed because none of Moonlight's connection testing servers were reachable from this PC. Check your Internet connection or try again later.")
                imageSrc = "qrc:/res/baseline-warning-24px.svg"
            }
            else if (result === 0) {
                text = qsTr("This network does not appear to be blocking Moonlight. If you still have trouble connecting, check your PC's firewall settings.") + "\n\n" + qsTr("If you are trying to stream over the Internet, install the Moonlight Internet Hosting Tool on your gaming PC and run the included Internet Streaming Tester to check your gaming PC's Internet connection.")
                imageSrc = "qrc:/res/baseline-check_circle_outline-24px.svg"
            }
            else {
                text = qsTr("Your PC's current network connection seems to be blocking Moonlight. Streaming over the Internet may not work while connected to this network.") + "\n\n" + qsTr("The following network ports were blocked:") + "\n"
                text += blockedPorts
                imageSrc = "qrc:/res/baseline-error_outline-24px.svg"
            }

            // Stop showing the spinner and show the image instead
            showSpinner = false
        }
    }

    NavigableDialog {
        id: renamePcDialog
        property string label: qsTr("Enter the new name for this PC:")
        property string originalName
        property int pcIndex : -1;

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
                computerModel.renameComputer(pcIndex, editText.text)
            }
        }

        ColumnLayout {
            Label {
                text: renamePcDialog.label
                font.bold: true
            }

            TextField {
                id: editText
                placeholderText: renamePcDialog.originalName
                Layout.fillWidth: true
                focus: true

                Keys.onReturnPressed: {
                    renamePcDialog.accept()
                }

                Keys.onEnterPressed: {
                    renamePcDialog.accept()
                }
            }
        }
    }

    NavigableDialog {
        id: addPcDialog

        standardButtons: Dialog.Ok | Dialog.Cancel

        onOpened: {
            // Force keyboard focus on the textbox so keyboard navigation works
            addressField.forceActiveFocus()
        }

        onClosed: {
            addressField.clear()
        }

        onAccepted: {
            if (addressField.text) {
                ComputerManager.addNewHostManually(addressField.text.trim())
            }
        }

        ColumnLayout {
            Label {
                text: qsTr("Enter the IP address of your host PC:")
                font.bold: true
            }

            TextField {
                id: addressField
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

    NavigableMessageDialog {
        id: showPcDetailsDialog
        property string pcDetails : "";
        text: showPcDetailsDialog.pcDetails
        imageSrc: "qrc:/res/baseline-help_outline-24px.svg"
        standardButtons: Dialog.Ok
    }

    ScrollBar.vertical: ScrollBar {}
}
