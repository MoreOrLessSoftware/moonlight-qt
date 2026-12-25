import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.3
import QtQuick.Window 2.2
import QtQml 2.15

import AppModel 1.0
import ComputerModel 1.0
import ComputerManager 1.0
import SdlGamepadKeyNavigation 1.0
import SplitSetup 1.0
import StreamHandoff 1.0
import StreamingPreferences 1.0
import SystemProperties 1.0

// Setting up a split screen: a host, an app and stream settings for each side, then the
// settings both share. Start runs it in the stream executable while we hide, like a stream.
Flickable {
    id: splitPage
    objectName: qsTr("Split Screen")

    // From a PC's or an app's context menu: the first side's host (and app)
    property string initialUuid: ""
    property string initialAppName: ""

    readonly property bool horizontal: layoutComboBox.currentIndex === 1
    readonly property size halfSize: SplitSetup.getHalfSize(Screen.virtualX, Screen.virtualY, horizontal)
    readonly property var heights: SplitSetup.getHeights(Screen.virtualX, Screen.virtualY, horizontal)
    readonly property var lastSplit: SplitSetup.loadLastSplit()
    property ComputerModel computerModel: createComputerModel()
    property string startError: ""

    readonly property bool ready: side0.status === "" && side1.status === ""

    // The CLI's names for the codecs
    readonly property var codecs: [
        { text: qsTr("Automatic"), name: "auto", val: StreamingPreferences.VCC_AUTO },
        { text: qsTr("H.264"), name: "H.264", val: StreamingPreferences.VCC_FORCE_H264 },
        { text: qsTr("HEVC (H.265)"), name: "HEVC", val: StreamingPreferences.VCC_FORCE_HEVC },
        { text: qsTr("AV1"), name: "AV1", val: StreamingPreferences.VCC_FORCE_AV1 },
        { text: qsTr("PyroWave"), name: "PyroWave", val: StreamingPreferences.VCC_FORCE_PYROWAVE },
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

    // A side's saved values: the last split's, with the context menu's host on the first side
    function savedSide(side)
    {
        var sides = lastSplit.sides || []
        var saved0 = sides[0] || {}
        var saved1 = sides[1] || {}
        if (initialUuid !== "") {
            // Whichever side that host was on last time gives its settings
            if (saved1.uuid === initialUuid) {
                var swapped = saved0
                saved0 = saved1
                saved1 = swapped
            }
            if (saved0.uuid !== initialUuid) {
                saved0 = Object.assign({}, saved0)
                saved0.uuid = initialUuid
                saved0.app = ""
            }
            if (initialAppName !== "") {
                saved0 = Object.assign({}, saved0)
                saved0.app = initialAppName
            }
            if (saved1.uuid === initialUuid) {
                saved1 = Object.assign({}, saved1)
                saved1.uuid = ""
            }
        }
        return side === 0 ? saved0 : saved1
    }

    function startSplit()
    {
        startError = ""
        if (!ready) {
            return
        }

        var sides = [side0, side1]
        var args = [side0.uuid, side0.appName, side1.uuid, side1.appName,
                    "--layout", horizontal ? "horizontal" : "vertical"]
        var savedSides = []
        for (var i = 0; i < 2; i++) {
            var panel = sides[i]
            var n = i + 1
            if (panel.streamHeight > 0 && panel.streamHeight !== halfSize.height) {
                args.push("--height" + n, "" + panel.streamHeight)
            }
            args.push("--fps" + n, "" + panel.fps,
                      "--video-codec" + n, panel.codecName,
                      "--bitrate" + n, "" + panel.bitrateKbps)
            var launchArgs = panel.launchArgs()
            for (var k = 0; k < launchArgs.length; k++) {
                args.push("--launch-arg" + n, launchArgs[k])
            }
            savedSides.push({
                uuid: panel.uuid,
                app: panel.appName,
                height: panel.streamHeight === halfSize.height ? 0 : panel.streamHeight,
                fps: panel.fps,
                codec: panel.codecName,
                bitrate: panel.bitrateKbps,
                args: panel.launchArgText
            })
        }
        // As options, so they win over the settings the streams read
        args.push("--video-send-rate=" + sendRate(), "--video-fec=" + fecPercentage())

        SplitSetup.saveLastSplit({
            sides: savedSides,
            layout: horizontal ? "horizontal" : "vertical",
            sendRate: sendRate(),
            fec: fecPercentage()
        })

        // Let go of the gamepads for the gamepad chooser, as for a stream
        SdlGamepadKeyNavigation.disable()
        if (!StreamHandoff.launchSplit(args, window)) {
            SdlGamepadKeyNavigation.enable()
            startError = qsTr("The split screen couldn't start.")
            return
        }
        StreamHandoff.streamFinished.connect(splitFinished)

        // Hiding also stops polling the hosts
        window.visible = false
    }

    function splitFinished(quitAndExit)
    {
        StreamHandoff.streamFinished.disconnect(splitFinished)
        if (quitAndExit) {
            Qt.quit()
            return
        }

        SdlGamepadKeyNavigation.enable()
        window.visible = true
        window.raise()
        window.requestActivate()
    }

    function sendRate()
    {
        return sendRateComboBox.currentIndex === 0 ? 0 : Math.round(sendRateSlider.value / 50) * 50
    }

    function fecPercentage()
    {
        return fecComboBox.currentIndex === 0 ? -1 : (fecComboBox.currentIndex === 1 ? 0 : Math.round(fecSlider.value))
    }

    StackView.onActivated: {
        SdlGamepadKeyNavigation.setUiNavMode(true)
        if (!splitPage.Window.activeFocusItem || !isDescendant(splitPage.Window.activeFocusItem)) {
            side0.focusFirst()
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

    // Keeps the control with the focus in view
    Connections {
        target: splitPage.Window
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

    component SidePanel: ColumnLayout {
        id: panel

        property int side
        property var other
        property string uuid: ""
        readonly property int computerIndex: hostInfo.count >= 0 ? splitPage.computerIndexOf(uuid) : -1
        readonly property var host: computerIndex >= 0 ? hostInfo.objectAt(computerIndex) : null
        property AppModel appModel: null
        property string wantedApp: ""
        readonly property string appName: appComboBox.currentIndex >= 0 ? appComboBox.currentText : ""
        property string runningApp: ""
        property int streamHeight: 0
        property int fps: StreamingPreferences.fps
        property string codecName: "auto"
        property int bitrateKbps: StreamingPreferences.bitrateKbps
        property alias launchArgText: launchArgsField.text

        // Empty when this side can start
        readonly property string status: {
            if (host === null) {
                return qsTr("Choose a PC.")
            }
            if (uuid === other.uuid) {
                return qsTr("Both sides have the same PC. A PC streams one session at a time.")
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
            return ""
        }

        spacing: 10
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        Layout.alignment: Qt.AlignTop

        function focusFirst()
        {
            hostComboBox.forceActiveFocus(Qt.TabFocus)
        }

        function load(saved)
        {
            uuid = saved.uuid || ""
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
            launchArgsField.text = saved.args || ""

            fillHeights()
            fillFrameRates()
            codecComboBox.select()
            bitrateSlider.value = bitrateKbps
            findHost()
        }

        // Selects this side's host in the list, and loads its apps
        function findHost()
        {
            var index = splitPage.computerIndexOf(uuid)
            hostComboBox.currentIndex = index
            hostComboBox.recalculateWidth()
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

        // The launch arguments, as plugin.name=value each. A value can have spaces, so a new
        // one starts at the next plugin.name=.
        function launchArgs()
        {
            var text = launchArgsField.text.trim()
            if (text === "") {
                return []
            }
            return text.split(/\s+(?=[\w-]+\.[\w.-]+=)/)
        }

        Connections {
            target: splitPage
            function onHeightsChanged() {
                panel.fillHeights()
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
            text: splitPage.horizontal ? (side === 0 ? qsTr("Top") : qsTr("Bottom"))
                                       : (side === 0 ? qsTr("Left") : qsTr("Right"))
            font.pointSize: 14
        }

        GridLayout {
            columns: 2
            columnSpacing: 10
            rowSpacing: 5
            Layout.fillWidth: true

            Label {
                text: qsTr("PC")
            }
            AutoResizingComboBox {
                id: hostComboBox
                model: splitPage.computerModel
                textRole: "name"
                displayText: currentIndex >= 0 ? currentText : qsTr("Choose a PC")
                maximumWidth: panel.width * 0.6
                onActivated: {
                    panel.uuid = splitPage.computerModel.getComputerUuid(currentIndex)
                    panel.wantedApp = ""
                    panel.loadApps(currentIndex)
                }
                onDisplayTextChanged: recalculateWidth()
            }

            Label {
                text: qsTr("App")
            }
            AutoResizingComboBox {
                id: appComboBox
                textRole: "name"
                displayText: currentIndex >= 0 ? (currentText === panel.runningApp ? qsTr("%1 (running)").arg(currentText) : currentText)
                                               : qsTr("No apps")
                maximumWidth: panel.width * 0.6
                onActivated: panel.wantedApp = currentText
                onDisplayTextChanged: recalculateWidth()
            }

            Label {
                text: qsTr("Resolution")
            }
            AutoResizingComboBox {
                id: heightComboBox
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
                Slider {
                    id: bitrateSlider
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

            Label {
                text: qsTr("Launch arguments")
            }
            TextField {
                id: launchArgsField
                Layout.fillWidth: true
                placeholderText: qsTr("plugin.name=value")

                ToolTip.delay: 1000
                ToolTip.timeout: 5000
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Arguments for this host's plugins, such as playnite.game=Hades. Put a space between them.")
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: text !== ""
            text: panel.status !== "" ? panel.status
                                      : (panel.runningApp !== "" && panel.runningApp !== panel.appName
                                         ? qsTr("%1 is running there. Starting asks to quit it.").arg(panel.runningApp) : "")
            font.pointSize: 9
            opacity: 0.8
        }

        Button {
            text: qsTr("Wake PC")
            visible: panel.host !== null && !panel.host.online && !panel.host.statusUnknown && panel.host.wakeable
            onClicked: splitPage.computerModel.wakeComputer(panel.computerIndex)
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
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
            spacing: 40

            SidePanel {
                id: side0
                side: 0
                other: side1
            }

            SidePanel {
                id: side1
                side: 1
                other: side0
            }
        }

        Label {
            text: qsTr("Both sides")
            font.pointSize: 14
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
                currentIndex: splitPage.lastSplit.layout === "horizontal" ? 1 : 0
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
                        var rate = splitPage.lastSplit.sendRate !== undefined ? splitPage.lastSplit.sendRate
                                                                             : StreamingPreferences.videoSendRateMbps
                        currentIndex = rate > 0 ? 1 : 0
                        sendRateSlider.value = rate > 0 ? rate : 800
                        recalculateWidth()
                    }

                    ToolTip.delay: 1000
                    ToolTip.timeout: 5000
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("The rate this client's network takes video in, for both hosts together: each sends at half of it.")
                }
                Slider {
                    id: sendRateSlider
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
                        var fec = splitPage.lastSplit.fec !== undefined ? splitPage.lastSplit.fec
                                                                       : StreamingPreferences.fecPercentage
                        currentIndex = fec < 0 ? 0 : (fec === 0 ? 1 : 2)
                        fecSlider.value = fec > 0 ? fec : 10
                        recalculateWidth()
                    }
                }
                Slider {
                    id: fecSlider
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
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pointSize: 9
            opacity: 0.8
            text: qsTr("Everything else, such as audio, input and matching the display's exact refresh rate, comes from the settings. The gamepads are chosen once it starts.")
        }

        RowLayout {
            spacing: 10

            Button {
                id: startButton
                text: qsTr("Start Split Screen")
                enabled: splitPage.ready
                highlighted: true
                onClicked: splitPage.startSplit()
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
            }

            Label {
                visible: splitPage.startError !== ""
                text: splitPage.startError
                color: "#ef9a9a"
            }
        }
    }
}
