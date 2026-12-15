/****************************************************************************
 * Compact, distinct payload pictograms with short identity captions.
 ****************************************************************************/
import QtQuick
import QtQuick.Layouts
import QGroundControl.ScreenTools

Rectangle {
    id: root
    property int selectedCamera: 0
    property bool a8Online: false
    property bool roukeOnline: false
    property bool roukePending: false
    signal cameraSelected(int cameraIndex)
    readonly property real inset: ScreenTools.defaultFontPixelHeight * 0.22
    implicitWidth: choices.implicitWidth + inset * 2
    implicitHeight: choices.implicitHeight + inset * 2
    radius: ScreenTools.defaultFontPixelHeight * 0.6
    color: "#b3f8fafb"
    border.color: "#cbd6de"
    RowLayout {
        id: choices
        anchors.fill: parent
        anchors.margins: root.inset
        spacing: root.inset
        Repeater {
            model: [0, 1]
            CameraControlButton {
                required property int modelData
                readonly property bool payloadOnline: modelData === 0 ? root.a8Online : root.roukeOnline
                objectName: modelData === 0 ? "selectA8" : "selectRouke"
                implicitHeight: Math.max(implicitWidth, ScreenTools.defaultFontPixelHeight * 2.4)
                text: modelData === 0 ? qsTr("A8 Mini") : qsTr("Rouke")
                caption: modelData === 0 ? "A8" : "RK"
                iconName: modelData === 0 ? "payloadA8" : "payloadRouke"
                checked: root.selectedCamera === modelData
                muted: !payloadOnline
                iconColor: "#536878"
                onClicked: root.cameraSelected(modelData)
                Rectangle {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: ScreenTools.defaultFontPixelHeight * 0.2
                    width: Math.max(4, Math.round(ScreenTools.defaultFontPixelHeight * 0.25))
                    height: width
                    radius: width / 2
                    color: !parent.payloadOnline ? "#8795a3"
                         : parent.modelData === 1 && root.roukePending ? "#96621d" : "#187653"
                }
            }
        }
    }
}
