import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Controls.Material 2.2
import QtQuick.Layouts 1.3
import QtQml 2.15

import ComputerManager 1.0
import ComputerModel 1.0
import SplitSetup 1.0
import StreamingPreferences 1.0
import SdlGamepadKeyNavigation 1.0

// The saved split screens, to start, edit and manage, with a new one at the end
ListView {
    id: profileList
    objectName: qsTr("Split Screen")

    readonly property string localHost: "local"
    property ComputerModel computerModel: createComputerModel()
    property var profiles: []

    focus: true
    activeFocusOnTab: true
    topMargin: 20
    bottomMargin: 20
    spacing: 8
    boundsBehavior: Flickable.OvershootBounds
    ScrollBar.vertical: ScrollBar {}

    // null is the row for a new one
    model: profiles.concat([null])

    StackView.onActivated: reload(SplitSetup.getLastProfile())

    function createComputerModel()
    {
        var model = Qt.createQmlObject('import ComputerModel 1.0; ComputerModel {}', profileList, '')
        model.initialize(ComputerManager)
        return model
    }

    // With this one selected, or the first
    function reload(id)
    {
        profiles = SplitSetup.getProfiles()
        var index = 0
        for (var i = 0; i < profiles.length; i++) {
            if (profiles[i].id === id) {
                index = i
            }
        }
        currentIndex = index
        positionViewAtIndex(index, ListView.Contain)

        // The rows are new, so the focus went with the old one
        if (currentItem) {
            currentItem.forceActiveFocus()
        }
    }

    function computerIndexOf(uuid)
    {
        for (var i = 0; i < hostInfo.count; i++) {
            if (computerModel.getComputerUuid(i) === uuid) {
                return i
            }
        }
        return -1
    }

    function hostOf(side)
    {
        var index = computerIndexOf(side.uuid)
        return index >= 0 ? hostInfo.objectAt(index) : null
    }

    function sideText(side)
    {
        var host = side.uuid === localHost ? null : hostOf(side)
        return qsTr("%1: %2").arg(side.uuid === localHost ? qsTr("This PC") : host !== null ? host.name : side.host).arg(side.title)
    }

    // Why a profile can't start, or empty. A PC we haven't heard from yet may well be there.
    function problemOf(profile)
    {
        for (var i = 0; i < profile.sides.length; i++) {
            var side = profile.sides[i]
            if (side.uuid === localHost) {
                continue
            }
            var host = hostOf(side)
            if (host === null) {
                return qsTr("%1 isn't in the PC list any more.").arg(side.host)
            }
            if (host.statusUnknown) {
                continue
            }
            if (!host.online) {
                return qsTr("%1 is offline.").arg(host.name)
            }
            if (!host.paired) {
                return qsTr("%1 isn't paired. Pair it from the PC list first.").arg(host.name)
            }
        }
        return ""
    }

    function canWake(profile)
    {
        return profile.sides.some(function(side) {
            var host = side.uuid === localHost ? null : hostOf(side)
            return host !== null && !host.statusUnknown && !host.online && host.wakeable
        })
    }

    function wake(profile)
    {
        for (var i = 0; i < profile.sides.length; i++) {
            var index = computerIndexOf(profile.sides[i].uuid)
            if (index >= 0 && !hostInfo.objectAt(index).online) {
                computerModel.wakeComputer(index)
            }
        }
    }

    function edit(id)
    {
        if (id !== "") {
            SplitSetup.setLastProfile(id)
        }
        stackView.push("qrc:/gui/SplitSetupView.qml", {"initialProfileId": id})
    }

    function start(profile)
    {
        var problem = problemOf(profile)
        if (problem !== "") {
            showMessage(problem)
            return
        }
        SplitSetup.setLastProfile(profile.id)
        if (!window.startSplitScreen(profile.args)) {
            showMessage(qsTr("The split screen couldn't start."))
        }
    }

    function activate(profile)
    {
        if (profile === null) {
            edit("")
        }
        else {
            start(profile)
        }
    }

    // The gamepad's Start button
    function gamepadStart()
    {
        if (currentIndex >= 0) {
            activate(currentIndex < profiles.length ? profiles[currentIndex] : null)
        }
    }

    function showMessage(text)
    {
        messageDialog.text = text
        messageDialog.open()
    }

    // Each host's state, to say what can't start
    Instantiator {
        id: hostInfo
        model: profileList.computerModel
        delegate: QtObject {
            readonly property string name: model.name
            readonly property bool online: model.online
            readonly property bool paired: model.paired
            readonly property bool wakeable: model.wakeable
            readonly property bool statusUnknown: model.statusUnknown
        }
    }

    delegate: ItemDelegate {
        id: row
        readonly property var profile: modelData
        readonly property string problem: profile !== null && hostInfo.count >= 0 ? profileList.problemOf(profile) : ""

        // The list places its rows at the left, so a narrower one is drawn in the middle
        readonly property real margin: Math.max(20, (profileList.width - 900) / 2)
        width: profileList.width
        height: 76
        leftInset: margin
        rightInset: margin
        leftPadding: margin + 20
        rightPadding: margin + 12
        highlighted: profileList.activeFocus && ListView.isCurrentItem

        function openMenu(atPointer)
        {
            if (profile === null || !menuLoader.item) {
                return
            }
            profileList.currentIndex = index
            if (atPointer) {
                menuLoader.item.popup()
            }
            else {
                menuLoader.item.open()
            }
        }

        onClicked: {
            profileList.currentIndex = index
            profileList.activate(profile)
        }
        onPressAndHold: openMenu(true)

        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()
        Keys.onMenuPressed: openMenu(false)
        Keys.onDeletePressed: {
            if (profile !== null) {
                deleteDialog.openFor(profile)
            }
        }
        Keys.onDownPressed: profileList.incrementCurrentIndex()
        Keys.onUpPressed: {
            if (index > 0) {
                profileList.decrementCurrentIndex()
            }
            else {
                // The toolbar
                nextItemInFocusChain(false).forceActiveFocus(Qt.TabFocus)
            }
        }

        contentItem: RowLayout {
            spacing: 10

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                Label {
                    Layout.fillWidth: true
                    text: row.profile !== null ? row.profile.name : qsTr("New split screen profile...")
                    font.pointSize: 15
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    visible: row.profile !== null
                    text: row.profile !== null && hostInfo.count >= 0 ? row.profile.sides.map(profileList.sideText).join("   |   ") : ""
                    font.pointSize: 10
                    opacity: 0.7
                    elide: Text.ElideRight
                }
            }

            Label {
                visible: row.problem !== ""
                Layout.maximumWidth: row.availableWidth * 0.35
                text: row.problem
                font.pointSize: 10
                color: "#ffb74d"
                elide: Text.ElideRight
            }

            // For the mouse. The keyboard and gamepads start the row itself, and open its menu with a
            // key of their own.
            Button {
                visible: row.profile !== null
                text: qsTr("Start")
                highlighted: true
                // As on the setup page
                Material.accent: Material.color(Material.Green, Material.Shade700)
                icon.source: "qrc:/res/play_arrow_FILL1_wght700_GRAD200_opsz48.svg"
                icon.width: 20
                icon.height: 20
                focusPolicy: Qt.NoFocus
                onClicked: {
                    profileList.currentIndex = index
                    profileList.start(row.profile)
                }
            }
            ToolButton {
                visible: row.profile !== null
                icon.source: "qrc:/res/more_vert.svg"
                Accessible.name: qsTr("Menu")
                focusPolicy: Qt.NoFocus
                onClicked: row.openMenu(true)
            }
        }

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.RightButton
            onClicked: row.openMenu(true)
        }

        Loader {
            id: menuLoader
            active: row.profile !== null
            asynchronous: true
            sourceComponent: NavigableMenu {
                initiator: row
                x: row.margin

                NavigableMenuItem {
                    text: qsTr("Edit Profile")
                    onTriggered: profileList.edit(row.profile.id)
                }
                NavigableMenuItem {
                    text: qsTr("Rename")
                    onTriggered: renameDialog.openFor(row.profile)
                }
                NavigableMenuItem {
                    text: qsTr("Duplicate")
                    onTriggered: profileList.reload(SplitSetup.duplicateProfile(row.profile.id))
                }
                NavigableMenuItem {
                    text: qsTr("Wake PC")
                    visible: hostInfo.count >= 0 && profileList.canWake(row.profile)
                    onTriggered: profileList.wake(row.profile)
                }
                NavigableMenuItem {
                    text: qsTr("Copy command")
                    onTriggered: SplitSetup.copyProfileCommand(row.profile.name)
                }
                NavigableMenuItem {
                    text: qsTr("Delete")
                    onTriggered: deleteDialog.openFor(row.profile)
                }
            }
        }
    }

    NavigableMessageDialog {
        id: messageDialog
        standardButtons: Dialog.Ok
    }

    NavigableMessageDialog {
        id: deleteDialog
        property string profileId: ""

        function openFor(profile)
        {
            profileId = profile.id
            text = qsTr("Are you sure you want to delete '%1'?").arg(profile.name)
            open()
        }

        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: {
            var index = profileList.currentIndex
            SplitSetup.deleteProfile(profileId)
            profileList.reload("")
            profileList.currentIndex = Math.max(0, Math.min(index, profileList.profiles.length - 1))
        }
    }

    NavigableDialog {
        id: renameDialog
        property string profileId: ""
        readonly property string newName: SplitSetup.cleanName(renameField.text)
        readonly property bool taken: newName !== "" && SplitSetup.isNameTaken(newName, profileId)

        function openFor(profile)
        {
            profileId = profile.id
            renameField.text = profile.name
            open()
        }

        function finish()
        {
            if (newName !== "" && !taken) {
                accept()
            }
        }

        standardButtons: Dialog.Ok | Dialog.Cancel

        onOpened: {
            renameField.forceActiveFocus()
            renameField.selectAll()
        }
        onAccepted: {
            if (newName !== "" && !taken) {
                SplitSetup.renameProfile(profileId, newName)
                profileList.reload(profileId)
            }
        }

        ColumnLayout {
            Label {
                text: qsTr("Enter a name for this split screen:")
                font.bold: true
            }
            TextField {
                id: renameField
                Layout.fillWidth: true
                Layout.preferredWidth: 350
                focus: true
                Keys.onReturnPressed: renameDialog.finish()
                Keys.onEnterPressed: renameDialog.finish()
            }
            Label {
                // Keeps its room, so the dialog doesn't move
                opacity: renameDialog.taken ? 1 : 0
                text: qsTr("Another split screen has this name.")
                color: "#ef9a9a"
            }
        }
    }
}
