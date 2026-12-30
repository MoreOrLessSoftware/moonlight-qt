import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Controls.Material 2.2
import QtQuick.Layouts 1.2
import QtQuick.Window 2.2

// For Binding.restoreMode
import QtQml 2.15

import StreamingPreferences 1.0
import ComputerManager 1.0
import SdlGamepadKeyNavigation 1.0
import SystemProperties 1.0
import AutoUpdateChecker 1.0
import GamepadSettingsModel 1.0

Item {
    id: settingsPage

    // Added above a dropdown's title where it's right below another dropdown
    readonly property int stackedGap: 10
    objectName: qsTr("Settings")

    signal languageChanged()

    readonly property var tabs: [videoTab, audioTab, inputTab, otherTab]

    function isChildOfFlickable(item) {
        return item !== settingsFlickable.contentItem && isDescendantOf(item, settingsFlickable.contentItem)
    }

    function isDescendantOf(item, ancestor) {
        while (item) {
            if (item === ancestor) {
                return true
            }

            item = item.parent
        }
        return false
    }

    // Gives the focus to the first control on the current tab
    function focusFirstItemOnTab() {
        var tab = tabs[tabBar.currentIndex]
        var item = tab.nextItemInFocusChain(true)
        if (item && isDescendantOf(item, tab)) {
            item.forceActiveFocus(Qt.TabFocus)
        }
    }

    // Moves delta tabs along, wrapping around at either end. The focus follows
    // to the new tab if it was on a control on the page (or if asked to).
    function switchTab(delta, moveFocus) {
        // Not while another page or a popup (a dialog or an open combo box list) is up
        if (StackView.status !== StackView.Active ||
                isDescendantOf(Window.activeFocusItem, ApplicationWindow.overlay)) {
            return
        }

        moveFocus = moveFocus || isChildOfFlickable(Window.activeFocusItem)
        tabBar.currentIndex = (tabBar.currentIndex + delta + tabBar.count) % tabBar.count
        if (moveFocus) {
            focusFirstItemOnTab()
        }
    }

    // The gamepad's shoulder buttons switch tabs
    Connections {
        target: SdlGamepadKeyNavigation

        function onTabSwitchRequested(delta) {
            settingsPage.switchTab(delta, true)
        }
    }

    // And so do the usual tab switching keys, and Page Up/Down. They're only
    // taken while this page is up, so pages pushed on top of it keep them.
    Shortcut {
        enabled: settingsPage.StackView.status === StackView.Active
        sequences: [StandardKey.NextChild, "Ctrl+PgDown", "PgDown"]
        onActivated: settingsPage.switchTab(1, false)
    }

    Shortcut {
        enabled: settingsPage.StackView.status === StackView.Active
        sequences: [StandardKey.PreviousChild, "Ctrl+PgUp", "PgUp"]
        onActivated: settingsPage.switchTab(-1, false)
    }

    // The section (group box) an item is in: tabs hold columns of sections
    function sectionOf(item) {
        while (item && item.parent) {
            if (item.parent.parent && tabs.indexOf(item.parent.parent) >= 0) {
                return item
            }
            item = item.parent
        }
        return null
    }

    // The control that last had the focus in each section, for coming back to it
    property var lastFocusInSection: new Map()

    // The section's remembered control, if it can still take the focus. first is
    // the section's first control in the focus chain.
    function rememberedFocusIn(section, first) {
        var remembered = lastFocusInSection.get(section)
        if (!remembered) {
            return null
        }

        // Only controls still in the focus chain (shown and enabled) count
        for (var item = first, i = 0;
             item && sectionOf(item) === section && i < 1000;
             item = item.nextItemInFocusChain(true), i++) {
            if (item === remembered) {
                return item
            }
        }
        return null
    }

    // Moves the focus to the control that last had it in the next or previous
    // section on the tab, or to the section's first control. It stays put at the
    // first and last sections.
    function moveToSection(forward) {
        var item = Window.activeFocusItem
        if (!item || !isChildOfFlickable(item)) {
            return
        }

        var tab = tabs[tabBar.currentIndex]
        var section = sectionOf(item)
        var target = null
        var targetSection = null

        // Bounded in case the focus chain loops without leaving the tab
        for (var next = item.nextItemInFocusChain(forward), i = 0;
             next && next !== item && i < 1000;
             next = next.nextItemInFocusChain(forward), i++) {
            if (!isDescendantOf(next, tab)) {
                break
            }

            var nextSection = sectionOf(next)
            if (!targetSection) {
                if (nextSection && nextSection !== section) {
                    target = next
                    targetSection = nextSection

                    // Going forward, this is already the section's first control
                    if (forward) {
                        break
                    }
                }
            }
            else if (nextSection === targetSection) {
                // Going back, keep going to the section's first control
                target = next
            }
            else {
                break
            }
        }

        if (target) {
            (rememberedFocusIn(targetSection, target) || target).forceActiveFocus(Qt.TabFocus)
        }
    }

    // Left and right move between sections when the control with the focus
    // doesn't use them itself. Text fields accept them. Sliders (and spin boxes)
    // are checked for here, so a slider moving can never also change section.
    function usesArrowKeys(item) {
        return item && typeof item.increase === "function" && typeof item.decrease === "function"
    }

    Keys.onLeftPressed: {
        if (!usesArrowKeys(Window.activeFocusItem)) {
            moveToSection(false)
        }
    }

    Keys.onRightPressed: {
        if (!usesArrowKeys(Window.activeFocusItem)) {
            moveToSection(true)
        }
    }

    Window.onActiveFocusItemChanged: {
        var item = Window.activeFocusItem
        if (item) {
            // Ignore non-child elements like the toolbar buttons
            if (!isChildOfFlickable(item)) {
                return
            }

            var section = sectionOf(item)
            if (section) {
                lastFocusInSection.set(section, item)
            }

            var flickable = settingsFlickable

            // Map the focus item's position into our content item's coordinate space
            var pos = item.mapToItem(flickable.contentItem, 0, 0)

            // Ensure some extra space is visible around the element we're scrolling to
            var scrollMargin = flickable.height > 100 ? 50 : 0

            if (pos.y - scrollMargin < flickable.contentY) {
                autoScrollAnimation.from = flickable.contentY
                autoScrollAnimation.to = Math.max(pos.y - scrollMargin, 0)
                autoScrollAnimation.start()
            }
            else if (pos.y + item.height + scrollMargin > flickable.contentY + flickable.height) {
                autoScrollAnimation.from = flickable.contentY
                autoScrollAnimation.to = Math.min(pos.y + item.height + scrollMargin - flickable.height,
                                                  flickable.contentHeight - flickable.height)
                autoScrollAnimation.start()
            }
        }
    }

    StackView.onActivated: {
        // This enables Tab and BackTab based navigation rather than arrow keys.
        // It is required to shift focus between controls on the settings page.
        SdlGamepadKeyNavigation.setUiNavMode(true)

        // Highlight the first item if a gamepad is connected
        if (StreamingPreferences.uiGamepadNavigation && SdlGamepadKeyNavigation.getConnectedGamepads() > 0) {
            focusFirstItemOnTab()
        }
    }

    StackView.onDeactivating: {
        SdlGamepadKeyNavigation.setUiNavMode(false)

        // Save the prefs so the Session can observe the changes
        StreamingPreferences.save()
    }

    Component.onDestruction: {
        // Also save preferences on destruction, since we won't get a
        // deactivating callback if the user just closes Moonlight
        StreamingPreferences.save()
    }

    // Brings every control in the Video Settings section in line with
    // StreamingPreferences after a preset has been applied.
    // The controls only read the preferences when they're created, and several have
    // had their bindings broken by user input, so they have to be refreshed explicitly.
    function syncVideoControlsFromPreferences() {
        resolutionComboBox.syncFromPreferences()
        fpsComboBox.syncFromPreferences()
        codecComboBox.syncFromPreferences()
        windowModeComboBox.reinitialize()

        slider.value = StreamingPreferences.bitrateKbps
        fpsLimitComboBox.syncFromPreferences()

        vsyncCheck.checked = Qt.binding(function() { return StreamingPreferences.enableVsync })
        framePacingCheck.checked = Qt.binding(function() { return StreamingPreferences.enableVsync && StreamingPreferences.framePacing })
        enableHdr.checked = Qt.binding(function() { return enableHdr.enabled && StreamingPreferences.enableHdr })
        enableYUV444.checked = Qt.binding(function() { return StreamingPreferences.enableYUV444 })
    }

    TabBar {
        id: tabBar
        anchors {
            top: parent.top
            left: parent.left
            right: parent.right
        }

        // Each tab starts at the top
        onCurrentIndexChanged: {
            autoScrollAnimation.stop()
            settingsFlickable.contentY = 0
        }

        // A divider under the tabs sets them apart from the settings, on the
        // window's own background. The tabs that aren't selected are dimmed, and the selected
        // one is bold in the accent color.
        Material.foreground: "#9e9e9e"
        background: Rectangle {
            color: Material.background

            Rectangle {
                anchors {
                    left: parent.left
                    right: parent.right
                    bottom: parent.bottom
                }
                height: 1
                color: "#4a4a4a"
            }
        }

        Repeater {
            model: [qsTr("Video"), qsTr("Audio"), qsTr("Input"), qsTr("Other")]

            // The tabs are switched with LB/RB or Ctrl+Tab rather than being
            // focused, so Tab/D-pad navigation stays among the settings
            TabButton {
                text: modelData
                font.pointSize: 12
                font.bold: checked
                focusPolicy: Qt.NoFocus
            }
        }
    }

    Flickable {
        id: settingsFlickable
        anchors {
            top: tabBar.bottom
            left: parent.left
            right: parent.right
            bottom: parent.bottom
        }

        clip: true
        boundsBehavior: Flickable.OvershootBounds

        contentWidth: width
        contentHeight: settingsPage.tabs[tabBar.currentIndex].height

        ScrollBar.vertical: ScrollBar {
            anchors {
                left: parent.right
                leftMargin: -10
            }
        }

        NumberAnimation on contentY {
            id: autoScrollAnimation
            duration: 100
        }

        Item {
            id: videoTab
            visible: tabBar.currentIndex === 0
            // A tab only follows the page's width while it's showing. Hidden tabs keep
            // the width they had, so resizing the window only lays out the one tab.
            Binding on width {
                value: settingsFlickable.width
                when: videoTab.visible
                restoreMode: Binding.RestoreNone
            }
            height: Math.max(videoColumn1.height, videoColumn2.height)

            Column {
                id: videoColumn1
                padding: 10
                width: parent.width / 2
                spacing: 15

                SettingsGroupBox {
                    id: basicSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("Video Settings") + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        Label {
                            width: parent.width
                            id: presetTitle
                            text: qsTr("Presets")
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                        }

                        Item {
                            id: presetSelectorArea
                            width: parent.width

                            // The buttons go beside the dropdown when it fits next to them at its
                            // full text width, otherwise they drop below it, right-aligned
                            property bool buttonsBeside: presetComboBox.desiredWidth + 5 + presetButtonsRow.width <= width
                            height: buttonsBeside ? Math.max(presetComboBox.height, presetButtonsRow.height) : presetComboBox.height + 5 + presetButtonsRow.height

                            VideoPresetComboBox {
                                id: presetComboBox
                                maximumWidth: presetSelectorArea.buttonsBeside ? presetSelectorArea.width - presetButtonsRow.width - 5 : presetSelectorArea.width

                                Component.onCompleted: {
                                    initialize()
                                    languageChanged.connect(function() { reload(selectedPresetName()) })
                                }

                                // Refresh the other controls to match the preset that was just applied
                                onPresetApplied: settingsPage.syncVideoControlsFromPreferences()
                            }

                            Row {
                                id: presetButtonsRow
                                anchors.right: parent.right
                                y: presetSelectorArea.buttonsBeside ? (parent.height - height) / 2 : presetComboBox.height + 5
                                spacing: 5

                                Button {
                                    id: presetSaveButton
                                    text: qsTr("Save...")
                                    onClicked: presetNameDialog.openForSave()
                                }

                                Button {
                                    id: presetEditButton
                                    icon.source: "qrc:/res/edit.svg"
                                    // Just the icon, without the style's minimum button width
                                    implicitWidth: implicitContentWidth + leftPadding + rightPadding
                                    enabled: presetComboBox.count > 1
                                    onClicked: editPresetsDialog.openDialog()

                                    Accessible.name: qsTr("Edit presets")
                                    ToolTip.text: qsTr("Rename, reorder, or delete presets")
                                    ToolTip.delay: 1000
                                    ToolTip.timeout: 3000
                                    ToolTip.visible: hovered
                                }

                                NavigableDialog {
                                    id: presetNameDialog
                                    standardButtons: Dialog.Ok | Dialog.Cancel
                                    title: qsTr("Save preset")

                                    // Stores the current settings under the entered name
                                    function openForSave() {
                                        presetNameField.text = StreamingPreferences.suggestedVideoPresetName()
                                        open()
                                    }

                                    function enteredName() {
                                        return presetNameField.text.trim()
                                    }

                                    function nameTaken() {
                                        return StreamingPreferences.videoPresetNames().indexOf(enteredName()) >= 0
                                    }

                                    function isInputValid() {
                                        // Saving over an existing preset is allowed
                                        return enteredName() !== ""
                                    }

                                    function updateOkButton() {
                                        // standardButton() was added in Qt 5.10, so we must check for it first
                                        if (presetNameDialog.standardButton) {
                                            presetNameDialog.standardButton(Dialog.Ok).enabled = isInputValid()
                                        }
                                    }

                                    onOpened: {
                                        // Force keyboard focus on the textbox so keyboard navigation works
                                        presetNameField.forceActiveFocus()
                                        presetNameField.selectAll()
                                        updateOkButton()
                                    }

                                    onAccepted: {
                                        if (!isInputValid()) {
                                            reject()
                                            return
                                        }

                                        var name = enteredName()
                                        if (StreamingPreferences.saveVideoPreset(name)) {
                                            presetComboBox.reload(name)
                                        }
                                    }

                                    ColumnLayout {
                                        Label {
                                            text: qsTr("Enter a name for this preset:")
                                            font.bold: true
                                        }

                                        TextField {
                                            id: presetNameField
                                            Layout.minimumWidth: 400
                                            Layout.maximumWidth: 400
                                            focus: true

                                            onTextChanged: presetNameDialog.updateOkButton()

                                            Keys.onReturnPressed: {
                                                if (presetNameDialog.isInputValid()) {
                                                    presetNameDialog.accept()
                                                }
                                            }

                                            Keys.onEnterPressed: {
                                                if (presetNameDialog.isInputValid()) {
                                                    presetNameDialog.accept()
                                                }
                                            }
                                        }

                                        Label {
                                            visible: presetNameDialog.enteredName() && presetNameDialog.nameTaken()
                                            text: qsTr("A preset with this name already exists and will be replaced.")
                                            Layout.maximumWidth: 400
                                            wrapMode: Label.WordWrap
                                        }
                                    }
                                }

                                // Renames, reorders and deletes presets on a working copy of the list,
                                // which Save commits all at once
                                NavigableDialog {
                                    id: editPresetsDialog
                                    title: qsTr("Edit presets")
                                    standardButtons: Dialog.Save | Dialog.Cancel

                                    // Why the edits can't be saved, or empty when they can
                                    property string problemText: ""

                                    function openDialog() {
                                        editPresetsModel.clear()
                                        var names = StreamingPreferences.videoPresetNames()
                                        for (var i = 0; i < names.length; i++) {
                                            editPresetsModel.append({ "originalName": names[i], "name": names[i] })
                                        }
                                        open()
                                    }

                                    function problem() {
                                        var seen = {}
                                        for (var i = 0; i < editPresetsModel.count; i++) {
                                            var name = editPresetsModel.get(i).name.trim()
                                            if (!name) {
                                                return qsTr("Every preset needs a name.")
                                            }
                                            if (seen[name]) {
                                                return qsTr("More than one preset is named \"%1\".").arg(name)
                                            }
                                            seen[name] = true
                                        }
                                        return ""
                                    }

                                    function validate() {
                                        problemText = problem()

                                        // standardButton() was added in Qt 5.10, so we must check for it first
                                        if (standardButton) {
                                            standardButton(Dialog.Save).enabled = problemText === ""
                                        }
                                    }

                                    // Keeps the focus on the same arrow in the row's new place, or the
                                    // opposite arrow once that one can't move any further
                                    function moveRow(from, to, up) {
                                        editPresetsModel.move(from, to, 1)
                                        Qt.callLater(function() {
                                            var row = editPresetsRepeater.itemAt(to)
                                            if (row) {
                                                row.focusMoveButton(up)
                                            }
                                        })
                                    }

                                    function deleteRow(index) {
                                        editPresetsModel.remove(index)
                                        validate()
                                        Qt.callLater(function() {
                                            var row = editPresetsRepeater.itemAt(Math.min(index, editPresetsModel.count - 1))
                                            if (row) {
                                                row.focusDeleteButton()
                                            }
                                            else if (standardButton) {
                                                standardButton(Dialog.Save).forceActiveFocus(Qt.TabFocus)
                                            }
                                        })
                                    }

                                    onOpened: {
                                        validate()

                                        // Give keyboard focus to the first name so keyboard navigation works
                                        var row = editPresetsRepeater.itemAt(0)
                                        if (row) {
                                            row.focusName()
                                        }
                                    }

                                    onAccepted: {
                                        if (problem()) {
                                            return
                                        }

                                        var originalNames = []
                                        var newNames = []
                                        for (var i = 0; i < editPresetsModel.count; i++) {
                                            originalNames.push(editPresetsModel.get(i).originalName)
                                            newNames.push(editPresetsModel.get(i).name.trim())
                                        }

                                        // Keep the selected preset selected under its new name
                                        var selected = originalNames.indexOf(presetComboBox.selectedPresetName())
                                        if (StreamingPreferences.updateVideoPresets(originalNames, newNames)) {
                                            presetComboBox.reload(selected >= 0 ? newNames[selected] : "")
                                        }
                                    }

                                    ListModel {
                                        id: editPresetsModel
                                    }

                                    ColumnLayout {
                                        spacing: 5

                                        Label {
                                            visible: editPresetsModel.count === 0
                                            text: qsTr("Every preset will be deleted.")
                                        }

                                        ScrollView {
                                            Layout.preferredWidth: editPresetsColumn.implicitWidth
                                            Layout.preferredHeight: Math.min(editPresetsColumn.implicitHeight, 360)
                                            visible: editPresetsModel.count > 0
                                            clip: true
                                            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                                            Column {
                                                id: editPresetsColumn
                                                spacing: 2

                                                Repeater {
                                                    id: editPresetsRepeater
                                                    model: editPresetsModel

                                                    delegate: RowLayout {
                                                        spacing: 5

                                                        function focusName() {
                                                            nameField.forceActiveFocus(Qt.TabFocus)
                                                        }

                                                        function focusMoveButton(up) {
                                                            var wanted = up ? upButton : downButton
                                                            var other = up ? downButton : upButton
                                                            if (wanted.enabled) {
                                                                wanted.forceActiveFocus(Qt.TabFocus)
                                                            }
                                                            else if (other.enabled) {
                                                                other.forceActiveFocus(Qt.TabFocus)
                                                            }
                                                            else {
                                                                nameField.forceActiveFocus(Qt.TabFocus)
                                                            }
                                                        }

                                                        function focusDeleteButton() {
                                                            deleteButton.forceActiveFocus(Qt.TabFocus)
                                                        }

                                                        TextField {
                                                            id: nameField
                                                            Layout.preferredWidth: 560
                                                            Component.onCompleted: text = model.name

                                                            // The settings saved in this preset
                                                            hoverEnabled: true
                                                            ToolTip.text: StreamingPreferences.videoPresetDetails(model.originalName)
                                                            ToolTip.delay: 500
                                                            ToolTip.timeout: 10000
                                                            ToolTip.visible: hovered

                                                            onTextChanged: {
                                                                if (text !== model.name) {
                                                                    editPresetsModel.setProperty(index, "name", text)
                                                                    editPresetsDialog.validate()
                                                                }
                                                            }

                                                            Keys.onReturnPressed: {
                                                                if (!editPresetsDialog.problem()) {
                                                                    editPresetsDialog.accept()
                                                                }
                                                            }

                                                            Keys.onEnterPressed: {
                                                                if (!editPresetsDialog.problem()) {
                                                                    editPresetsDialog.accept()
                                                                }
                                                            }
                                                        }

                                                        Button {
                                                            id: upButton
                                                            // Square, as wide as the visible button is tall
                                                            implicitWidth: implicitHeight - topInset - bottomInset
                                                            leftPadding: 0
                                                            rightPadding: 0
                                                            text: "▲"
                                                            enabled: index > 0
                                                            onClicked: editPresetsDialog.moveRow(index, index - 1, true)

                                                            Accessible.name: qsTr("Move up")
                                                            ToolTip.text: qsTr("Move this preset up")
                                                            ToolTip.delay: 1000
                                                            ToolTip.timeout: 3000
                                                            ToolTip.visible: hovered
                                                        }

                                                        Button {
                                                            id: downButton
                                                            // Square, as wide as the visible button is tall
                                                            implicitWidth: implicitHeight - topInset - bottomInset
                                                            leftPadding: 0
                                                            rightPadding: 0
                                                            text: "▼"
                                                            enabled: index < editPresetsModel.count - 1
                                                            onClicked: editPresetsDialog.moveRow(index, index + 1, false)

                                                            Accessible.name: qsTr("Move down")
                                                            ToolTip.text: qsTr("Move this preset down")
                                                            ToolTip.delay: 1000
                                                            ToolTip.timeout: 3000
                                                            ToolTip.visible: hovered
                                                        }

                                                        Button {
                                                            id: deleteButton
                                                            // Square, as wide as the visible button is tall
                                                            implicitWidth: implicitHeight - topInset - bottomInset
                                                            leftPadding: 0
                                                            rightPadding: 0
                                                            text: "✕"
                                                            onClicked: editPresetsDialog.deleteRow(index)

                                                            Accessible.name: qsTr("Delete")
                                                            ToolTip.text: qsTr("Delete this preset")
                                                            ToolTip.delay: 1000
                                                            ToolTip.timeout: 3000
                                                            ToolTip.visible: hovered
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        Label {
                                            visible: editPresetsDialog.problemText !== ""
                                            text: editPresetsDialog.problemText
                                            color: Material.accent
                                            Layout.maximumWidth: 480
                                            wrapMode: Label.WordWrap
                                        }
                                    }
                                }
                            }
                        }

                        // Divider with some breathing room above and below
                        Item {
                            width: parent.width
                            height: 21

                            Rectangle {
                                y: 10
                                width: parent.width
                                height: 1
                                color: Qt.rgba(0.5, 0.5, 0.5, 0.5)
                            }
                        }

                        Label {
                            width: parent.width
                            id: resFPStitle
                            text: qsTr("Resolution and FPS")
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                        }

                        Label {
                            width: parent.width
                            id: resFPSdesc
                            text: qsTr("Setting values too high for your PC or network connection may cause lag, stuttering, or errors.")
                            font.pointSize: 9
                            wrapMode: Text.Wrap
                        }

                        Row {
                            spacing: 5
                            width: parent.width

                            AutoResizingComboBox {
                                property int lastIndexValue

                                function addDetectedResolution(friendlyNamePrefix, rect) {
                                    var indexToAdd = 0
                                    for (var j = 0; j < resolutionComboBox.count; j++) {
                                        var existing_width = parseInt(resolutionListModel.get(j).video_width);
                                        var existing_height = parseInt(resolutionListModel.get(j).video_height);

                                        if (rect.width === existing_width && rect.height === existing_height) {
                                            // Duplicate entry, skip
                                            indexToAdd = -1
                                            break
                                        }
                                        else if (rect.width * rect.height > existing_width * existing_height) {
                                            // Candidate entrypoint after this entry
                                            indexToAdd = j + 1
                                        }
                                    }

                                    // Insert this display's resolution if it's not a duplicate
                                    if (indexToAdd >= 0) {
                                        resolutionListModel.insert(indexToAdd,
                                                                   {
                                                                       "text": friendlyNamePrefix+" ("+rect.width+"x"+rect.height+")",
                                                                       "video_width": ""+rect.width,
                                                                       "video_height": ""+rect.height,
                                                                       "is_custom": false,
                                                                       "is_saved": false
                                                                   })
                                    }
                                }

                                // While a remembered custom resolution is selected, an entry after
                                // Custom offers to remove it from the list
                                function refreshRemoveEntry() {
                                    var entry = currentIndex >= 0 && currentIndex < resolutionListModel.count ? resolutionListModel.get(currentIndex) : null
                                    if (entry && entry.is_remove) {
                                        // It's being picked right now
                                        return
                                    }

                                    var last = resolutionListModel.count - 1
                                    if (last >= 0 && resolutionListModel.get(last).is_remove) {
                                        resolutionListModel.remove(last)
                                    }

                                    if (entry && entry.is_saved) {
                                        resolutionListModel.append({
                                                             "text": qsTr("Remove %1").arg(entry.text),
                                                             "video_width": "",
                                                             "video_height": "",
                                                             "is_custom": false,
                                                             "is_saved": false,
                                                             "is_remove": true
                                                         })
                                    }

                                    recalculateWidth()
                                }

                                onCurrentIndexChanged: refreshRemoveEntry()

                                // Returns the index of the entry for this resolution, inserting one in
                                // order of pixel count (ahead of the Custom entry) if there isn't one
                                function findOrInsertResolution(width, height, saved) {
                                    var indexToAdd = 0
                                    for (var j = 0; j < resolutionListModel.count; j++) {
                                        var entry = resolutionListModel.get(j)
                                        if (entry.is_custom) {
                                            break
                                        }

                                        var existing_width = parseInt(entry.video_width)
                                        var existing_height = parseInt(entry.video_height)
                                        if (width === existing_width && height === existing_height) {
                                            return j
                                        }
                                        else if (width * height > existing_width * existing_height) {
                                            indexToAdd = j + 1
                                        }
                                    }

                                    resolutionListModel.insert(indexToAdd,
                                                               {
                                                                   "text": width+"x"+height,
                                                                   "video_width": ""+width,
                                                                   "video_height": ""+height,
                                                                   "is_custom": false,
                                                                   "is_saved": saved
                                                               })
                                    return indexToAdd
                                }

                                // Lists a custom resolution from now on, unless it's listed already.
                                // Returns its index.
                                function rememberResolution(width, height) {
                                    var index = findOrInsertResolution(width, height, true)
                                    if (resolutionListModel.get(index).is_saved) {
                                        var key = width+"x"+height
                                        var list = []
                                        var current = StreamingPreferences.customResolutions
                                        for (var i = 0; i < current.length; i++) {
                                            list.push(current[i])
                                        }
                                        if (list.indexOf(key) < 0) {
                                            list.push(key)
                                            StreamingPreferences.customResolutions = list
                                        }
                                    }
                                    return index
                                }

                                // Removes the selected custom resolution from the list, and selects
                                // the listed resolution nearest to it in pixel count instead
                                function forgetSelectedResolution() {
                                    var removed = resolutionListModel.get(currentIndex)
                                    if (!removed || !removed.is_saved) {
                                        return
                                    }

                                    var removedWidth = parseInt(removed.video_width)
                                    var removedHeight = parseInt(removed.video_height)
                                    var key = removedWidth+"x"+removedHeight
                                    var list = []
                                    var current = StreamingPreferences.customResolutions
                                    for (var i = 0; i < current.length; i++) {
                                        if (current[i] !== key) {
                                            list.push(current[i])
                                        }
                                    }
                                    StreamingPreferences.customResolutions = list

                                    resolutionListModel.remove(currentIndex)

                                    var best = -1
                                    var bestDiff = 0
                                    for (var j = 0; j < resolutionListModel.count; j++) {
                                        var entry = resolutionListModel.get(j)
                                        if (entry.is_custom || entry.is_remove) {
                                            continue
                                        }

                                        var diff = Math.abs(parseInt(entry.video_width) * parseInt(entry.video_height) - removedWidth * removedHeight)
                                        if (best < 0 || diff < bestDiff) {
                                            best = j
                                            bestDiff = diff
                                        }
                                    }

                                    currentIndex = best
                                    updateBitrateForSelection()
                                    recalculateWidth()
                                    refreshRemoveEntry()
                                }

                                // ignore setting the index at first, and actually set it when the component is loaded
                                Component.onCompleted: {
                                    // Refresh display data before using it to build the list
                                    SystemProperties.refreshDisplays()

                                    // Add native and safe area resolutions for all attached displays
                                    var done = false
                                    for (var displayIndex = 0; !done; displayIndex++) {
                                        var screenRect = SystemProperties.getNativeResolution(displayIndex);
                                        var safeAreaRect = SystemProperties.getSafeAreaResolution(displayIndex);

                                        if (screenRect.width === 0) {
                                            // Exceeded max count of displays
                                            done = true
                                            break
                                        }

                                        addDetectedResolution(qsTr("Native"), screenRect)
                                        addDetectedResolution(qsTr("Native (Excluding Notch)"), safeAreaRect)
                                    }

                                    // Prune resolutions that are over the decoder's maximum
                                    var max_pixels = SystemProperties.maximumResolution.width * SystemProperties.maximumResolution.height;
                                    if (max_pixels > 0) {
                                        for (var j = 0; j < resolutionComboBox.count; j++) {
                                            var existing_width = parseInt(resolutionListModel.get(j).video_width);
                                            var existing_height = parseInt(resolutionListModel.get(j).video_height);

                                            if (existing_width * existing_height > max_pixels) {
                                                resolutionListModel.remove(j)
                                                j--
                                            }
                                        }
                                    }

                                    // The Custom entry, which asks for a resolution, always comes last
                                    resolutionListModel.append({
                                                                   "text": qsTr("Custom"),
                                                                   "video_width": "",
                                                                   "video_height": "",
                                                                   "is_custom": true,
                                                                   "is_saved": false
                                                               })

                                    // Add the custom resolutions entered before
                                    var savedResolutions = StreamingPreferences.customResolutions
                                    for (var k = 0; k < savedResolutions.length; k++) {
                                        var parts = savedResolutions[k].split("x")
                                        var savedResWidth = parseInt(parts[0])
                                        var savedResHeight = parseInt(parts[1])
                                        if (parts.length === 2 && savedResWidth > 0 && savedResHeight > 0) {
                                            findOrInsertResolution(savedResWidth, savedResHeight, true)
                                        }
                                    }

                                    // Select the saved resolution, remembering it if it isn't listed
                                    // (it was set some other way than this page, like a preset)
                                    currentIndex = rememberResolution(StreamingPreferences.width, StreamingPreferences.height)
                                    refreshRemoveEntry()

                                    // Since we don't call activate() here, we need to trigger
                                    // width calculation manually
                                    recalculateWidth()

                                    lastIndexValue = currentIndex
                                }

                                id: resolutionComboBox
                                maximumWidth: parent.width / 2
                                textRole: "text"
                                model: ListModel {
                                    id: resolutionListModel
                                    // Other elements may be added at runtime
                                    // based on attached display resolution
                                    ListElement {
                                        text: qsTr("720p")
                                        video_width: "1280"
                                        video_height: "720"
                                        is_custom: false
                                        is_saved: false
                                    }
                                    ListElement {
                                        text: qsTr("1080p")
                                        video_width: "1920"
                                        video_height: "1080"
                                        is_custom: false
                                        is_saved: false
                                    }
                                    ListElement {
                                        text: qsTr("1440p")
                                        video_width: "2560"
                                        video_height: "1440"
                                        is_custom: false
                                        is_saved: false
                                    }
                                    ListElement {
                                        text: qsTr("4K")
                                        video_width: "3840"
                                        video_height: "2160"
                                        is_custom: false
                                        is_saved: false
                                    }
                                }

                                // Selects the entry matching the saved resolution, remembering
                                // it as a custom resolution if it isn't one of the listed ones
                                function syncFromPreferences() {
                                    currentIndex = rememberResolution(StreamingPreferences.width, StreamingPreferences.height)
                                    recalculateWidth()
                                    refreshRemoveEntry()
                                    lastIndexValue = currentIndex
                                }

                                function updateBitrateForSelection() {
                                    var selectedWidth = parseInt(resolutionListModel.get(currentIndex).video_width)
                                    var selectedHeight = parseInt(resolutionListModel.get(currentIndex).video_height)

                                    // Only modify the bitrate if the values actually changed
                                    if (StreamingPreferences.width !== selectedWidth || StreamingPreferences.height !== selectedHeight) {
                                        StreamingPreferences.width = selectedWidth
                                        StreamingPreferences.height = selectedHeight

                                        if (StreamingPreferences.autoAdjustBitrate) {
                                            StreamingPreferences.bitrateKbps = StreamingPreferences.getDefaultBitrate(StreamingPreferences.width,
                                                                                                                      StreamingPreferences.height,
                                                                                                                      StreamingPreferences.fps,
                                                                                                                      StreamingPreferences.enableYUV444,
                                                                                                                      StreamingPreferences.videoCodecConfig);
                                            slider.value = StreamingPreferences.bitrateKbps
                                        }
                                    }

                                    lastIndexValue = currentIndex
                                }

                                // ::onActivated must be used, as it only listens for when the index is changed by a human
                                onActivated : {
                                    if (resolutionListModel.get(currentIndex).is_remove) {
                                        // Removes the entry that was selected before this one
                                        currentIndex = lastIndexValue
                                        forgetSelectedResolution()
                                    }
                                    else if (resolutionListModel.get(currentIndex).is_custom) {
                                        customResolutionDialog.open()
                                    }
                                    else {
                                        updateBitrateForSelection()
                                    }
                                }

                                NavigableDialog {
                                    id: customResolutionDialog
                                    standardButtons: Dialog.Ok | Dialog.Cancel
                                    onOpened: {
                                        // Force keyboard focus on the textbox so keyboard navigation works
                                        widthField.forceActiveFocus()

                                        // standardButton() was added in Qt 5.10, so we must check for it first
                                        if (customResolutionDialog.standardButton) {
                                            customResolutionDialog.standardButton(Dialog.Ok).enabled = customResolutionDialog.isInputValid()
                                        }
                                    }

                                    onClosed: {
                                        widthField.clear()
                                        heightField.clear()
                                    }

                                    onRejected: {
                                        resolutionComboBox.currentIndex = resolutionComboBox.lastIndexValue
                                    }

                                    function isInputValid() {
                                        // If we have text in either textbox that isn't valid,
                                        // reject the input.
                                        if ((!widthField.acceptableInput && widthField.text) ||
                                                (!heightField.acceptableInput && heightField.text)) {
                                            return false
                                        }

                                        // The textboxes need to have text or placeholder text
                                        if ((!widthField.text && !widthField.placeholderText) ||
                                                (!heightField.text && !heightField.placeholderText)) {
                                            return false
                                        }

                                        return true
                                    }

                                    onAccepted: {
                                        // Reject if there's invalid input
                                        if (!isInputValid()) {
                                            reject()
                                            return
                                        }

                                        var width = parseInt(widthField.text ? widthField.text : widthField.placeholderText)
                                        var height = parseInt(heightField.text ? heightField.text : heightField.placeholderText)

                                        // List it from now on, and select it
                                        resolutionComboBox.currentIndex = resolutionComboBox.rememberResolution(width, height)
                                        resolutionComboBox.refreshRemoveEntry()

                                        // Now update the bitrate using the custom resolution
                                        resolutionComboBox.updateBitrateForSelection()

                                        // Update the combobox width too
                                        resolutionComboBox.recalculateWidth()
                                    }

                                    ColumnLayout {
                                        Label {
                                            text: qsTr("Custom resolutions are not officially supported by GeForce Experience, so it will not set your host display resolution. You will need to set it manually while in game.") + "\n\n" +
                                                  qsTr("Resolutions that are not supported by your client or host PC may cause streaming errors.") + "\n"
                                            wrapMode: Label.WordWrap
                                            Layout.maximumWidth: 300
                                        }

                                        Label {
                                            text: qsTr("Enter a custom resolution:")
                                            font.bold: true
                                        }

                                        RowLayout {
                                            TextField {
                                                id: widthField
                                                maximumLength: 5
                                                inputMethodHints: Qt.ImhDigitsOnly
                                                placeholderText: resolutionComboBox.lastIndexValue >= 0 && resolutionComboBox.lastIndexValue < resolutionListModel.count ?
                                                                     resolutionListModel.get(resolutionComboBox.lastIndexValue).video_width : ""
                                                validator: IntValidator{bottom:256; top:8192}
                                                focus: true

                                                onTextChanged: {
                                                    // standardButton() was added in Qt 5.10, so we must check for it first
                                                    if (customResolutionDialog.standardButton) {
                                                        customResolutionDialog.standardButton(Dialog.Ok).enabled = customResolutionDialog.isInputValid()
                                                    }
                                                }

                                                Keys.onReturnPressed: {
                                                    customResolutionDialog.accept()
                                                }

                                                Keys.onEnterPressed: {
                                                    customResolutionDialog.accept()
                                                }
                                            }

                                            Label {
                                                text: "x"
                                                font.bold: true
                                            }

                                            TextField {
                                                id: heightField
                                                maximumLength: 5
                                                inputMethodHints: Qt.ImhDigitsOnly
                                                placeholderText: resolutionComboBox.lastIndexValue >= 0 && resolutionComboBox.lastIndexValue < resolutionListModel.count ?
                                                                     resolutionListModel.get(resolutionComboBox.lastIndexValue).video_height : ""
                                                validator: IntValidator{bottom:256; top:8192}

                                                onTextChanged: {
                                                    // standardButton() was added in Qt 5.10, so we must check for it first
                                                    if (customResolutionDialog.standardButton) {
                                                        customResolutionDialog.standardButton(Dialog.Ok).enabled = customResolutionDialog.isInputValid()
                                                    }
                                                }

                                                Keys.onReturnPressed: {
                                                    customResolutionDialog.accept()
                                                }

                                                Keys.onEnterPressed: {
                                                    customResolutionDialog.accept()
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            AutoResizingComboBox {
                                property int lastIndexValue

                                // Selects the entry matching the saved frame rate, remembering
                                // it as a custom rate if it isn't one of the listed ones
                                function syncFromPreferences() {
                                    currentIndex = rememberFrameRate(StreamingPreferences.fps)
                                    recalculateWidth()
                                    refreshRemoveEntry()
                                    lastIndexValue = currentIndex
                                }

                                // While a remembered custom frame rate is selected, an entry after
                                // Custom offers to remove it from the list
                                function refreshRemoveEntry() {
                                    var entry = currentIndex >= 0 && currentIndex < fpsListModel.count ? fpsListModel.get(currentIndex) : null
                                    if (entry && entry.is_remove) {
                                        // It's being picked right now
                                        return
                                    }

                                    var last = fpsListModel.count - 1
                                    if (last >= 0 && fpsListModel.get(last).is_remove) {
                                        fpsListModel.remove(last)
                                    }

                                    if (entry && entry.is_saved) {
                                        fpsListModel.append({
                                                             "text": qsTr("Remove %1").arg(entry.text),
                                                             "video_fps": "",
                                                             "is_custom": false,
                                                             "is_saved": false,
                                                             "is_remove": true
                                                         })
                                    }

                                    recalculateWidth()
                                }

                                onCurrentIndexChanged: refreshRemoveEntry()

                                // Returns the index of the entry for this frame rate, inserting one
                                // in order (ahead of the Custom entry) if there isn't one
                                function findOrInsertFrameRate(fps, saved) {
                                    var indexToAdd = 0
                                    for (var j = 0; j < fpsListModel.count; j++) {
                                        var entry = fpsListModel.get(j)
                                        if (entry.is_custom) {
                                            break
                                        }

                                        var existing_fps = parseInt(entry.video_fps)
                                        if (fps === existing_fps) {
                                            return j
                                        }
                                        else if (fps > existing_fps) {
                                            indexToAdd = j + 1
                                        }
                                    }

                                    fpsListModel.insert(indexToAdd,
                                                        {
                                                            "text": qsTr("%1 FPS").arg(fps),
                                                            "video_fps": ""+fps,
                                                            "is_custom": false,
                                                            "is_saved": saved
                                                        })
                                    return indexToAdd
                                }

                                // Lists a custom frame rate from now on, unless it's listed already.
                                // Returns its index.
                                function rememberFrameRate(fps) {
                                    var index = findOrInsertFrameRate(fps, true)
                                    if (fpsListModel.get(index).is_saved) {
                                        var key = ""+fps
                                        var list = []
                                        var current = StreamingPreferences.customFrameRates
                                        for (var i = 0; i < current.length; i++) {
                                            list.push(current[i])
                                        }
                                        if (list.indexOf(key) < 0) {
                                            list.push(key)
                                            StreamingPreferences.customFrameRates = list
                                        }
                                    }
                                    return index
                                }

                                // Removes the selected custom frame rate from the list, and selects
                                // the nearest listed frame rate instead
                                function forgetSelectedFrameRate() {
                                    var removed = fpsListModel.get(currentIndex)
                                    if (!removed || !removed.is_saved) {
                                        return
                                    }

                                    var removedFps = parseInt(removed.video_fps)
                                    var list = []
                                    var current = StreamingPreferences.customFrameRates
                                    for (var i = 0; i < current.length; i++) {
                                        if (parseInt(current[i]) !== removedFps) {
                                            list.push(current[i])
                                        }
                                    }
                                    StreamingPreferences.customFrameRates = list

                                    fpsListModel.remove(currentIndex)

                                    var best = -1
                                    var bestDiff = 0
                                    for (var j = 0; j < fpsListModel.count; j++) {
                                        var entry = fpsListModel.get(j)
                                        if (entry.is_custom || entry.is_remove) {
                                            continue
                                        }

                                        var diff = Math.abs(parseInt(entry.video_fps) - removedFps)
                                        if (best < 0 || diff < bestDiff) {
                                            best = j
                                            bestDiff = diff
                                        }
                                    }

                                    currentIndex = best
                                    updateBitrateForSelection()
                                    recalculateWidth()
                                    refreshRemoveEntry()
                                }

                                function updateBitrateForSelection() {
                                    // Only modify the bitrate if the values actually changed
                                    var selectedFps = parseInt(model.get(fpsComboBox.currentIndex).video_fps)
                                    if (StreamingPreferences.fps !== selectedFps) {
                                        StreamingPreferences.fps = selectedFps

                                        if (StreamingPreferences.autoAdjustBitrate) {
                                            StreamingPreferences.bitrateKbps = StreamingPreferences.getDefaultBitrate(StreamingPreferences.width,
                                                                                                                      StreamingPreferences.height,
                                                                                                                      StreamingPreferences.fps,
                                                                                                                      StreamingPreferences.enableYUV444,
                                                                                                                      StreamingPreferences.videoCodecConfig);
                                            slider.value = StreamingPreferences.bitrateKbps
                                        }
                                    }

                                    lastIndexValue = currentIndex
                                }

                                NavigableDialog {
                                    function isInputValid() {
                                        // If we have text that isn't valid, reject the input.
                                        if (!fpsField.acceptableInput && fpsField.text) {
                                            return false
                                        }

                                        // The textbox needs to have text or placeholder text
                                        if (!fpsField.text && !fpsField.placeholderText) {
                                            return false
                                        }

                                        return true
                                    }

                                    id: customFpsDialog
                                    standardButtons: Dialog.Ok | Dialog.Cancel
                                    onOpened: {
                                        // Force keyboard focus on the textbox so keyboard navigation works
                                        fpsField.forceActiveFocus()

                                        // standardButton() was added in Qt 5.10, so we must check for it first
                                        if (customFpsDialog.standardButton) {
                                            customFpsDialog.standardButton(Dialog.Ok).enabled = customFpsDialog.isInputValid()
                                        }
                                    }

                                    onClosed: {
                                        fpsField.clear()
                                    }

                                    onRejected: {
                                        fpsComboBox.currentIndex = fpsComboBox.lastIndexValue
                                    }

                                    onAccepted: {
                                        // Reject if there's invalid input
                                        if (!isInputValid()) {
                                            reject()
                                            return
                                        }

                                        var fps = parseInt(fpsField.text ? fpsField.text : fpsField.placeholderText)

                                        // List it from now on, and select it
                                        fpsComboBox.currentIndex = fpsComboBox.rememberFrameRate(fps)
                                        fpsComboBox.refreshRemoveEntry()

                                        // Now update the bitrate using the custom frame rate
                                        fpsComboBox.updateBitrateForSelection()

                                        // Update the combobox width too
                                        fpsComboBox.recalculateWidth()
                                    }

                                    ColumnLayout {
                                        Label {
                                            text: qsTr("Enter a custom frame rate:")
                                            font.bold: true
                                        }

                                        RowLayout {
                                            TextField {
                                                id: fpsField
                                                maximumLength: 4
                                                inputMethodHints: Qt.ImhDigitsOnly
                                                placeholderText: fpsComboBox.lastIndexValue >= 0 && fpsComboBox.lastIndexValue < fpsListModel.count ?
                                                                     fpsListModel.get(fpsComboBox.lastIndexValue).video_fps : ""
                                                validator: IntValidator{bottom:10; top:9999}
                                                focus: true

                                                onTextChanged: {
                                                    // standardButton() was added in Qt 5.10, so we must check for it first
                                                    if (customFpsDialog.standardButton) {
                                                        customFpsDialog.standardButton(Dialog.Ok).enabled = customFpsDialog.isInputValid()
                                                    }
                                                }

                                                Keys.onReturnPressed: {
                                                    customFpsDialog.accept()
                                                }

                                                Keys.onEnterPressed: {
                                                    customFpsDialog.accept()
                                                }
                                            }
                                        }
                                    }
                                }

                                function addRefreshRateOrdered(fpsListModel, refreshRate, description, custom) {
                                    var indexToAdd = 0
                                    for (var j = 0; j < fpsListModel.count; j++) {
                                        var existing_fps = parseInt(fpsListModel.get(j).video_fps);

                                        if (refreshRate === existing_fps || (custom && fpsListModel.get(j).is_custom)) {
                                            // Duplicate entry, skip
                                            indexToAdd = -1
                                            break
                                        }
                                        else if (refreshRate > existing_fps) {
                                            // Candidate entrypoint after this entry
                                            indexToAdd = j + 1
                                        }
                                    }

                                    // Insert this frame rate if it's not a duplicate
                                    if (indexToAdd >= 0) {
                                        // Custom values always go at the end of the list
                                        if (custom) {
                                            indexToAdd = fpsListModel.count
                                        }

                                        fpsListModel.insert(indexToAdd,
                                                            {
                                                                "text": description,
                                                                "video_fps": ""+refreshRate,
                                                                "is_custom": custom,
                                                                "is_saved": false
                                                            })
                                    }

                                    return indexToAdd
                                }

                                function reinitialize() {
                                    // Add native refresh rate for all attached displays
                                    var done = false
                                    for (var displayIndex = 0; !done; displayIndex++) {
                                        var refreshRate = SystemProperties.getRefreshRate(displayIndex);
                                        if (refreshRate === 0) {
                                            // Exceeded max count of displays
                                            done = true
                                            break
                                        }

                                        addRefreshRateOrdered(fpsListModel, refreshRate, qsTr("%1 FPS").arg(refreshRate), false)
                                    }

                                    // The Custom entry, which asks for a frame rate, always comes last
                                    addRefreshRateOrdered(model, "", qsTr("Custom"), true)

                                    // Add the custom frame rates entered before
                                    var savedRates = StreamingPreferences.customFrameRates
                                    for (var k = 0; k < savedRates.length; k++) {
                                        var savedRate = parseInt(savedRates[k])
                                        if (savedRate > 0) {
                                            findOrInsertFrameRate(savedRate, true)
                                        }
                                    }

                                    // Select the saved frame rate, remembering it if it isn't listed
                                    // (it was set some other way than this page, like a preset)
                                    currentIndex = rememberFrameRate(StreamingPreferences.fps)
                                    refreshRemoveEntry()

                                    recalculateWidth()

                                    lastIndexValue = currentIndex
                                }

                                // ignore setting the index at first, and actually set it when the component is loaded
                                Component.onCompleted: {
                                    reinitialize()
                                    languageChanged.connect(reinitialize)
                                }

                                model: ListModel {
                                    id: fpsListModel
                                    // Other elements may be added at runtime
                                    ListElement {
                                        text: qsTr("30 FPS")
                                        video_fps: "30"
                                        is_custom: false
                                        is_saved: false
                                    }
                                    ListElement {
                                        text: qsTr("60 FPS")
                                        video_fps: "60"
                                        is_custom: false
                                        is_saved: false
                                    }
                                }

                                id: fpsComboBox
                                maximumWidth: parent.width / 2
                                textRole: "text"
                                // ::onActivated must be used, as it only listens for when the index is changed by a human
                                onActivated : {
                                    if (model.get(currentIndex).is_remove) {
                                        // Removes the entry that was selected before this one
                                        currentIndex = lastIndexValue
                                        forgetSelectedFrameRate()
                                    }
                                    else if (model.get(currentIndex).is_custom) {
                                        customFpsDialog.open()
                                    }
                                    else {
                                        updateBitrateForSelection()
                                    }
                                }
                            }
                        }

                        Label {
                            width: parent.width
                            id: bitrateTitle
                            // The value is a link that opens bitrateDialog, to enter a bitrate
                            // the slider can't reach
                            text: qsTr("Video bitrate: %1").arg("<a href=\"#\">" + qsTr("%1 Mbps").arg(StreamingPreferences.bitrateKbps / 1000.0) + "</a>")
                            textFormat: Text.StyledText
                            font.pointSize: 12
                            wrapMode: Text.Wrap

                            onLinkActivated: bitrateDialog.open()

                            // Focusable, so keyboard and gamepad navigation can reach the link.
                            // The gamepad's A button sends Space in UI nav mode.
                            activeFocusOnTab: true
                            Keys.onSpacePressed: bitrateDialog.openFromKeys()
                            Keys.onReturnPressed: bitrateDialog.openFromKeys()
                            Keys.onEnterPressed: bitrateDialog.openFromKeys()

                            // Highlights the text while the label has the focus
                            Rectangle {
                                z: -1
                                x: -4
                                y: -2
                                width: parent.contentWidth + 8
                                height: parent.contentHeight + 4
                                radius: 3
                                color: Material.accent
                                opacity: 0.25
                                visible: parent.activeFocus
                            }

                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.NoButton
                                cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor
                            }
                        }

                        NavigableDialog {
                            id: bitrateDialog
                            standardButtons: Dialog.Ok | Dialog.Cancel
                            title: qsTr("Video bitrate")

                            // Set when the keyboard or gamepad opened the dialog, to give the
                            // focus back to the link when it closes
                            property bool restoreFocus: false

                            function openFromKeys() {
                                restoreFocus = true
                                open()
                            }

                            onClosed: {
                                if (restoreFocus) {
                                    restoreFocus = false
                                    // After NavigableDialog has given the focus to the stackView
                                    Qt.callLater(function() { bitrateTitle.forceActiveFocus(Qt.TabFocus) })
                                }
                            }

                            // In Kbps, or 0 if what was entered isn't a valid bitrate
                            function enteredKbps() {
                                var mbps = Number(bitrateField.text.trim())
                                if (bitrateField.text.trim() === "" || !isFinite(mbps)) {
                                    return 0
                                }

                                // Kbps are stored in an int
                                var kbps = Math.round(mbps * 1000)
                                return kbps > 0 && kbps <= 2147483647 ? kbps : 0
                            }

                            function updateOkButton() {
                                // standardButton() was added in Qt 5.10, so we must check for it first
                                if (bitrateDialog.standardButton) {
                                    bitrateDialog.standardButton(Dialog.Ok).enabled = enteredKbps() > 0
                                }
                            }

                            onOpened: {
                                bitrateField.text = StreamingPreferences.bitrateKbps / 1000.0

                                // Force keyboard focus on the textbox so keyboard navigation works
                                bitrateField.forceActiveFocus()
                                bitrateField.selectAll()
                                updateOkButton()
                            }

                            onAccepted: {
                                var kbps = enteredKbps()
                                if (kbps <= 0) {
                                    return
                                }

                                StreamingPreferences.bitrateKbps = kbps
                                StreamingPreferences.autoAdjustBitrate = false

                                // The slider shows its end if the bitrate is past it
                                slider.value = kbps
                            }

                            ColumnLayout {
                                Label {
                                    text: qsTr("Enter a bitrate in Mbps:")
                                    font.bold: true
                                }

                                TextField {
                                    id: bitrateField
                                    Layout.minimumWidth: 200
                                    Layout.maximumWidth: 200
                                    focus: true
                                    inputMethodHints: Qt.ImhFormattedNumbersOnly

                                    onTextChanged: bitrateDialog.updateOkButton()

                                    Keys.onReturnPressed: {
                                        if (bitrateDialog.enteredKbps() > 0) {
                                            bitrateDialog.accept()
                                        }
                                    }

                                    Keys.onEnterPressed: {
                                        if (bitrateDialog.enteredKbps() > 0) {
                                            bitrateDialog.accept()
                                        }
                                    }
                                }
                            }
                        }

                        Label {
                            width: parent.width
                            id: bitrateDesc
                            text: qsTr("Lower the bitrate on slower connections. Raise the bitrate to increase image quality.")
                            font.pointSize: 9
                            wrapMode: Text.Wrap
                        }

                        Row {
                            width: parent.width
                            spacing: 5

                            Slider {
                                id: slider

                                value: StreamingPreferences.bitrateKbps

                                // Steps are 5 Mbps. The range starts at zero so the steps land on whole
                                // multiples of 5 Mbps, but the bitrate itself never goes below 500 Kbps.
                                stepSize: 5000
                                from : 0
                                // PyroWave runs at much higher bitrates than the other codecs
                                to: StreamingPreferences.videoCodecConfig === StreamingPreferences.VCC_FORCE_PYROWAVE ? 2000000 : 1000000

                                // The slider clamped its value to the old end, so take the bitrate
                                // again now that the end has moved
                                onToChanged: value = StreamingPreferences.bitrateKbps

                                snapMode: "SnapOnRelease"
                                width: Math.min(bitrateDesc.implicitWidth, parent.width - (resetBitrateButton.visible ? resetBitrateButton.width + parent.spacing : 0))

                                // Only the user moving the slider sets the bitrate. A bitrate entered in
                                // bitrateDialog can be past the slider's end, which the slider clamps its
                                // value to, and that mustn't overwrite it.
                                onMoved: setBitrate(value)

                                function setBitrate(kbps) {
                                    StreamingPreferences.bitrateKbps = Math.max(kbps, 500)
                                    StreamingPreferences.autoAdjustBitrate = false
                                }

                                // With a gamepad, left and right only move the slider while A is held
                                // (5 Mbps steps) or X is held (50 Mbps steps). Otherwise they move
                                // between sections like elsewhere on the page. The keyboard's arrow
                                // keys move the slider as usual.
                                readonly property int coarseStepKbps: 50000
                                property bool gamepadAdjustHeld: false
                                property bool gamepadCoarseHeld: false

                                onActiveFocusChanged: {
                                    if (!activeFocus) {
                                        gamepadAdjustHeld = false
                                        gamepadCoarseHeld = false
                                    }
                                }

                                // The event arrives here unaccepted, and an unaccepted one goes on to
                                // the Slider's own handling, which would move it a step as well
                                Keys.onPressed: function(event) {
                                    if (!SdlGamepadKeyNavigation.isSendingKey()) {
                                        event.accepted = false
                                        return
                                    }

                                    event.accepted = true
                                    switch (event.key) {
                                    case Qt.Key_Space:
                                        // A
                                        gamepadAdjustHeld = true
                                        break
                                    case Qt.Key_Menu:
                                        // X
                                        gamepadCoarseHeld = true
                                        break
                                    case Qt.Key_Left:
                                    case Qt.Key_Right:
                                        var forward = event.key === Qt.Key_Right
                                        if (gamepadCoarseHeld) {
                                            value = Math.min(Math.max(value + (forward ? coarseStepKbps : -coarseStepKbps), from), to)
                                            setBitrate(value)
                                        }
                                        else if (gamepadAdjustHeld) {
                                            if (forward) {
                                                increase()
                                            }
                                            else {
                                                decrease()
                                            }
                                            setBitrate(value)
                                        }
                                        else {
                                            settingsPage.moveToSection(forward)
                                        }
                                        break
                                    default:
                                        event.accepted = false
                                        break
                                    }
                                }

                                Keys.onReleased: function(event) {
                                    if (event.key === Qt.Key_Space) {
                                        gamepadAdjustHeld = false
                                    }
                                    else if (event.key === Qt.Key_Menu) {
                                        gamepadCoarseHeld = false
                                    }
                                    event.accepted = false
                                }
                            }

                            Button {
                                id: resetBitrateButton
                                text: qsTr("Use Default (%1 Mbps)").arg(StreamingPreferences.getDefaultBitrate(StreamingPreferences.width, StreamingPreferences.height, StreamingPreferences.fps, StreamingPreferences.enableYUV444, StreamingPreferences.videoCodecConfig) / 1000.0)
                                visible: StreamingPreferences.bitrateKbps !== StreamingPreferences.getDefaultBitrate(StreamingPreferences.width, StreamingPreferences.height, StreamingPreferences.fps, StreamingPreferences.enableYUV444, StreamingPreferences.videoCodecConfig)
                                onClicked: {
                                    var defaultBitrate = StreamingPreferences.getDefaultBitrate(StreamingPreferences.width, StreamingPreferences.height, StreamingPreferences.fps, StreamingPreferences.enableYUV444, StreamingPreferences.videoCodecConfig)
                                    StreamingPreferences.bitrateKbps = defaultBitrate
                                    StreamingPreferences.autoAdjustBitrate = true
                                    slider.value = defaultBitrate
                                }
                            }
                        }

                        Row {
                            spacing: 6
                            width: parent.width

                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("FPS limit")
                                font.pointSize: 12
                            }

                            // Hover shows the help, and a click (or a tap) keeps it open until clicked again
                            Image {
                                id: fpsLimitHelp
                                anchors.verticalCenter: parent.verticalCenter
                                source: "qrc:/res/baseline-help_outline-24px.svg"
                                sourceSize {
                                    width: 18
                                    height: 18
                                }
                                opacity: fpsLimitHelpArea.containsMouse || pinned ? 1.0 : 0.6

                                property bool pinned: false

                                function updateTip() {
                                    if (fpsLimitHelpArea.containsMouse || pinned) {
                                        fpsLimitHelpTip.open()
                                    }
                                    else {
                                        fpsLimitHelpTip.close()
                                    }
                                }

                                MouseArea {
                                    id: fpsLimitHelpArea
                                    // Within the icon, so a click on it doesn't count as outside the tip's parent and close it first
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onContainsMouseChanged: parent.updateTip()
                                    onClicked: {
                                        parent.pinned = !parent.pinned
                                        parent.updateTip()
                                    }
                                }

                                ToolTip {
                                    id: fpsLimitHelpTip
                                    width: Math.min(implicitWidth, 450)
                                    // Just above the icon, centered on it; the window's edges push it back in
                                    x: (fpsLimitHelp.width - width) / 2
                                    y: -height - 6
                                    // Closed by a click elsewhere, it isn't kept open any more
                                    onClosed: fpsLimitHelp.pinned = false
                                    text: qsTr("The frame rate the host limits games to. VRR is 3 FPS under the stream's frame rate, which avoids extra latency when games run right at it.") + "\n\n" +
                                          qsTr("Only works on supported hosts, like MoreOrLessSoftware Sunshine with its RTSS Frame Limit plugin turned on. Other hosts ignore it.")
                                }
                            }
                        }

                        Row {
                            width: parent.width
                            spacing: 10

                            AutoResizingComboBox {
                                id: fpsLimitComboBox
                                maximumWidth: parent.width / 2
                                textRole: "text"
                                model: ListModel {
                                    id: fpsLimitListModel
                                    ListElement {
                                        text: qsTr("Match stream")
                                        val: StreamingPreferences.FLM_MATCH_STREAM
                                    }
                                    ListElement {
                                        text: qsTr("VRR")
                                        val: StreamingPreferences.FLM_VRR
                                    }
                                    ListElement {
                                        text: qsTr("Custom")
                                        val: StreamingPreferences.FLM_CUSTOM
                                    }
                                }

                                function syncFromPreferences() {
                                    currentIndex = 0
                                    for (var i = 0; i < fpsLimitListModel.count; i++) {
                                        if (fpsLimitListModel.get(i).val === StreamingPreferences.fpsLimitMode) {
                                            currentIndex = i
                                            break
                                        }
                                    }
                                }

                                Component.onCompleted: {
                                    syncFromPreferences()
                                    recalculateWidth()
                                    languageChanged.connect(recalculateWidth)
                                }

                                // ::onActivated must be used, as it only listens for when the index is changed by a human
                                onActivated: {
                                    var mode = fpsLimitListModel.get(currentIndex).val
                                    // Starts at the stream's frame rate, until one is entered
                                    if (mode === StreamingPreferences.FLM_CUSTOM && StreamingPreferences.customFpsLimitX1000 <= 0) {
                                        StreamingPreferences.customFpsLimitX1000 = StreamingPreferences.fps * 1000
                                    }
                                    StreamingPreferences.fpsLimitMode = mode
                                }
                            }

                            // What is asked for. A custom limit is a link that opens fpsLimitDialog.
                            Label {
                                id: fpsLimitValue
                                anchors.verticalCenter: parent.verticalCenter

                                readonly property bool custom: StreamingPreferences.fpsLimitMode === StreamingPreferences.FLM_CUSTOM
                                readonly property string rate: {
                                    // Read here, so the text follows them
                                    var fps = StreamingPreferences.fps
                                    var customLimit = StreamingPreferences.customFpsLimitX1000

                                    if (StreamingPreferences.fpsLimitMode === StreamingPreferences.FLM_MATCH_STREAM) {
                                        // The host limits games to the exact rate it's asked for
                                        return "" + (exactFrameRateCheck.active ? Number(exactFrameRateCheck.exactRate.toFixed(2)) : fps)
                                    }
                                    return StreamingPreferences.formatFpsX1000(StreamingPreferences.requestedFpsLimitX1000())
                                }

                                text: custom ? "<a href=\"#\">" + qsTr("%1 FPS").arg(rate) + "</a>" : qsTr("%1 FPS").arg(rate)
                                textFormat: Text.StyledText
                                font.pointSize: 12

                                onLinkActivated: fpsLimitDialog.open()

                                // Focusable, so keyboard and gamepad navigation can reach the link.
                                // The gamepad's A button sends Space in UI nav mode.
                                activeFocusOnTab: custom
                                Keys.enabled: custom
                                Keys.onSpacePressed: fpsLimitDialog.openFromKeys()
                                Keys.onReturnPressed: fpsLimitDialog.openFromKeys()
                                Keys.onEnterPressed: fpsLimitDialog.openFromKeys()

                                // Highlights the text while the label has the focus
                                Rectangle {
                                    z: -1
                                    x: -4
                                    y: -2
                                    width: parent.contentWidth + 8
                                    height: parent.contentHeight + 4
                                    radius: 3
                                    color: Material.accent
                                    opacity: 0.25
                                    visible: parent.activeFocus
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    acceptedButtons: Qt.NoButton
                                    cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor
                                }
                            }
                        }

                        NavigableDialog {
                            id: fpsLimitDialog
                            standardButtons: Dialog.Ok | Dialog.Cancel
                            title: qsTr("FPS limit")

                            // Set when the keyboard or gamepad opened the dialog, to give the
                            // focus back to the link when it closes
                            property bool restoreFocus: false

                            function openFromKeys() {
                                restoreFocus = true
                                open()
                            }

                            onClosed: {
                                if (restoreFocus) {
                                    restoreFocus = false
                                    // After NavigableDialog has given the focus to the stackView
                                    Qt.callLater(function() { fpsLimitValue.forceActiveFocus(Qt.TabFocus) })
                                }
                            }

                            // In thousandths, or 0 if what was entered isn't a valid limit
                            function enteredX1000() {
                                return StreamingPreferences.parseFpsLimitX1000(fpsLimitField.text)
                            }

                            function updateOkButton() {
                                // standardButton() was added in Qt 5.10, so we must check for it first
                                if (fpsLimitDialog.standardButton) {
                                    fpsLimitDialog.standardButton(Dialog.Ok).enabled = enteredX1000() > 0
                                }
                            }

                            function acceptIfValid() {
                                if (enteredX1000() > 0) {
                                    accept()
                                }
                            }

                            onOpened: {
                                fpsLimitField.text = StreamingPreferences.formatFpsX1000(StreamingPreferences.requestedFpsLimitX1000())

                                // Force keyboard focus on the textbox so keyboard navigation works
                                fpsLimitField.forceActiveFocus()
                                fpsLimitField.selectAll()
                                updateOkButton()
                            }

                            onAccepted: {
                                var limit = enteredX1000()
                                if (limit > 0) {
                                    StreamingPreferences.customFpsLimitX1000 = limit
                                }
                            }

                            ColumnLayout {
                                Label {
                                    text: qsTr("Enter an FPS limit, such as 78 or 78.5:")
                                    font.bold: true
                                }

                                TextField {
                                    id: fpsLimitField
                                    Layout.minimumWidth: 200
                                    Layout.maximumWidth: 200
                                    focus: true
                                    inputMethodHints: Qt.ImhFormattedNumbersOnly

                                    onTextChanged: fpsLimitDialog.updateOkButton()

                                    Keys.onReturnPressed: fpsLimitDialog.acceptIfValid()
                                    Keys.onEnterPressed: fpsLimitDialog.acceptIfValid()
                                }
                            }
                        }

                        // The PyroWave late frames setting goes beside the codec, or below it where
                        // the two don't fit side by side
                        Flow {
                            id: codecFlow
                            spacing: 5
                            width: parent.width

                            Column {
                                spacing: 5

                                Label {
                                    text: qsTr("Video codec")
                                    font.pointSize: 12
                                }

                                AutoResizingComboBox {
                                    // ignore setting the index at first, and actually set it when the component is loaded
                                    Component.onCompleted: {
                                        // PyroWave is only implemented for Windows (D3D11 + Vulkan interop)
                                        // and Linux (the Vulkan renderer)
                                        if (Qt.platform.os !== "windows" && Qt.platform.os !== "linux") {
                                            for (var j = codecListModel.count - 1; j >= 0; j--) {
                                                if (codecListModel.get(j).val === StreamingPreferences.VCC_FORCE_PYROWAVE) {
                                                    codecListModel.remove(j)
                                                }
                                            }
                                        }

                                        var saved_vcc = StreamingPreferences.videoCodecConfig

                                        // Default to Automatic (relevant if HDR is enabled,
                                        // where we will match none of the codecs in the list)
                                        currentIndex = 0

                                        for(var i = 0; i < codecListModel.count; i++) {
                                            var el_vcc = codecListModel.get(i).val;
                                            if (saved_vcc === el_vcc) {
                                                currentIndex = i
                                                break
                                            }
                                        }

                                        activated(currentIndex)
                                    }

                                    function syncFromPreferences() {
                                        // Default to Automatic if the saved codec isn't in the list
                                        var index = 0
                                        for (var i = 0; i < codecListModel.count; i++) {
                                            if (codecListModel.get(i).val === StreamingPreferences.videoCodecConfig) {
                                                index = i
                                                break
                                            }
                                        }
                                        currentIndex = index
                                    }

                                    id: codecComboBox
                                    // The column is only as wide as its widest child, so cap at the row's width
                                    maximumWidth: codecFlow.width
                                    textRole: "text"
                                    model: ListModel {
                                        id: codecListModel
                                        ListElement {
                                            text: qsTr("Automatic (Recommended)")
                                            val: StreamingPreferences.VCC_AUTO
                                        }
                                        ListElement {
                                            text: qsTr("H.264")
                                            val: StreamingPreferences.VCC_FORCE_H264
                                        }
                                        ListElement {
                                            text: qsTr("HEVC (H.265)")
                                            val: StreamingPreferences.VCC_FORCE_HEVC
                                        }
                                        ListElement {
                                            text: qsTr("AV1")
                                            val: StreamingPreferences.VCC_FORCE_AV1
                                        }
                                        ListElement {
                                            text: qsTr("PyroWave")
                                            val: StreamingPreferences.VCC_FORCE_PYROWAVE
                                        }
                                    }
                                    // ::onActivated must be used, as it only listens for when the index is changed by a human
                                    onActivated : {
                                        if (enabled) {
                                            var selectedVcc = codecListModel.get(currentIndex).val

                                            // PyroWave has its own default bitrate. Only a change counts, as this
                                            // also runs when the page loads.
                                            if (StreamingPreferences.videoCodecConfig !== selectedVcc) {
                                                StreamingPreferences.videoCodecConfig = selectedVcc

                                                if (StreamingPreferences.autoAdjustBitrate) {
                                                    StreamingPreferences.bitrateKbps = StreamingPreferences.getDefaultBitrate(StreamingPreferences.width,
                                                                                                                              StreamingPreferences.height,
                                                                                                                              StreamingPreferences.fps,
                                                                                                                              StreamingPreferences.enableYUV444,
                                                                                                                              StreamingPreferences.videoCodecConfig);
                                                    slider.value = StreamingPreferences.bitrateKbps
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            // How PyroWave shows frames that aren't all here when they're due
                            Column {
                                spacing: 5
                                // Only where the window is too narrow for the two side by side
                                topPadding: y > 0 ? settingsPage.stackedGap : 0
                                visible: StreamingPreferences.videoCodecConfig === StreamingPreferences.VCC_FORCE_PYROWAVE

                                Label {
                                    text: qsTr("Late frames")
                                    font.pointSize: 12
                                }

                                AutoResizingComboBox {
                                    id: pyrowaveLateFramesComboBox
                                    // The column is only as wide as its widest child, so cap at the row's width
                                    maximumWidth: codecFlow.width
                                    textRole: "text"
                                    model: ListModel {
                                        id: pyrowaveLateFramesListModel
                                        ListElement {
                                            text: qsTr("Off (no blur)")
                                            val: StreamingPreferences.PLF_OFF
                                        }
                                        ListElement {
                                            text: qsTr("Balanced (Recommended)")
                                            val: StreamingPreferences.PLF_BALANCED
                                        }
                                        ListElement {
                                            text: qsTr("Smoother (more blur)")
                                            val: StreamingPreferences.PLF_SMOOTHER
                                        }
                                    }

                                    Component.onCompleted: {
                                        currentIndex = 1
                                        for (var i = 0; i < pyrowaveLateFramesListModel.count; i++) {
                                            if (pyrowaveLateFramesListModel.get(i).val === StreamingPreferences.pyrowaveLateFrames) {
                                                currentIndex = i
                                                break
                                            }
                                        }
                                        recalculateWidth()
                                    }

                                    // ::onActivated must be used, as it only listens for when the index is changed by a human
                                    onActivated: {
                                        StreamingPreferences.pyrowaveLateFrames = pyrowaveLateFramesListModel.get(currentIndex).val
                                    }

                                    ToolTip.delay: 1000
                                    ToolTip.timeout: 10000
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("How PyroWave shows frames that aren't all here when they're due.") + "\n\n" +
                                                  qsTr("Off never shows a frame before it has all arrived, so nothing blurs, but a late frame is shown late. A frame that lost packets is shown only if nearly all of it arrived.") + "\n\n" +
                                                  qsTr("Balanced shows a frame still arriving at its deadline (with frame pacing) from what has arrived, missing its finest detail, if at least half of it is here.") + "\n\n" +
                                                  qsTr("Smoother does that with less of the frame here, and shows frames that lost more of their packets, so more frames blur but fewer are held on screen.")
                                }
                            }
                        }

                        Label {
                            width: parent.width
                            id: windowModeTitle
                            text: qsTr("Display mode")
                            topPadding: settingsPage.stackedGap
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                            visible: SystemProperties.hasDesktopEnvironment
                        }

                        AutoResizingComboBox {
                            function createModel() {
                                var model = Qt.createQmlObject('import QtQuick 2.0; ListModel {}', parent, '')

                                model.append({
                                                 text: qsTr("Fullscreen"),
                                                 val: StreamingPreferences.WM_FULLSCREEN
                                             })

                                model.append({
                                                 text: qsTr("Borderless windowed"),
                                                 val: StreamingPreferences.WM_FULLSCREEN_DESKTOP
                                             })

                                model.append({
                                                 text: qsTr("Windowed"),
                                                 val: StreamingPreferences.WM_WINDOWED
                                             })


                                // Set the recommended option based on the OS
                                for (var i = 0; i < model.count; i++) {
                                    var thisWm = model.get(i).val;
                                    if (thisWm === StreamingPreferences.recommendedFullScreenMode) {
                                        model.get(i).text += " " + qsTr("(Recommended)")
                                        model.move(i, 0, 1)
                                        break
                                    }
                                }

                                return model
                            }


                            // This is used on initialization and upon retranslation
                            function reinitialize() {
                                if (!SystemProperties.hasDesktopEnvironment) {
                                    // Do nothing if the control won't even be visible
                                    return
                                }

                                model = createModel()
                                currentIndex = 0

                                // Set the current value based on the saved preferences
                                var savedWm = StreamingPreferences.windowMode
                                for (var i = 0; i < model.count; i++) {
                                     var thisWm = model.get(i).val;
                                     if (savedWm === thisWm) {
                                         currentIndex = i
                                         break
                                     }
                                }

                                activated(currentIndex)
                            }

                            Component.onCompleted: {
                                reinitialize()
                                languageChanged.connect(reinitialize)
                            }

                            id: windowModeComboBox
                            visible: SystemProperties.hasDesktopEnvironment
                            enabled: !SystemProperties.rendererAlwaysFullScreen
                            hoverEnabled: true
                            textRole: "text"
                            onActivated: {
                                StreamingPreferences.windowMode = model.get(currentIndex).val
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Fullscreen generally provides the best performance, but borderless windowed may work better with features like macOS Spaces, Alt+Tab, screenshot tools, on-screen overlays, etc.")
                        }

                        Row {
                            spacing: 5
                            width: parent.width

                            CheckBox {
                                id: vsyncCheck
                                hoverEnabled: true
                                text: qsTr("V-Sync")
                                font.pointSize:  12
                                checked: StreamingPreferences.enableVsync
                                onCheckedChanged: {
                                    StreamingPreferences.enableVsync = checked
                                }

                                ToolTip.delay: 1000
                                ToolTip.timeout: 5000
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Disabling V-Sync allows sub-frame rendering latency, but it can display visible tearing")
                            }

                            CheckBox {
                                id: framePacingCheck
                                hoverEnabled: true
                                text: qsTr("Frame pacing")
                                font.pointSize:  12
                                enabled: StreamingPreferences.enableVsync
                                checked: StreamingPreferences.enableVsync && StreamingPreferences.framePacing
                                onCheckedChanged: {
                                    StreamingPreferences.framePacing = checked
                                }
                                ToolTip.delay: 1000
                                ToolTip.timeout: 5000
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Frame pacing reduces micro-stutter by delaying frames that come in too early")
                            }
                        }

                        Row {
                            spacing: 5
                            width: parent.width

                            CheckBox {
                                id: enableHdr
                                hoverEnabled: true
                                text: qsTr("Enable HDR / 10-bit SDR")
                                font.pointSize: 12

                                enabled: SystemProperties.supportsHdr
                                checked: enabled && StreamingPreferences.enableHdr
                                onCheckedChanged: {
                                    StreamingPreferences.enableHdr = checked
                                }

                                // Updating StreamingPreferences.videoCodecConfig is handled above

                                ToolTip.delay: 1000
                                ToolTip.timeout: 10000
                                ToolTip.visible: hovered
                                ToolTip.text: enabled ?
                                                  qsTr("The stream will use 10-bit color. It will be HDR when HDR is enabled on your host PC (some games may require an HDR monitor on the host), and 10-bit SDR otherwise, which reduces banding.")
                                                :
                                                  qsTr("HDR streaming is not supported on this PC.")
                            }

                            CheckBox {
                                id: enableYUV444
                                hoverEnabled: true
                                text: qsTr("Enable YUV 4:4:4")
                                font.pointSize: 12

                                checked: StreamingPreferences.enableYUV444
                                onCheckedChanged: {
                                    // This is called on init, so only reset to default bitrate when checked state changes.
                                    if (StreamingPreferences.enableYUV444 != checked) {
                                        StreamingPreferences.enableYUV444 = checked
                                        if (StreamingPreferences.autoAdjustBitrate) {
                                            StreamingPreferences.bitrateKbps = StreamingPreferences.getDefaultBitrate(StreamingPreferences.width,
                                                                                                                      StreamingPreferences.height,
                                                                                                                      StreamingPreferences.fps,
                                                                                                                      StreamingPreferences.enableYUV444,
                                                                                                                      StreamingPreferences.videoCodecConfig);
                                            slider.value = StreamingPreferences.bitrateKbps
                                        }
                                    }
                                }

                                ToolTip.delay: 1000
                                ToolTip.timeout: 5000
                                ToolTip.visible: hovered
                                ToolTip.text: enabled ?
                                                  qsTr("Good for streaming desktop and text-heavy games, but not recommended for fast-paced games.")
                                                :
                                                  qsTr("YUV 4:4:4 is not supported on this PC.")
                            }
                        }
                    }
                }
            }

            Column {
                id: videoColumn2
                padding: 10
                rightPadding: 20
                x: parent.width / 2
                width: parent.width / 2
                spacing: 15

                SettingsGroupBox {

                    id: framePacingGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    // Says when Frame pacing is off in Video Settings, where these settings don't apply
                    title: "<font color=\"skyblue\">" + (framePacingCheck.checked ? qsTr("Frame Pacing") : qsTr("Frame Pacing (not enabled)")) + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        Label {
                            width: parent.width
                            enabled: framePacingCheck.checked
                            text: qsTr("Tearing")
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                        }

                        AutoResizingComboBox {
                            function createModel() {
                                var model = Qt.createQmlObject('import QtQuick 2.0; ListModel {}', parent, '')

                                model.append({ text: qsTr("Never (Recommended)"), val: 0 })
                                model.append({ text: qsTr("Below 80% of the refresh rate"), val: 80 })
                                model.append({ text: qsTr("Below 90% of the refresh rate"), val: 90 })
                                model.append({ text: qsTr("Below 96% of the refresh rate"), val: 96 })
                                model.append({ text: qsTr("Below the refresh rate"), val: 100 })

                                // Keep a value chosen elsewhere, such as by the environment variable
                                var saved = StreamingPreferences.pacingTearPercent
                                for (var i = 0; i < model.count; i++) {
                                    if (saved === model.get(i).val) {
                                        return model
                                    }
                                }

                                model.append({ text: qsTr("Below %1% of the refresh rate").arg(saved), val: saved })
                                return model
                            }

                            function reinitialize() {
                                model = createModel()
                                currentIndex = 0

                                var saved = StreamingPreferences.pacingTearPercent
                                for (var i = 0; i < model.count; i++) {
                                    if (saved === model.get(i).val) {
                                        currentIndex = i
                                        break
                                    }
                                }

                                activated(currentIndex)
                            }

                            Component.onCompleted: {
                                reinitialize()
                                languageChanged.connect(reinitialize)
                            }

                            id: pacingTearComboBox
                            enabled: framePacingCheck.checked
                            hoverEnabled: true
                            textRole: "text"
                            onActivated: {
                                StreamingPreferences.pacingTearPercent = model.get(currentIndex).val
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Tearing gives the lowest latency and is rarely visible on a variable refresh rate display. Frames are presented tear-free once the stream reaches this share of your display's refresh rate. Default: Never.")
                        }

                        // Cadence smoothing goes beside the jitter tolerance, or below it where
                        // the two don't fit side by side
                        Flow {
                            id: pacingFlow
                            topPadding: settingsPage.stackedGap
                            spacing: 5
                            width: parent.width

                            Column {
                                spacing: 5

                                Label {
                                    enabled: framePacingCheck.checked
                                    text: qsTr("Network jitter tolerance")
                                    font.pointSize: 12
                                }

                                AutoResizingComboBox {
                                    function createModel() {
                                        var model = Qt.createQmlObject('import QtQuick 2.0; ListModel {}', parent, '')

                                        model.append({ text: qsTr("Lowest latency"), val: 90 })
                                        model.append({ text: qsTr("Balanced (Recommended)"), val: 97 })
                                        model.append({ text: qsTr("Smoothest"), val: 99 })

                                        return model
                                    }

                                    function reinitialize() {
                                        model = createModel()
                                        currentIndex = 0

                                        var saved = StreamingPreferences.pacingArrivalPercentile
                                        for (var i = 0; i < model.count; i++) {
                                            if (saved === model.get(i).val) {
                                                currentIndex = i
                                                break
                                            }
                                        }

                                        activated(currentIndex)
                                    }

                                    Component.onCompleted: {
                                        reinitialize()
                                        languageChanged.connect(reinitialize)
                                    }

                                    id: pacingJitterComboBox
                                    // The column is only as wide as its widest child, so cap at the row's width
                                    maximumWidth: pacingFlow.width
                                    enabled: framePacingCheck.checked
                                    hoverEnabled: true
                                    textRole: "text"
                                    onActivated: {
                                        StreamingPreferences.pacingArrivalPercentile = model.get(currentIndex).val
                                    }

                                    ToolTip.delay: 1000
                                    ToolTip.timeout: 5000
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("How long frames wait for late arrivals from the network. Lowest latency shows frames sooner but more of them arrive after their turn; smoothest waits longer so fewer do. Default: Balanced.")
                                }
                            }

                            Column {
                                spacing: 5
                                // Only where the window is too narrow for the two side by side
                                topPadding: y > settingsPage.stackedGap ? settingsPage.stackedGap : 0

                                Label {
                                    enabled: framePacingCheck.checked
                                    text: qsTr("Cadence smoothing")
                                    font.pointSize: 12
                                }

                                AutoResizingComboBox {
                                    function createModel() {
                                        var model = Qt.createQmlObject('import QtQuick 2.0; ListModel {}', parent, '')

                                        model.append({ text: qsTr("On"), val: 50 })
                                        model.append({ text: qsTr("Off"), val: 100 })

                                        return model
                                    }

                                    function reinitialize() {
                                        model = createModel()

                                        // Any gain below 100% is On, including the old Light and Strong
                                        currentIndex = StreamingPreferences.pacingSmoothingPercent >= 100 ? 1 : 0

                                        activated(currentIndex)
                                    }

                                    Component.onCompleted: {
                                        reinitialize()
                                        languageChanged.connect(reinitialize)
                                    }

                                    id: pacingSmoothingComboBox
                                    // The column is only as wide as its widest child, so cap at the row's width
                                    maximumWidth: pacingFlow.width
                                    enabled: framePacingCheck.checked
                                    hoverEnabled: true
                                    textRole: "text"
                                    onActivated: {
                                        StreamingPreferences.pacingSmoothingPercent = model.get(currentIndex).val
                                    }

                                    ToolTip.delay: 1000
                                    ToolTip.timeout: 5000
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Irons out jitter in the host's frame timing, including hosts that only time their frames to the nearest few milliseconds. Off follows the host's timing exactly. Default: On.")
                                }
                            }
                        }
                    }
                }

                SettingsGroupBox {
                    id: perfStatsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("Performance Stats") + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        // The color goes below the mode where the two don't fit side by side
                        Flow {
                            id: perfStatsFlow
                            spacing: 5
                            width: parent.width

                            Column {
                                spacing: 5

                                Label {
                                    text: qsTr("Stats overlay")
                                    font.pointSize: 12
                                }

                                AutoResizingComboBox {
                                    id: perfOverlayModeComboBox
                                    // The column is only as wide as its widest child, so cap at the row's width
                                    maximumWidth: perfStatsFlow.width
                                    textRole: "text"
                                    model: ListModel {
                                        id: perfOverlayModeListModel
                                        ListElement {
                                            text: qsTr("Off")
                                            val: StreamingPreferences.POM_OFF
                                        }
                                        ListElement {
                                            text: qsTr("Minimal")
                                            val: StreamingPreferences.POM_MINIMAL
                                        }
                                        ListElement {
                                            text: qsTr("Minimal (with total latency)")
                                            val: StreamingPreferences.POM_MINIMAL_LATENCY
                                        }
                                        ListElement {
                                            text: qsTr("Compact")
                                            val: StreamingPreferences.POM_COMPACT
                                        }
                                        ListElement {
                                            text: qsTr("Compact (with total latency)")
                                            val: StreamingPreferences.POM_COMPACT_LATENCY
                                        }
                                        ListElement {
                                            text: qsTr("Basic")
                                            val: StreamingPreferences.POM_BASIC
                                        }
                                        ListElement {
                                            text: qsTr("Detailed")
                                            val: StreamingPreferences.POM_DETAILED
                                        }
                                        ListElement {
                                            text: qsTr("Detailed (offset from top)")
                                            val: StreamingPreferences.POM_DETAILED_OFFSET
                                        }
                                    }

                                    Component.onCompleted: {
                                        currentIndex = 0
                                        for (var i = 0; i < perfOverlayModeListModel.count; i++) {
                                            if (perfOverlayModeListModel.get(i).val === StreamingPreferences.perfOverlayMode) {
                                                currentIndex = i
                                                break
                                            }
                                        }
                                        recalculateWidth()
                                    }

                                    // ::onActivated must be used, as it only listens for when the index is changed by a human
                                    onActivated: {
                                        StreamingPreferences.perfOverlayMode = perfOverlayModeListModel.get(currentIndex).val
                                    }

                                    ToolTip.delay: 1000
                                    ToolTip.timeout: 5000
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Display real-time stream performance information while streaming.") + "\n\n" +
                                                  qsTr("You can toggle it at any time while streaming using Ctrl+Alt+Shift+S or Select+L1+R1+X.") + "\n\n" +
                                                  qsTr("The performance overlay is not supported on Steam Link or Raspberry Pi.")
                                }
                            }

                            Column {
                                spacing: 5
                                // Only where the window is too narrow for the two side by side
                                topPadding: y > 0 ? settingsPage.stackedGap : 0

                                Label {
                                    text: qsTr("Text color")
                                    font.pointSize: 12
                                }

                                AutoResizingComboBox {
                                    id: overlayColorComboBox
                                    // The column is only as wide as its widest child, so cap at the row's width
                                    maximumWidth: perfStatsFlow.width
                                    textRole: "text"
                                    model: ListModel {
                                        id: overlayColorListModel
                                        ListElement {
                                            text: qsTr("Yellow")
                                            val: StreamingPreferences.OC_YELLOW
                                        }
                                        ListElement {
                                            text: qsTr("Red")
                                            val: StreamingPreferences.OC_RED
                                        }
                                        ListElement {
                                            text: qsTr("Blue")
                                            val: StreamingPreferences.OC_BLUE
                                        }
                                        ListElement {
                                            text: qsTr("Green")
                                            val: StreamingPreferences.OC_GREEN
                                        }
                                        ListElement {
                                            text: qsTr("Magenta")
                                            val: StreamingPreferences.OC_MAGENTA
                                        }
                                        ListElement {
                                            text: qsTr("Cyan")
                                            val: StreamingPreferences.OC_CYAN
                                        }
                                    }

                                    Component.onCompleted: {
                                        currentIndex = 0
                                        for (var i = 0; i < overlayColorListModel.count; i++) {
                                            if (overlayColorListModel.get(i).val === StreamingPreferences.overlayColor) {
                                                currentIndex = i
                                                break
                                            }
                                        }
                                        recalculateWidth()
                                    }

                                    // ::onActivated must be used, as it only listens for when the index is changed by a human
                                    onActivated: {
                                        StreamingPreferences.overlayColor = overlayColorListModel.get(currentIndex).val
                                    }

                                    ToolTip.delay: 1000
                                    ToolTip.timeout: 5000
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Color of the performance stats text")
                                }
                            }
                        }
                    }
                }

                SettingsGroupBox {
                    id: advancedSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("Advanced Settings") + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        Row {
                            width: parent.width
                            spacing: 0

                            CheckBox {
                                id: exactFrameRateCheck
                                hoverEnabled: true

                                // The stream goes on the display this window is on. Depends on the FPS,
                                // and on the combo box, which is filled once the displays are known.
                                property int fps: fpsComboBox.currentIndex >= 0 ? StreamingPreferences.fps : 0
                                property real displayRate: SystemProperties.getExactRefreshRate(Screen.virtualX, Screen.virtualY)
                                property real exactRate: SystemProperties.getExactFrameRate(Screen.virtualX, Screen.virtualY, fps)
                                property bool active: checked && exactRate > 0

                                // The rate it asks for, or why it isn't active, after the label in smaller text
                                property string statusNote: {
                                    if (!checked) {
                                        return ""
                                    }
                                    else if (active) {
                                        return qsTr("(active: %1 Hz)").arg(exactRate.toFixed(2))
                                    }
                                    else if (displayRate > 0) {
                                        return qsTr("(not active at %1 FPS on %2 Hz)").arg(fps).arg(displayRate.toFixed(2))
                                    }
                                    return qsTr("(not active)")
                                }

                                text: qsTr("Match the display's exact refresh rate")
                                Accessible.name: qsTr("Match the display's exact refresh rate") + (statusNote ? " " + statusNote : "")
                                font.pointSize: 12
                                checked: StreamingPreferences.autoExactFps
                                onCheckedChanged: {
                                    StreamingPreferences.autoExactFps = checked
                                }

                                ToolTip.delay: 1000
                                ToolTip.timeout: 10000
                                ToolTip.visible: hovered
                                ToolTip.text: {
                                    var text = qsTr("Asks the host for the display's exact refresh rate, such as 119.88 Hz on a \"120 Hz\" display, or a whole fraction of it, allowing for the host's clock. " +
                                                    "Without VRR, a stream at a slightly different rate skips or repeats a frame every few seconds. " +
                                                    "Most accurate on MoreOrLessSoftware Sunshine.")
                                    if (exactRate > 0) {
                                        text += "\n\n" + qsTr("On this display, it asks for %1 FPS.").arg(exactRate.toFixed(4))
                                    }
                                    else if (displayRate > 0) {
                                        text += "\n\n" + qsTr("Not active: the FPS isn't near the display's refresh rate or a whole fraction of it.")
                                    }
                                    else {
                                        text += "\n\n" + qsTr("Not active: this display's refresh rate isn't known.")
                                    }
                                    return text
                                }
                            }

                            // Smaller, beside the checkbox; clicking it toggles the checkbox too
                            Label {
                                anchors.verticalCenter: exactFrameRateCheck.verticalCenter
                                visible: text !== ""
                                text: exactFrameRateCheck.statusNote
                                font.pointSize: 9
                                opacity: 0.8

                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: exactFrameRateCheck.toggle()
                                }
                            }
                        }

                        Label {
                            width: parent.width
                            id: resVDSTitle
                            text: qsTr("Video decoder")
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                        }

                        AutoResizingComboBox {
                            // ignore setting the index at first, and actually set it when the component is loaded
                            Component.onCompleted: {
                                var saved_vds = StreamingPreferences.videoDecoderSelection
                                currentIndex = 0
                                for (var i = 0; i < decoderListModel.count; i++) {
                                    var el_vds = decoderListModel.get(i).val;
                                    if (saved_vds === el_vds) {
                                        currentIndex = i
                                        break
                                    }
                                }
                                activated(currentIndex)
                            }

                            id: decoderComboBox
                            textRole: "text"
                            model: ListModel {
                                id: decoderListModel
                                ListElement {
                                    text: qsTr("Automatic (Recommended)")
                                    val: StreamingPreferences.VDS_AUTO
                                }
                                ListElement {
                                    text: qsTr("Force software decoding")
                                    val: StreamingPreferences.VDS_FORCE_SOFTWARE
                                }
                                ListElement {
                                    text: qsTr("Force hardware decoding")
                                    val: StreamingPreferences.VDS_FORCE_HARDWARE
                                }
                            }
                            // ::onActivated must be used, as it only listens for when the index is changed by a human
                            onActivated: {
                                if (enabled) {
                                    StreamingPreferences.videoDecoderSelection = decoderListModel.get(currentIndex).val
                                }
                            }
                        }

                        Label {
                            width: parent.width
                            id: rendererTitle
                            text: qsTr("Renderer")
                            topPadding: settingsPage.stackedGap
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                            visible: SystemProperties.isDarwin
                        }

                        AutoResizingComboBox {
                            // ignore setting the index at first, and actually set it when the component is loaded
                            Component.onCompleted: {
                                var saved_rs = StreamingPreferences.rendererSelection

                                // Default to Automatic
                                currentIndex = 0

                                for(var i = 0; i < rendererListModel.count; i++) {
                                    var el_rs = rendererListModel.get(i).val;
                                    if (saved_rs === el_rs) {
                                        currentIndex = i
                                        break
                                    }
                                }

                                activated(currentIndex)
                            }

                            id: rendererComboBox
                            visible: SystemProperties.isDarwin
                            textRole: "text"
                            model: ListModel {
                                id: rendererListModel
                                ListElement {
                                    text: qsTr("Automatic (Recommended)")
                                    val: StreamingPreferences.RS_AUTO
                                }
                                ListElement {
                                    text: "Vulkan"
                                    val: StreamingPreferences.RS_VULKAN
                                }
                                ListElement {
                                    text: "Metal"
                                    val: StreamingPreferences.RS_METAL
                                }
                                ListElement {
                                    text: "AVSampleBufferDisplayLayer"
                                    val: StreamingPreferences.RS_AVSBDL
                                }
                            }
                            // ::onActivated must be used, as it only listens for when the index is changed by a human
                            onActivated : {
                                StreamingPreferences.rendererSelection = rendererListModel.get(currentIndex).val
                            }
                        }

                        Row {
                            spacing: 6
                            width: parent.width
                            topPadding: settingsPage.stackedGap

                            Label {
                                id: fecTitle
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.verticalCenterOffset: settingsPage.stackedGap / 2
                                // A custom percentage is a link that opens fecDialog, to enter one
                                // the slider can't reach
                                text: StreamingPreferences.fecPercentage > 0 ?
                                          qsTr("Error correction: %1").arg("<a href=\"#\">" + qsTr("%1%").arg(StreamingPreferences.fecPercentage) + "</a>") :
                                          qsTr("Error correction")
                                textFormat: Text.StyledText
                                font.pointSize: 12

                                onLinkActivated: fecDialog.open()

                                // Focusable while it holds the link, so keyboard and gamepad navigation
                                // can reach it. The gamepad's A button sends Space in UI nav mode.
                                activeFocusOnTab: StreamingPreferences.fecPercentage > 0
                                Keys.onSpacePressed: fecDialog.openFromKeys()
                                Keys.onReturnPressed: fecDialog.openFromKeys()
                                Keys.onEnterPressed: fecDialog.openFromKeys()

                                // Highlights the text while the label has the focus
                                Rectangle {
                                    z: -1
                                    x: -4
                                    y: -2
                                    width: parent.contentWidth + 8
                                    height: parent.contentHeight + 4
                                    radius: 3
                                    color: Material.accent
                                    opacity: 0.25
                                    visible: parent.activeFocus
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    acceptedButtons: Qt.NoButton
                                    cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor
                                }
                            }

                            // Hover shows the help, and a click (or a tap) keeps it open until clicked again
                            Image {
                                id: fecHelp
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.verticalCenterOffset: settingsPage.stackedGap / 2
                                source: "qrc:/res/baseline-help_outline-24px.svg"
                                sourceSize {
                                    width: 18
                                    height: 18
                                }
                                opacity: fecHelpArea.containsMouse || pinned ? 1.0 : 0.6

                                property bool pinned: false

                                function updateTip() {
                                    if (fecHelpArea.containsMouse || pinned) {
                                        fecHelpTip.open()
                                    }
                                    else {
                                        fecHelpTip.close()
                                    }
                                }

                                MouseArea {
                                    id: fecHelpArea
                                    // Within the icon, so a click on it doesn't count as outside the tip's parent and close it first
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onContainsMouseChanged: parent.updateTip()
                                    onClicked: {
                                        parent.pinned = !parent.pinned
                                        parent.updateTip()
                                    }
                                }

                                ToolTip {
                                    id: fecHelpTip
                                    width: Math.min(implicitWidth, 450)
                                    // Just above the icon, centered on it; the window's edges push it back in
                                    x: (fecHelp.width - width) / 2
                                    y: -height - 6
                                    // Closed by a click elsewhere, it isn't kept open any more
                                    onClosed: fecHelp.pinned = false
                                    text: qsTr("Extra packets sent with each video frame to rebuild lost ones. Raise it on lossy connections. Lower it on clean wired ones to save bandwidth and host CPU time. Requires compatible host.")
                                }
                            }
                        }

                        NavigableDialog {
                            id: fecDialog
                            standardButtons: Dialog.Ok | Dialog.Cancel
                            title: qsTr("Error correction")

                            // Set when the keyboard or gamepad opened the dialog, to give the
                            // focus back to the link when it closes
                            property bool restoreFocus: false

                            function openFromKeys() {
                                restoreFocus = true
                                open()
                            }

                            onClosed: {
                                if (restoreFocus) {
                                    restoreFocus = false
                                    // After NavigableDialog has given the focus to the stackView
                                    Qt.callLater(function() { fecTitle.forceActiveFocus(Qt.TabFocus) })
                                }
                            }

                            // The percentage, or 0 if what was entered isn't one Sunshine takes
                            // (up to 255; Off is chosen in the box next to the slider)
                            function enteredPercent() {
                                var text = fecField.text.trim()
                                var pct = Number(text)
                                if (text === "" || !isFinite(pct)) {
                                    return 0
                                }

                                pct = Math.round(pct)
                                return pct >= 1 && pct <= 255 ? pct : 0
                            }

                            function updateOkButton() {
                                // standardButton() was added in Qt 5.10, so we must check for it first
                                if (fecDialog.standardButton) {
                                    fecDialog.standardButton(Dialog.Ok).enabled = enteredPercent() > 0
                                }
                            }

                            onOpened: {
                                fecField.text = StreamingPreferences.fecPercentage

                                // Force keyboard focus on the textbox so keyboard navigation works
                                fecField.forceActiveFocus()
                                fecField.selectAll()
                                updateOkButton()
                            }

                            onAccepted: {
                                var pct = enteredPercent()
                                if (pct <= 0) {
                                    return
                                }

                                StreamingPreferences.fecPercentage = pct
                                fecRow.lastCustomFec = pct

                                // The slider shows its end if the percentage is past it
                                fecSlider.value = pct
                            }

                            ColumnLayout {
                                Label {
                                    text: qsTr("Enter a percentage (1-255):")
                                    font.bold: true
                                }

                                TextField {
                                    id: fecField
                                    Layout.minimumWidth: 200
                                    Layout.maximumWidth: 200
                                    focus: true
                                    inputMethodHints: Qt.ImhDigitsOnly

                                    onTextChanged: fecDialog.updateOkButton()

                                    Keys.onReturnPressed: {
                                        if (fecDialog.enteredPercent() > 0) {
                                            fecDialog.accept()
                                        }
                                    }

                                    Keys.onEnterPressed: {
                                        if (fecDialog.enteredPercent() > 0) {
                                            fecDialog.accept()
                                        }
                                    }
                                }
                            }
                        }

                        Row {
                            id: fecRow
                            spacing: 5
                            width: parent.width

                            // Restored when switching back to Custom from Host setting or Off
                            property int lastCustomFec: 10

                            AutoResizingComboBox {
                                id: fecComboBox
                                textRole: "text"
                                model: ListModel {
                                    ListElement { text: qsTr("Host setting") }
                                    ListElement { text: qsTr("Off") }
                                    ListElement { text: qsTr("Custom") }
                                }

                                currentIndex: StreamingPreferences.fecPercentage < 0 ? 0 :
                                              StreamingPreferences.fecPercentage === 0 ? 1 : 2

                                Component.onCompleted: recalculateWidth()

                                // ::onActivated must be used, as it only listens for when the index is changed by a human
                                onActivated: {
                                    recalculateWidth()
                                    if (currentIndex === 0) {
                                        StreamingPreferences.fecPercentage = -1
                                    }
                                    else if (currentIndex === 1) {
                                        StreamingPreferences.fecPercentage = 0
                                    }
                                    else {
                                        StreamingPreferences.fecPercentage = parent.lastCustomFec
                                    }
                                }

                                ToolTip.delay: 1000
                                ToolTip.timeout: 5000
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Host setting leaves it to the host. Off sends no extra packets, so any lost packet damages its frame. Custom sends the chosen percentage.")
                            }

                            Slider {
                                id: fecSlider
                                visible: fecComboBox.currentIndex === 2
                                anchors.verticalCenter: fecComboBox.verticalCenter

                                // A percentage entered in fecDialog can be past the end, which the
                                // slider shows at its end
                                value: Math.max(1, Math.min(50, StreamingPreferences.fecPercentage))

                                stepSize: 1
                                from: 1
                                to: 50

                                snapMode: "SnapOnRelease"
                                width: Math.min(250, Math.max(0, parent.width - fecComboBox.width - parent.spacing))

                                onMoved: {
                                    var pct = Math.round(value)
                                    parent.lastCustomFec = pct
                                    StreamingPreferences.fecPercentage = pct
                                }

                                ToolTip.delay: 1000
                                ToolTip.timeout: 5000
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("More recovers from more packet loss but uses more bandwidth and host CPU time.")
                            }
                        }

                        Row {
                            spacing: 6
                            width: parent.width
                            topPadding: settingsPage.stackedGap

                            Label {
                                id: sendRateTitle
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.verticalCenterOffset: settingsPage.stackedGap / 2
                                // A custom rate is a link that opens sendRateDialog, to enter a rate
                                // the slider can't reach
                                text: StreamingPreferences.videoSendRateMbps > 0 ?
                                          qsTr("Video send rate: %1").arg("<a href=\"#\">" + qsTr("%1 Mbps").arg(StreamingPreferences.videoSendRateMbps) + "</a>") :
                                          qsTr("Video send rate")
                                textFormat: Text.StyledText
                                font.pointSize: 12

                                onLinkActivated: sendRateDialog.open()

                                // Focusable while it holds the link, so keyboard and gamepad navigation
                                // can reach it. The gamepad's A button sends Space in UI nav mode.
                                activeFocusOnTab: StreamingPreferences.videoSendRateMbps > 0
                                Keys.onSpacePressed: sendRateDialog.openFromKeys()
                                Keys.onReturnPressed: sendRateDialog.openFromKeys()
                                Keys.onEnterPressed: sendRateDialog.openFromKeys()

                                // Highlights the text while the label has the focus
                                Rectangle {
                                    z: -1
                                    x: -4
                                    y: -2
                                    width: parent.contentWidth + 8
                                    height: parent.contentHeight + 4
                                    radius: 3
                                    color: Material.accent
                                    opacity: 0.25
                                    visible: parent.activeFocus
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    acceptedButtons: Qt.NoButton
                                    cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor
                                }
                            }

                            // Hover shows the help, and a click (or a tap) keeps it open until clicked again
                            Image {
                                id: sendRateHelp
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.verticalCenterOffset: settingsPage.stackedGap / 2
                                source: "qrc:/res/baseline-help_outline-24px.svg"
                                sourceSize {
                                    width: 18
                                    height: 18
                                }
                                opacity: sendRateHelpArea.containsMouse || pinned ? 1.0 : 0.6

                                property bool pinned: false

                                function updateTip() {
                                    if (sendRateHelpArea.containsMouse || pinned) {
                                        sendRateHelpTip.open()
                                    }
                                    else {
                                        sendRateHelpTip.close()
                                    }
                                }

                                MouseArea {
                                    id: sendRateHelpArea
                                    // Within the icon, so a click on it doesn't count as outside the tip's parent and close it first
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onContainsMouseChanged: parent.updateTip()
                                    onClicked: {
                                        parent.pinned = !parent.pinned
                                        parent.updateTip()
                                    }
                                }

                                ToolTip {
                                    id: sendRateHelpTip
                                    width: Math.min(implicitWidth, 450)
                                    // Just above the icon, centered on it; the window's edges push it back in
                                    x: (sendRateHelp.width - width) / 2
                                    y: -height - 6
                                    // Closed by a click elsewhere, it isn't kept open any more
                                    onClosed: sendRateHelp.pinned = false
                                    text: qsTr("How fast the host sends each video frame's packets. A faster rate gets frames here sooner, but sending faster than the slowest link on the way (such as a 1 Gbps adapter or Wi-Fi) overfills it, delaying the end of each frame or dropping it. Set it a little under that link's speed. Requires compatible host.")
                                }
                            }
                        }

                        NavigableDialog {
                            id: sendRateDialog
                            standardButtons: Dialog.Ok | Dialog.Cancel
                            title: qsTr("Video send rate")

                            // Set when the keyboard or gamepad opened the dialog, to give the
                            // focus back to the link when it closes
                            property bool restoreFocus: false

                            function openFromKeys() {
                                restoreFocus = true
                                open()
                            }

                            onClosed: {
                                if (restoreFocus) {
                                    restoreFocus = false
                                    // After NavigableDialog has given the focus to the stackView
                                    Qt.callLater(function() { sendRateTitle.forceActiveFocus(Qt.TabFocus) })
                                }
                            }

                            // In Mbps, or 0 if what was entered isn't a rate Sunshine takes (100-100000)
                            function enteredMbps() {
                                var text = sendRateField.text.trim()
                                var mbps = Number(text)
                                if (text === "" || !isFinite(mbps)) {
                                    return 0
                                }

                                mbps = Math.round(mbps)
                                return mbps >= 100 && mbps <= 100000 ? mbps : 0
                            }

                            function updateOkButton() {
                                // standardButton() was added in Qt 5.10, so we must check for it first
                                if (sendRateDialog.standardButton) {
                                    sendRateDialog.standardButton(Dialog.Ok).enabled = enteredMbps() > 0
                                }
                            }

                            onOpened: {
                                sendRateField.text = StreamingPreferences.videoSendRateMbps

                                // Force keyboard focus on the textbox so keyboard navigation works
                                sendRateField.forceActiveFocus()
                                sendRateField.selectAll()
                                updateOkButton()
                            }

                            onAccepted: {
                                var mbps = enteredMbps()
                                if (mbps <= 0) {
                                    return
                                }

                                StreamingPreferences.videoSendRateMbps = mbps
                                sendRateRow.lastCustomSendRate = mbps

                                // The slider shows its end if the rate is past it
                                sendRateSlider.value = mbps
                            }

                            ColumnLayout {
                                Label {
                                    text: qsTr("Enter a send rate in Mbps (100-100000):")
                                    font.bold: true
                                }

                                TextField {
                                    id: sendRateField
                                    Layout.minimumWidth: 200
                                    Layout.maximumWidth: 200
                                    focus: true
                                    inputMethodHints: Qt.ImhDigitsOnly

                                    onTextChanged: sendRateDialog.updateOkButton()

                                    Keys.onReturnPressed: {
                                        if (sendRateDialog.enteredMbps() > 0) {
                                            sendRateDialog.accept()
                                        }
                                    }

                                    Keys.onEnterPressed: {
                                        if (sendRateDialog.enteredMbps() > 0) {
                                            sendRateDialog.accept()
                                        }
                                    }
                                }
                            }
                        }

                        Row {
                            id: sendRateRow
                            spacing: 5
                            width: parent.width

                            // Restored when switching back to Custom from Host setting
                            property int lastCustomSendRate: 900

                            AutoResizingComboBox {
                                id: sendRateComboBox
                                textRole: "text"
                                model: ListModel {
                                    ListElement { text: qsTr("Host setting") }
                                    ListElement { text: qsTr("Custom") }
                                }

                                currentIndex: StreamingPreferences.videoSendRateMbps > 0 ? 1 : 0

                                Component.onCompleted: recalculateWidth()

                                // ::onActivated must be used, as it only listens for when the index is changed by a human
                                onActivated: {
                                    recalculateWidth()
                                    if (currentIndex === 0) {
                                        StreamingPreferences.videoSendRateMbps = 0
                                    }
                                    else {
                                        StreamingPreferences.videoSendRateMbps = parent.lastCustomSendRate
                                    }
                                }

                                ToolTip.delay: 1000
                                ToolTip.timeout: 5000
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Host setting leaves it to the host. Custom sends at the chosen rate.")
                            }

                            Slider {
                                id: sendRateSlider
                                visible: sendRateComboBox.currentIndex === 1
                                anchors.verticalCenter: sendRateComboBox.verticalCenter

                                // A rate entered in sendRateDialog can be past the end, which the
                                // slider shows at its end
                                value: Math.max(100, Math.min(2500, StreamingPreferences.videoSendRateMbps))

                                stepSize: 50
                                from: 100
                                to: 2500

                                snapMode: "SnapOnRelease"
                                width: Math.min(250, Math.max(0, parent.width - sendRateComboBox.width - parent.spacing))

                                onMoved: {
                                    var mbps = Math.round(value / 50) * 50
                                    parent.lastCustomSendRate = mbps
                                    StreamingPreferences.videoSendRateMbps = mbps
                                }

                                ToolTip.delay: 1000
                                ToolTip.timeout: 5000
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Keep it well above the stream's bitrate: it's the rate within each frame, not the stream's average.")
                            }
                        }

                        CheckBox {
                            id: pyrowaveKeepWarmCheck
                            width: parent.width
                            // Only PyroWave decodes on the GPU this way
                            visible: StreamingPreferences.videoCodecConfig === StreamingPreferences.VCC_FORCE_PYROWAVE
                            text: qsTr("Keep the GPU awake between PyroWave frames")
                            font.pointSize: 12
                            checked: StreamingPreferences.pyrowaveKeepWarm
                            onCheckedChanged: {
                                StreamingPreferences.pyrowaveKeepWarm = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Gives the GPU a little work whenever it has been idle for 5 ms, so it doesn't power down between frames and start each one slowly. Helps on GPUs that do this, such as AMD's integrated Radeon graphics, at frame rates under about 100 FPS. Uses slightly more power.")
                        }
                    }
                }
            }
        }

        Item {
            id: audioTab
            visible: tabBar.currentIndex === 1
            Binding on width {
                value: settingsFlickable.width
                when: audioTab.visible
                restoreMode: Binding.RestoreNone
            }
            height: audioColumn1.height

            Column {
                id: audioColumn1
                padding: 10
                width: parent.width / 2
                spacing: 15

                SettingsGroupBox {

                    id: audioSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("Audio Settings") + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        Label {
                            width: parent.width
                            id: resAudioTitle
                            text: qsTr("Audio configuration")
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                        }

                        AutoResizingComboBox {
                            // ignore setting the index at first, and actually set it when the component is loaded
                            Component.onCompleted: {
                                var saved_audio = StreamingPreferences.audioConfig
                                currentIndex = 0
                                for (var i = 0; i < audioListModel.count; i++) {
                                    var el_audio = audioListModel.get(i).val;
                                    if (saved_audio === el_audio) {
                                        currentIndex = i
                                        break
                                    }
                                }
                                activated(currentIndex)
                            }

                            id: audioComboBox
                            textRole: "text"
                            model: ListModel {
                                id: audioListModel
                                ListElement {
                                    text: qsTr("Stereo")
                                    val: StreamingPreferences.AC_STEREO
                                }
                                ListElement {
                                    text: qsTr("5.1 surround sound")
                                    val: StreamingPreferences.AC_51_SURROUND
                                }
                                ListElement {
                                    text: qsTr("7.1 surround sound")
                                    val: StreamingPreferences.AC_71_SURROUND
                                }
                            }
                            // ::onActivated must be used, as it only listens for when the index is changed by a human
                            onActivated : {
                                StreamingPreferences.audioConfig = audioListModel.get(currentIndex).val
                            }
                        }


                        CheckBox {
                            id: audioPcCheck
                            width: parent.width
                            text: qsTr("Mute host PC speakers while streaming")
                            font.pointSize: 12
                            checked: !StreamingPreferences.playAudioOnHost
                            onCheckedChanged: {
                                StreamingPreferences.playAudioOnHost = !checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("You must restart any game currently in progress for this setting to take effect")
                        }

                        CheckBox {
                            id: muteOnFocusLossCheck
                            width: parent.width
                            text: qsTr("Mute audio stream when Moonlight is not the active window")
                            font.pointSize: 12
                            visible: SystemProperties.hasDesktopEnvironment
                            checked: StreamingPreferences.muteOnFocusLoss
                            onCheckedChanged: {
                                StreamingPreferences.muteOnFocusLoss = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Mutes Moonlight's audio when you Alt+Tab out of the stream or click on a different window.")
                        }

                        CheckBox {
                            id: audioCatchUpCheck
                            width: parent.width
                            text: qsTr("Reduce audio delay that builds up while streaming")
                            font.pointSize: 12
                            checked: StreamingPreferences.audioCatchUp
                            onCheckedChanged: {
                                StreamingPreferences.audioCatchUp = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Plays audio very slightly faster until the extra delay is gone. Turn this off if you hear a change in pitch.")
                        }
                    }
                }
            }
        }

        Item {
            id: inputTab
            visible: tabBar.currentIndex === 2
            Binding on width {
                value: settingsFlickable.width
                when: inputTab.visible
                restoreMode: Binding.RestoreNone
            }
            height: Math.max(inputColumn1.height, inputColumn2.height)

            Column {
                id: inputColumn1
                padding: 10
                width: parent.width / 2
                spacing: 15

                SettingsGroupBox {
                    id: inputSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("Input Settings") + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        CheckBox {
                            id: absoluteMouseCheck
                            hoverEnabled: true
                            width: parent.width
                            text: qsTr("Optimize mouse for remote desktop instead of games")
                            font.pointSize:  12
                            checked: StreamingPreferences.absoluteMouseMode
                            onCheckedChanged: {
                                StreamingPreferences.absoluteMouseMode = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 10000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("This enables seamless mouse control without capturing the client's mouse cursor. It is ideal for remote desktop usage but will not work in most games.") + " " +
                                          qsTr("You can toggle this while streaming using Ctrl+Alt+Shift+M.") + "\n\n" +
                                          qsTr("NOTE: Due to a bug in GeForce Experience, this option may not work properly if your host PC has multiple monitors.")
                        }

                        Row {
                            spacing: 5
                            width: parent.width

                            CheckBox {
                                id: captureSysKeysCheck
                                hoverEnabled: true
                                text: qsTr("Capture system keyboard shortcuts")
                                font.pointSize: 12
                                enabled: SystemProperties.hasDesktopEnvironment
                                checked: StreamingPreferences.captureSysKeysMode !== StreamingPreferences.CSK_OFF || !SystemProperties.hasDesktopEnvironment

                                ToolTip.delay: 1000
                                ToolTip.timeout: 10000
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("This enables the capture of system-wide keyboard shortcuts like Alt+Tab that would normally be handled by the client OS while streaming.") + "\n\n" +
                                              qsTr("NOTE: Certain keyboard shortcuts like Ctrl+Alt+Del on Windows cannot be intercepted by any application, including Moonlight.")
                            }

                            AutoResizingComboBox {
                                // ignore setting the index at first, and actually set it when the component is loaded
                                Component.onCompleted: {
                                    var saved_syskeysmode = StreamingPreferences.captureSysKeysMode
                                    currentIndex = 0
                                    for (var i = 0; i < captureSysKeysModeListModel.count; i++) {
                                        var el_syskeysmode = captureSysKeysModeListModel.get(i).val;
                                        if (saved_syskeysmode === el_syskeysmode) {
                                            currentIndex = i
                                            break
                                        }
                                    }

                                    activated(currentIndex)
                                }

                                enabled: captureSysKeysCheck.checked && captureSysKeysCheck.enabled
                                textRole: "text"
                                model: ListModel {
                                    id: captureSysKeysModeListModel
                                    ListElement {
                                        text: qsTr("in fullscreen")
                                        val: StreamingPreferences.CSK_FULLSCREEN
                                    }
                                    ListElement {
                                        text: qsTr("always")
                                        val: StreamingPreferences.CSK_ALWAYS
                                    }
                                }

                                function updatePref() {
                                    if (!enabled) {
                                        StreamingPreferences.captureSysKeysMode = StreamingPreferences.CSK_OFF
                                    }
                                    else {
                                        StreamingPreferences.captureSysKeysMode = captureSysKeysModeListModel.get(currentIndex).val
                                    }
                                }

                                // ::onActivated must be used, as it only listens for when the index is changed by a human
                                onActivated: {
                                    updatePref()
                                }

                                // This handles transition of the checkbox state
                                onEnabledChanged: {
                                    updatePref()
                                }
                            }
                        }

                        CheckBox {
                            id: absoluteTouchCheck
                            hoverEnabled: true
                            width: parent.width
                            text: qsTr("Use touchscreen as a virtual trackpad")
                            font.pointSize:  12
                            checked: !StreamingPreferences.absoluteTouchMode
                            onCheckedChanged: {
                                StreamingPreferences.absoluteTouchMode = !checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("When checked, the touchscreen acts like a trackpad. When unchecked, the touchscreen will directly control the mouse pointer.")
                        }

                        CheckBox {
                            id: swapMouseButtonsCheck
                            hoverEnabled: true
                            width: parent.width
                            text: qsTr("Swap left and right mouse buttons")
                            font.pointSize:  12
                            checked: StreamingPreferences.swapMouseButtons
                            onCheckedChanged: {
                                StreamingPreferences.swapMouseButtons = checked
                            }
                        }

                        CheckBox {
                            id: reverseScrollButtonsCheck
                            hoverEnabled: true
                            width: parent.width
                            text: qsTr("Reverse mouse scrolling direction")
                            font.pointSize: 12
                            checked: StreamingPreferences.reverseScrollDirection
                            onCheckedChanged: {
                                StreamingPreferences.reverseScrollDirection = checked
                            }
                        }
                    }
                }

                SettingsGroupBox {
                    id: overlayMenuSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("In-Stream Menu") + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        Label {
                            width: parent.width
                            text: qsTr("Open the in-stream menu by holding")
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                        }

                        AutoResizingComboBox {
                            function createModel() {
                                var model = Qt.createQmlObject('import QtQuick 2.0; ListModel {}', parent, '')

                                model.append({ text: qsTr("Select / Back / View"), val: StreamingPreferences.OMT_SELECT })
                                model.append({ text: qsTr("Start / Menu"), val: StreamingPreferences.OMT_START })
                                model.append({ text: qsTr("Guide / Home"), val: StreamingPreferences.OMT_GUIDE })
                                model.append({ text: qsTr("LB + RB"), val: StreamingPreferences.OMT_LB_RB })
                                model.append({ text: qsTr("Nothing (keyboard only)"), val: StreamingPreferences.OMT_OFF })

                                return model
                            }

                            function reinitialize() {
                                model = createModel()
                                currentIndex = 0

                                var saved = StreamingPreferences.overlayMenuTrigger
                                for (var i = 0; i < model.count; i++) {
                                    if (saved === model.get(i).val) {
                                        currentIndex = i
                                        break
                                    }
                                }

                                activated(currentIndex)
                            }

                            Component.onCompleted: {
                                reinitialize()
                                languageChanged.connect(reinitialize)
                            }

                            id: overlayMenuTriggerComboBox
                            hoverEnabled: true
                            textRole: "text"
                            onActivated: {
                                StreamingPreferences.overlayMenuTrigger = model.get(currentIndex).val
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Holding these gamepad buttons on their own opens the in-stream menu. Ctrl+Alt+Shift+O opens it from the keyboard.")
                        }

                        Label {
                            width: parent.width
                            text: qsTr("For")
                            topPadding: settingsPage.stackedGap
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                            enabled: overlayMenuTriggerComboBox.currentIndex >= 0 &&
                                     overlayMenuTriggerComboBox.model.get(overlayMenuTriggerComboBox.currentIndex).val !== StreamingPreferences.OMT_OFF
                        }

                        AutoResizingComboBox {
                            function createModel() {
                                var model = Qt.createQmlObject('import QtQuick 2.0; ListModel {}', parent, '')

                                var durations = [500, 1000, 1500, 2000, 2500, 3000]
                                for (var i = 0; i < durations.length; i++) {
                                    model.append({ text: qsTr("%1 seconds").arg((durations[i] / 1000).toLocaleString(Qt.locale(), 'f', 1)),
                                                   val: durations[i] })
                                }

                                return model
                            }

                            function reinitialize() {
                                model = createModel()

                                // 1.5 seconds unless the saved time is one of the others
                                currentIndex = 2
                                var saved = StreamingPreferences.overlayMenuHoldMs
                                for (var i = 0; i < model.count; i++) {
                                    if (saved === model.get(i).val) {
                                        currentIndex = i
                                        break
                                    }
                                }

                                activated(currentIndex)
                            }

                            Component.onCompleted: {
                                reinitialize()
                                languageChanged.connect(reinitialize)
                            }

                            id: overlayMenuHoldComboBox
                            hoverEnabled: true
                            textRole: "text"
                            enabled: overlayMenuTriggerComboBox.currentIndex >= 0 &&
                                     overlayMenuTriggerComboBox.model.get(overlayMenuTriggerComboBox.currentIndex).val !== StreamingPreferences.OMT_OFF
                            onActivated: {
                                StreamingPreferences.overlayMenuHoldMs = model.get(currentIndex).val
                            }
                        }

                        CheckBox {
                            id: overlayMenuSessionOnlyCheck
                            width: parent.width
                            text: qsTr("Video settings changes apply to current session only")
                            font.pointSize: 12
                            checked: StreamingPreferences.overlayMenuSessionOnly
                            onCheckedChanged: {
                                StreamingPreferences.overlayMenuSessionOnly = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("The stats overlay, network jitter tolerance and PyroWave late frames picked from the in-stream menu last until the stream ends. Uncheck to save them as your settings too.")
                        }

                        Button {
                            id: overlayMenuCommandsButton
                            text: qsTr("Custom Commands…")
                            onClicked: stackView.push("qrc:/gui/OverlayMenuCommandsView.qml")

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Commands along the bottom of the in-stream menu that press keys on the host")
                        }
                    }
                }
            }

            Column {
                id: inputColumn2
                padding: 10
                rightPadding: 20
                x: parent.width / 2
                width: parent.width / 2
                spacing: 15

                SettingsGroupBox {
                    id: gamepadSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("Gamepad Settings") + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        CheckBox {
                            id: singleControllerCheck
                            width: parent.width
                            text: qsTr("Force gamepad #1 always connected")
                            font.pointSize:  12
                            checked: !StreamingPreferences.multiController
                            onCheckedChanged: {
                                StreamingPreferences.multiController = !checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Forces a single gamepad to always stay connected to the host, even if no gamepads are actually connected to this PC.") + " " +
                                          qsTr("Only enable this option when streaming a game that doesn't support gamepads being connected after startup.")
                        }

                        CheckBox {
                            id: gamepadMouseCheck
                            hoverEnabled: true
                            width: parent.width
                            text: qsTr("Enable mouse control with gamepads by holding the 'Start' button")
                            font.pointSize: 12
                            checked: StreamingPreferences.gamepadMouse
                            onCheckedChanged: {
                                StreamingPreferences.gamepadMouse = checked
                            }
                        }

                        CheckBox {
                            id: backgroundGamepadCheck
                            width: parent.width
                            text: qsTr("Process gamepad input when Moonlight is in the background")
                            font.pointSize: 12
                            visible: SystemProperties.hasDesktopEnvironment
                            checked: StreamingPreferences.backgroundGamepad
                            onCheckedChanged: {
                                StreamingPreferences.backgroundGamepad = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Allows Moonlight to capture gamepad inputs even if it's not the current window in focus")
                        }

                        CheckBox {
                            id: gameInputGamepadsCheck
                            width: parent.width
                            text: qsTr("Use GameInput for Xbox controllers")
                            font.pointSize: 12
                            visible: Qt.platform.os === "windows"
                            checked: StreamingPreferences.gameInputGamepads
                            onCheckedChanged: {
                                StreamingPreferences.gameInputGamepads = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Reads Xbox controllers through GameInput for lower input latency, Guide/Share buttons and impulse trigger rumble. Requires the GameInput runtime; falls back to the standard gamepad support when it is unavailable.")
                        }

                        Button {
                            text: qsTr("Saved Gamepads…")
                            onClicked: savedGamepadsDialog.open()

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("See which gamepads have settings kept for them, and forget any of them")
                        }
                    }
                }

                // Settings kept for each gamepad (by its serial where it has one), for the
                // gamepad picked here. Gyro is the only kind so far.
                SettingsGroupBox {
                    id: perGamepadSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("Per-Gamepad Settings") + "</font>"
                    font.pointSize: 12

                    GamepadSettingsModel {
                        id: perGamepadModel
                    }

                    NavigableDialog {
                        id: renameGamepadDialog
                        standardButtons: Dialog.Ok | Dialog.Cancel

                        onOpened: {
                            gamepadNameField.text = perGamepadModel.currentName === perGamepadModel.currentDefaultName ?
                                        "" : perGamepadModel.currentName
                            // Force keyboard focus on the textbox so keyboard navigation works
                            gamepadNameField.forceActiveFocus()
                        }

                        onAccepted: perGamepadModel.renameCurrent(gamepadNameField.text)

                        ColumnLayout {
                            Label {
                                text: qsTr("Enter the new name for this gamepad (leave it empty for the default):")
                                font.bold: true
                            }

                            TextField {
                                id: gamepadNameField
                                placeholderText: perGamepadModel.currentDefaultName
                                Layout.fillWidth: true
                                focus: true

                                Keys.onReturnPressed: renameGamepadDialog.accept()
                                Keys.onEnterPressed: renameGamepadDialog.accept()
                            }
                        }
                    }

                    NavigableMessageDialog {
                        id: forgetGamepadDialog
                        text: qsTr("Forget the name and all settings of '%1'? It goes back to the defaults.").arg(perGamepadModel.currentName)
                        standardButtons: Dialog.Yes | Dialog.No
                        onAccepted: perGamepadModel.forgetCurrent()
                    }

                    // Every gamepad with saved settings, connected or not, to forget one at a time
                    // (opened from Gamepad Settings)
                    NavigableDialog {
                        id: savedGamepadsDialog
                        title: qsTr("Saved Gamepads")
                        standardButtons: Dialog.Close

                        onOpened: {
                            // Give the dialog focus so gamepad and keyboard navigation work in it
                            standardButton(Dialog.Close).forceActiveFocus(Qt.TabFocus)
                        }

                        ColumnLayout {
                            spacing: 5

                            Label {
                                Layout.maximumWidth: 400
                                wrapMode: Text.Wrap
                                text: perGamepadModel.savedGamepads.length > 0 ?
                                          qsTr("Gamepads with settings kept for them:") :
                                          qsTr("No gamepads have settings kept for them.")
                            }

                            Repeater {
                                model: perGamepadModel.savedGamepads

                                RowLayout {
                                    spacing: 10
                                    Layout.fillWidth: true

                                    Label {
                                        Layout.fillWidth: true
                                        Layout.maximumWidth: 300
                                        text: modelData.name
                                        elide: Text.ElideRight
                                    }

                                    Label {
                                        text: qsTr("Connected")
                                        font.italic: true
                                        opacity: 0.7
                                        visible: modelData.connected
                                    }

                                    Button {
                                        text: qsTr("Forget")
                                        onClicked: perGamepadModel.forgetSaved(modelData.key)
                                    }
                                }
                            }
                        }
                    }

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        Label {
                            width: parent.width
                            wrapMode: Text.Wrap
                            font.pointSize: 9
                            text: qsTr("Connect a gamepad to change its settings.")
                            visible: perGamepadModel.gamepadNames.length === 0
                        }

                        Row {
                            id: perGamepadPickerRow
                            width: parent.width
                            spacing: 5
                            visible: perGamepadModel.gamepadNames.length > 0

                            AutoResizingComboBox {
                                id: perGamepadComboBox
                                model: perGamepadModel.gamepadNames
                                currentIndex: perGamepadModel.currentIndex
                                maximumWidth: perGamepadPickerRow.width - renameGamepadButton.width - forgetGamepadButton.width - 2 * perGamepadPickerRow.spacing
                                // Also covers the arrow keys, which change the selection without activating
                                onCurrentIndexChanged: perGamepadModel.currentIndex = currentIndex
                                onCountChanged: recalculateWidth()
                                onModelChanged: recalculateWidth()
                                Component.onCompleted: recalculateWidth()
                            }

                            Button {
                                id: renameGamepadButton
                                text: qsTr("Rename…")
                                anchors.verticalCenter: perGamepadComboBox.verticalCenter
                                onClicked: renameGamepadDialog.open()
                            }

                            Button {
                                id: forgetGamepadButton
                                text: qsTr("Forget…")
                                anchors.verticalCenter: perGamepadComboBox.verticalCenter
                                onClicked: forgetGamepadDialog.open()

                                ToolTip.delay: 1000
                                ToolTip.timeout: 5000
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Forget this gamepad's name and settings")
                            }
                        }

                        CheckBox {
                            width: parent.width
                            text: qsTr("Swap A/B and X/Y buttons")
                            font.pointSize: 12
                            visible: perGamepadModel.gamepadNames.length > 0
                            checked: perGamepadModel.swapFaceButtons
                            onClicked: perGamepadModel.swapFaceButtons = checked

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("This switches the gamepad into a Nintendo-style button layout")
                        }

                        Label {
                            width: parent.width
                            text: qsTr("Open the in-stream menu by holding")
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                            visible: perGamepadModel.gamepadNames.length > 0
                        }

                        AutoResizingComboBox {
                            // The gamepad's own buttons for it, or -1 for the In-Stream Menu setting's
                            function createModel() {
                                var model = Qt.createQmlObject('import QtQuick 2.0; ListModel {}', parent, '')

                                model.append({ text: qsTr("Same as other gamepads"), val: -1 })
                                model.append({ text: qsTr("Select / Back / View"), val: StreamingPreferences.OMT_SELECT })
                                model.append({ text: qsTr("Start / Menu"), val: StreamingPreferences.OMT_START })
                                model.append({ text: qsTr("Guide / Home"), val: StreamingPreferences.OMT_GUIDE })
                                model.append({ text: qsTr("LB + RB"), val: StreamingPreferences.OMT_LB_RB })
                                model.append({ text: qsTr("Nothing (keyboard only)"), val: StreamingPreferences.OMT_OFF })

                                return model
                            }

                            function selectSaved() {
                                for (var i = 0; i < model.count; i++) {
                                    if (model.get(i).val === perGamepadModel.overlayMenuTrigger) {
                                        currentIndex = i
                                        return
                                    }
                                }
                                currentIndex = 0
                            }

                            function reinitialize() {
                                model = createModel()
                                selectSaved()
                                recalculateWidth()
                            }

                            Component.onCompleted: {
                                reinitialize()
                                languageChanged.connect(reinitialize)
                            }

                            Connections {
                                target: perGamepadModel
                                function onOverlayMenuTriggerChanged() {
                                    perGamepadTriggerComboBox.selectSaved()
                                }
                            }

                            id: perGamepadTriggerComboBox
                            hoverEnabled: true
                            textRole: "text"
                            visible: perGamepadModel.gamepadNames.length > 0
                            onActivated: perGamepadModel.overlayMenuTrigger = model.get(currentIndex).val

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("The buttons for this gamepad only, in place of the ones set under In-Stream Menu. They're held for the time set there.")
                        }

                        // Gyro: only whether it's filtered here; how is set while calibrating
                        Label {
                            width: parent.width
                            text: qsTr("Gyro")
                            font.pointSize: 12
                            font.bold: true
                            topPadding: 10
                            visible: perGamepadModel.hasGyro
                        }

                        Row {
                            id: gyroFilterRow
                            width: parent.width
                            spacing: 5
                            visible: perGamepadModel.hasGyro

                            CheckBox {
                                // Leave room for the button, shortening the text if it must
                                width: Math.min(implicitWidth, gyroFilterRow.width - gyroCalibrateButton.width - gyroFilterRow.spacing)
                                text: qsTr("Filter gyro and accelerometer readings")
                                font.pointSize: 12
                                anchors.verticalCenter: gyroCalibrateButton.verticalCenter
                                checked: perGamepadModel.gyroFilterEnabled
                                onClicked: perGamepadModel.gyroFilterEnabled = checked

                                ToolTip.delay: 1000
                                ToolTip.timeout: 5000
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("For gamepads whose gyro drifts or jitters at rest. Off sends the readings to the host as they are.")
                            }

                            Button {
                                id: gyroCalibrateButton
                                text: qsTr("Calibrate…")
                                onClicked: stackView.push("qrc:/gui/GyroTestView.qml", { "initialIndex": perGamepadModel.currentIndex })

                                ToolTip.delay: 1000
                                ToolTip.timeout: 5000
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Adjust the filtering live, with a crosshair and the gyro's readings")
                            }
                        }
                    }
                }
            }
        }

        Item {
            id: otherTab
            visible: tabBar.currentIndex === 3
            Binding on width {
                value: settingsFlickable.width
                when: otherTab.visible
                restoreMode: Binding.RestoreNone
            }
            height: Math.max(otherColumn1.height, otherColumn2.height)

            Column {
                id: otherColumn1
                padding: 10
                width: parent.width / 2
                spacing: 15

                SettingsGroupBox {
                    id: hostSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("Host Settings") + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        CheckBox {
                            id: optimizeGameSettingsCheck
                            width: parent.width
                            text: qsTr("Optimize game settings")
                            font.pointSize:  12
                            checked: StreamingPreferences.gameOptimizations
                            onCheckedChanged: {
                                StreamingPreferences.gameOptimizations = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Request the host to change its display resolution to match the stream (varies by host)")
                        }

                        CheckBox {
                            id: quitAppAfter
                            width: parent.width
                            text: qsTr("Quit app on host PC after ending stream")
                            font.pointSize: 12
                            checked: StreamingPreferences.quitAppAfter
                            onCheckedChanged: {
                                StreamingPreferences.quitAppAfter = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("This will close the app or game you are streaming when you end your stream. You will lose any unsaved progress!")
                        }
                    }
                }

                SettingsGroupBox {
                    id: uiSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("UI Settings") + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        Label {
                            width: parent.width
                            id: languageTitle
                            text: qsTr("Language")
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                        }

                        AutoResizingComboBox {
                            // ignore setting the index at first, and actually set it when the component is loaded
                            Component.onCompleted: {
                                var saved_language = StreamingPreferences.language
                                currentIndex = 0
                                for (var i = 0; i < languageListModel.count; i++) {
                                    var el_language = languageListModel.get(i).val;
                                    if (saved_language === el_language) {
                                        currentIndex = i
                                        break
                                    }
                                }

                                activated(currentIndex)
                            }

                            id: languageComboBox
                            textRole: "text"
                            model: ListModel {
                                id: languageListModel
                                ListElement {
                                    text: qsTr("Automatic")
                                    val: StreamingPreferences.LANG_AUTO
                                }
                                ListElement {
                                    text: "Deutsch" // German
                                    val: StreamingPreferences.LANG_DE
                                }
                                ListElement {
                                    text: "English"
                                    val: StreamingPreferences.LANG_EN
                                }
                                ListElement {
                                    text: "Français" // French
                                    val: StreamingPreferences.LANG_FR
                                }
                                ListElement {
                                    text: "简体中文" // Simplified Chinese
                                    val: StreamingPreferences.LANG_ZH_CN
                                }
                                ListElement {
                                    text: "Norwegian Bokmål"
                                    val: StreamingPreferences.LANG_NB_NO
                                }
                                ListElement {
                                    text: "русский" // Russian
                                    val: StreamingPreferences.LANG_RU
                                }
                                ListElement {
                                    text: "Español" // Spanish
                                    val: StreamingPreferences.LANG_ES
                                }
                                ListElement {
                                    text: "日本語" // Japanese
                                    val: StreamingPreferences.LANG_JA
                                }
                                ListElement {
                                    text: "Tiếng Việt" // Vietnamese
                                    val: StreamingPreferences.LANG_VI
                                }
                                ListElement {
                                    text: "ภาษาไทย" // Thai
                                    val: StreamingPreferences.LANG_TH
                                }
                                ListElement {
                                    text: "한국어" // Korean
                                    val: StreamingPreferences.LANG_KO
                                }
                                ListElement {
                                    text: "Magyar" // Hungarian
                                    val: StreamingPreferences.LANG_HU
                                }
                                ListElement {
                                    text: "Nederlands" // Dutch
                                    val: StreamingPreferences.LANG_NL
                                }
                                ListElement {
                                    text: "Svenska" // Swedish
                                    val: StreamingPreferences.LANG_SV
                                }
                                ListElement {
                                    text: "Türkçe" // Turkish
                                    val: StreamingPreferences.LANG_TR
                                }
                                /* ListElement {
                                    text: "Українська" // Ukrainian
                                    val: StreamingPreferences.LANG_UK
                                } */
                                ListElement {
                                    text: "繁體中文" // Traditional Chinese
                                    val: StreamingPreferences.LANG_ZH_TW
                                }
                                ListElement {
                                    text: "Português" // Portuguese
                                    val: StreamingPreferences.LANG_PT
                                }
                                ListElement {
                                    text: "Português do Brasil" // Brazilian Portuguese
                                    val: StreamingPreferences.LANG_PT_BR
                                }
                                ListElement {
                                    text: "Ελληνικά" // Greek
                                    val: StreamingPreferences.LANG_EL
                                }
                                ListElement {
                                    text: "Italiano" // Italian
                                    val: StreamingPreferences.LANG_IT
                                }
                                /* ListElement {
                                    text: "हिन्दी, हिंदी" // Hindi
                                    val: StreamingPreferences.LANG_HI
                                } */
                                ListElement {
                                    text: "Język polski" // Polish
                                    val: StreamingPreferences.LANG_PL
                                }
                                ListElement {
                                    text: "Čeština" // Czech
                                    val: StreamingPreferences.LANG_CS
                                }
                                /* ListElement {
                                    text: "עִבְרִית" // Hebrew
                                    val: StreamingPreferences.LANG_HE
                                } */
                                /* ListElement {
                                    text: "کرمانجیی خواروو" // Central Kurdish
                                    val: StreamingPreferences.LANG_CKB
                                } */
                                /* ListElement {
                                    text: "Lietuvių kalba" // Lithuanian
                                    val: StreamingPreferences.LANG_LT
                                } */
                                /* ListElement {
                                    text: "Eesti" // Estonian
                                    val: StreamingPreferences.LANG_ET
                                } */
                                ListElement {
                                    text: "Български" // Bulgarian
                                    val: StreamingPreferences.LANG_BG
                                }
                                /* ListElement {
                                    text: "Esperanto"
                                    val: StreamingPreferences.LANG_EO
                                } */
                                ListElement {
                                    text: "தமிழ்" // Tamil
                                    val: StreamingPreferences.LANG_TA
                                }
                            }
                            // ::onActivated must be used, as it only listens for when the index is changed by a human
                            onActivated : {
                                // Retranslating is expensive, so only do it if the language actually changed
                                var new_language = languageListModel.get(currentIndex).val
                                if (StreamingPreferences.language !== new_language) {
                                    StreamingPreferences.language = languageListModel.get(currentIndex).val
                                    if (!StreamingPreferences.retranslate()) {
                                        ToolTip.show(qsTr("You must restart Moonlight for this change to take effect"), 5000)
                                    }
                                    else {
                                        // Force the back operation to pop any AppView pages that exist.
                                        // The AppView stops working after retranslate() for some reason.
                                        window.clearOnBack = true

                                        // Signal other controls to adjust their text
                                        languageChanged()
                                    }
                                }
                            }
                        }

                        Label {
                            width: parent.width
                            id: uiDisplayModeTitle
                            text: qsTr("GUI display mode")
                            topPadding: settingsPage.stackedGap
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                            visible: SystemProperties.hasDesktopEnvironment
                        }

                        AutoResizingComboBox {
                            // ignore setting the index at first, and actually set it when the component is loaded
                            Component.onCompleted: {
                                if (!SystemProperties.hasDesktopEnvironment) {
                                    // Do nothing if the control won't even be visible
                                    return
                                }

                                var saved_uidisplaymode = StreamingPreferences.uiDisplayMode
                                currentIndex = 0
                                for (var i = 0; i < uiDisplayModeListModel.count; i++) {
                                    var el_uidisplaymode = uiDisplayModeListModel.get(i).val;
                                    if (saved_uidisplaymode === el_uidisplaymode) {
                                        currentIndex = i
                                        break
                                    }
                                }

                                activated(currentIndex)
                            }

                            id: uiDisplayModeComboBox
                            visible: SystemProperties.hasDesktopEnvironment
                            textRole: "text"
                            model: ListModel {
                                id: uiDisplayModeListModel
                                ListElement {
                                    text: qsTr("Windowed")
                                    val: StreamingPreferences.UI_WINDOWED
                                }
                                ListElement {
                                    text: qsTr("Maximized")
                                    val: StreamingPreferences.UI_MAXIMIZED
                                }   
                                ListElement {
                                    text: qsTr("Fullscreen")
                                    val: StreamingPreferences.UI_FULLSCREEN
                                }
                            }
                            // ::onActivated must be used, as it only listens for when the index is changed by a human
                            onActivated : {
                                StreamingPreferences.uiDisplayMode = uiDisplayModeListModel.get(currentIndex).val
                            }
                        }

                        CheckBox {
                            id: connectionWarningsCheck
                            width: parent.width
                            text: qsTr("Show connection quality warnings")
                            font.pointSize: 12
                            checked: StreamingPreferences.connectionWarnings
                            onCheckedChanged: {
                                StreamingPreferences.connectionWarnings = checked
                            }
                        }

                        CheckBox {
                            id: configurationWarningsCheck
                            width: parent.width
                            text: qsTr("Show configuration warnings")
                            font.pointSize: 12
                            checked: StreamingPreferences.configurationWarnings
                            onCheckedChanged: {
                                StreamingPreferences.configurationWarnings = checked
                            }
                        }

                        CheckBox {
                            visible: SystemProperties.hasDiscordIntegration
                            id: discordPresenceCheck
                            width: parent.width
                            text: qsTr("Discord Rich Presence integration")
                            font.pointSize: 12
                            checked: StreamingPreferences.richPresence
                            onCheckedChanged: {
                                StreamingPreferences.richPresence = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Updates your Discord status to display the name of the game you're streaming.")
                        }

                        CheckBox {
                            id: keepAwakeCheck
                            width: parent.width
                            text: qsTr("Keep the display awake while streaming")
                            font.pointSize: 12
                            checked: StreamingPreferences.keepAwake
                            onCheckedChanged: {
                                StreamingPreferences.keepAwake = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Prevents the screensaver from starting or the display from going to sleep while streaming.")
                        }

                        CheckBox {
                            id: uiGamepadNavigationCheck
                            width: parent.width
                            text: qsTr("Navigate the UI with a gamepad")
                            font.pointSize: 12
                            checked: StreamingPreferences.uiGamepadNavigation
                            onCheckedChanged: {
                                StreamingPreferences.uiGamepadNavigation = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Lets a gamepad move around and select things in Moonlight's windows. Gamepads still work while streaming when this is off.")
                        }
                    }
                }
            }

            Column {
                id: otherColumn2
                padding: 10
                rightPadding: 20
                x: parent.width / 2
                width: parent.width / 2
                spacing: 15

                SettingsGroupBox {
                    id: appSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("App Settings") + "</font>"
                    font.pointSize: 12

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        CheckBox {
                            id: enableMdns
                            width: parent.width
                            text: qsTr("Automatically find PCs on the local network")
                            font.pointSize: 12
                            checked: StreamingPreferences.enableMdns
                            onCheckedChanged: {
                                // This is called on init, so only do the work if we've
                                // actually changed the value.
                                if (StreamingPreferences.enableMdns != checked) {
                                    StreamingPreferences.enableMdns = checked

                                    // Restart polling so the mDNS change takes effect
                                    if (window.pollingActive) {
                                        ComputerManager.stopPollingAsync()
                                        ComputerManager.startPolling()
                                    }
                                }
                            }
                        }

                        CheckBox {
                            id: openLastPcCheck
                            width: parent.width
                            text: qsTr("Automatically open last used PC")
                            font.pointSize: 12
                            checked: StreamingPreferences.openLastPc
                            onCheckedChanged: {
                                StreamingPreferences.openLastPc = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Starts in the app list of the PC you last used, once it's found online. Go back to see your other PCs.")
                        }

                        CheckBox {
                            id: detectNetworkBlocking
                            width: parent.width
                            text: qsTr("Automatically detect blocked connections")
                            font.pointSize: 12
                            checked: StreamingPreferences.detectNetworkBlocking
                            onCheckedChanged: {
                                StreamingPreferences.detectNetworkBlocking = checked
                            }
                        }

                        CheckBox {
                            id: sessionTracingCheck
                            width: parent.width
                            text: qsTr("Enable session performance tracing (requires supported host)")
                            font.pointSize: 12
                            checked: StreamingPreferences.sessionTracing
                            onCheckedChanged: {
                                StreamingPreferences.sessionTracing = checked
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 8000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Asks the host to trace each session, and sends it this PC's frame pacing trace and log once the stream ends, so they're kept with the host's own trace of the session. The pacing trace is recorded while frame pacing follows the host. Supported by Sunshine hosts that list Session Traces on their Troubleshooting page.")
                        }
                    }
                }

                SettingsGroupBox {
                    id: updateSettingsGroupBox
                    width: (parent.width - (parent.leftPadding + parent.rightPadding))
                    title: "<font color=\"skyblue\">" + qsTr("App Updates") + "</font>"
                    font.pointSize: 12
                    visible: AutoUpdateChecker.supported

                    Column {
                        anchors.fill: parent
                        spacing: 5

                        Label {
                            width: parent.width
                            text: qsTr("Automatically check for updates")
                            font.pointSize: 12
                            wrapMode: Text.Wrap
                        }

                        AutoResizingComboBox {
                            function reinitialize() {
                                model = [
                                    { text: qsTr("Off"), val: StreamingPreferences.UCI_OFF },
                                    { text: qsTr("Daily"), val: StreamingPreferences.UCI_DAILY },
                                    { text: qsTr("Weekly"), val: StreamingPreferences.UCI_WEEKLY },
                                ]
                                currentIndex = Math.max(0, model.findIndex(function(item) {
                                    return item.val === StreamingPreferences.updateCheckInterval
                                }))
                                recalculateWidth()
                            }

                            Component.onCompleted: {
                                reinitialize()
                                languageChanged.connect(reinitialize)
                            }

                            id: updateCheckComboBox
                            hoverEnabled: true
                            textRole: "text"
                            onActivated: {
                                StreamingPreferences.updateCheckInterval = model[currentIndex].val
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Looks for a new release while Moonlight is open, and shows an update button at the top when there is one. Nothing is installed until you choose to.")
                        }

                        Button {
                            id: checkForUpdatesButton
                            enabled: AutoUpdateChecker.state < AutoUpdateChecker.StateDownloading
                            text: qsTr("Check Now")
                            // Stays enabled while it checks, to keep the focus
                            onClicked: AutoUpdateChecker.checkNow()
                        }

                        Label {
                            width: parent.width
                            visible: text !== ""
                            font.pointSize: 9
                            wrapMode: Text.Wrap
                            text: {
                                switch (AutoUpdateChecker.state) {
                                case AutoUpdateChecker.StateChecking:
                                    return qsTr("Checking for updates…")
                                case AutoUpdateChecker.StateUpToDate:
                                    return qsTr("You have the latest release, %1.").arg(AutoUpdateChecker.currentVersion)
                                case AutoUpdateChecker.StateIdle:
                                    return AutoUpdateChecker.errorText
                                default:
                                    return AutoUpdateChecker.currentVersion !== "" ?
                                                qsTr("Moonlight %1 is available.").arg(AutoUpdateChecker.latestVersion) :
                                                qsTr("The latest release is Moonlight %1. This is a development build, which can be newer.").arg(AutoUpdateChecker.latestVersion)
                                }
                            }
                        }

                        Button {
                            id: installUpdateButton
                            visible: AutoUpdateChecker.state >= AutoUpdateChecker.StateAvailable &&
                                     (AutoUpdateChecker.canInstall || SystemProperties.hasBrowser)
                            enabled: AutoUpdateChecker.state === AutoUpdateChecker.StateAvailable
                            text: AutoUpdateChecker.canInstall ? qsTr("Install %1…").arg(AutoUpdateChecker.latestVersion) :
                                                                 qsTr("Open Download Page")
                            onClicked: window.showUpdate()
                        }

                        Button {
                            visible: installUpdateButton.visible && AutoUpdateChecker.canInstall &&
                                     SystemProperties.hasBrowser && AutoUpdateChecker.releaseUrl !== ""
                            text: qsTr("Release Notes")
                            onClicked: Qt.openUrlExternally(AutoUpdateChecker.releaseUrl)
                        }
                    }
                }
            }
        }
    }
}
