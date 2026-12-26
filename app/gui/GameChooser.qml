import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Controls.Material 2.2
import QtQuick.Layouts 1.3

import HostGamesModel 1.0
import SdlGamepadKeyNavigation 1.0

// Chooses one of a host's games: its libraries on the left, each with its categories below it,
// and the games of the chosen one on the right. A search is of every library.
NavigableDialog {
    id: chooser

    property HostGamesModel games
    property string hostName: ""
    // The game chosen now, or an empty string
    property string currentGame: ""
    property string currentPlugin: ""

    // A map with the game's plugin, id, name and library
    signal chosen(var game)
    signal cleared()
    signal refreshRequested()

    readonly property var library: games ? games.libraries[games.libraryIndex] || null : null

    readonly property bool searching: games ? games.search.trim() !== "" : false

    // Why there's nothing to choose, or empty
    readonly property string message: {
        if (!games || games.state === "loading") {
            return ""
        }
        if (games.state === "failed") {
            return qsTr("Couldn't get the games from %1.").arg(hostName)
        }
        if (library === null) {
            return ""
        }
        if (searching) {
            return gameList.count > 0 ? "" : qsTr("No games match.")
        }
        if (library.status === "no_user") {
            return qsTr("Nobody is signed in to Windows on %1. Sign in there to see its games.").arg(hostName)
        }
        if (gameList.count > 0) {
            return ""
        }
        if (library.status === "failed") {
            return qsTr("The %1 plugin on %2 couldn't list its games. Its log in Sunshine says why.").arg(library.name).arg(hostName)
        }
        return qsTr("No installed games.")
    }

    title: qsTr("Choose a game on %1").arg(hostName)
    width: Math.min(parent ? parent.width - 40 : 800, 900)
    height: Math.min(parent ? parent.height - 40 : 600, 700)

    function openFor(plugin, gameId)
    {
        currentGame = gameId
        currentPlugin = plugin
        games.search = ""
        // All the games of the chosen one's library, or else of the one used last
        games.selectLibrary(plugin !== "" || library === null ? plugin : library.plugin)
        open()
    }

    function choose(row)
    {
        var game = games.gameAt(row)
        if (game.id !== undefined) {
            games.rememberLibrary(game.plugin)
            chosen(game)
            close()
        }
    }

    function selectCurrentGame()
    {
        gameList.currentIndex = Math.max(0, games.rowOf(currentPlugin, currentGame))
        gameList.positionViewAtIndex(gameList.currentIndex, ListView.Center)
    }

    function focusGames()
    {
        if (gameList.count > 0) {
            gameList.forceActiveFocus(Qt.TabFocus)
        }
        else {
            searchField.forceActiveFocus(Qt.TabFocus)
        }
    }

    // A gamepad's directions are the arrow keys here, to move in the lists
    onOpened: {
        SdlGamepadKeyNavigation.setUiNavMode(false)
        selectCurrentGame()
        focusGames()
    }
    onAboutToHide: SdlGamepadKeyNavigation.setUiNavMode(true)

    Connections {
        target: chooser.opened ? SdlGamepadKeyNavigation : null
        ignoreUnknownSignals: true
        function onTabSwitchRequested(delta) {
            var count = chooser.games.libraries.length
            if (count > 1) {
                chooser.games.selectCategory((chooser.games.libraryIndex + delta + count) % count, "all")
            }
        }
    }

    Connections {
        target: chooser.opened ? chooser.games : null
        ignoreUnknownSignals: true
        function onStateChanged() {
            if (chooser.games.state === "ready") {
                chooser.selectCurrentGame()
                if (!searchField.activeFocus) {
                    chooser.focusGames()
                }
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: 10

        TextField {
            id: searchField
            Layout.fillWidth: true
            placeholderText: chooser.games && chooser.games.libraries.length > 1 ? qsTr("Search all libraries") : qsTr("Search")
            text: chooser.games ? chooser.games.search : ""
            // Not onTextEdited, which screen readers and the like don't cause
            onTextChanged: {
                if (chooser.games) {
                    chooser.games.search = text
                }
            }
            Keys.onDownPressed: chooser.focusGames()
            Keys.onReturnPressed: chooser.focusGames()
            Keys.onEnterPressed: chooser.focusGames()
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 10

            ListView {
                id: categoryList
                Layout.preferredWidth: 220
                Layout.fillHeight: true
                clip: true
                activeFocusOnTab: true
                boundsBehavior: Flickable.StopAtBounds
                model: chooser.games ? chooser.games.categories : []
                ScrollBar.vertical: ScrollBar {}

                // The current row follows the model's library and category
                function selectCurrent() {
                    // A search isn't of any one of them
                    if (chooser.searching) {
                        currentIndex = -1
                        return
                    }
                    for (var i = 0; i < count; i++) {
                        if (model[i].library === chooser.games.libraryIndex && model[i].key === chooser.games.category) {
                            currentIndex = i
                            return
                        }
                    }
                }
                onModelChanged: selectCurrent()
                Connections {
                    target: chooser
                    function onSearchingChanged() {
                        categoryList.selectCurrent()
                    }
                }
                Connections {
                    target: chooser.games
                    ignoreUnknownSignals: true
                    function onCategoryChanged() {
                        categoryList.selectCurrent()
                    }
                }

                function select(row) {
                    if (row >= 0 && row < count) {
                        chooser.games.selectCategory(model[row].library, model[row].key)
                    }
                }

                Keys.onUpPressed: {
                    if (currentIndex > 0) {
                        select(currentIndex - 1)
                    }
                    else {
                        searchField.forceActiveFocus(Qt.TabFocus)
                    }
                }
                Keys.onDownPressed: {
                    if (currentIndex < count - 1) {
                        select(currentIndex + 1)
                    }
                    else {
                        noGameButton.forceActiveFocus(Qt.TabFocus)
                    }
                }
                Keys.onRightPressed: chooser.focusGames()
                Keys.onReturnPressed: chooser.focusGames()
                Keys.onEnterPressed: chooser.focusGames()

                delegate: ItemDelegate {
                    width: categoryList.width
                    height: 40
                    focusPolicy: Qt.NoFocus
                    highlighted: ListView.isCurrentItem
                    onClicked: categoryList.select(index)

                    contentItem: RowLayout {
                        Label {
                            Layout.fillWidth: true
                            Layout.leftMargin: modelData.top ? 0 : 16
                            text: modelData.name
                            font.bold: modelData.top
                            elide: Text.ElideRight
                            color: categoryList.activeFocus && highlighted ? "skyblue" : Material.foreground
                        }
                        Label {
                            text: modelData.count
                            opacity: 0.6
                        }
                    }
                }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                // Which library the games are from, as the same game can be in more than one
                Label {
                    id: gamesHeading
                    anchors.left: parent.left
                    anchors.right: parent.right
                    leftPadding: 16
                    height: 40
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    color: "skyblue"
                    text: {
                        if (chooser.searching) {
                            return qsTr("Search results")
                        }
                        var category = categoryList.currentIndex >= 0 ? categoryList.model[categoryList.currentIndex] : undefined
                        if (chooser.library === null || category === undefined) {
                            return ""
                        }
                        return category.top ? chooser.library.name : chooser.library.name + "  ·  " + category.name
                    }
                }

                ListView {
                    id: gameList
                    anchors.fill: parent
                    anchors.topMargin: gamesHeading.height
                    clip: true
                    activeFocusOnTab: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: chooser.games
                    ScrollBar.vertical: ScrollBar {}

                    // Other games start at the chosen one or the top, once the model has them
                    Connections {
                        target: chooser.games
                        ignoreUnknownSignals: true
                        function onSearchChanged() {
                            Qt.callLater(chooser.selectCurrentGame)
                        }
                        function onCategoryChanged() {
                            Qt.callLater(chooser.selectCurrentGame)
                        }
                    }

                    Keys.onUpPressed: {
                        if (currentIndex > 0) {
                            currentIndex--
                        }
                        else {
                            searchField.forceActiveFocus(Qt.TabFocus)
                        }
                    }
                    Keys.onDownPressed: {
                        if (currentIndex < count - 1) {
                            currentIndex++
                        }
                        else {
                            noGameButton.forceActiveFocus(Qt.TabFocus)
                        }
                    }
                    Keys.onLeftPressed: categoryList.forceActiveFocus(Qt.TabFocus)
                    Keys.onReturnPressed: chooser.choose(currentIndex)
                    Keys.onEnterPressed: chooser.choose(currentIndex)
                    Keys.onSpacePressed: chooser.choose(currentIndex)

                    delegate: ItemDelegate {
                        readonly property string gameId: model.gameId

                        width: gameList.width
                        height: 44
                        focusPolicy: Qt.NoFocus
                        highlighted: gameList.activeFocus && ListView.isCurrentItem
                        onClicked: chooser.choose(index)

                        contentItem: RowLayout {
                            spacing: 10
                            Label {
                                Layout.fillWidth: true
                                text: model.name
                                elide: Text.ElideRight
                                font.bold: gameId === chooser.currentGame && model.plugin === chooser.currentPlugin
                            }
                            Label {
                                Layout.maximumWidth: gameList.width * 0.4
                                // Which library a result is from, as the same game can be in more than one
                                text: !chooser.searching ? model.categoryNames
                                                         : model.libraryName + (model.categoryNames !== "" ? "  ·  " + model.categoryNames : "")
                                elide: Text.ElideRight
                                font.pointSize: 9
                                opacity: 0.6
                            }
                        }
                    }
                }

                BusyIndicator {
                    anchors.centerIn: parent
                    running: chooser.games !== null && chooser.games.state === "loading"
                    visible: running
                }

                Label {
                    anchors.centerIn: parent
                    width: parent.width - 40
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    visible: text !== ""
                    text: chooser.message
                    opacity: 0.8
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 5

            component FooterButton: Button {
                flat: true
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                Keys.onUpPressed: chooser.focusGames()
                Keys.onRightPressed: nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocus)
                Keys.onLeftPressed: nextItemInFocusChain(false).forceActiveFocus(Qt.TabFocus)
            }

            FooterButton {
                id: noGameButton
                text: qsTr("No game")
                onClicked: {
                    chooser.cleared()
                    chooser.close()
                }
            }
            FooterButton {
                text: qsTr("Refresh")
                enabled: chooser.games !== null && chooser.games.state !== "loading"
                onClicked: chooser.refreshRequested()
            }
            Item {
                Layout.fillWidth: true
            }
            FooterButton {
                text: qsTr("Cancel")
                onClicked: chooser.close()
            }
        }
    }
}
