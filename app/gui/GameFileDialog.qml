import QtQuick
import QtQuick.Dialogs

// Picks a game's program, or a script to run around it. Loaded on its own (see SplitSetupView.qml), since QtQuick.Dialogs'
// FileDialog is only in Qt 6.
Item {
    signal chosen(url file)
    signal scriptChosen(url file)

    function open() {
        dialog.open()
    }

    function openForScript() {
        scriptDialog.open()
    }

    FileDialog {
        id: dialog
        title: qsTr("Choose a game's program")
        nameFilters: [ qsTr("Programs (*.exe)") ]
        onAccepted: chosen(selectedFile)
    }

    FileDialog {
        id: scriptDialog
        title: qsTr("Choose a PowerShell script")
        nameFilters: [ qsTr("PowerShell scripts (*.ps1)") ]
        onAccepted: scriptChosen(selectedFile)
    }
}
