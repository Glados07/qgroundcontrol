import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts

import QGroundControl.ScreenTools

Controls.Popup {
    id: root
    objectName: "weakSignalPrompt"
    required property var manager
    required property bool flightViewVisible
    readonly property real unit: ScreenTools.defaultFontPixelHeight

    parent: Controls.Overlay.overlay
    anchors.centerIn: parent
    width: parent ? Math.min(parent.width - unit * 2, unit * 21) : unit * 21
    padding: unit
    modal: true
    focus: true
    dim: true
    z: 130
    closePolicy: Controls.Popup.NoAutoClose
    visible: !!parent && flightViewVisible && !!manager && manager.weakSignalPromptVisible
    enter: null
    exit: null
    background: Rectangle {
        radius: root.unit * 0.7
        color: "#f8fafc"
        border.color: "#dce4e9"
    }

    component Choice: Controls.Button {
        id: choice
        required property bool confirm
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        implicitHeight: Math.max(root.unit * 2.2, ScreenTools.isMobile ? ScreenTools.minTouchPixels : 0)
        onClicked: root.manager.respondToWeakSignal(confirm)
        background: Rectangle {
            radius: root.unit * 0.38
            color: choice.confirm ? (choice.down ? "#0d4873" : "#175e8c")
                                  : (choice.down ? "#cbd7df" : "#e5ebf0")
            border.width: choice.visualFocus ? 2 : 0
            border.color: "#619fc6"
        }
        contentItem: Text {
            text: choice.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.family: ScreenTools.normalFontFamily
            font.pointSize: ScreenTools.defaultFontPointSize
            font.weight: Font.DemiBold
            color: choice.confirm ? "#ffffff" : "#23384a"
        }
    }

    contentItem: ColumnLayout {
        spacing: root.unit
        Keys.onEscapePressed: root.manager.respondToWeakSignal(false)
        Text {
            objectName: "weakSignalMessage"
            Layout.fillWidth: true
            Layout.topMargin: root.unit * 0.15
            text: qsTr("The current link signal is weak. Switch to 4G?")
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            font.family: ScreenTools.normalFontFamily
            font.pointSize: ScreenTools.defaultFontPointSize
            font.weight: Font.DemiBold
            lineHeight: 1.15
            color: "#1e303e"
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: root.unit * 0.55
            Choice { objectName: "cancelWeakSignal"; confirm: false; text: qsTr("Cancel") }
            Choice { objectName: "confirmWeakSignal"; confirm: true; text: qsTr("Confirm") }
        }
    }
}
