/****************************************************************************
 *
 * Fly View 右侧相机控制区域覆盖。
 * 启用 A8 Mini 或柔克负载时，加载对应的相机控制栏；
 * 两个模块均关闭时自动回退 QGC 原生 PhotoVideoControl。
 *
 ****************************************************************************/

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QtControls

import QGroundControl
import QGroundControl.Controls
import QGroundControl.FlightDisplay
import QGroundControl.FlightMap
import QGroundControl.ScreenTools
import Custom.FlightDisplay as CustomFlightDisplay

Item {
    id: root

    property real spacing: 5
    implicitHeight: contentLayout.implicitHeight
    width: Math.max(_rightPanelWidth,
                    cameraControlDock.visible
                    ? cameraControlDock.implicitWidth
                    : 0)

    property var _activeVehicle: globals.activeVehicle
    property var _gimbalManager: QGroundControl.corePlugin
                                 ? QGroundControl.corePlugin.gimbalControlManager
                                 : null
    property var _roukeManager: QGroundControl.corePlugin
                              ? QGroundControl.corePlugin.roukeControlManager
                              : null
    property bool _a8Enabled: Boolean(_gimbalManager && _gimbalManager.enabled)
    property bool _roukeEnabled: Boolean(_roukeManager && _roukeManager.enabled)
    property bool _usePrivateCameraControl: _a8Enabled || _roukeEnabled
    property var _linkController: QGroundControl.corePlugin
                                 ? (QGroundControl.corePlugin.flyViewLinkController || null) : null
    readonly property bool _linkSettingsExpanded: linkSettingsPopup.visible
    property int _selectedCamera: 0 // 0: A8 Mini, 1: Rouke
    property bool _cameraControlsExpanded: false
    readonly property string _mainViewKey: typeof _cameraMainViewKey !== "undefined"
                                           ? _cameraMainViewKey : "map"
    function selectCamera(cameraIndex) {
        if (_selectedCamera === cameraIndex) {
            return
        }

        if (cameraControlLoader && cameraControlLoader.item
                && typeof cameraControlLoader.item.closeTransientUi === "function") {
            cameraControlLoader.item.closeTransientUi()
        }
        _selectedCamera = cameraIndex
    }

    function normalizeSelectedCamera() {
        if (_selectedCamera === 0 && !_a8Enabled && _roukeEnabled) {
            selectCamera(1)
        } else if (_selectedCamera === 1 && !_roukeEnabled && _a8Enabled) {
            selectCamera(0)
        }
    }

    function syncCameraToMainView() {
        if (_mainViewKey === "video1" && _a8Enabled) {
            selectCamera(0)
        } else if (_mainViewKey === "video2" && _roukeEnabled) {
            selectCamera(1)
        } else {
            // Map/mission view preserves the user's current panel. Disabled
            // camera modules still use the existing enabled-module fallback.
            normalizeSelectedCamera()
        }
    }

    on_MainViewKeyChanged: syncCameraToMainView()
    on_A8EnabledChanged: syncCameraToMainView()
    on_RoukeEnabledChanged: syncCameraToMainView()
    on_UsePrivateCameraControlChanged: if (!_usePrivateCameraControl) _cameraControlsExpanded = false
    on_CameraControlsExpandedChanged: {
        if (_cameraControlsExpanded) {
            linkSettingsPopup.close()
            syncCameraToMainView()
        } else if (cameraControlLoader.item
                && typeof cameraControlLoader.item.closeTransientUi === "function") {
            cameraControlLoader.item.closeTransientUi()
        }
    }
    onVisibleChanged: if (!visible) linkSettingsPopup.close()
    on_LinkControllerChanged: if (!_linkController) linkSettingsPopup.close()
    function toggleLinkSettings() {
        if (linkSettingsPopup.visible) {
            linkSettingsPopup.close()
        } else {
            _cameraControlsExpanded = false
            linkSettingsPopup.showPage(0)
        }
    }
    Component.onCompleted: syncCameraToMainView()

    CustomFlightDisplay.WeakSignalPrompt {
        manager: root._linkController
        parent: cameraControlDock
        flightViewVisible: root.visible
    }

    CustomFlightDisplay.FlyViewLinkSettings {
        id: linkSettingsPopup
        manager: root._linkController
        primaryVideoFact: QGroundControl.settingsManager && QGroundControl.settingsManager.videoSettings
                          ? QGroundControl.settingsManager.videoSettings.rtspUrl : null
        secondaryVideoFact: QGroundControl.corePlugin && QGroundControl.corePlugin.videoCustomSettings
                            ? QGroundControl.corePlugin.videoCustomSettings.secondaryRtspUrl : null
        anchorItem: entryColumn
        toggleItem: linkPanelToggle
        boundsItem: typeof _cameraSettingsBounds !== "undefined" ? _cameraSettingsBounds : root
    }

    ColumnLayout {
        id: contentLayout
        width: root.width
        height: Math.min(implicitHeight, root.height)
        spacing: root.spacing

        TerrainProgress {
            Layout.alignment:       Qt.AlignTop | Qt.AlignRight
            Layout.preferredWidth:  _rightPanelWidth
        }

        // 选择器通过 Custom.FlightDisplay 导出；相机面板继续用显式 custom QRC 加载。
        // The camera entry stays on the right; panels expand to its left.
        // Keep the loaded panel alive while hidden so drafts and recording UI survive.
        // The native widget layer anchors this column above the bottom instruments.
        // Respect that available height instead of allowing minimum-size controls
        // to overflow onto the compass. Small screens scroll without shrinking taps.
        RowLayout {
            id: cameraControlDock
            objectName: "cameraControlDock"
            visible: root._usePrivateCameraControl || Boolean(root._linkController)
            Layout.alignment: Qt.AlignTop | Qt.AlignRight
            Layout.preferredWidth: implicitWidth
            Layout.preferredHeight: implicitHeight
            Layout.minimumHeight: Math.min(entryColumn.implicitHeight, implicitHeight)
            Layout.maximumHeight: implicitHeight
            Layout.fillHeight: true
            spacing: ScreenTools.defaultFontPixelHeight * 0.35

            Flickable {
                id: privateCameraControlLayout
                objectName: "cameraColumnScroll"

                visible: root._usePrivateCameraControl && root._cameraControlsExpanded
                Layout.alignment: Qt.AlignTop | Qt.AlignRight
                Layout.preferredWidth: implicitWidth
                Layout.preferredHeight: implicitHeight
                Layout.minimumHeight: 0
                Layout.maximumHeight: implicitHeight
                Layout.fillHeight: true
                implicitWidth: privateCameraColumn.implicitWidth
                implicitHeight: privateCameraColumn.implicitHeight
                contentWidth: width
                contentHeight: privateCameraColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                // Layouts round the viewport to whole pixels at fractional font scales.
                interactive: contentHeight > height + 1
                QtControls.ScrollIndicator.vertical: QtControls.ScrollIndicator {
                    active: privateCameraControlLayout.interactive
                    visible: privateCameraControlLayout.interactive
                    padding: 1
                    contentItem: Rectangle {
                        implicitWidth: 3
                        radius: width / 2
                        color: "#8299a6"
                    }
                }
                WheelHandler {
                    target: null
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: function(event) {
                        // Keep wheel input over the rail from zooming the map below.
                        event.accepted = true
                        if (!privateCameraControlLayout.interactive) return
                        const delta = event.pixelDelta.y || event.angleDelta.y / 120 * ScreenTools.defaultFontPixelHeight * 3
                        privateCameraControlLayout.contentY = Math.max(0,
                            Math.min(privateCameraControlLayout.contentHeight - privateCameraControlLayout.height,
                                     privateCameraControlLayout.contentY - delta))
                    }
                }

                property real rightEdgeCenterInset: visible ? parent.width - x : 0

                ColumnLayout {
                    id: privateCameraColumn
                    width: privateCameraControlLayout.width
                    spacing: ScreenTools.defaultFontPixelHeight * 0.35

                    CustomFlightDisplay.CameraPayloadSelector {
                        id: cameraSelector
                        visible: root._a8Enabled && root._roukeEnabled
                        Layout.alignment: Qt.AlignHCenter
                        Layout.preferredWidth: implicitWidth
                        Layout.preferredHeight: implicitHeight
                        selectedCamera: root._selectedCamera
                        a8Online: Boolean(root._gimbalManager && root._gimbalManager.sdkResponding)
                        roukeOnline: Boolean(root._roukeManager && root._roukeManager.sdkResponding)
                        roukePending: Boolean(root._roukeManager && root._roukeManager.pending)
                        onCameraSelected: function(cameraIndex) { root.selectCamera(cameraIndex) }
                    }

                    Loader {
                        id: cameraControlLoader

                        active: root._usePrivateCameraControl
                        visible: Boolean(active && item)
                        source: root._selectedCamera === 1
                                ? "qrc:/Custom/qml/QGroundControl/FlightDisplay/RoukeCameraControl.qml"
                                : "qrc:/Custom/qml/QGroundControl/FlightDisplay/GimbalCameraControl.qml"
                        Layout.alignment: Qt.AlignTop | Qt.AlignHCenter
                        Layout.preferredWidth: item ? item.implicitWidth : 0
                        Layout.preferredHeight: item ? item.implicitHeight : 0
                        Layout.minimumWidth: Layout.preferredWidth
                        Layout.minimumHeight: Layout.preferredHeight

                        onLoaded: {
                            privateCameraControlLayout.contentY = 0
                            // Keep the old item's manager stable while Loader destroys it.
                            // Its teardown can still cancel A8 continuous zoom after the
                            // selected camera has already changed to Rouke.
                            const loadedCameraIndex = root._selectedCamera
                            item.showConnectionStatus = Qt.binding(function() {
                                return !(root._a8Enabled && root._roukeEnabled)
                            })
                            if (loadedCameraIndex === 1) {
                                item.settingsAnchorItem = privateCameraControlLayout
                                item.settingsBoundsItem = typeof _cameraSettingsBounds !== "undefined"
                                                          ? _cameraSettingsBounds : root
                            }
                            item.manager = Qt.binding(function() {
                                return loadedCameraIndex === 1 ? root._roukeManager : root._gimbalManager
                            })
                        }

                        onStatusChanged: {
                            if (status === Loader.Error) {
                                console.warn("Camera control failed to load:", source)
                            }
                        }
                    }
                }
            }

            Rectangle {
                id: entryColumn
                objectName: "cameraSettingsEntries"
                readonly property real inset: ScreenTools.defaultFontPixelHeight * 0.18
                Layout.alignment: Qt.AlignTop | Qt.AlignRight
                Layout.minimumWidth: implicitWidth
                Layout.minimumHeight: implicitHeight
                implicitWidth: entryButtons.implicitWidth + 2 * inset
                implicitHeight: entryButtons.implicitHeight
                radius: ScreenTools.defaultFontPixelHeight * 0.6
                color: "#b3f8fafb"
                border.color: "#cbd6de"

                Column {
                    id: entryButtons
                    anchors.centerIn: parent
                    CustomFlightDisplay.CameraControlButton {
                        id: cameraPanelToggle
                        objectName: "cameraPanelToggle"
                        visible: root._usePrivateCameraControl
                        height: implicitHeight + 2 * entryColumn.inset
                        topInset: entryColumn.inset
                        bottomInset: entryColumn.inset
                        iconName: "camera"
                        text: root._cameraControlsExpanded ? qsTr("Collapse camera controls") : qsTr("Expand camera controls")
                        checked: root._cameraControlsExpanded
                        onClicked: root._cameraControlsExpanded = !root._cameraControlsExpanded
                    }
                    Rectangle {
                        visible: cameraPanelToggle.visible
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: linkPanelToggle.width * 0.65
                        height: 1
                        color: "#d2dde2"
                    }
                    CustomFlightDisplay.CameraControlButton {
                        id: linkPanelToggle
                        objectName: "linkPanelToggle"
                        height: implicitHeight + 3 * entryColumn.inset
                        topInset: entryColumn.inset
                        bottomInset: entryColumn.inset
                        iconName: "communication"
                        iconColor: root._linkController && root._linkController.connected ? "#187653" : "#63717d"
                        caption: !root._linkController ? "—"
                                 : root._linkController.selectedProfile === "cellular" ? "4G" : "Local"
                        text: root._linkSettingsExpanded ? qsTr("Collapse link settings") : qsTr("Expand link settings")
                        checked: root._linkSettingsExpanded
                        enabled: Boolean(root._linkController)
                        Accessible.name: text + " " + caption
                        contentItem: Item {
                            scale: linkPanelToggle.down ? 0.94 : 1
                            Behavior on scale { NumberAnimation { duration: 90 } }
                            Column {
                                anchors.centerIn: parent
                                width: parent.width
                                CustomFlightDisplay.CameraControlIcon {
                                    objectName: "activeLinkIcon"
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    width: Math.round(ScreenTools.defaultFontPixelHeight * 1.15)
                                    height: width
                                    kind: linkPanelToggle.iconName
                                    color: linkPanelToggle.iconColor
                                }
                                Text {
                                    objectName: "activeLinkLabel"
                                    width: parent.width
                                    horizontalAlignment: Text.AlignHCenter
                                    text: linkPanelToggle.caption
                                    font.family: ScreenTools.normalFontFamily
                                    font.weight: Font.Bold
                                    font.pixelSize: Math.round(ScreenTools.defaultFontPixelHeight * 0.72)
                                    fontSizeMode: Text.HorizontalFit
                                    minimumPixelSize: Math.max(8, Math.round(font.pixelSize * 0.8))
                                    color: linkPanelToggle.iconColor
                                }
                            }
                        }
                        onClicked: root.toggleLinkSettings()
                    }
                }
            }
        }

        // 模块关闭时保留 QGC 原生拍照/录像功能，避免影响其他相机使用场景。
        Loader {
            id:                     photoVideoControlLoader
            active:                 Boolean(root._activeVehicle && !root._usePrivateCameraControl)
            visible:                active
            sourceComponent:        active ? photoVideoControlComponent : undefined
            Layout.alignment:       Qt.AlignTop | Qt.AlignRight

            property real rightEdgeCenterInset: visible ? parent.width - x : 0

            Component {
                id: photoVideoControlComponent

                PhotoVideoControl {
                }
            }
        }
    }
}
