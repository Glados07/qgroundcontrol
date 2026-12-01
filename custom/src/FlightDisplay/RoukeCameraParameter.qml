/****************************************************************************
 * One editable parameter. Draft values never stand in for device state.
 ****************************************************************************/
import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Controls as QtControls
import QGroundControl.ScreenTools

Rectangle {
    id: root
    required property var manager
    required property string parameterKey
    required property string title
    property string hint: ""
    property string unit: ""
    property int minimum: 0
    property int maximum: 2147483647
    property var options: []
    property bool readable: false
    property bool showReadSupportHint: true
    // Some commands report a physical value but accept a separate setting code.
    property bool syncReportedValueToDraft: true
    property Item popupBoundsItem
    property real minimumEditorWidth: ScreenTools.defaultFontPixelWidth * 6
    property real sharedEditorWidth: 0
    property real sharedActionsWidth: 0
    property real controlHeight: Math.max(ScreenTools.defaultFontPixelHeight * 1.65,
                                          ScreenTools.isMobile ? ScreenTools.minTouchPixels * 0.75 : 0)
    property real actionWidth: ScreenTools.defaultFontPixelWidth * 7
    property int resetSerial: 0
    property bool dirty: false
    property var optionDraftValue: undefined
    property var submittedValue: undefined
    property var appliedValue: undefined
    property bool awaitingApply: false
    property bool showSeparator: true
    readonly property bool known: Boolean(manager && manager.cameraParameters
                                          && manager.cameraParameters[parameterKey] !== undefined)
    readonly property var confirmedValue: known ? manager.cameraParameters[parameterKey] : undefined
    readonly property bool online: Boolean(manager && manager.enabled && manager.sdkResponding)
    readonly property string verification: manager && manager.cameraParameterVerification
                                           ? (manager.cameraParameterVerification[parameterKey] || "") : ""
    readonly property bool verifying: verification === "applying" || verification === "verifying"
    readonly property bool verificationFailed: verification === "mismatch" || verification === "unverified"
    readonly property string statusText: verification === "applying" ? qsTr("Applying…")
                                        : verification === "verifying" ? qsTr("Verifying…")
                                        : verification === "mismatch" ? qsTr("Value differs")
                                        : verification === "unverified" ? qsTr("Not verified")
                                        : verification === "reported" && !pending ? qsTr("Read back")
                                        : pending ? qsTr("Waiting for payload…") : ""
    readonly property string valueStatusText: !known ? qsTr("Not confirmed")
        : !online || verifying || verification === "unverified"
          ? qsTr("Last confirmed: %1").arg(valueText(confirmedValue))
          : qsTr("Confirmed: %1").arg(valueText(confirmedValue))
    readonly property bool busy: Boolean(manager && manager.pending)
    readonly property bool pending: Boolean(busy && manager.pendingParameter === parameterKey)
    readonly property bool showRead: readable && (!known || !online || pending || verifying || verificationFailed)
    // A read can establish the first payload response. Writes still require
    // a responding endpoint, while offline drafts remain editable.
    readonly property bool canRead: Boolean(manager && manager.enabled
                                            && manager.controlAvailable && !busy)
    readonly property bool canControl: Boolean(manager && manager.enabled && manager.sdkResponding
                                               && manager.controlAvailable && !busy)
    readonly property bool hasOptions: options.length > 0
    readonly property var draftValue: hasOptions
                                     ? optionDraftValue
                                     : (numeric.text.length && numeric.acceptableInput ? Number(numeric.text) : undefined)
    readonly property bool valid: draftValue !== undefined && isFinite(draftValue)
                                 && Math.floor(draftValue) === draftValue
                                 && draftValue >= minimum && draftValue <= maximum
    readonly property bool wideLayout: width >= ScreenTools.defaultFontPixelWidth * 28
    readonly property real numericEditorWidth: Math.max(numericMetrics.advanceWidth, minimumMetrics.advanceWidth)
                                               + numeric.leftPadding + numeric.rightPadding + 3
    readonly property real optionEditorWidth: {
        if (optionMetrics.font.pointSize <= 0) return minimumEditorWidth
        let widest = 0
        for (let i = 0; i < options.length; ++i)
            widest = Math.max(widest, optionMetrics.advanceWidth(options[i].text))
        return widest + ScreenTools.defaultFontPixelHeight * 0.8 + ScreenTools.defaultFontPixelWidth * 2.2 + 3
    }
    readonly property real naturalEditorWidth: Math.max(minimumEditorWidth,
        hasOptions ? optionEditorWidth : numericEditorWidth)
    readonly property real preferredEditorWidth: Math.max(naturalEditorWidth, sharedEditorWidth)
    readonly property real editorFontPointSize: ScreenTools.defaultFontPointSize * 0.95
    readonly property real columnGap: ScreenTools.defaultFontPixelWidth * 0.5
    readonly property real naturalActionsWidth: Math.max(actionWidth, applyButton.implicitWidth)
    readonly property real actionsWidth: Math.max(naturalActionsWidth, sharedActionsWidth)
    readonly property bool inlineEditorLayout: layout.width >= preferredEditorWidth + actionsWidth
        + ScreenTools.defaultFontPixelWidth * 9 + columnGap * 2
    readonly property bool inlineActions: layout.width >= preferredEditorWidth + actionsWidth + columnGap
    readonly property real editorOffset: layout.x + inputGrid.x + editorItem.x
    readonly property real actualEditorWidth: editorItem.width
    readonly property real inset: ScreenTools.defaultFontPixelHeight * 0.22
    readonly property real horizontalInset: ScreenTools.defaultFontPixelWidth * 0.45
    objectName: "parameter_" + parameterKey
    implicitHeight: layout.implicitHeight + inset * 2
    radius: ScreenTools.defaultFontPixelHeight * 0.25
    color: pending ? "#24c4dbe5" : "transparent"

    CameraControlFont { id: controlFont }
    TextMetrics { id: numericMetrics; font: numeric.font; text: String(root.maximum) }
    TextMetrics { id: minimumMetrics; font: numeric.font; text: String(root.minimum) }
    FontMetrics { id: optionMetrics; font: choices.font }
    component EditorSurface: Rectangle {
        property bool controlEnabled: true
        property bool focused: false
        property bool pointerOver: false
        radius: ScreenTools.defaultFontPixelHeight * 0.2
        color: controlEnabled ? "#38ffffff" : "#18ffffff"
        border.width: 1
        border.color: !controlEnabled ? "#40aab8c2" : focused ? "#6f9eaf"
                      : pointerOver ? "#a7bfce" : "#80aab8c2"
        Behavior on border.color { ColorAnimation { duration: 100 } }
    }
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: root.horizontalInset
        anchors.rightMargin: root.horizontalInset
        height: 1
        visible: root.showSeparator
        color: "#50aab8c2"
    }

    function valueText(value) {
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === Number(value)) return String(value) + " · " + options[i].text
        }
        return String(value) + (unit.length ? " " + unit : "")
    }
    function syncDraft() {
        if (!syncReportedValueToDraft) return
        // A read updates the report beside the editor, never an unsent edit.
        // A successful confirmation only settles a draft that still matches it.
        if (dirty) {
            if (!known || draftValue !== confirmedValue || verifying || verificationFailed) return
            dirty = false
        }
        const value = known ? confirmedValue : undefined
        numeric.text = value === undefined ? "" : String(value)
        optionDraftValue = value
        syncOptionSelection()
    }
    function syncOptionSelection() {
        choices.currentIndex = -1
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === Number(optionDraftValue)) choices.currentIndex = i
        }
    }
    function editDraft() {
        dirty = true
        appliedValue = undefined
    }
    function applyDraft() {
        submittedValue = draftValue
        appliedValue = undefined
        awaitingApply = false
        awaitingApply = manager.setCameraParameter(parameterKey, submittedValue)
        updateApplyResult()
    }
    function updateApplyResult() {
        if (!awaitingApply || !manager) return
        const state = manager.cameraParameterVerification ? (manager.cameraParameterVerification[parameterKey] || "") : ""
        if ((manager.pending && manager.pendingParameter === parameterKey)
                || state === "applying" || state === "verifying") return
        awaitingApply = false
        const value = manager.cameraParameters ? manager.cameraParameters[parameterKey] : undefined
        if (manager.enabled && manager.sdkResponding && value !== undefined && !manager.lastError
                && state !== "mismatch" && state !== "unverified"
                && (syncReportedValueToDraft ? value === submittedValue : state === "reported")) {
            appliedValue = submittedValue
        }
    }
    Connections {
        target: root.manager
        // Capture the result before another command can replace lastError.
        function onStateChanged() { root.updateApplyResult() }
    }
    // Translated labels rebuild the model; retain the selected protocol value.
    onOptionsChanged: Qt.callLater(syncOptionSelection)
    onConfirmedValueChanged: syncDraft()
    onVerificationChanged: syncDraft()
    onKnownChanged: if (!known) appliedValue = undefined
    onOnlineChanged: if (!online) appliedValue = undefined
    onManagerChanged: { appliedValue = undefined; awaitingApply = false }
    onPendingChanged: {
        // A successful reply may report the same device value as before,
        // including when the requested value was adjusted by the camera.
        // Failed writes retain the draft so the operator can retry it.
        if (!pending && manager && !manager.lastError) syncDraft()
    }
    onVisibleChanged: if (!visible) choices.popup.close()
    onResetSerialChanged: choices.popup.close()
    Component.onCompleted: syncDraft()

    ColumnLayout {
        id: layout
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: root.horizontalInset
        anchors.rightMargin: root.horizontalInset
        anchors.topMargin: root.inset
        spacing: ScreenTools.defaultFontPixelHeight * 0.12
        GridLayout {
            id: inputGrid
            Layout.fillWidth: true
            columns: root.inlineActions ? 3 : 1
            columnSpacing: root.columnGap
            rowSpacing: ScreenTools.defaultFontPixelHeight * 0.15
            Text {
                id: titleLabel
                Layout.fillWidth: true
                Layout.columnSpan: root.inlineEditorLayout ? 1 : parent.columns
                text: root.title
                color: "#152733"
                font.family: controlFont.status === FontLoader.Ready ? controlFont.name : ScreenTools.normalFontFamily
                font.styleName: ""
                font.pointSize: root.editorFontPointSize
                font.weight: Font.Medium
                wrapMode: Text.Wrap
            }
            Item {
                visible: !root.inlineEditorLayout && root.inlineActions
                Layout.fillWidth: true
            }
            Item {
                id: editorItem
                Layout.alignment: Qt.AlignRight
                Layout.preferredWidth: Math.min(root.preferredEditorWidth, layout.width)
                Layout.minimumWidth: Layout.preferredWidth
                Layout.maximumWidth: Layout.preferredWidth
                Layout.preferredHeight: root.controlHeight
                QtControls.TextField {
                    id: numeric
                    objectName: "editor_" + root.parameterKey
                    Accessible.name: root.title
                    anchors.fill: parent
                    visible: !root.hasOptions
                    enabled: !root.busy
                    placeholderText: ""
                    color: enabled ? "#152733" : "#8b98a3"
                    placeholderTextColor: "#3d5262"
                    selectionColor: "#c5e1e9"
                    selectedTextColor: "#152733"
                    font.family: controlFont.status === FontLoader.Ready ? controlFont.name : ScreenTools.normalFontFamily
                    font.styleName: ""
                    font.pointSize: root.editorFontPointSize
                    font.weight: Font.Medium
                    hoverEnabled: true
                    leftPadding: ScreenTools.defaultFontPixelWidth * 0.6
                    rightPadding: root.unit.length ? unitLabel.implicitWidth + ScreenTools.defaultFontPixelWidth * 1.2
                                                  : ScreenTools.defaultFontPixelWidth * 0.6
                    Text {
                        id: unitLabel
                        anchors.right: parent.right
                        anchors.rightMargin: ScreenTools.defaultFontPixelWidth * 0.6
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root.unit.length > 0
                        text: root.unit
                        color: "#3d5262"
                        font.family: ScreenTools.normalFontFamily
                        font.pointSize: ScreenTools.smallFontPointSize
                        font.weight: Font.Medium
                    }
                    inputMethodHints: Qt.ImhDigitsOnly
                    validator: IntValidator { bottom: root.minimum; top: root.maximum }
                    onTextEdited: root.editDraft()
                    background: EditorSurface {
                        controlEnabled: numeric.enabled
                        focused: numeric.activeFocus
                        pointerOver: numeric.hovered
                    }
                }
                QtControls.ComboBox {
                    id: choices
                    objectName: "choice_" + root.parameterKey
                    Accessible.name: root.title
                    anchors.fill: parent
                    visible: root.hasOptions
                    enabled: !root.busy
                    model: root.options
                    textRole: "text"
                    currentIndex: -1
                    onWidthChanged: if (optionPopup.visible) optionPopup.reposition()
                    onHeightChanged: if (optionPopup.visible) optionPopup.reposition()
                    onActivated: function(index) {
                        root.optionDraftValue = root.options[index].value
                        root.editDraft()
                    }
                    font.family: controlFont.status === FontLoader.Ready ? controlFont.name : ScreenTools.normalFontFamily
                    font.styleName: ""
                    font.pointSize: root.editorFontPointSize
                    font.weight: Font.Medium
                    hoverEnabled: true
                    leftPadding: 0
                    rightPadding: 0
                    contentItem: Text {
                        leftPadding: ScreenTools.defaultFontPixelWidth * 0.6
                        rightPadding: ScreenTools.defaultFontPixelHeight * 0.8 + ScreenTools.defaultFontPixelWidth * 1.2
                        text: choices.currentIndex < 0 ? "" : choices.displayText
                        color: !choices.enabled ? "#8b98a3" : choices.currentIndex < 0 ? "#3d5262" : "#152733"
                        font: choices.font
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                    indicator: CameraControlIcon {
                        width: ScreenTools.defaultFontPixelHeight * 0.8
                        height: width
                        x: choices.width - width - ScreenTools.defaultFontPixelWidth * 0.6
                        anchors.verticalCenter: parent.verticalCenter
                        kind: "chevronDown"
                        color: choices.enabled ? "#3d5262" : "#8b98a3"
                    }
                    background: EditorSurface {
                        controlEnabled: choices.enabled
                        focused: choices.activeFocus
                        pointerOver: choices.hovered
                    }
                    delegate: QtControls.ItemDelegate {
                        required property var modelData
                        required property int index
                        width: choices.popup.availableWidth
                        height: root.controlHeight
                        leftPadding: ScreenTools.defaultFontPixelWidth * 0.6
                        rightPadding: leftPadding
                        highlighted: choices.highlightedIndex === index
                        contentItem: Text {
                            text: modelData.text
                            color: "#152733"
                            font: choices.font
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                        }
                        background: Rectangle {
                            radius: ScreenTools.defaultFontPixelHeight * 0.25
                            color: parent.highlighted ? "#50b9d0dc" : "transparent"
                        }
                    }
                    popup: QtControls.Popup {
                        id: optionPopup
                        objectName: "options_" + root.parameterKey
                        y: choices.height + 2
                        width: choices.width
                        padding: 2
                        closePolicy: QtControls.Popup.CloseOnEscape | QtControls.Popup.CloseOnPressOutside
                        function reposition() {
                            const bounds = root.popupBoundsItem || (root.Window.window ? root.Window.window.contentItem : null)
                            const p = bounds ? bounds.mapToItem(choices, 0, 0) : Qt.point(0, -choices.height)
                            const top = p.y + 2
                            const bottom = bounds ? p.y + bounds.height - 2 : ScreenTools.defaultFontPixelHeight * 15
                            const above = Math.max(0, -top - 2)
                            const below = Math.max(0, bottom - choices.height - 2)
                            const desired = Math.min(optionList.contentHeight + padding * 2,
                                                     ScreenTools.defaultFontPixelHeight * 10)
                            const openBelow = below >= desired || below >= above
                            height = Math.min(desired, Math.max(0, bottom - top), openBelow ? below : above)
                            y = Math.max(top, Math.min(bottom - height,
                                openBelow ? choices.height + 2 : -height - 2))
                            width = Math.min(choices.width, bounds ? Math.max(0, bounds.width - 4) : choices.width)
                            x = bounds ? Math.max(p.x + 2, Math.min(0, p.x + bounds.width - width - 2)) : 0
                        }
                        onAboutToShow: reposition()
                        onOpened: reposition()
                        Connections {
                            target: root.popupBoundsItem
                            function onWidthChanged() { if (optionPopup.visible) optionPopup.reposition() }
                            function onHeightChanged() { if (optionPopup.visible) optionPopup.reposition() }
                        }
                        contentItem: ListView {
                            id: optionList
                            clip: true
                            implicitHeight: contentHeight
                            model: choices.popup.visible ? choices.delegateModel : null
                            currentIndex: choices.highlightedIndex
                            onContentHeightChanged: if (optionPopup.visible) optionPopup.reposition()
                            QtControls.ScrollIndicator.vertical: QtControls.ScrollIndicator {
                                contentItem: Rectangle {
                                    implicitWidth: 4
                                    implicitHeight: 20
                                    radius: 2
                                    color: "#8b98a3"
                                }
                            }
                        }
                        background: Rectangle { color: "#ccf5f7fa"; radius: 4; border.color: "#8fa6b3" }
                    }
                }
            }
            RoukeCameraButton {
                id: applyButton
                objectName: "apply_" + root.parameterKey
                Layout.alignment: Qt.AlignRight
                Layout.preferredWidth: Math.min(root.actionsWidth, layout.width)
                Layout.minimumWidth: Layout.preferredWidth
                Layout.maximumWidth: Layout.preferredWidth
                Layout.preferredHeight: root.controlHeight
                Layout.minimumHeight: root.controlHeight
                Layout.maximumHeight: root.controlHeight
                compact: true
                font.pointSize: root.editorFontPointSize
                leftPadding: ScreenTools.defaultFontPixelWidth * 0.4
                rightPadding: leftPadding
                text: qsTr("Apply")
                showApplyIndicator: true
                applySucceeded: root.online && root.known && root.valid && !root.pending
                                && !root.verifying && !root.verificationFailed
                                && root.appliedValue !== undefined && root.draftValue === root.appliedValue
                primary: root.dirty || !root.known
                enabled: root.canControl && root.valid
                onClicked: root.applyDraft()
            }
        }
        Item {
            Layout.fillWidth: true
            implicitHeight: Math.max(statusDetails.implicitHeight, root.showRead ? root.controlHeight : 0)
            GridLayout {
                id: statusDetails
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, parent.width - (root.showRead ? root.controlHeight + root.columnGap : 0))
                columns: root.wideLayout ? 2 : 1
                columnSpacing: root.columnGap
                rowSpacing: ScreenTools.defaultFontPixelHeight * 0.08
                Rectangle {
                    objectName: "confirmation_" + root.parameterKey
                    Layout.fillWidth: true
                    implicitWidth: badgeText.implicitWidth
                    implicitHeight: badgeText.implicitHeight
                    color: "transparent"
                    Text {
                        id: badgeText
                        objectName: "confirmed_" + root.parameterKey
                        width: parent.width
                        text: (root.statusText.length ? root.statusText + " · " : "") + root.valueStatusText
                        color: root.verificationFailed ? "#96621d" : root.pending || root.verifying ? "#176b83"
                               : root.known && root.online ? "#236548" : "#3d5262"
                        font.family: ScreenTools.normalFontFamily
                        font.pointSize: ScreenTools.smallFontPointSize
                        wrapMode: Text.Wrap
                    }
                }
                Text {
                    id: hintLabel
                    objectName: "hint_" + root.parameterKey
                    Layout.fillWidth: !root.wideLayout
                    Layout.maximumWidth: root.wideLayout ? statusDetails.width * 0.5 : statusDetails.width
                    Layout.alignment: root.wideLayout ? Qt.AlignRight : Qt.AlignLeft
                    visible: text.length > 0
                    text: root.hint + (!root.readable && root.showReadSupportHint
                                      ? (root.hint.length ? " · " : "") + qsTr("Set only; no read command.")
                                      : "")
                    color: "#526674"
                    font.family: ScreenTools.normalFontFamily
                    font.pointSize: ScreenTools.smallFontPointSize
                    wrapMode: Text.WordWrap
                }
            }
            RoukeCameraButton {
                objectName: "read_" + root.parameterKey
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: root.controlHeight
                height: root.controlHeight
                visible: root.showRead
                compact: true
                text: qsTr("Read")
                iconName: "read"
                iconOnly: true
                subtle: true
                enabled: root.canRead
                onClicked: root.manager.requestCameraParameter(root.parameterKey)
            }
        }
    }
}
