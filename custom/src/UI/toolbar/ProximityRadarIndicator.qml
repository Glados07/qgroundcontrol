/****************************************************************************
 *
 * (c) 2009-2024 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

import QtQuick

import QGroundControl
import QGroundControl.Controls
import QGroundControl.ScreenTools

import Custom.Widgets

Item {
    id: control

    anchors.top:    parent.top
    anchors.bottom: parent.bottom
    width:          distanceGrid.implicitWidth

    property bool showIndicator: !!radarModel.activeVehicle && !radarModel.activeVehicle.isOfflineEditingVehicle

    Accessible.role: Accessible.Button
    Accessible.name: radarModel.toolbarEntries.map(entry => entry.direction + " " + radarModel.toolbarDistanceText(entry.fact, true)).join(", ")
    Accessible.onPressAction: mainWindow.showIndicatorDrawer(indicatorPage, control)

    QtObject {
        id: radarModel

        readonly property var  flyViewCustomSettings: QGroundControl.corePlugin ? QGroundControl.corePlugin.flyViewCustomSettings : null
        readonly property var  alertDistanceFact:    flyViewCustomSettings ? flyViewCustomSettings.proximityRadarAlertDistance : null
        readonly property real alertDistanceMeters:  alertDistanceFact && isFinite(Number(alertDistanceFact.rawValue))
                                                     ? Number(alertDistanceFact.rawValue)
                                                     : 5.0
        readonly property var  activeVehicle:         QGroundControl.multiVehicleManager.activeVehicleAvailable
                                                      ? QGroundControl.multiVehicleManager.activeVehicle : null
        readonly property var  distanceSensors:       activeVehicle ? activeVehicle.distanceSensors : null
        readonly property var  freshness:             activeVehicle?.autopilotPlugin?.proximityRadarFreshness
        readonly property var  directions:            freshness ? freshness.directions : ({})
        readonly property var  entries:              distanceSensors ? [
            { fact: distanceSensors.rotationNone,     direction: qsTr("Forward"), label: qsTr("F"), position: 0, fixedInDetails: true },
            { fact: distanceSensors.rotationYaw45,    direction: qsTr("Forward/Right") },
            { fact: distanceSensors.rotationYaw90,    direction: qsTr("Right"),   label: qsTr("R"), position: 3, fixedInDetails: true },
            { fact: distanceSensors.rotationYaw135,   direction: qsTr("Rear/Right") },
            { fact: distanceSensors.rotationYaw180,   direction: qsTr("Rear"),    fixedInDetails: true },
            { fact: distanceSensors.rotationYaw225,   direction: qsTr("Rear/Left") },
            { fact: distanceSensors.rotationYaw270,   direction: qsTr("Left"),    label: qsTr("L"), position: 2, fixedInDetails: true },
            { fact: distanceSensors.rotationYaw315,   direction: qsTr("Forward/Left") },
            { fact: distanceSensors.rotationPitch90,  direction: qsTr("Up") },
            { fact: distanceSensors.rotationPitch270, direction: qsTr("Down"),    label: qsTr("D"), position: 1 }
        ] : []
        readonly property var toolbarEntries: entries.filter(entry => entry.label).sort((a, b) => a.position - b.position)

        function factAvailable(fact) {
            return !!fact && directions[fact.name] === true && Number.isFinite(fact.rawValue)
        }

        function factInAlert(fact) {
            return factAvailable(fact) && fact !== distanceSensors.rotationPitch270 && fact.rawValue < alertDistanceMeters
        }

        function toolbarDistanceText(fact, withUnits) {
            return factAvailable(fact) ? fact.value.toFixed(0) + (withUnits ? " " + fact.units : "") : "—"
        }
    }

    FontMetrics {
        id: distanceMetrics
        font.family:    ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize

        readonly property real cellWidth: {
            const labelWidths = radarModel.toolbarEntries.map(entry => distanceMetrics.advanceWidth(entry.label))
            const valueWidth = advanceWidth(radarModel.distanceSensors?.rotationNone.units === "ft" ? "8888" : "888")
            const gap = Math.max(2, Math.round(averageCharacterWidth / 3))
            return Math.ceil(Math.max(0, ...labelWidths) + valueWidth) + gap
        }
    }

    Grid {
        id: distanceGrid
        anchors.centerIn: parent
        columns:          2
        columnSpacing:    Math.floor(distanceMetrics.averageCharacterWidth)

        Repeater {
            model: radarModel.toolbarEntries

            delegate: Item {
                id: cell
                required property var modelData
                readonly property bool alert: radarModel.factInAlert(modelData.fact)
                readonly property color textColor: alert ? QGroundControl.globalPalette.colorRed : QGroundControl.globalPalette.text

                width:  distanceMetrics.cellWidth
                height: Math.max(direction.implicitHeight, distance.implicitHeight)

                Rectangle {
                    anchors.fill: parent
                    visible:      cell.alert
                    color:        QGroundControl.globalPalette.colorRed

                    SequentialAnimation on opacity {
                        running: cell.alert
                        loops:   Animation.Infinite
                        NumberAnimation { from: 0.05; to: 0.25; duration: 400 }
                        NumberAnimation { from: 0.25; to: 0.05; duration: 400 }
                    }
                }

                QGCLabel {
                    id: direction
                    anchors.verticalCenter: parent.verticalCenter
                    font:  distanceMetrics.font
                    text:  cell.modelData.label
                    color: cell.textColor
                }

                QGCLabel {
                    id: distance
                    anchors.right:    parent.right
                    anchors.baseline: direction.baseline
                    font:  distanceMetrics.font
                    text:  radarModel.toolbarDistanceText(cell.modelData.fact, false)
                    color: radarModel.factAvailable(cell.modelData.fact) ? cell.textColor : QGroundControl.globalPalette.colorGrey
                }
            }
        }
    }

    MouseArea {
        anchors.centerIn: parent
        width:            parent.width
        height:           Math.max(parent.height, ScreenTools.defaultFontPixelHeight * 2.2)
        enabled:          control.showIndicator
        onClicked:        mainWindow.showIndicatorDrawer(indicatorPage, control)
    }

    Component {
        id: indicatorPage

        ProximityRadarIndicatorPage {
            radarData: radarModel
        }
    }
}
