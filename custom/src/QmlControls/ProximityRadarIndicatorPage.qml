/****************************************************************************
 *
 * (c) 2009-2024 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

import QtQuick
import QtQuick.Layouts

import QGroundControl
import QGroundControl.Controls
import QGroundControl.FactControls
import QGroundControl.ScreenTools

ToolIndicatorPage {
    id: root

    showExpand: false

    required property var radarData

    Connections {
        target: root.radarData
        function onActiveVehicleChanged() {
            if (root.drawer) root.drawer.close()
        }
    }

    contentComponent: Component {
        ColumnLayout {
            spacing: ScreenTools.defaultFontPixelHeight / 2

            SettingsGroupLayout {
                heading:        qsTr("Alert Settings")
                showDividers:   false
                contentSpacing: 0
                Layout.fillWidth: true

                LabelledFactTextField {
                    label:       qsTr("Alert Distance")
                    fact:        root.radarData.alertDistanceFact
                    visible:     fact !== null
                }
            }

            SettingsGroupLayout {
                heading:        qsTr("Proximity Radar")
                showDividers:   false
                contentSpacing: 0
                Layout.fillWidth: true

                Repeater {
                    model: root.radarData.entries

                    delegate: RowLayout {
                        id: radarRow

                        required property var modelData

                        readonly property var   fact:           modelData ? modelData.fact : null
                        readonly property bool  proximityAlert: root.radarData.factInAlert(fact)
                        readonly property color textColor:       proximityAlert ? QGroundControl.globalPalette.colorRed : QGroundControl.globalPalette.text

                        visible: !!modelData.fixedInDetails || (fact && root.radarData.directions[fact.name] !== undefined)
                        spacing: ScreenTools.defaultFontPixelWidth * 2

                        QGCLabel {
                            Layout.fillWidth: true
                            text:             radarRow.modelData ? qsTr("%1 Radar").arg(radarRow.modelData.direction) : ""
                            color:            radarRow.textColor
                        }

                        QGCLabel {
                            readonly property bool available: root.radarData.factAvailable(radarRow.fact)
                            text:  available ? radarRow.fact.valueString + " " + radarRow.fact.units : "—"
                            color: available ? radarRow.textColor : QGroundControl.globalPalette.colorGrey
                        }
                    }
                }
            }
        }
    }
}
