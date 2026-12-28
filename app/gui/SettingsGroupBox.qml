import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Controls.Material 2.2

// A group of settings with a title above it, on a darker background instead of in the Material
// style's frame, and with more room around the controls
GroupBox {
    id: control

    leftPadding: 20
    rightPadding: 20
    bottomPadding: 18
    topPadding: bottomPadding + (implicitLabelWidth > 0 ? implicitLabelHeight + spacing : 0)

    background: Rectangle {
        // Below the title
        y: control.topPadding - control.bottomPadding
        width: control.width
        height: control.height - y
        radius: 10
        color: "#242424"
    }
}
