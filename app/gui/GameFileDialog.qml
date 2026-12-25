import QtQuick
import QtQuick.Dialogs

// Picks a game's program. Loaded on its own (see SplitSetupView.qml), since QtQuick.Dialogs'
// FileDialog is only in Qt 6.
Item {
    signal chosen(url file)

    function open() {
        dialog.open()
    }

    FileDialog {
        id: dialog
        title: qsTr("Choose a game's program")
        nameFilters: [ qsTr("Programs (*.exe)") ]
        onAccepted: chosen(selectedFile)
    }
}
