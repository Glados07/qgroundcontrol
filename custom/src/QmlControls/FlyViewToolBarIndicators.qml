/****************************************************************************
 *
 * (c) 2009-2020 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

import QtQuick

import QGroundControl
import QGroundControl.ScreenTools
import QGroundControl.Toolbar

//-------------------------------------------------------------------------
//-- Toolbar Indicators
Row {
    id:                 indicatorRow
    anchors.top:        parent.top
    anchors.bottom:     parent.bottom
    anchors.margins:    indicatorMargin
    spacing:            ScreenTools.defaultFontPixelWidth * 1.75

    readonly property real indicatorMargin:         ScreenTools.defaultFontPixelHeight * 0.66
    readonly property url  remoteIDIndicatorSource: _vehicleIndicators.remoteID

    readonly property var    _activeVehicle:        QGroundControl.multiVehicleManager.activeVehicle
    readonly property var    _vehicleIndicators:    vehicleToolIndicators()
    readonly property string _uniRcIndicatorSource: "qrc:/Custom/qml/QGroundControl/Toolbar/UniRcLinkIndicator.qml"

    function vehicleToolIndicators() {
        const indicators = { scrollable: [], remoteID: "" }
        if (!_activeVehicle) {
            return indicators
        }
        const nativeIndicators = _activeVehicle.toolIndicators
        let insertUniRc = !!QGroundControl.corePlugin?.uniRcChannelController

        for (let index = 0; index < nativeIndicators.length; ++index) {
            const source = String(nativeIndicators[index])
            // Only pin RID when the firmware provides it. Keep the original resource URL.
            if (source.endsWith("/RemoteIDIndicator.qml")) {
                indicators.remoteID = source
                continue
            }
            if (insertUniRc && source.endsWith("/GimbalIndicator.qml")) {
                indicators.scrollable.push(_uniRcIndicatorSource)
                insertUniRc = false
            }
            indicators.scrollable.push(nativeIndicators[index])
        }
        // Some firmware (for example ArduSub) has no gimbal indicator.
        if (insertUniRc) {
            indicators.scrollable.push(_uniRcIndicatorSource)
        }
        return indicators
    }

    Repeater {
        id:     appRepeater
        model:  QGroundControl.corePlugin.toolBarIndicators
        Loader {
            anchors.top:        parent.top
            anchors.bottom:     parent.bottom
            source:             modelData
            visible:            item.showIndicator
        }
    }

    Repeater {
        id:     toolIndicatorsRepeater
        model:  indicatorRow._vehicleIndicators.scrollable

        Loader {
            objectName:         String(modelData) === indicatorRow._uniRcIndicatorSource ? "uniRcLinkIndicatorLoader" : ""
            anchors.top:        parent.top
            anchors.bottom:     parent.bottom
            source:             modelData
            visible:            item ? item.showIndicator : false
        }
    }

    Repeater {
        model: _activeVehicle ? _activeVehicle.modeIndicators : []
        Loader {
            anchors.top:        parent.top
            anchors.bottom:     parent.bottom
            source:             modelData
            visible:            item.showIndicator
        }
    }

}
