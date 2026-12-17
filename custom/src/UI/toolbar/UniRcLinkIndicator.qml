/****************************************************************************
 *
 * UniRC air-link indicator for the active vehicle's connected toolbar.
 *
 ****************************************************************************/

import QtQuick

import QGroundControl
import QGroundControl.Controls
import QGroundControl.Palette
import QGroundControl.ScreenTools

import Custom.Widgets

Item {
    id: control
    objectName: "uniRcLinkIndicator"

    anchors.top: parent.top
    anchors.bottom: parent.bottom
    width: Math.max(indicatorRow.width, ScreenTools.defaultFontPixelHeight * 2.5)
    activeFocusOnTab: showIndicator

    property bool showIndicator: !!_controller && !!_vehicleLinkManager
                                 && !_vehicleLinkManager.communicationLost
    property bool waitForParameters: false
    readonly property var _activeVehicle: QGroundControl.multiVehicleManager.activeVehicle
    readonly property var _vehicleLinkManager: _activeVehicle ? _activeVehicle.vehicleLinkManager : null
    readonly property var _controller: QGroundControl.corePlugin
                                       ? QGroundControl.corePlugin.uniRcChannelController : null
    readonly property var _linkStatus: _controller ? _controller.linkStatus : null
    readonly property bool _available: !!_linkStatus && _linkStatus.available
    readonly property string _qualityText: _available ? String(_linkStatus.signalQuality) : "--"

    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Air link quality") + ": " + (_available ? _qualityText : qsTr("Not available"))
    Accessible.onPressAction: openDetails()

    function openDetails() {
        if (showIndicator) {
            mainWindow.showIndicatorDrawer(indicatorPage, control)
        }
    }

    Keys.onReturnPressed: openDetails()
    Keys.onSpacePressed: openDetails()

    QGCPalette { id: linkPalette }

    TextMetrics {
        id: maximumQualityMetrics
        font: qualityLabel.font
        text: "-15"
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: -ScreenTools.defaultFontPixelWidth / 3
        radius: ScreenTools.defaultFontPixelWidth / 2
        color: "transparent"
        border.width: 1
        border.color: signalIcon.signalColor
        visible: control.activeFocus
    }

    Row {
        id: indicatorRow

        anchors.centerIn: parent
        spacing: ScreenTools.defaultFontPixelWidth / 2

        UniRcSignalIcon {
            id: signalIcon
            objectName: "uniRcToolbarSignalIcon"

            width: control.height
            height: width
            available: control._available
            // Map the drawer's weak, medium and strong quality tiers to 1, 3 and 5 bars.
            strengthLevel: control._available ? 1 + 2 * control._linkStatus.qualityLevel : 0
        }

        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: Math.ceil(Math.max(linkLabel.implicitWidth, maximumQualityMetrics.advanceWidth))

            QGCLabel {
                id: linkLabel
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Air link")
                font.pointSize: ScreenTools.smallFontPointSize
                color: linkPalette.text
            }

            QGCLabel {
                id: qualityLabel
                objectName: "uniRcToolbarQuality"
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: control._qualityText
                font.pointSize: ScreenTools.smallFontPointSize
                font.bold: true
                color: signalIcon.signalColor
            }
        }
    }

    MouseArea {
        objectName: "uniRcLinkTouchArea"
        anchors.centerIn: parent
        width: parent.width
        height: Math.max(parent.height, ScreenTools.defaultFontPixelHeight * 2.2)
        enabled: control.showIndicator
        onClicked: control.openDetails()
    }

    Component {
        id: indicatorPage

        UniRcLinkIndicatorPage {
            linkStatus: control._linkStatus
        }
    }
}
