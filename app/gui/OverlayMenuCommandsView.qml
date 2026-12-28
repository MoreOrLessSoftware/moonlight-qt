import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.3

import OverlayMenuCommandModel 1.0
import KeyRecorder 1.0
import SdlGamepadKeyNavigation 1.0

// The in-stream menu's custom commands: a list to add to, edit, reorder and delete from
Item {
    id: commandsPage
    objectName: qsTr("Custom Commands")

    readonly property string iconFont: commandModel.iconFontFamily()

    function glyph(name) {
        return commandModel.iconGlyph(name)
    }

    function postActionText(action) {
        switch (action) {
        case 1: return qsTr("Closes the menu")
        case 2: return qsTr("Then disconnects")
        case 3: return qsTr("Then quits the session")
        default: return qsTr("Menu stays open")
        }
    }

    function targetText(target, delayMs) {
        switch (target) {
        case 1: return qsTr("Client only")
        case 2: return delayMs > 0 ? qsTr("Client then host (%1 ms)").arg(delayMs) : qsTr("Client then host")
        case 3: return delayMs > 0 ? qsTr("Host then client (%1 ms)").arg(delayMs) : qsTr("Host then client")
        default: return qsTr("Host only")
        }
    }

    StackView.onActivated: {
        SdlGamepadKeyNavigation.setUiNavMode(true)
    }

    StackView.onDeactivating: {
        recorder.stop()
        SdlGamepadKeyNavigation.setUiNavMode(false)
    }

    OverlayMenuCommandModel {
        id: commandModel
    }

    KeyRecorder {
        id: recorder

        onChordRecorded: function(keys) {
            // A new array, so bindings to the steps see the change
            commandEditor.steps = commandEditor.steps.concat([keys])
        }
    }

    ColumnLayout {
        // As wide as the split screen profiles, and only as tall as the commands need, so the button
        // comes right below them until they fill the page
        anchors.top: parent.top
        anchors.topMargin: 20
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width - 40, 900)
        height: Math.min(implicitHeight, parent.height - 40)
        spacing: 10

        // On the same background as the groups of settings
        SettingsGroupBox {
            Layout.fillWidth: true

            contentItem: Label {
                wrapMode: Text.Wrap
                font.pointSize: 12
                text: qsTr("Custom commands appear in the overlay menu and can send keypresses to the host and/or client.")
            }
        }

        ListView {
            id: commandList
            readonly property int rowHeight: 64
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            Layout.preferredHeight: count > 0 ? count * (rowHeight + spacing) - spacing : 0
            visible: count > 0
            clip: true
            spacing: 4
            model: commandModel

            ScrollBar.vertical: ScrollBar {}

            delegate: ItemDelegate {
                width: commandList.width
                height: commandList.rowHeight

                onClicked: commandEditor.openFor(index)

                contentItem: RowLayout {
                    spacing: 12

                    Image {
                        Layout.preferredWidth: 32
                        Layout.preferredHeight: 32
                        fillMode: Image.PreserveAspectFit
                        source: model.icon !== "" ? commandModel.iconPreview(model.icon, "#ffffff", 64) : ""
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        Label {
                            Layout.fillWidth: true
                            text: model.label
                            font.pointSize: 13
                            elide: Text.ElideRight
                        }

                        Label {
                            Layout.fillWidth: true
                            text: model.keys + (model.target !== 0 ? "  ·  " + targetText(model.target, model.targetDelayMs) : "") + "  ·  " + postActionText(model.postAction)
                            font.pointSize: 10
                            opacity: 0.7
                            elide: Text.ElideRight
                        }
                    }

                    ToolButton {
                        text: glyph("arrow_upward")
                        font.family: iconFont
                        font.pixelSize: 22
                        enabled: index > 0
                        onClicked: commandModel.move(index, index - 1)

                        ToolTip.delay: 1000
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Move left in the menu")
                    }

                    ToolButton {
                        text: glyph("arrow_downward")
                        font.family: iconFont
                        font.pixelSize: 22
                        enabled: index < commandList.count - 1
                        onClicked: commandModel.move(index, index + 1)

                        ToolTip.delay: 1000
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Move right in the menu")
                    }

                    ToolButton {
                        text: glyph("delete")
                        font.family: iconFont
                        font.pixelSize: 22
                        onClicked: commandModel.remove(index)

                        ToolTip.delay: 1000
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Delete")
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            visible: commandList.count === 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            font.pointSize: 12
            opacity: 0.7
            text: qsTr("No custom commands yet.")
        }

        Button {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Add Command")
            font.pointSize: 12
            onClicked: commandEditor.openFor(-1)
        }
    }

    NavigableDialog {
        id: commandEditor

        // The command's row, or -1 for a new one
        property int row: -1
        property string icon: ""
        property var steps: []
        readonly property var modifierKeys: commandModel.modifierKeys()
        readonly property var pickableKeys: commandModel.pickableKeys()
        property bool hasPickedModifier: false

        title: row < 0 ? qsTr("Add Command") : qsTr("Edit Command")
        standardButtons: Dialog.Ok | Dialog.Cancel
        width: Math.min(commandsPage.width - 40, 760)

        // Escape is a key to record while recording
        closePolicy: recorder.recording ? Popup.NoAutoClose : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)

        function openFor(index) {
            row = index

            var command = index >= 0 ? commandModel.get(index) : { name: "", icon: "", postAction: 0, target: 0, targetDelayMs: 0, steps: [] }
            nameField.text = command.name
            icon = command.icon
            steps = command.steps
            postActionBox.currentIndex = command.postAction
            targetBox.currentIndex = command.target
            targetDelayField.text = command.targetDelayMs > 0 ? String(command.targetDelayMs) : ""
            resetChordPicker()
            open()
        }

        function updatePickedModifiers() {
            var anyChecked = false
            for (var i = 0; i < modifierRepeater.count; i++) {
                var box = modifierRepeater.itemAt(i)
                if (box && box.checked) {
                    anyChecked = true
                    break
                }
            }
            hasPickedModifier = anyChecked
        }

        function resetChordPicker() {
            for (var i = 0; i < modifierRepeater.count; i++) {
                var box = modifierRepeater.itemAt(i)
                if (box) {
                    box.checked = false
                }
            }
            hasPickedModifier = false
            chordKeyBox.currentIndex = 0
        }

        function addPickedChord() {
            recorder.stop()

            var chord = []
            for (var i = 0; i < modifierRepeater.count; i++) {
                var box = modifierRepeater.itemAt(i)
                if (box && box.checked) {
                    chord.push(modifierKeys[i].vk)
                }
            }

            var key = chordKeyBox.currentIndex >= 0 && chordKeyBox.currentIndex < pickableKeys.length ?
                          pickableKeys[chordKeyBox.currentIndex].vk : 0
            if (key !== 0) {
                chord.push(key)
            }

            if (chord.length > 0) {
                steps = steps.concat([chord])
            }

            resetChordPicker()
        }

        function updateOkButton() {
            // A command needs keys to send
            if (standardButton) {
                standardButton(Dialog.Ok).enabled = steps.length > 0
            }
        }

        onStepsChanged: updateOkButton()
        onOpened: updateOkButton()
        onAboutToHide: recorder.stop()

        onAccepted: {
            var delayMs = parseInt(targetDelayField.text, 10)
            var command = {
                name: nameField.text,
                icon: icon,
                postAction: postActionBox.currentIndex,
                target: targetBox.currentIndex,
                targetDelayMs: (targetBox.currentIndex === 2 || targetBox.currentIndex === 3) && !isNaN(delayMs) ? Math.max(0, Math.min(60000, delayMs)) : 0,
                steps: steps
            }

            if (row < 0) {
                commandModel.add(command)
            }
            else {
                commandModel.update(row, command)
            }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 8

            Label {
                text: qsTr("Keys")
                font.bold: true
            }

            Flow {
                Layout.fillWidth: true
                spacing: 6
                visible: commandEditor.steps.length > 0

                Repeater {
                    model: commandEditor.steps

                    delegate: Rectangle {
                        height: 32
                        width: chipRow.implicitWidth + 20
                        radius: 16
                        color: "#33ffffff"

                        RowLayout {
                            id: chipRow
                            anchors.centerIn: parent
                            spacing: 6

                            Label {
                                text: commandModel.describeKeys([modelData])
                            }

                            Label {
                                text: glyph("close")
                                font.family: iconFont
                                font.pixelSize: 16

                                MouseArea {
                                    anchors.fill: parent
                                    anchors.margins: -6
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        var steps = commandEditor.steps.slice()
                                        steps.splice(index, 1)
                                        commandEditor.steps = steps
                                    }
                                }
                            }
                        }
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                visible: commandEditor.steps.length === 0 && !recorder.recording
                wrapMode: Text.Wrap
                opacity: 0.7
                text: qsTr("No keys yet. Press Record to capture shortcuts, or pick a chord below.")
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Button {
                    id: recordButton
                    text: recorder.recording ? qsTr("Stop Recording") : qsTr("Record")
                    highlighted: recorder.recording

                    // Not taken from a click, which would stop the recording (see keyCatcher).
                    // Pressed another way (like by a screen reader), it can still have it.
                    focusPolicy: Qt.NoFocus

                    onClicked: {
                        if (recorder.recording) {
                            recorder.stop()
                        }
                        else {
                            recorder.start()

                            // For keys that come through QML rather than the system's hook
                            keyCatcher.forceActiveFocus()
                        }
                    }
                }

                Button {
                    text: qsTr("Clear")
                    enabled: commandEditor.steps.length > 0
                    onClicked: commandEditor.steps = []
                }

                Label {
                    Layout.fillWidth: true
                    visible: recorder.recording
                    elide: Text.ElideRight
                    text: recorder.pressedKeys !== "" ? recorder.pressedKeys : qsTr("Press keys…")
                }
            }

            Flow {
                id: chordPickerFlow
                Layout.fillWidth: true
                spacing: 8

                readonly property real rowHeight: Math.max(chordKeyBox.implicitHeight, chordAddButton.implicitHeight)

                Label {
                    text: qsTr("Or add a chord:")
                    height: chordPickerFlow.rowHeight
                    verticalAlignment: Text.AlignVCenter
                }

                Repeater {
                    id: modifierRepeater
                    model: commandEditor.modifierKeys

                    delegate: CheckBox {
                        text: modelData.name
                        height: chordPickerFlow.rowHeight
                        onClicked: recorder.stop()
                        onCheckedChanged: commandEditor.updatePickedModifiers()
                    }
                }

                AutoResizingComboBox {
                    id: chordKeyBox
                    height: chordPickerFlow.rowHeight
                    maximumWidth: chordPickerFlow.width > 0 ? Math.min(200, chordPickerFlow.width) : 200
                    model: commandEditor.pickableKeys
                    textRole: "name"
                    Accessible.name: qsTr("Key")
                    Component.onCompleted: recalculateWidth()

                    Connections {
                        target: chordKeyBox.popup
                        function onAboutToShow() {
                            recorder.stop()
                        }
                    }
                }

                Button {
                    id: chordAddButton
                    height: chordPickerFlow.rowHeight
                    text: qsTr("Add")
                    enabled: commandEditor.hasPickedModifier || chordKeyBox.currentIndex > 0
                    onClicked: commandEditor.addPickedChord()
                }
            }

            Label {
                text: qsTr("Name")
                font.bold: true
            }

            TextField {
                id: nameField
                Layout.fillWidth: true
                placeholderText: commandEditor.steps.length > 0 ? commandModel.describeKeys(commandEditor.steps) : qsTr("Shown in the menu")
            }

            Label {
                text: qsTr("Icon")
                font.bold: true
            }

            RowLayout {
                spacing: 10

                Image {
                    Layout.preferredWidth: 32
                    Layout.preferredHeight: 32
                    fillMode: Image.PreserveAspectFit
                    visible: commandEditor.icon !== ""
                    source: commandEditor.icon !== "" ? commandModel.iconPreview(commandEditor.icon, "#ffffff", 64) : ""
                }

                Button {
                    text: commandEditor.icon !== "" ? qsTr("Change…") : qsTr("Choose…")
                    onClicked: iconChooser.open()
                }

                Button {
                    text: qsTr("None")
                    visible: commandEditor.icon !== ""
                    onClicked: commandEditor.icon = ""
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 180
                    Layout.alignment: Qt.AlignTop
                    spacing: 8

                    Label {
                        text: qsTr("After sending the keys")
                        font.bold: true
                    }

                    ComboBox {
                        id: postActionBox
                        Layout.fillWidth: true
                        model: [
                            qsTr("Keep the menu open"),
                            qsTr("Close the menu first"),
                            qsTr("Disconnect"),
                            qsTr("Quit the session")
                        ]
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 180
                    Layout.alignment: Qt.AlignTop
                    spacing: 8

                    Label {
                        text: qsTr("Run on")
                        font.bold: true
                    }

                    ComboBox {
                        id: targetBox
                        Layout.fillWidth: true
                        model: [
                            qsTr("Host only"),
                            qsTr("Client only"),
                            qsTr("Client then host"),
                            qsTr("Host then client")
                        ]
                    }
                }

                ColumnLayout {
                    visible: targetBox.currentIndex === 2 || targetBox.currentIndex === 3
                    Layout.fillWidth: false
                    Layout.minimumWidth: 110
                    Layout.preferredWidth: 110
                    Layout.maximumWidth: 110
                    Layout.alignment: Qt.AlignTop
                    spacing: 8

                    Label {
                        text: qsTr("Delay (ms)")
                        font.bold: true
                    }

                    TextField {
                        id: targetDelayField
                        Layout.fillWidth: true
                        Layout.preferredWidth: 110
                        placeholderText: "0"
                        maximumLength: 5
                        inputMethodHints: Qt.ImhDigitsOnly
                        validator: IntValidator { bottom: 0; top: 60000 }
                    }
                }
            }

            // Takes the keys while recording, where the system's hook doesn't. It has the focus
            // while recording, so clicking any other control (which takes the focus) stops it.
            Item {
                id: keyCatcher
                width: 0
                height: 0

                // Except to the Record button, whose click decides (it would otherwise stop
                // the recording, then start it again)
                onActiveFocusChanged: {
                    if (!activeFocus) {
                        Qt.callLater(function() {
                            if (!keyCatcher.activeFocus && !recordButton.activeFocus) {
                                recorder.stop()
                            }
                        })
                    }
                }

                Keys.onPressed: function(event) {
                    if (recorder.recording) {
                        recorder.keyEvent(event.key, event.nativeVirtualKey, true, event.isAutoRepeat)
                        event.accepted = true
                    }
                }

                Keys.onReleased: function(event) {
                    if (recorder.recording) {
                        recorder.keyEvent(event.key, event.nativeVirtualKey, false, event.isAutoRepeat)
                        event.accepted = true
                    }
                }
            }
        }
    }

    NavigableDialog {
        id: iconChooser

        property string importError: ""

        title: qsTr("Choose an Icon")
        standardButtons: Dialog.Cancel
        width: Math.min(commandsPage.width - 40, 760)
        height: Math.min(commandsPage.height - 40, 640)

        onAboutToShow: {
            // Its keys are for searching
            recorder.stop()
        }

        onOpened: {
            importError = ""
            searchField.text = ""
            searchField.forceActiveFocus()
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                TextField {
                    id: searchField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Search icons")
                }

                Button {
                    text: qsTr("Use My Own Image…")
                    visible: fileDialogLoader.status === Loader.Ready
                    onClicked: fileDialogLoader.item.open()
                }

                CheckBox {
                    id: keepColorsCheck
                    text: qsTr("Keep its colours")
                    visible: fileDialogLoader.status === Loader.Ready

                    ToolTip.delay: 1000
                    ToolTip.timeout: 5000
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Otherwise the image's shape is drawn in the menu's colours, like the other icons")
                }
            }

            Label {
                Layout.fillWidth: true
                visible: iconChooser.importError !== ""
                wrapMode: Text.Wrap
                color: "#ff8a80"
                text: iconChooser.importError
            }

            GridView {
                id: iconGrid
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                cellWidth: 64
                cellHeight: 64
                model: commandModel.searchIcons(searchField.text)

                ScrollBar.vertical: ScrollBar {}

                delegate: ItemDelegate {
                    width: 64
                    height: 64

                    contentItem: Text {
                        text: glyph(modelData)
                        font.family: iconFont
                        font.pixelSize: 32
                        color: "white"
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }

                    ToolTip.delay: 500
                    ToolTip.visible: hovered
                    ToolTip.text: modelData.replace(/_/g, " ")

                    onClicked: {
                        commandEditor.icon = "material:" + modelData
                        iconChooser.close()
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                visible: iconGrid.count === 0
                opacity: 0.7
                text: qsTr("No icons match.")
            }
        }
    }

    // QtQuick.Dialogs' file dialog, where there is one (Qt 6)
    Loader {
        id: fileDialogLoader
        source: commandModel.canImportIcons() ? "qrc:/gui/IconFileDialog.qml" : ""
    }

    Connections {
        target: fileDialogLoader.item
        ignoreUnknownSignals: true

        function onChosen(file) {
            var icon = commandModel.importIcon(file, keepColorsCheck.checked)
            if (icon !== "") {
                commandEditor.icon = icon
                iconChooser.close()
            }
            else {
                iconChooser.importError = qsTr("That file couldn't be used as an icon. Choose an SVG, PNG or other image of up to 4 MB.")
            }
        }
    }
}
