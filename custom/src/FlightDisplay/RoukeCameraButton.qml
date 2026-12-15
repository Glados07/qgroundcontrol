/****************************************************************************
 * Shared visual treatment for the Rouke payload settings controls.
 ****************************************************************************/
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QtControls
import QGroundControl.ScreenTools

QtControls.Button {
    id: root
    property bool destructive: false
    property bool compact: false
    property bool subtle: false
    property bool iconOnly: false
    property string iconName: ""
    property string symbol: ""
    property bool showApplyIndicator: false
    property bool applySucceeded: false
    property bool waitingForResult: false
    readonly property color foreground: highlight.selected ? highlight.selectedInk
                                       : !enabled ? "#8795a3" : destructive ? "#b53647" : "#1e303e"
    readonly property real iconSize: ScreenTools.defaultFontPixelHeight * (iconOnly ? 1.05 : 0.9)
    implicitHeight: Math.max(ScreenTools.defaultFontPixelHeight * (compact ? 1.65 : 1.9),
                             contentItem.implicitHeight + topPadding + bottomPadding,
                             ScreenTools.isMobile ? ScreenTools.minTouchPixels * 0.75 : 0)
    implicitWidth: iconOnly ? implicitHeight : contentItem.implicitWidth + leftPadding + rightPadding
    leftPadding: ScreenTools.defaultFontPixelWidth * (showApplyIndicator ? 0.4 : 0.65)
    rightPadding: leftPadding
    topPadding: compact ? 0 : ScreenTools.defaultFontPixelHeight * 0.3
    bottomPadding: topPadding
    hoverEnabled: true
    font.pointSize: ScreenTools.defaultFontPointSize * 0.95
    font.family: controlFont.status === FontLoader.Ready ? controlFont.name : ScreenTools.normalFontFamily
    font.styleName: ""
    font.weight: Font.DemiBold
    Accessible.name: text
    CameraControlFont { id: controlFont }
    QtControls.ToolTip {
        id: helpTip
        visible: root.hovered && root.iconOnly && root.visible && root.enabled
        text: root.text
        delay: 550
        timeout: 2000
        font.family: ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize
        font.weight: Font.Medium
        horizontalPadding: ScreenTools.defaultFontPixelWidth
        verticalPadding: ScreenTools.defaultFontPixelHeight * 0.4
        contentItem: Text {
            text: helpTip.text
            font: helpTip.font
            color: "#1e303e"
            wrapMode: Text.Wrap
        }
        background: Rectangle {
            radius: ScreenTools.defaultFontPixelHeight * 0.3
            color: "#f8fafb"
            border.color: "#cbd6de"
        }
    }
    background: CameraControlHighlight {
        id: highlight
        control: root
        radius: ScreenTools.defaultFontPixelHeight * 0.3
        selected: root.showApplyIndicator && (root.down || root.waitingForResult || root.applySucceeded)
        muted: !root.enabled && !selected
        restColor: root.iconOnly || root.subtle ? "transparent"
                   : root.showApplyIndicator || !root.enabled ? "#edf1f4" : "#e3e8ec"
        hoverColor: "#e3e8ec"
    }
    contentItem: GridLayout {
        scale: root.iconOnly && root.down ? 0.94 : 1
        Behavior on scale { NumberAnimation { duration: 90 } }
        columns: 2
        rowSpacing: ScreenTools.defaultFontPixelHeight * 0.2
        columnSpacing: ScreenTools.defaultFontPixelWidth * 0.4
        CameraControlIcon {
            visible: !root.showApplyIndicator && root.iconName.length > 0
            Layout.preferredWidth: root.iconSize
            Layout.preferredHeight: root.iconSize
            Layout.alignment: Qt.AlignCenter
            kind: root.iconName
            color: root.foreground
        }
        Item {
            visible: root.showApplyIndicator
            Layout.preferredWidth: Math.max(6, ScreenTools.defaultFontPixelHeight * 0.5)
            Layout.preferredHeight: root.iconSize
            Layout.alignment: Qt.AlignCenter
            Rectangle {
                objectName: "applyIndicator"
                anchors.centerIn: parent
                width: Math.max(5, ScreenTools.defaultFontPixelHeight * 0.32)
                height: width
                radius: width / 2
                color: root.applySucceeded ? "#23835f" : "#a3afb8"
            }
        }
        Text {
            visible: !root.iconOnly
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.alignment: Qt.AlignCenter
            text: root.symbol.length ? root.symbol + "  " + root.text : root.text
            color: root.foreground
            font: root.font
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            fontSizeMode: Text.HorizontalFit
            minimumPointSize: Math.max(7, Math.floor(root.font.pointSize * 0.78))
            maximumLineCount: 1
            elide: Text.ElideRight
        }
    }
}
