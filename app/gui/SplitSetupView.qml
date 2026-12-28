import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Controls.Material 2.2
import QtQuick.Layouts 1.3
import QtQuick.Window 2.2
import QtQml 2.15

import AppModel 1.0
import ComputerModel 1.0
import ComputerManager 1.0
import HostGamesModel 1.0
import SdlGamepadKeyNavigation 1.0
import SplitSetup 1.0
import StreamHandoff 1.0
import StreamingPreferences 1.0
import SystemProperties 1.0

// Setting up a split screen: a host, an app and stream settings for each side, then the
// settings both share. One side can be a game on this PC instead of a stream. It's saved as a
// profile, for the list (SplitProfilesView.qml) and the command line.
Flickable {
    id: splitPage
    objectName: qsTr("Split Screen")

    // The profile to edit, or empty for a new one
    property string initialProfileId: ""

    // From a PC's or an app's context menu: the first side's host (and app)
    property string initialUuid: ""
    property string initialAppName: ""

    readonly property bool horizontal: layoutComboBox.currentIndex === 1
    readonly property size halfSize: SplitSetup.getHalfSize(Screen.virtualX, Screen.virtualY, horizontal)
    readonly property var heights: SplitSetup.getHeights(Screen.virtualX, Screen.virtualY, horizontal)
    readonly property var savedProfile: SplitSetup.getProfile(initialProfileId)
    readonly property var savedSplit: savedProfile.split || {}
    // The app chosen for each host while the page is open, by the host's UUID
    property var hostApps: savedHostApps()
    property ComputerModel computerModel: createComputerModel()
    property string startError: ""

    // What a side with a game on this PC has for its host, as on the command line
    readonly property string localHost: "local"
    readonly property bool anyLocal: side0.local || side1.local

    // Whether HidHide is installed, looked for again when we get the focus back
    property bool canHideGamepads: SplitSetup.canHideGamepads()
    // The same for GameInput
    property bool hasGameInput: SplitSetup.hasGameInput()

    readonly property bool ready: side0.status === "" && side1.status === ""

    readonly property bool anyHostAvailable: {
        for (var i = 0; i < hostInfo.count; i++) {
            var host = hostInfo.objectAt(i)
            if (host && host.online && host.paired) {
                return true
            }
        }
        return false
    }

    // The CLI's names for the codecs
    readonly property var codecs: [
        { text: qsTr("Automatic"), name: "auto", val: StreamingPreferences.VCC_AUTO },
        { text: qsTr("H.264"), name: "H.264", val: StreamingPreferences.VCC_FORCE_H264 },
        { text: qsTr("HEVC (H.265)"), name: "HEVC", val: StreamingPreferences.VCC_FORCE_HEVC },
        { text: qsTr("AV1"), name: "AV1", val: StreamingPreferences.VCC_FORCE_AV1 },
        { text: qsTr("PyroWave"), name: "PyroWave", val: StreamingPreferences.VCC_FORCE_PYROWAVE },
    ]

    // The same for the stats overlay's layouts, in the settings page's order
    readonly property var statsModes: [
        { text: qsTr("Off"), name: "off", val: StreamingPreferences.POM_OFF },
        { text: qsTr("Minimal"), name: "minimal", val: StreamingPreferences.POM_MINIMAL },
        { text: qsTr("Minimal (with total latency)"), name: "minimal-latency", val: StreamingPreferences.POM_MINIMAL_LATENCY },
        { text: qsTr("Compact"), name: "compact", val: StreamingPreferences.POM_COMPACT },
        { text: qsTr("Compact (with total latency)"), name: "compact-latency", val: StreamingPreferences.POM_COMPACT_LATENCY },
        { text: qsTr("Basic"), name: "basic", val: StreamingPreferences.POM_BASIC },
        { text: qsTr("Detailed"), name: "detailed", val: StreamingPreferences.POM_DETAILED },
        { text: qsTr("Detailed (offset from top)"), name: "detailed-offset", val: StreamingPreferences.POM_DETAILED_OFFSET },
    ]

    clip: true
    contentWidth: width
    contentHeight: pageColumn.implicitHeight + 40
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    function createComputerModel()
    {
        var model = Qt.createQmlObject('import ComputerModel 1.0; ComputerModel {}', splitPage, '')
        model.initialize(ComputerManager)
        return model
    }

    function computerIndexOf(uuid)
    {
        if (uuid === "") {
            return -1
        }
        for (var i = 0; i < hostInfo.count; i++) {
            if (computerModel.getComputerUuid(i) === uuid) {
                return i
            }
        }
        return -1
    }

    // The frame rates to offer: the usual ones, the displays', the custom ones entered in the
    // settings and the one in the settings now
    function frameRates()
    {
        var rates = [30, 60, StreamingPreferences.fps]
        for (var i = 0; ; i++) {
            var rate = SystemProperties.getRefreshRate(i)
            if (rate === 0) {
                break
            }
            rates.push(rate)
        }
        var saved = StreamingPreferences.customFrameRates
        for (var j = 0; j < saved.length; j++) {
            var custom = parseInt(saved[j])
            if (custom > 0) {
                rates.push(custom)
            }
        }
        rates.sort(function(a, b) { return a - b })
        return rates.filter(function(rate, index) { return index === 0 || rate !== rates[index - 1] })
    }

    function savedHostApps()
    {
        var apps = {}
        var sides = savedSplit.sides || []
        for (var i = 0; i < sides.length; i++) {
            if (sides[i].uuid && sides[i].uuid !== localHost && sides[i].app) {
                apps[sides[i].uuid] = sides[i].app
            }
        }
        return apps
    }

    // A side's saved values, or for a new profile the context menu's host on the first side
    function savedSide(side)
    {
        if (side === 0 && initialUuid !== "") {
            return { uuid: initialUuid, app: initialAppName }
        }
        return (savedSplit.sides || [])[side] || {}
    }

    // The split command's arguments after "split", with each host by UUID, or by name to
    // show (a name is easier to read, and the command line takes either)
    function splitArguments(byName)
    {
        var sides = [side0, side1]
        var args = []
        for (var i = 0; i < 2; i++) {
            if (sides[i].local) {
                args.push(localHost, byName ? sides[i].gameCommandName : sides[i].gameId)
                continue
            }
            args.push(byName && sides[i].host !== null ? sides[i].host.name : sides[i].uuid, sides[i].chosenApp)
        }
        args.push("--layout", horizontal ? "horizontal" : "vertical")
        for (var j = 0; j < 2; j++) {
            var panel = sides[j]
            var n = j + 1
            if (panel.audioDevice !== "") {
                args.push("--audio-device" + n, panel.audioDevice)
            }
            if (panel.audioOutput !== "all") {
                args.push("--audio-output" + n, panel.audioOutput)
            }
            if (panel.local) {
                if (panel.gameArguments !== "") {
                    args.push("--local-args=" + panel.gameArguments)
                }
                if (panel.gameScripts.before) {
                    args.push("--local-before", panel.gameScripts.before)
                    if (panel.gameScripts.beforeArguments) {
                        args.push("--local-before-args=" + panel.gameScripts.beforeArguments)
                    }
                }
                if (panel.gameScripts.after) {
                    args.push("--local-after", panel.gameScripts.after)
                    if (panel.gameScripts.afterArguments) {
                        args.push("--local-after-args=" + panel.gameScripts.afterArguments)
                    }
                }
                if (panel.restartSteam) {
                    args.push("--restart-steam")
                }
                continue
            }
            if (panel.streamHeight > 0 && panel.streamHeight !== halfSize.height) {
                args.push("--height" + n, "" + panel.streamHeight)
            }
            args.push("--fps" + n, "" + panel.fps,
                      "--video-codec" + n, panel.codecName,
                      "--bitrate" + n, "" + panel.bitrateKbps)
            if (panel.sendsGame) {
                args.push("--launch-arg" + n, panel.hostGame.plugin + ".game=" +
                                              (byName ? panel.hostGameCommandName : panel.hostGame.id))
            }
        }
        // As options, so they win over the settings the streams read
        args.push("--video-send-rate=" + sendRate(), "--video-fec=" + fecPercentage(),
                  "--stats-overlay", statsMode())
        return args
    }

    // Quoted for a Windows command line
    function quoteArgument(arg)
    {
        // Braces mean something to PowerShell
        if (arg !== "" && !/[\s"{}]/.test(arg)) {
            return arg
        }
        return '"' + arg.replace(/"/g, '\\"') + '"'
    }

    // The command that starts this split screen, to copy
    readonly property string commandLine: {
        var parts = [quoteArgument(SplitSetup.getProgramPath()), "split"]
        var args = splitArguments(true)
        for (var i = 0; i < args.length; i++) {
            parts.push(quoteArgument(args[i]))
        }
        if (Screen.virtualX !== 0 || Screen.virtualY !== 0) {
            parts.push("--display-origin", Screen.virtualX + "," + Screen.virtualY)
        }
        return parts.join(" ")
    }

    // The gamepad's Start button
    function gamepadStart()
    {
        startSplit()
    }

    // What's chosen on the page, to save
    function currentSplit()
    {
        var sides = [side0, side1]
        var savedSides = []
        for (var i = 0; i < 2; i++) {
            var panel = sides[i]
            savedSides.push({
                uuid: panel.uuid,
                // While it's a game on this PC, the app and settings are the last stream's
                app: panel.wantedApp,
                game: panel.gameId,
                gameArguments: panel.gameArguments,
                restartSteam: panel.restartSteamChecked,
                scripts: panel.gameScripts,
                height: panel.streamHeight === halfSize.height ? 0 : panel.streamHeight,
                fps: panel.fps,
                codec: panel.codecName,
                bitrate: panel.bitrateKbps,
                audioDevice: panel.audioDevice,
                audioOutput: panel.audioOutput,
                hostGame: panel.hostGame !== null ? panel.hostGame : {},
                match: panel.matchSettings
            })
        }
        return {
            sides: savedSides,
            layout: horizontal ? "horizontal" : "vertical",
            sendRate: sendRate(),
            fec: fecPercentage(),
            stats: statsMode()
        }
    }

    // The profile on the page, empty until it's saved
    property string profileId: initialProfileId
    property string profileName: savedProfile.name || ""

    // What's on the page as text, without what the hosts tell us about their games, and that as it
    // opened or was last saved (empty until it has opened)
    readonly property string currentText: {
        var split = currentSplit()
        for (var i = 0; i < split.sides.length; i++) {
            var game = split.sides[i].hostGame
            split.sides[i].hostGame = game.plugin ? game.plugin + "/" + game.id : ""
        }
        return JSON.stringify(split)
    }
    property string keptText: ""

    readonly property bool changed: keptText !== "" && (currentText !== keptText || nameField.text !== profileName)

    // Saving doesn't need the hosts to be online, as starting does
    readonly property bool complete: side0.complete && side1.complete
    readonly property bool canSave: complete && !nameTaken

    // For a name that's left empty
    readonly property string suggestedName: complete ? SplitSetup.getFreeName(side0.shortName + " + " + side1.shortName, profileId) : ""
    readonly property bool nameTaken: SplitSetup.cleanName(nameField.text) !== "" && SplitSetup.isNameTaken(nameField.text, profileId)

    function save()
    {
        if (!canSave) {
            return
        }

        // An app that came up by itself counts as chosen now
        var sides = [side0, side1]
        var savedSides = []
        for (var i = 0; i < 2; i++) {
            if (!sides[i].local) {
                sides[i].wantedApp = sides[i].chosenApp
            }
            savedSides.push({ uuid: sides[i].uuid, host: sides[i].hostName, title: sides[i].title })
        }

        var saved = SplitSetup.saveProfile({
            id: profileId,
            name: SplitSetup.cleanName(nameField.text) !== "" ? nameField.text : suggestedName,
            args: splitArguments(false),
            split: currentSplit(),
            sides: savedSides
        })
        profileId = saved.id
        profileName = saved.name
        nameField.text = saved.name
        keptText = currentText
    }

    // For main.qml, before it goes back: whether we stay to ask about unsaved changes
    property bool leaving: false
    function holdBack()
    {
        if (leaving || !changed) {
            return false
        }
        leaveDialog.open()
        return true
    }

    function leave()
    {
        leaving = true
        window.goBack()
    }

    NavigableMessageDialog {
        id: leaveDialog
        text: splitPage.canSave ? qsTr("Save the changes to this split screen?") :
              splitPage.nameTaken ? qsTr("Another split screen has this name, so this one can't be saved. Leave without saving?") :
                                    qsTr("This split screen isn't finished, so it can't be saved. Leave without saving?")
        imageSrc: "qrc:/res/baseline-help_outline-24px.svg"
        standardButtons: splitPage.canSave ? Dialog.Save | Dialog.Discard | Dialog.Cancel : Dialog.Discard | Dialog.Cancel
        onAccepted: {
            splitPage.save()
            splitPage.leave()
        }
        onDiscarded: {
            close()
            splitPage.leave()
        }
    }

    // As it is on the page, saved or not
    function startSplit()
    {
        startError = ""
        if (ready && !window.startSplitScreen(splitArguments(false))) {
            startError = qsTr("The split screen couldn't start.")
        }
    }

    function sendRate()
    {
        return sendRateComboBox.currentIndex === 0 ? 0 : Math.round(sendRateSlider.value / 50) * 50
    }

    function fecPercentage()
    {
        return fecComboBox.currentIndex === 0 ? -1 : (fecComboBox.currentIndex === 1 ? 0 : Math.round(fecSlider.value))
    }

    function statsMode()
    {
        return statsModes[Math.max(0, statsComboBox.currentIndex)].name
    }

    StackView.onActivated: {
        SdlGamepadKeyNavigation.setUiNavMode(true)
        if (!splitPage.Window.activeFocusItem || !isDescendant(splitPage.Window.activeFocusItem)) {
            side0.focusFirst()
        }
        if (keptText === "") {
            keptText = currentText
        }
    }

    StackView.onDeactivating: {
        SdlGamepadKeyNavigation.setUiNavMode(false)
    }

    function isDescendant(item)
    {
        while (item) {
            if (item === splitPage) {
                return true
            }
            item = item.parent
        }
        return false
    }

    // The page's two columns: the sides, and under them the settings for both beside Start
    readonly property var columnPairs: [[side0, side1], [bothSidesColumn, startColumn]]

    // The last move between the columns, to go back to the same control
    property Item switchedFrom: null
    property Item switchedTo: null

    // Which column an item is in, as [pair, 0 or 1], or null
    function columnOf(item)
    {
        for (; item; item = item.parent) {
            for (var i = 0; i < columnPairs.length; i++) {
                var index = columnPairs[i].indexOf(item)
                if (index >= 0) {
                    return [i, index]
                }
            }
        }
        return null
    }

    // Moves the focus to the control across from it in the other column
    function moveToColumn(right)
    {
        var item = Window.activeFocusItem
        var from = columnOf(item)
        if (!from || from[1] === (right ? 1 : 0)) {
            return
        }

        var y = item.mapToItem(contentItem, 0, item.height / 2).y
        var best = null
        var bestDistance = 0
        // Bounded in case the focus chain never comes back to it
        for (var next = item.nextItemInFocusChain(true), i = 0;
             next && next !== item && i < 1000;
             next = next.nextItemInFocusChain(true), i++) {
            var column = columnOf(next)
            if (!column || column[0] !== from[0] || column[1] === from[1]) {
                continue
            }
            if (item === switchedTo && next === switchedFrom) {
                best = next
                break
            }
            var distance = Math.abs(next.mapToItem(contentItem, 0, next.height / 2).y - y)
            if (!best || distance < bestDistance - 1) {
                best = next
                bestDistance = distance
            }
        }

        if (best) {
            best.forceActiveFocus(Qt.TabFocus)
            switchedFrom = item
            switchedTo = best
        }
    }

    // For the controls that don't use left and right themselves
    Keys.onLeftPressed: moveToColumn(false)
    Keys.onRightPressed: moveToColumn(true)

    // As the settings page's bitrate slider: with a gamepad, left and right only move it while A
    // (a step) or X (a bigger one) is held. Otherwise they move between the columns, as
    // elsewhere on the page. The keyboard's arrow keys move it as usual.
    component GamepadSlider: Slider {
        property real coarseStep: stepSize
        property bool gamepadAdjustHeld: false
        property bool gamepadCoarseHeld: false

        onActiveFocusChanged: {
            if (!activeFocus) {
                gamepadAdjustHeld = false
                gamepadCoarseHeld = false
            }
        }

        // An event that isn't accepted goes on to the Slider's own handling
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
                if (gamepadAdjustHeld || gamepadCoarseHeld) {
                    var step = gamepadCoarseHeld ? coarseStep : stepSize
                    value = Math.min(Math.max(value + (forward ? step : -step), from), to)
                    moved()
                }
                else {
                    splitPage.moveToColumn(forward)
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

    // A PowerShell script to run around a local game, with its arguments
    component ScriptRow: RowLayout {
        id: scriptRow
        property string path: ""
        property string description: ""
        property real buttonWidth: 200
        readonly property string arguments: path !== "" ? scriptArgsField.text.trim() : ""

        function load(scriptPath, scriptArguments)
        {
            path = scriptPath || ""
            scriptArgsField.text = scriptArguments || ""
        }

        spacing: 10
        Layout.fillWidth: true

        Button {
            id: scriptButton
            Layout.maximumWidth: scriptRow.buttonWidth
            // A single & would underline the next letter instead
            text: scriptRow.path !== "" ? scriptRow.path.replace(/^.*[\\/]/, "").replace(/&/g, "&&") : qsTr("None")
            onClicked: {
                fileDialogLoader.scriptRow = scriptRow
                fileDialogLoader.item.openForScript()
            }
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()

            ToolTip.delay: 1000
            ToolTip.timeout: 10000
            ToolTip.visible: hovered
            ToolTip.text: scriptRow.path !== "" ? scriptRow.path + "\n" + scriptRow.description : scriptRow.description
        }
        TextField {
            id: scriptArgsField
            visible: scriptRow.path !== ""
            Layout.fillWidth: true
            placeholderText: qsTr("Arguments")

            // As for the game's arguments
            Keys.onPressed: function(event) {
                event.accepted = SdlGamepadKeyNavigation.isSendingKey() &&
                        (event.key === Qt.Key_Left || event.key === Qt.Key_Right)
                if (event.accepted) {
                    splitPage.moveToColumn(event.key === Qt.Key_Right)
                }
            }

            ToolTip.delay: 1000
            ToolTip.timeout: 10000
            ToolTip.visible: hovered
            ToolTip.text: qsTr("The script's arguments, as typed in PowerShell. {width} and {height} become the size of the game's half in pixels.")
        }
        Button {
            visible: scriptRow.path !== ""
            text: qsTr("Remove")
            onClicked: {
                scriptButton.forceActiveFocus()
                scriptRow.load("", "")
            }
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
        }
    }

    // Keeps the control with the focus in view
    Connections {
        target: splitPage.Window
        function onActiveChanged() {
            if (splitPage.Window.active) {
                splitPage.canHideGamepads = SplitSetup.canHideGamepads()
                splitPage.hasGameInput = SplitSetup.hasGameInput()
                // The audio device may be another one now
                side0.fillAudioDevices()
                side0.fillAudioOutputs()
                side1.fillAudioDevices()
                side1.fillAudioOutputs()
            }
        }
        function onActiveFocusItemChanged() {
            var item = splitPage.Window.activeFocusItem
            if (!item || !splitPage.isDescendant(item)) {
                return
            }
            var top = item.mapToItem(splitPage.contentItem, 0, 0).y
            if (top < splitPage.contentY) {
                splitPage.contentY = Math.max(0, top - 20)
            }
            else if (top + item.height > splitPage.contentY + splitPage.height) {
                splitPage.contentY = Math.min(splitPage.contentHeight - splitPage.height,
                                              top + item.height - splitPage.height + 20)
            }
        }
    }

    Component.onCompleted: {
        // For the displays' refresh rates
        SystemProperties.refreshDisplays()
        side0.load(savedSide(0))
        side1.load(savedSide(1))
    }

    // Each host's state, to say why a side can't start
    Instantiator {
        id: hostInfo
        model: splitPage.computerModel
        delegate: QtObject {
            readonly property string name: model.name
            readonly property bool online: model.online
            readonly property bool paired: model.paired
            readonly property bool wakeable: model.wakeable
            readonly property bool statusUnknown: model.statusUnknown
            readonly property bool serverSupported: model.serverSupported
        }

        // The model's indexes move when PCs come and go
        onCountChanged: {
            side0.findHost()
            side1.findHost()
        }
    }

    // QtQuick.Dialogs' file dialog, where there is one (Qt 6)
    Loader {
        id: fileDialogLoader
        property var panel: null
        property var scriptRow: null
        source: SplitSetup.canPlayLocally() ? "qrc:/gui/GameFileDialog.qml" : ""
    }

    Connections {
        target: fileDialogLoader.item
        ignoreUnknownSignals: true
        function onChosen(file) {
            fileDialogLoader.panel.addGame(file)
        }
        function onScriptChosen(file) {
            fileDialogLoader.scriptRow.path = SplitSetup.getFilePath(file)
        }
    }

    GameChooser {
        id: gameChooser
        property var panel: null

        function openForPanel(sidePanel)
        {
            panel = sidePanel
            games = sidePanel.hostGames
            hostName = sidePanel.host.name
            // Try again after a failure
            if (games.state === "failed") {
                games.load(ComputerManager, sidePanel.uuid, sidePanel.appId, false)
            }
            openFor(sidePanel.hostGame !== null ? sidePanel.hostGame.plugin : "",
                    sidePanel.hostGame !== null ? sidePanel.hostGame.id : "")
        }

        onChosen: function(game) { panel.hostGame = game }
        onCleared: panel.hostGame = null
        onRefreshRequested: games.load(ComputerManager, panel.uuid, panel.appId, true)
        // After the dialog's own, which gives the page the focus
        onClosed: Qt.callLater(panel.focusGame)
    }

    component SidePanel: ColumnLayout {
        id: panel

        property int side
        property var other
        property string uuid: ""
        readonly property int computerIndex: hostInfo.count >= 0 ? splitPage.computerIndexOf(uuid) : -1
        readonly property var host: computerIndex >= 0 ? hostInfo.objectAt(computerIndex) : null
        property AppModel appModel: null
        property string wantedApp: ""
        // What saving and showing it need, which an offline host still has
        readonly property string chosenApp: appName !== "" ? appName : wantedApp
        readonly property bool complete: local ? game !== null : uuid !== "" && uuid !== other.uuid && chosenApp !== ""
        readonly property string hostName: local ? qsTr("This PC") : host !== null ? host.name : savedHostName
        property string savedHostName: ""
        readonly property string title: local ? (game !== null ? game.name : "") : sendsGame ? hostGame.name : chosenApp
        readonly property string shortName: local ? title : hostName
        readonly property string appName: appComboBox.currentIndex >= 0 ? appComboBox.currentText : ""
        property string runningApp: ""
        property int streamHeight: 0
        property int fps: StreamingPreferences.fps
        property string codecName: "auto"
        property int bitrateKbps: StreamingPreferences.bitrateKbps
        // The audio device this side plays on, or empty for the default one, and the speakers of
        // it (see SplitSetup.getAudioDevices() and getAudioOutputs())
        property string audioDevice: ""
        property string audioOutput: "all"

        // The game the host starts in place of the app, as a map with its plugin, id, name and
        // library, or null for none
        property var hostGame: null
        property HostGamesModel hostGames: HostGamesModel {
            onStateChanged: panel.checkHostGame()
            onLibrariesChanged: panel.checkHostGame()
        }
        // Which plugins have games depends on the app
        readonly property int appId: appModel !== null && appName !== "" ? appModel.getAppId(appComboBox.currentIndex) : 0
        readonly property string gamesFrom: !local && appId !== 0 && host !== null && host.online && host.paired ? uuid + "/" + appId : ""
        onGamesFromChanged: {
            if (gamesFrom !== "") {
                hostGames.load(ComputerManager, uuid, appId, false)
            }
            else {
                hostGames.clear()
            }
        }
        // Not once the host said it has no games to start, which the row then shows instead (or
        // isn't there at all, for a host that can't start any)
        readonly property bool hostHasGames: hostGames.state !== "unsupported" && !(hostGames.state === "ready" && hostGames.libraries.length === 0)
        readonly property bool sendsGame: hostGame !== null && hostHasGames
        readonly property bool hostGameMissing: {
            if (!sendsGame || hostGames.state !== "ready") {
                return false
            }
            for (var i = 0; i < hostGames.libraries.length; i++) {
                var library = hostGames.libraries[i]
                if (library.plugin === hostGame.plugin) {
                    // Without a list there's no telling
                    return library.status === "ok" && hostGames.find(hostGame.plugin, hostGame.id).id === undefined
                }
            }
            return true
        }
        readonly property string hostGameCommandName: sendsGame && hostGames.libraries.length >= 0 ? hostGames.commandName(hostGame.plugin, hostGame.id) : ""

        // A game on this PC rather than a stream. The games are only looked for once one is.
        readonly property bool local: uuid === splitPage.localHost
        property string gameId: ""
        property var games: []
        readonly property var game: {
            for (var i = 0; i < games.length; i++) {
                if (games[i].id === gameId) {
                    return games[i]
                }
            }
            return null
        }
        readonly property string gameArguments: game !== null && game.takesArguments ? gameArgsField.text.trim() : ""
        readonly property bool restartSteam: local && restartSteamCheckBox.visible && restartSteamCheckBox.checked
        readonly property var gameScripts: ({
            before: beforeScriptRow.path,
            beforeArguments: beforeScriptRow.arguments,
            after: afterScriptRow.path,
            afterArguments: afterScriptRow.arguments
        })
        property alias restartSteamChecked: restartSteamCheckBox.checked
        // A program goes by its path, and the others by name
        readonly property string gameCommandName: game === null ? "" : (/\.exe$/i.test(gameId) ? gameId : game.name)

        // The second side can take the first side's stream settings, and keeps them in step
        property bool matchSettings: false
        readonly property bool following: side === 1 && matchSettings && !local && !other.local
        onFollowingChanged: {
            if (following) {
                copyFromOther()
            }
        }
        onLocalChanged: {
            if (local) {
                loadGames()
            }
        }

        // The width of the labels in front of the controls, the widest of them
        readonly property real labelWidth: launchArgsLabel.implicitWidth

        // Empty when this side can start
        readonly property string status: {
            if (local) {
                return game === null ? qsTr("Choose a game.") : ""
            }
            if (uuid === "") {
                return qsTr("Choose a host.")
            }
            if (host === null) {
                return qsTr("%1 isn't in the PC list any more.").arg(savedHostName)
            }
            if (uuid === other.uuid) {
                return qsTr("Both sides have the same host. A host streams one session at a time.")
            }
            if (host.statusUnknown) {
                return qsTr("Looking for %1...").arg(host.name)
            }
            if (!host.online) {
                return qsTr("%1 is offline.").arg(host.name)
            }
            if (!host.paired) {
                return qsTr("%1 isn't paired. Pair it from the PC list first.").arg(host.name)
            }
            if (!host.serverSupported) {
                return qsTr("This version of Moonlight can't stream from %1.").arg(host.name)
            }
            if (appName === "") {
                return qsTr("Choose an app.")
            }
            if (hostGameMissing) {
                return qsTr("%1 can't be started with this app. Choose another game, or none.").arg(hostGame.name)
            }
            return ""
        }

        // Whether that's just something not chosen yet, which the lists show themselves
        readonly property bool unchosen: local ? game === null : uuid === "" ||
                                                                   (host !== null && host.online && host.paired && host.serverSupported && appName === "")

        readonly property bool searching: !local && host !== null && host.statusUnknown

        // What to know about the host, beside it
        readonly property string notice: {
            if (status !== "") {
                return unchosen ? "" : status
            }
            return !local && runningApp !== "" && runningApp !== appName ?
                        qsTr("%1 is running there. Starting asks to quit it.").arg(runningApp) : ""
        }

        // Where the audio settings start
        readonly property real audioTop: audioGrid.y

        spacing: 10
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        Layout.alignment: Qt.AlignTop

        function focusGame()
        {
            hostGameButton.forceActiveFocus(Qt.TabFocus)
        }

        function focusFirst()
        {
            hostComboBox.forceActiveFocus(Qt.TabFocus)
        }

        // What the host list offers: this PC, the PCs that are online and paired, and the one
        // chosen whatever its state. Not what the other side has: a host can't stream to both,
        // and one side at least has to stream.
        readonly property var hostChoices: {
            var choices = []
            if (SplitSetup.canPlayLocally() && !other.local) {
                choices.push({ uuid: splitPage.localHost, text: qsTr("This PC") })
            }
            var listed = local
            for (var i = 0; i < hostInfo.count; i++) {
                var candidate = hostInfo.objectAt(i)
                var candidateUuid = splitPage.computerModel.getComputerUuid(i)
                if (!candidate) {
                    continue
                }
                if (candidateUuid === uuid) {
                    listed = true
                    choices.push({ uuid: uuid, text: candidate.name })
                }
                else if (candidate.online && candidate.paired && candidateUuid !== other.uuid) {
                    choices.push({ uuid: candidateUuid, text: candidate.name })
                }
            }
            // Saved, and deleted from the PC list since
            if (!listed && savedHostName !== "") {
                choices.push({ uuid: uuid, text: savedHostName })
            }
            return choices
        }
        property string filledHosts: ""
        onHostChoicesChanged: fillHosts()
        Component.onCompleted: fillHosts()

        function fillHosts()
        {
            // The hosts' states update all the time, mostly to what they were
            var hosts = JSON.stringify([uuid, hostChoices])
            if (hosts === filledHosts) {
                return
            }
            filledHosts = hosts

            hostModel.clear()
            var selected = -1
            for (var i = 0; i < hostChoices.length; i++) {
                hostModel.append(hostChoices[i])
                if (hostChoices[i].uuid === uuid) {
                    selected = i
                }
            }
            hostComboBox.currentIndex = selected
            hostComboBox.recalculateWidth()
        }

        function chooseHost(hostUuid)
        {
            if (uuid === hostUuid) {
                return
            }
            uuid = hostUuid
            if (local) {
                loadApps(-1)
                return
            }
            wantedApp = splitPage.hostApps[hostUuid] || ""
            hostGame = null
            loadApps(splitPage.computerIndexOf(hostUuid))
        }

        // Takes the other side's resolution, frame rate, codec and bitrate
        function copyFromOther()
        {
            streamHeight = other.streamHeight
            fps = other.fps
            codecName = other.codecName
            bitrateKbps = other.bitrateKbps
            fillHeights()
            fillFrameRates()
            codecComboBox.select()
            bitrateSlider.value = bitrateKbps
        }

        function load(saved)
        {
            if (saved.game) {
                gameOptions[saved.game] = { arguments: saved.gameArguments, restartSteam: saved.restartSteam, scripts: saved.scripts }
            }
            gameId = saved.game || ""
            var savedSides = splitPage.savedProfile.sides || []
            savedHostName = savedSides[side] ? savedSides[side].host : ""
            uuid = saved.uuid === splitPage.localHost && !SplitSetup.canPlayLocally() ? "" : (saved.uuid || "")
            wantedApp = saved.app || ""
            streamHeight = saved.height || 0
            fps = saved.fps || StreamingPreferences.fps
            var codec = saved.codec
            if (!codec) {
                codec = "auto"
                for (var i = 0; i < splitPage.codecs.length; i++) {
                    if (splitPage.codecs[i].val === StreamingPreferences.videoCodecConfig) {
                        codec = splitPage.codecs[i].name
                    }
                }
            }
            codecName = codec
            bitrateKbps = saved.bitrate || StreamingPreferences.bitrateKbps
            audioDevice = saved.audioDevice || ""
            audioOutput = saved.audioOutput || "all"
            hostGame = saved.hostGame && saved.hostGame.plugin ? saved.hostGame : null
            matchSettings = side === 1 && (saved.match === undefined || saved.match)

            fillHeights()
            fillFrameRates()
            fillAudioDevices()
            fillAudioOutputs()
            codecComboBox.select()
            bitrateSlider.value = bitrateKbps
            if (following) {
                copyFromOther()
            }
            findHost()
        }

        // Brings the game up to date with the host's list, such as one saved by name
        function checkHostGame()
        {
            if (hostGame !== null && hostGames.state === "ready") {
                var found = hostGames.find(hostGame.plugin, hostGame.id)
                if (found.id !== undefined && (found.id !== hostGame.id || found.name !== hostGame.name || found.library !== hostGame.library)) {
                    hostGame = found
                }
            }
        }

        // The options of each game chosen while the page is open, by its ID, to go back to one
        property var gameOptions: ({})

        function keepGameOptions()
        {
            if (game !== null) {
                gameOptions[gameId] = { arguments: gameArguments, restartSteam: restartSteamChecked, scripts: gameScripts }
            }
        }

        // With this game chosen, or the one there is
        function loadGames(id)
        {
            keepGameOptions()
            if (id) {
                gameId = id
            }
            games = SplitSetup.getLocalGames()
            gameModel.clear()
            var selected = -1
            for (var i = 0; i < games.length; i++) {
                gameModel.append({ text: games[i].name })
                if (games[i].id === gameId) {
                    selected = i
                }
            }
            if (fileDialogLoader.status === Loader.Ready) {
                gameModel.append({ text: qsTr("Add a game...") })
            }
            selectGame(selected < 0 && games.length > 0 ? 0 : selected)
        }

        function selectGame(index)
        {
            gameId = index >= 0 ? games[index].id : ""
            var options = gameOptions[gameId] || {}
            var scripts = options.scripts || {}
            gameArgsField.text = options.arguments || ""
            restartSteamCheckBox.checked = options.restartSteam !== undefined ? options.restartSteam
                                                                              : index >= 0 && games[index].usesSteamInput
            beforeScriptRow.load(scripts.before, scripts.beforeArguments)
            afterScriptRow.load(scripts.after, scripts.afterArguments)
            gameComboBox.currentIndex = index
            gameComboBox.recalculateWidth()
        }

        function addGame(file)
        {
            var id = SplitSetup.addLocalGame(file)
            if (id !== "") {
                loadGames(id)
            }
        }

        // Selects this side's host in the list, and loads its apps
        function findHost()
        {
            var index = splitPage.computerIndexOf(uuid)
            if (appModel === null || appModel.getComputerUuid() !== uuid) {
                loadApps(index)
            }
        }

        function loadApps(index)
        {
            if (appModel !== null) {
                appComboBox.model = null
                appModel.destroy()
                appModel = null
            }
            runningApp = ""
            if (index < 0) {
                return
            }

            // Without making it the PC that opens at start
            appModel = Qt.createQmlObject('import AppModel 1.0; AppModel {}', panel, '')
            appModel.initialize(ComputerManager, index, false, false)
            appComboBox.model = appModel
            selectApp()
        }

        // The app asked for, or the running one, or the first
        function selectApp()
        {
            if (appModel === null) {
                return
            }
            runningApp = appModel.getRunningAppName()
            var index = wantedApp !== "" ? appComboBox.find(wantedApp) : -1
            if (index < 0 && runningApp !== "") {
                index = appComboBox.find(runningApp)
            }
            if (index < 0 && appComboBox.count > 0) {
                index = 0
            }
            appComboBox.currentIndex = index
            appComboBox.recalculateWidth()
        }

        function fillHeights()
        {
            heightModel.clear()
            var selected = -1
            for (var i = 0; i < splitPage.heights.length; i++) {
                var h = splitPage.heights[i]
                var isNative = h === splitPage.halfSize.height
                heightModel.append({ text: isNative ? qsTr("%1p (native)").arg(h) : qsTr("%1p").arg(h), value: h })
                if (h === streamHeight || (selected < 0 && isNative && streamHeight <= 0)) {
                    selected = i
                }
            }
            if (selected < 0) {
                // Not listed for this display: its half's own
                for (var j = 0; j < heightModel.count; j++) {
                    if (heightModel.get(j).value === splitPage.halfSize.height) {
                        selected = j
                    }
                }
            }
            heightComboBox.currentIndex = selected
            streamHeight = selected >= 0 ? heightModel.get(selected).value : 0
            heightComboBox.recalculateWidth()
        }

        function fillAudioDevices()
        {
            if (!audioDeviceComboBox.popup.visible) {
                fillAudioList(audioDeviceComboBox, audioDeviceModel, SplitSetup.getAudioDevices(audioDevice), audioDevice)
            }
        }

        function fillAudioOutputs()
        {
            if (!audioComboBox.popup.visible) {
                fillAudioList(audioComboBox, audioModel, SplitSetup.getAudioOutputs(audioDevice, audioOutput), audioOutput)
            }
        }

        function fillAudioList(comboBox, model, items, value)
        {
            var selected = 0
            model.clear()
            for (var i = 0; i < items.length; i++) {
                model.append(items[i])
                if (items[i].value === value) {
                    selected = i
                }
            }
            comboBox.currentIndex = selected
            comboBox.recalculateWidth()
        }

        function fillFrameRates()
        {
            fpsModel.clear()
            var rates = splitPage.frameRates()
            if (rates.indexOf(fps) < 0) {
                rates.push(fps)
                rates.sort(function(a, b) { return a - b })
            }
            for (var i = 0; i < rates.length; i++) {
                fpsModel.append({ text: qsTr("%1 FPS").arg(rates[i]), value: rates[i] })
                if (rates[i] === fps) {
                    fpsComboBox.currentIndex = i
                }
            }
            fpsComboBox.recalculateWidth()
        }

        Connections {
            target: splitPage
            function onHeightsChanged() {
                panel.fillHeights()
            }
        }

        Connections {
            target: panel.following ? panel.other : null
            ignoreUnknownSignals: true
            function onStreamHeightChanged() {
                panel.copyFromOther()
            }
            function onFpsChanged() {
                panel.copyFromOther()
            }
            function onCodecNameChanged() {
                panel.copyFromOther()
            }
            function onBitrateKbpsChanged() {
                panel.copyFromOther()
            }
        }

        Connections {
            target: panel.appModel
            ignoreUnknownSignals: true
            function onModelReset() {
                panel.selectApp()
            }
            function onRowsInserted() {
                panel.selectApp()
            }
            function onDataChanged() {
                panel.runningApp = panel.appModel.getRunningAppName()
            }
        }

        Label {
            text: splitPage.horizontal ? (side === 0 ? qsTr("Top side") : qsTr("Bottom side"))
                                       : (side === 0 ? qsTr("Left side") : qsTr("Right side"))
            // As the settings page's section titles
            font.pointSize: 12
            color: "skyblue"
        }

        GridLayout {
            columns: 2
            columnSpacing: 10
            rowSpacing: 5
            Layout.fillWidth: true

            Label {
                Layout.preferredWidth: panel.labelWidth
                text: qsTr("Host")
            }
            RowLayout {
                Layout.fillWidth: true

                AutoResizingComboBox {
                    id: hostComboBox
                    model: ListModel { id: hostModel }
                    textRole: "text"
                    displayText: currentIndex >= 0 ? currentText :
                                 splitPage.anyHostAvailable ? qsTr("Choose a host") : qsTr("No paired hosts are online")
                    maximumWidth: panel.width * 0.6
                    onActivated: panel.chooseHost(hostModel.get(currentIndex).uuid)
                    onDisplayTextChanged: recalculateWidth()
                }

                Image {
                    visible: panel.notice !== "" && !panel.searching
                    source: "qrc:/res/baseline-warning-24px.svg"
                    sourceSize.width: 24
                    sourceSize.height: 24
                    Layout.leftMargin: 5
                }
                // There without a text too: it takes the rest of the row, without which the whole
                // side would only be as wide as its controls
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: panel.notice
                    color: panel.searching ? "white" : "#ffb74d"
                }
            }

            Label {
                Layout.preferredWidth: panel.labelWidth
                text: panel.local ? qsTr("Game") : qsTr("App")
            }
            AutoResizingComboBox {
                id: gameComboBox
                visible: panel.local
                model: ListModel { id: gameModel }
                textRole: "text"
                displayText: currentIndex >= 0 ? currentText : qsTr("No games")
                maximumWidth: panel.width * 0.6
                onActivated: {
                    if (currentIndex < panel.games.length) {
                        panel.keepGameOptions()
                        panel.selectGame(currentIndex)
                        return
                    }

                    // Add a game, keeping the one there is until it's chosen
                    var index = -1
                    for (var i = 0; i < panel.games.length; i++) {
                        if (panel.games[i].id === panel.gameId) {
                            index = i
                        }
                    }
                    currentIndex = index
                    fileDialogLoader.panel = panel
                    fileDialogLoader.item.open()
                }
            }
            AutoResizingComboBox {
                id: appComboBox
                visible: !panel.local
                textRole: "name"
                displayText: currentIndex >= 0 ? (currentText === panel.runningApp ? qsTr("%1 (running)").arg(currentText) : currentText)
                                               : qsTr("No apps")
                maximumWidth: panel.width * 0.6
                onActivated: {
                    panel.wantedApp = currentText
                    splitPage.hostApps[panel.uuid] = currentText
                }
                onDisplayTextChanged: recalculateWidth()
            }

            // Not for a host that can't start games: other Sunshine versions and GFE
            Label {
                visible: hostGameRow.visible
                Layout.preferredWidth: panel.labelWidth
                text: qsTr("Game")
            }
            RowLayout {
                id: hostGameRow
                visible: !panel.local && panel.hostGames.state !== "unsupported"
                spacing: 10
                Layout.fillWidth: true

                Button {
                    id: hostGameButton
                    visible: panel.hostHasGames
                    enabled: panel.gamesFrom !== ""
                    Layout.maximumWidth: panel.width * 0.6
                    // A single & would underline the next letter instead
                    text: panel.hostGame !== null ? panel.hostGame.name.replace(/&/g, "&&") : qsTr("None")
                    onClicked: gameChooser.openForPanel(panel)
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()

                    ToolTip.delay: 1000
                    ToolTip.timeout: 5000
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Starts a game on the host in place of the app. The stream ends when the game does.")
                }
                Label {
                    visible: hostGameButton.visible && panel.hostGame !== null && text !== ""
                    text: panel.hostGame !== null ? panel.hostGame.library : ""
                    opacity: 0.6
                }
                Label {
                    visible: !hostGameButton.visible
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    opacity: 0.8
                    text: qsTr("No game plugin is on for this app. Turn on Steam or Playnite under Plugins in the host's Sunshine.")
                }
            }

            // The stream settings, which the second side can take from the first
            SettingsGroupBox {
                id: streamGroup
                visible: !panel.local
                Layout.columnSpan: 2
                Layout.fillWidth: true
                Layout.bottomMargin: 5

                label: Item {
                    x: streamGroup.leftPadding
                    width: streamGroup.availableWidth
                    readonly property bool canMatch: panel.side === 1 && !panel.other.local
                    implicitWidth: !canMatch ? streamTitle.implicitWidth : matchCheckBox.implicitWidth
                    implicitHeight: matchCheckBox.implicitHeight

                    Label {
                        id: streamTitle
                        visible: !parent.canMatch
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Video settings")
                        // A title for the group, like the checkbox's on the other side
                        font.bold: true
                    }

                    CheckBox {
                        id: matchCheckBox
                        visible: parent.canMatch
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: 0
                        font.bold: true
                        text: splitPage.horizontal ? qsTr("Match the top side's settings") : qsTr("Match the left side's settings")
                        checked: panel.matchSettings
                        // However it's changed (a click, a key, accessibility)
                        onCheckedChanged: {
                            if (panel.matchSettings !== checked) {
                                panel.matchSettings = checked
                                if (checked) {
                                    panel.copyFromOther()
                                }
                            }
                        }
                        Keys.onReturnPressed: toggle()
                        Keys.onEnterPressed: toggle()

                        ToolTip.delay: 1000
                        ToolTip.timeout: 5000
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Uses the same resolution, frame rate, codec and bitrate as the other side, and follows its changes.")
                    }
                }

                GridLayout {
                    id: streamGrid
                    // Its own width, not the group's, which it would share out among the columns
                    columns: 2
                    columnSpacing: 10
                    rowSpacing: 5

                    Label {
                        // So the controls line up with the ones outside the group
                        Layout.preferredWidth: panel.labelWidth - streamGroup.leftPadding
                        text: qsTr("Resolution")
                    }
                    AutoResizingComboBox {
                        id: heightComboBox
                        enabled: !panel.following
                        model: ListModel { id: heightModel }
                        textRole: "text"
                        maximumWidth: panel.width * 0.6
                        onActivated: panel.streamHeight = heightModel.get(currentIndex).value

                        ToolTip.delay: 1000
                        ToolTip.timeout: 5000
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("The stream's height. Its width keeps the shape of its half of the display (%1x%2). Anything but native is scaled to fit.")
                                          .arg(splitPage.halfSize.width).arg(splitPage.halfSize.height)
                    }

                    Label {
                        text: qsTr("Frame rate")
                    }
                    AutoResizingComboBox {
                        id: fpsComboBox
                        enabled: !panel.following
                        model: ListModel { id: fpsModel }
                        textRole: "text"
                        maximumWidth: panel.width * 0.6
                        onActivated: panel.fps = fpsModel.get(currentIndex).value
                    }

                    Label {
                        text: qsTr("Codec")
                    }
                    AutoResizingComboBox {
                        id: codecComboBox
                        enabled: !panel.following
                        model: splitPage.codecs
                        textRole: "text"
                        maximumWidth: panel.width * 0.6

                        function select() {
                            currentIndex = 0
                            for (var i = 0; i < splitPage.codecs.length; i++) {
                                if (splitPage.codecs[i].name === panel.codecName) {
                                    currentIndex = i
                                }
                            }
                            recalculateWidth()
                        }

                        onActivated: panel.codecName = splitPage.codecs[currentIndex].name
                    }

                    Label {
                        text: qsTr("Bitrate")
                    }
                    RowLayout {
                        spacing: 5
                        GamepadSlider {
                            id: bitrateSlider
                            coarseStep: 50000
                            enabled: !panel.following
                            from: 0
                            to: panel.codecName === "PyroWave" ? 2000000 : 1000000
                            stepSize: 5000
                            snapMode: "SnapOnRelease"
                            Layout.preferredWidth: Math.max(120, panel.width * 0.4)
                            onMoved: panel.bitrateKbps = Math.max(500, Math.round(value))
                            onToChanged: value = panel.bitrateKbps
                        }
                        Label {
                            text: qsTr("%1 Mbps").arg(panel.bitrateKbps / 1000.0)
                        }
                    }
                }
            }

            Label {
                id: launchArgsLabel
                visible: gameArgsField.visible
                Layout.preferredWidth: panel.labelWidth
                text: qsTr("Launch arguments")
            }
            TextField {
                id: gameArgsField

                // A gamepad has no use for the cursor, so it moves on from here too
                Keys.onPressed: function(event) {
                    event.accepted = SdlGamepadKeyNavigation.isSendingKey() &&
                            (event.key === Qt.Key_Left || event.key === Qt.Key_Right)
                    if (event.accepted) {
                        splitPage.moveToColumn(event.key === Qt.Key_Right)
                    }
                }

                visible: panel.local && panel.game !== null && panel.game.takesArguments
                Layout.fillWidth: true
                placeholderText: qsTr("Optional")

                ToolTip.delay: 1000
                ToolTip.timeout: 5000
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Command line arguments for the game. {width} and {height} become the size of its half in pixels. The ones set in Steam are used too.")
            }
            Label {
                visible: beforeScriptRow.visible
                Layout.preferredWidth: panel.labelWidth
                text: qsTr("Script before")
            }
            ScriptRow {
                id: beforeScriptRow
                visible: panel.local && panel.game !== null && fileDialogLoader.status === Loader.Ready
                buttonWidth: panel.width * 0.35
                description: qsTr("A PowerShell script to run before the game. The game starts once it has ended.")
            }

            Label {
                visible: afterScriptRow.visible
                Layout.preferredWidth: panel.labelWidth
                text: qsTr("Script after")
            }
            ScriptRow {
                id: afterScriptRow
                visible: panel.local && panel.game !== null && fileDialogLoader.status === Loader.Ready
                buttonWidth: panel.width * 0.35
                description: qsTr("A PowerShell script to run once the game has closed. It also runs if the split screen ended before the game.")
            }
            CheckBox {
                id: restartSteamCheckBox
                // Only for the gamepads HidHide hides
                visible: panel.local && panel.game !== null && panel.game.steam && splitPage.canHideGamepads
                Layout.columnSpan: 2
                leftPadding: 0
                text: qsTr("Restart Steam before starting the game")
                Keys.onReturnPressed: toggle()
                Keys.onEnterPressed: toggle()

                ToolTip.delay: 1000
                ToolTip.timeout: 10000
                ToolTip.visible: hovered
                ToolTip.text: qsTr("For games that use Steam Input, which otherwise get the other side's gamepads from Steam too. Steam's downloads stop while it restarts.")
            }
        }

        // A local game sees every gamepad unless HidHide hides the other side's
        RowLayout {
            visible: panel.local && !splitPage.canHideGamepads
            spacing: 10
            Layout.fillWidth: true

            Image {
                source: "qrc:/res/baseline-warning-24px.svg"
                sourceSize.width: 24
                sourceSize.height: 24
                Layout.alignment: Qt.AlignVCenter
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: "#ffb74d"
                text: qsTr("HidHide isn't installed, so gamepads on the other side will control this game too. Install it and restart this PC to keep them apart.")
            }
            Button {
                visible: SystemProperties.hasBrowser
                text: qsTr("Get HidHide")
                onClicked: Qt.openUrlExternally("https://github.com/nefarius/HidHide/releases/latest")
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
            }
        }

        // Without GameInput, Windows can drop a hidden Xbox controller for the stream too
        RowLayout {
            visible: panel.local && !splitPage.hasGameInput
            spacing: 10
            Layout.fillWidth: true

            Image {
                source: "qrc:/res/baseline-warning-24px.svg"
                sourceSize.width: 24
                sourceSize.height: 24
                Layout.alignment: Qt.AlignVCenter
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: "#ffb74d"
                text: qsTr("Microsoft GameInput isn't installed or is too old, so Xbox controllers may not work on the other side while this game runs.")
            }
            Button {
                visible: SystemProperties.hasBrowser
                text: qsTr("Get GameInput")
                onClicked: Qt.openUrlExternally("https://github.com/microsoftconnect/GameInput/releases/latest")
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: panel.local && panel.game !== null
            text: qsTr("If the game is full screen, set it to windowed in its own settings.")
            font.pointSize: 9
            opacity: 0.8
        }

        // A game has fewer settings than a stream, so this lines its audio up with the other
        // side's
        Item {
            id: audioSpacer
            visible: panel.local
            Layout.preferredHeight: Math.max(0, panel.other.audioTop - y - panel.spacing)
        }

        GridLayout {
            id: audioGrid
            columns: 2
            columnSpacing: 10
            rowSpacing: 5
            Layout.fillWidth: true

            Label {
                Layout.preferredWidth: panel.labelWidth
                text: qsTr("Audio device")
            }
            AutoResizingComboBox {
                id: audioDeviceComboBox
                model: ListModel { id: audioDeviceModel }
                textRole: "text"
                maximumWidth: panel.width * 0.6
                onActivated: {
                    var device = audioDeviceModel.get(currentIndex).value
                    if (device !== panel.audioDevice) {
                        panel.audioDevice = device
                        // The speakers were the other device's
                        panel.audioOutput = "all"
                        // Only this list: the device's own is still closing
                        panel.fillAudioOutputs()
                    }
                }

                ToolTip.delay: 1000
                ToolTip.timeout: 10000
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Where this side's sound goes, such as headphones for one side. While the device isn't connected, the default one is used.")
            }

            Label {
                Layout.preferredWidth: panel.labelWidth
                text: qsTr("Speakers")
            }
            RowLayout {
                spacing: 10
                Layout.fillWidth: true

                AutoResizingComboBox {
                    id: audioComboBox
                    model: ListModel { id: audioModel }
                    textRole: "text"
                    maximumWidth: panel.width * 0.6
                    onActivated: panel.audioOutput = audioModel.get(currentIndex).value

                    ToolTip.delay: 1000
                    ToolTip.timeout: 10000
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("The speakers this side plays on. Anything but all of them gets the whole mix, left and right together. The volume is in the stream's menu.")
                }

                // A game's sound has to be captured to play anywhere but where the game plays it
                // (see GameAudio)
                Image {
                    visible: audioDelayLabel.visible
                    source: "qrc:/res/baseline-warning-24px.svg"
                    sourceSize.width: 20
                    sourceSize.height: 20
                }
                Label {
                    id: audioDelayLabel
                    visible: panel.local && (panel.audioDevice !== "" || panel.audioOutput !== "all")
                    text: qsTr("Delays the game's sound by about 50 ms")
                    color: "#ffb74d"
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
            }
        }

    }

    ColumnLayout {
        id: pageColumn
        x: 20
        y: 20
        width: splitPage.width - 40
        spacing: 20

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Label {
                text: qsTr("Name")
            }
            TextField {
                id: nameField
                Layout.preferredWidth: 400
                text: splitPage.savedProfile.name || ""
                // Material would show it above a name too
                placeholderText: text === "" ? splitPage.suggestedName : ""
                maximumLength: 60
            }
            Label {
                visible: splitPage.nameTaken
                Layout.fillWidth: true
                text: qsTr("Another split screen has this name.")
                color: "#ef9a9a"
                elide: Text.ElideRight
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 20

            SidePanel {
                id: side0
                side: 0
                other: side1
            }

            Rectangle {
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                color: "white"
                opacity: 0.25
            }

            SidePanel {
                id: side1
                side: 1
                other: side0
            }
        }

        // The settings for both, with Start beside them, under the second side
        RowLayout {
            Layout.fillWidth: true
            // As far apart as the sides are, with the line between them
            spacing: 41

            // As wide as the first side, so Start lines up with the second
            ColumnLayout {
                id: bothSidesColumn
                Layout.preferredWidth: side0.width
                Layout.maximumWidth: side0.width
                Layout.alignment: Qt.AlignTop
                spacing: 20

                Label {
                    id: bothSidesTitle
                    text: qsTr("Both sides")
                    font.pointSize: 12
                    color: "skyblue"
                }

                GridLayout {
                    columns: 2
                    columnSpacing: 10
                    rowSpacing: 5

                    Label {
                        text: qsTr("Layout")
                    }
                    AutoResizingComboBox {
                        id: layoutComboBox
                        model: [qsTr("Side by side"), qsTr("One above the other")]
                        currentIndex: splitPage.savedSplit.layout === "horizontal" ? 1 : 0
                        Component.onCompleted: recalculateWidth()
                    }

                    Label {
                        text: qsTr("Send rate")
                    }
                    RowLayout {
                        spacing: 5
                        AutoResizingComboBox {
                            id: sendRateComboBox
                            // Not the row's width, which comes from ours
                            maximumWidth: 400
                            model: [qsTr("Host setting"), qsTr("Custom")]
                            Component.onCompleted: {
                                var rate = splitPage.savedSplit.sendRate !== undefined ? splitPage.savedSplit.sendRate
                                                                                     : StreamingPreferences.videoSendRateMbps
                                currentIndex = rate > 0 ? 1 : 0
                                sendRateSlider.value = rate > 0 ? rate : 800
                                recalculateWidth()
                            }

                            ToolTip.delay: 1000
                            ToolTip.timeout: 5000
                            ToolTip.visible: hovered
                            ToolTip.text: splitPage.anyLocal ? qsTr("The rate this client's network takes video in.") :
                                                                qsTr("The rate this client's network takes video in, for both hosts together: each sends at half of it.")
                        }
                        GamepadSlider {
                            id: sendRateSlider
                            coarseStep: 250
                            visible: sendRateComboBox.currentIndex === 1
                            from: 100
                            to: 2500
                            stepSize: 50
                            snapMode: "SnapOnRelease"
                            Layout.preferredWidth: 200
                        }
                        Label {
                            visible: sendRateSlider.visible
                            text: qsTr("%1 Mbps").arg(Math.round(sendRateSlider.value / 50) * 50)
                        }
                    }

                    Label {
                        text: qsTr("Error correction")
                    }
                    RowLayout {
                        spacing: 5
                        AutoResizingComboBox {
                            id: fecComboBox
                            // Not the row's width, which comes from ours
                            maximumWidth: 400
                            model: [qsTr("Host setting"), qsTr("Off"), qsTr("Custom")]
                            Component.onCompleted: {
                                var fec = splitPage.savedSplit.fec !== undefined ? splitPage.savedSplit.fec
                                                                               : StreamingPreferences.fecPercentage
                                currentIndex = fec < 0 ? 0 : (fec === 0 ? 1 : 2)
                                fecSlider.value = fec > 0 ? fec : 10
                                recalculateWidth()
                            }
                        }
                        GamepadSlider {
                            id: fecSlider
                            coarseStep: 5
                            visible: fecComboBox.currentIndex === 2
                            from: 1
                            to: 50
                            stepSize: 1
                            snapMode: "SnapOnRelease"
                            Layout.preferredWidth: 200
                        }
                        Label {
                            visible: fecSlider.visible
                            text: qsTr("%1%").arg(Math.round(fecSlider.value))
                        }
                    }

                    Label {
                        text: qsTr("Stats overlay")
                    }
                    AutoResizingComboBox {
                        id: statsComboBox
                        // Not the grid's width, which comes from ours
                        maximumWidth: 400
                        textRole: "text"
                        model: splitPage.statsModes
                        Component.onCompleted: {
                            var saved = splitPage.savedSplit.stats
                            currentIndex = Math.max(0, splitPage.statsModes.findIndex(function(mode) {
                                return saved !== undefined ? mode.name === saved
                                                           : mode.val === StreamingPreferences.perfOverlayMode
                            }))
                            recalculateWidth()
                        }

                        ToolTip.delay: 1000
                        ToolTip.timeout: 5000
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Each stream's performance stats. The in-stream menu can change them for one side.")
                    }
                }
            }

            // From the top, level with the first row of the settings, so showing the command
            // line under it doesn't move Start
            ColumnLayout {
                id: startColumn
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: bothSidesTitle.height + 20
                spacing: 5

                RowLayout {
                    spacing: 10
                    Button {
                        id: startButton
                        text: qsTr("Start Split Screen")
                        enabled: splitPage.ready
                        highlighted: true
                        // Apart from the PCs' buttons, in the accent color. A deep green, as the
                        // dark theme's own is too light for white text.
                        Material.accent: Material.color(Material.Green, Material.Shade700)
                        font.pointSize: 13
                        icon.source: "qrc:/res/play_arrow_FILL1_wght700_GRAD200_opsz48.svg"
                        icon.width: 28
                        icon.height: 28
                        leftPadding: 20
                        rightPadding: 24
                        Layout.preferredHeight: 64
                        onClicked: splitPage.startSplit()
                        Keys.onReturnPressed: clicked()
                        Keys.onEnterPressed: clicked()
                    }
                    Button {
                        text: qsTr("Save")
                        // It keeps the focus once it has saved, so it isn't disabled then
                        enabled: splitPage.canSave
                        font.pointSize: 13
                        leftPadding: 24
                        rightPadding: 24
                        Layout.preferredHeight: 64
                        onClicked: splitPage.save()
                        Keys.onReturnPressed: clicked()
                        Keys.onEnterPressed: clicked()
                    }
                    Label {
                        visible: splitPage.profileId !== "" || splitPage.changed
                        text: splitPage.changed ? qsTr("Not saved") : qsTr("Saved")
                        opacity: 0.7
                    }
                }

                Label {
                    visible: splitPage.startError !== ""
                    text: splitPage.startError
                    color: "#ef9a9a"
                }

                // A link that shows the command line, to copy
                Label {
                    id: commandLineLink
                    property bool shown: false
                    // Gone once it's shown the command line, which then stays
                    visible: !shown
                    text: qsTr("Show command line")
                    font.pointSize: 9
                    font.underline: linkArea.containsMouse || activeFocus
                    color: "skyblue"
                    activeFocusOnTab: true
                    Layout.topMargin: 10

                    // The focus would go with it, so it moves to Copy
                    onShownChanged: {
                        if (shown && activeFocus) {
                            copyButton.forceActiveFocus(Qt.TabFocus)
                        }
                    }

                    Keys.onReturnPressed: shown = true
                    Keys.onEnterPressed: shown = true
                    Keys.onSpacePressed: shown = true

                    MouseArea {
                        id: linkArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: commandLineLink.shown = true
                    }
                }

                RowLayout {
                    visible: commandLineLink.shown
                    Layout.fillWidth: true
                    Layout.topMargin: 10
                    spacing: 5

                    TextArea {
                        id: commandLineField
                        Layout.fillWidth: true
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
                        font.family: "Consolas"
                        font.pointSize: 9
                        topPadding: 6
                        bottomPadding: 6
                        leftPadding: 8
                        rightPadding: 8
                        text: splitPage.commandLine
                        // Not in the tab order, which goes to the buttons
                        activeFocusOnTab: false
                    }

                    Button {
                        id: copyButton
                        text: copied ? qsTr("Copied") : qsTr("Copy")
                        property bool copied: false
                        Layout.alignment: Qt.AlignTop
                        onClicked: {
                            commandLineField.selectAll()
                            commandLineField.copy()
                            commandLineField.deselect()
                            copied = true
                            copiedTimer.restart()
                        }
                        Keys.onReturnPressed: clicked()
                        Keys.onEnterPressed: clicked()

                        Timer {
                            id: copiedTimer
                            interval: 2000
                            onTriggered: copyButton.copied = false
                        }
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pointSize: 9
            opacity: 0.8
            text: qsTr("Everything else, such as surround sound, input and matching the display's exact refresh rate, comes from the settings. The gamepads are chosen once it starts.")
        }
    }
}
