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
    signal cameraSelected(int cameraIndex)
    readonly property real inset: ScreenTools.defaultFontPixelHeight * 0.22
    implicitWidth: choices.implicitWidth + inset * 2
    implicitHeight: choices.implicitHeight + inset * 2
    radius: ScreenTools.defaultFontPixelHeight * 0.55
    color: "#ccf5f7fa"
    border.color: "#cbd5df"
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
                implicitHeight: implicitWidth * 1.1
                text: modelData === 0 ? qsTr("A8 Mini") : qsTr("Rouke")
                caption: modelData === 0 ? "A8" : "RK"
                iconName: modelData === 0 ? "payloadA8" : "payloadRouke"
                checked: root.selectedCamera === modelData
                muted: !payloadOnline
                iconColor: checked ? "#176b83" : "#3d5262"
                onClicked: root.cameraSelected(modelData)
                Rectangle {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 4
                    width: 4; height: 4; radius: 2
                    color: (parent.modelData === 0 ? root.a8Online : root.roukeOnline) ? "#176b83" : "#8795a3"
                }
            }
        }
    }
}
