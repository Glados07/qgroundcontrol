"""Qt 6 resource-backed Rouke panel contract test (no network or real settings).

Uses the existing settings-layout UI doubles and the production Rouke panel.
Run directly with PySide6, or pass a prebuilt Qt 6 --resource and --output.
Screenshots render the real controls in a window-sized host, including popups.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys

sys.dont_write_bytecode = True

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")
os.environ.setdefault("QT_QUICK_CONTROLS_STYLE", "Basic")
ROOT = Path(__file__).resolve().parents[3]
STUBS = ROOT / "custom/test/UI/FlyViewSettingsLayout"
sys.path.insert(0, str(STUBS))
import run as ui
import PySide6
from PySide6.QtCore import QObject, Property, Signal, Slot, QResource, QUrl, QPoint, QPointF, QRectF, Qt, QTranslator, QMetaObject
from PySide6.QtGui import QColor, QGuiApplication, QFontDatabase, QFontMetricsF, QRawFont
from PySide6.QtQml import QQmlExpression, qmlRegisterSingletonInstance
from PySide6.QtQuick import QQuickItem, QQuickView
from PySide6.QtTest import QTest


class Manager(QObject):
    changed = Signal()
    stateChanged = Signal()
    recordingSessionStateChanged = Signal()
    focusValueSaved = Signal()
    tofDistanceChanged = Signal()
    photoCaptureCompleted = Signal()

    enabled = Property(bool, lambda self: self.values["enabled"], notify=changed)
    controlAvailable = Property(bool, lambda self: self.values["controlAvailable"], notify=changed)
    sdkResponding = Property(bool, lambda self: self.values["sdkResponding"], notify=changed)
    tofDistanceKnown = Property(bool, lambda self: self.values["tofDistanceKnown"], notify=tofDistanceChanged)
    tofDistanceMeters = Property(int, lambda self: self.values["tofDistanceMeters"], notify=tofDistanceChanged)
    pending = Property(bool, lambda self: self.values["pending"], notify=changed)
    photoCaptureModePending = Property(bool, lambda self: self.values["photoCaptureModePending"], notify=changed)
    gimbalCenterPending = Property(bool, lambda self: self.values["gimbalCenterPending"], notify=changed)
    gimbalCenterStatus = Property(str, lambda self: self.values["gimbalCenterStatus"], notify=changed)
    localMediaStorageEnabled = Property(bool, lambda self: self.values["localMediaStorageEnabled"], notify=changed)
    recordingSessionActive = Property(bool, lambda self: self.values["recordingSessionActive"], notify=changed)
    recordingSessionCapturing = Property(bool, lambda self: self.values["recordingSessionCapturing"], notify=changed)
    cameraRecordingPending = Property(bool, lambda self: self.values["cameraRecordingPending"], notify=changed)
    recordingStopRequired = Property(bool, lambda self: self.values["recordingStopRequired"], notify=changed)
    videoRecordingAvailable = Property(bool, lambda self: self.values["enabled"] and (
        self.values["controlAvailable"] or self.values["localMediaStorageEnabled"]
        or self.values["recordingSessionActive"]
        or self.values["localRecording"] or self.values["localRecordingPending"]), notify=changed)
    sdCardStatusKnown = Property(bool, lambda self: self.values["sdCardStatusKnown"], notify=changed)
    sdCardInserted = Property(bool, lambda self: self.values["sdCardInserted"], notify=changed)
    recording = Property(bool, lambda self: self.values["recording"], notify=changed)
    recordingKnown = Property(bool, lambda self: self.values["recordingKnown"], notify=changed)
    localRecording = Property(bool, lambda self: self.values["localRecording"], notify=changed)
    localRecordingPending = Property(bool, lambda self: self.values["localRecordingPending"], notify=changed)
    viewKnown = Property(bool, lambda self: self.values["viewKnown"], notify=changed)
    photoCount = Property(int, lambda self: self.values["photoCount"], notify=changed)
    localPhotoCount = Property(int, lambda self: self.values["localPhotoCount"], notify=changed)
    viewType = Property(int, lambda self: self.values["viewType"], notify=changed)
    lastError = Property(str, lambda self: self.values["lastError"], notify=changed)
    localMediaError = Property(str, lambda self: self.values["localMediaError"], notify=changed)
    cameraParameters = Property("QVariantMap", lambda self: self.values["cameraParameters"], notify=changed)
    focusMode = Property(int, lambda self: self.values["cameraParameters"].get("focusMode", 4), notify=changed)
    cameraParameterVerification = Property("QVariantMap", lambda self: self.values["cameraParameterVerification"], notify=changed)
    timeSyncStates = Property("QVariantMap", lambda self: self.values["timeSyncStates"], notify=changed)
    programExitStatus = Property(str, lambda self: self.values["programExitStatus"], notify=changed)
    pendingParameter = Property(str, lambda self: self.values["pendingParameter"], notify=changed)

    def __init__(self):
        super().__init__()
        self.values = dict(enabled=True, controlAvailable=False, sdkResponding=False,
                           tofDistanceKnown=False, tofDistanceMeters=0,
                           pending=False, photoCaptureModePending=False, gimbalCenterPending=False,
                           gimbalCenterStatus="idle", localMediaStorageEnabled=True,
                           recordingSessionActive=False, recordingSessionCapturing=False,
                           cameraRecordingPending=False, recordingStopRequired=False,
                           sdCardStatusKnown=False, sdCardInserted=False, recording=False,
                           recordingKnown=False, localRecording=False,
                           localRecordingPending=False, photoCount=0, localPhotoCount=0,
                           viewKnown=False, viewType=4, lastError="", localMediaError="",
                           cameraParameters={}, cameraParameterVerification={}, pendingParameter="", timeSyncStates={},
                           programExitStatus="idle")
        self.actions = []
        # The Controller's event-driven queue is covered by C++ tests. These
        # counters detect accidental network work tied to a popup lifecycle.
        self.refresh_requests = 0
        self.refresh_cancellations = 0

    @Slot()
    def refreshCameraParameters(self): self.refresh_requests += 1

    @Slot()
    def cancelCameraParameterRefresh(self): self.refresh_cancellations += 1

    def update(self, **values):
        if values.get("sdkResponding") is False or values.get("enabled") is False:
            values.update(tofDistanceKnown=False, tofDistanceMeters=0)
        self.values.update(values)
        if "tofDistanceKnown" in values or "tofDistanceMeters" in values:
            self.tofDistanceChanged.emit()
        self.changed.emit()
        self.stateChanged.emit()
        self.recordingSessionStateChanged.emit()
        QTest.qWait(30)

    def update_tof(self, distance):
        # The real controller separately expires this telemetry after 10 s.
        # Push notifications must not use the camera-command state signal.
        self.values.update(tofDistanceKnown=distance is not None,
                           tofDistanceMeters=0 if distance is None else distance)
        self.tofDistanceChanged.emit()
        QTest.qWait(30)

    @Slot()
    def takePhoto(self): self.actions.append("photo")

    @Slot()
    def startRecording(self): self.actions.append("start")

    @Slot()
    def stopRecording(self): self.actions.append("stop")

    @Slot(result=bool)
    def toggleVideoRecording(self):
        # Mirror only the public direction contract. Tests explicitly supply
        # ACK/failure state; transport and intent persistence have C++ tests.
        self.actions.append("stop" if self.values["recordingStopRequired"] else "start")
        self.update(recordingStopRequired=True, recordingSessionActive=True,
                    cameraRecordingPending=True, pending=True, lastError="")
        return True

    def finish_recording_stop(self):
        self.update(recordingStopRequired=False, recordingSessionActive=False,
                    recordingSessionCapturing=False, cameraRecordingPending=False,
                    pending=False, recording=False, recordingKnown=True,
                    localRecording=False, localRecordingPending=False, lastError="")

    @Slot()
    def autoFocus(self): self.actions.append("focus")

    @Slot(result=bool)
    def toggleFocusMode(self):
        self.actions.append("toggle-focus-mode")
        self.update(pending=True, pendingParameter="focusMode")
        return True

    @Slot(result=bool)
    def saveFocusValue(self):
        self.actions.append("save-focus-value")
        self.update(pending=True, pendingParameter="")
        return True

    @Slot()
    def centerGimbal(self): self.actions.append("center")

    @Slot(result=bool)
    def switchView(self):
        self.actions.append(5 if self.values["viewKnown"] and self.values["viewType"] == 4 else 4)
        self.update(pending=True)
        return True

    @Slot(str, "QVariant", result=bool)
    def setCameraParameter(self, key, value):
        self.actions.append(("set", key, value))
        verification = dict(self.values["cameraParameterVerification"])
        if key in ("iso", "whiteBalance", "focusValue", "imageSize"):
            verification[key] = "applying"
        self.update(pending=True, pendingParameter=key, cameraParameterVerification=verification, lastError="")
        return True

    @Slot(bool, result=bool)
    def setPhotoCaptureMode(self, tof):
        # Transport sequencing is covered by the controller tests. The UI
        # receives independently supplied ACKs and never confirms optimistically.
        self.actions.append(("capture-mode", tof))
        self.update(photoCaptureModePending=True, pending=True,
                    pendingParameter="photoMode", lastError="")
        return True

    @Slot(str, result=bool)
    def requestCameraParameter(self, key):
        self.actions.append(("get", key))
        self.update(pending=True, pendingParameter=key)
        return True

    @Slot(str, result=bool)
    def synchronizeTime(self, target):
        self.actions.append(("time-sync", target))
        states = dict(self.values["timeSyncStates"])
        states[target] = dict(states.get(target, {}), status="pending", time="2026-11-14 09:30:10 UTC+08:00", message="")
        self.update(timeSyncStates=states)
        return True

    @Slot(result=bool)
    def exitPayloadProgram(self):
        self.actions.append(("program-exit", "psdk"))
        self.update(programExitStatus="pending", pending=True, lastError="")
        return True

    def accept_write(self, key):
        verification = dict(self.values["cameraParameterVerification"])
        verification[key] = "verifying"
        self.update(cameraParameterVerification=verification)

    def acknowledge(self, key, value, verification=None):
        parameters = dict(self.values["cameraParameters"])
        parameters[key] = value
        states = dict(self.values["cameraParameterVerification"])
        if verification is not None:
            states[key] = verification
        self.update(cameraParameters=parameters, cameraParameterVerification=states,
                    pending=False, pendingParameter="")




class SpeedFact(ui.Fact):
    # Expose production Fact bounds alongside the shared value/notify contract.
    min = Property("QVariant", lambda self: self.data["min"], constant=True)
    max = Property("QVariant", lambda self: self.data["max"], constant=True)


class Core(QObject):
    def __init__(self, manager):
        super().__init__()
        self.manager = manager
        metadata = ui.facts("custom/src/Gimbal/GimbalControl.SettingsGroup.json")
        self.gimbal = {
            name: SpeedFact(metadata[name].get_value(), metadata[name].data)
            for name in ("roukeYawSpeedLimit", "roukePitchSpeedLimit", "roukeRollSpeedLimit")
        }

    corePlugin = Property("QVariantMap", lambda self: {
        "roukeControlManager": self.manager, "gimbalControlSettings": self.gimbal}, constant=True)


def assert_no_qml_warnings(warnings):
    # The Anaconda Qt host probes an absent default directory even though this
    # fixture explicitly registers its fonts. Keep every component/font-loader warning.
    messages = [message for message in warnings if not (
        message.startswith("QFontDatabase: Cannot find font directory ")
        and "\nNote that Qt no longer ships fonts." in message)]
    assert not messages, "\n".join(messages)


def assert_rouke_action_rows(panel, named):
    """Compare both rows in panel coordinates, including buttons inside nested layouts."""
    def bounds(name):
        item = named(name)
        pos = item.mapToItem(panel, QPointF())
        return QRectF(pos.x(), pos.y(), item.width(), item.height())

    focus, save = bounds("focusButton"), bounds("saveFocusValueButton")
    tof, manual = bounds("tofPhotoModeButton"), bounds("manualPhotoModeButton")
    track = bounds("captureModeBackground")
    assert track.adjusted(-1, -1, 1, 1).contains(tof.united(manual)), "Both modes share the background"
    assert not track.intersects(focus.united(save)), "Focus actions remain outside the mode group"
    assert bounds("sdStatusRow").bottom() < min(focus.top(), save.top())
    assert max(focus.bottom(), save.bottom()) < min(tof.top(), manual.top()), "Leave space between action rows"
    assert max(tof.bottom(), manual.bottom()) <= panel.height() + 1
    for left, right in ((focus, save), (tof, manual)):
        assert abs(left.top() - right.top()) <= 1 and left.right() <= right.left(), (left, right)
        for button in (left, right):
            assert abs(button.width() - panel.property("cellWidth")) <= 1, button
            assert abs(button.height() - panel.property("captionedHeight")) <= 1, button
    for upper, lower in ((focus, tof), (save, manual)):
        assert abs(upper.center().x() - lower.center().x()) <= 1, (upper, lower)


def assert_control_fonts(named):
    """Check actual bundled glyphs, including Chinese, without changing prose fonts."""
    def assert_bundled(item):
        font = item.property("font")
        assert font.family() == "QGC Camera Sans", (item.objectName(), font.family())
        raw = QRawFont.fromFont(font)
        assert raw.isValid() and raw.familyName() == "QGC Camera Sans"
        assert raw.weight() in (500, 600), ("Use the compact medium/semibold control typography", raw.familyName(), raw.weight())
        text = str(item.property("text") or "") + "0123456789白平衡应用拍摄距离阈值"
        assert all(raw.supportsCharacter(ord(character)) for character in text if not character.isspace()), text

    for key in ("iso", "whiteBalance", "focusMode", "focusValue", "shutterSpeed", "aperture",
                "imageQuality", "imageSize", "photoMode", "triggerPhoto", "distanceThreshold"):
        parameter = named("parameter_" + key)
        title = next(child for child in ui.descendants(parameter)
                     if child.property("text") == parameter.property("title"))
        assert_bundled(title)
        editor = named(("choice_" if parameter.property("hasOptions") else "editor_") + key)
        assert_bundled(editor)
        assert_bundled(named("apply_" + key))
        for name in ("hint_", "confirmed_"):
            assert named(name + key).property("font").family() == "Microsoft YaHei", (name, key)
        if parameter.property("unit"):
            unit = next(child for child in ui.descendants(editor)
                        if child.property("text") == parameter.property("unit"))
            assert unit.property("font").family() == "Microsoft YaHei", key


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--resource", help="Prebuilt Qt 6 custom resource; built automatically when omitted")
    parser.add_argument("--output", default=str(ROOT / "debug/rouke-camera-ui"))
    parser.add_argument("--translation")
    args = parser.parse_args()
    output = Path(args.output)
    output.mkdir(parents=True, exist_ok=True)
    resource = args.resource
    if not resource:
        qt_root = Path(PySide6.__file__).parent
        rcc = next(path for path in (qt_root / "rcc.exe", qt_root / "Qt/libexec/rcc")
                   if path.is_file())
        resource = str(output / "custom.rcc")
        subprocess.run([str(rcc), "--binary", str(ROOT / "custom/custom.qrc"),
                        "-o", resource], check=True)
    app = QGuiApplication([])
    for filename in ("C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/consola.ttf"):
        if Path(filename).exists():
            assert QFontDatabase.addApplicationFont(filename) >= 0
    assert QResource.registerResource(resource)
    manager = Manager()
    core = Core(manager)
    style = ui.Style()
    qmlRegisterSingletonInstance(Core, "QGroundControl", 1, 0, "QGroundControl", core)
    ui.register_qml("QGroundControl.ScreenTools", "ScreenTools", STUBS / "ScreenTools.qml", True)
    ui.register_qml("QGroundControl.Palette", "QGCPalette", STUBS / "QGCPalette.qml")
    for name in ("QGCLabel", "DeadMouseArea"):
        ui.register_qml("QGroundControl.Controls", name, ROOT / f"src/QmlControls/{name}.qml")
    ui.register_qml("QGroundControl.Controls", "QGCButton", STUBS / "QGCButton.qml")
    warnings = []
    def log_message(kind, context, message):
        warnings.append(message)
    ui.qInstallMessageHandler(log_message)
    view = QQuickView()
    view.engine().setImportPathList([str(Path(PySide6.__file__).parent / "qml"), "qrc:/qt/qml"])
    view.rootContext().setContextProperty("layoutTestStyle", style)
    harness = output / "rouke-panel-harness.qml"
    harness.write_text("""
import QtQuick
Rectangle {
    width: 1200; height: 850
    color: "#17232d"
    property real railTop: 16
    Loader {
        objectName: "cameraLoader"
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 16
        anchors.topMargin: parent.railTop
        source: "qrc:/Custom/qml/QGroundControl/FlightDisplay/RoukeCameraControl.qml"
    }
}
""", encoding="utf-8")
    view.setResizeMode(QQuickView.SizeRootObjectToView)
    view.resize(1200, 850)
    view.setSource(QUrl.fromLocalFile(str(harness.resolve())))
    assert view.status() != QQuickView.Error, "\n".join(e.toString() for e in view.errors())
    host = view.rootObject()
    loader = host.findChild(QQuickItem, "cameraLoader")
    root = loader.property("item")
    assert root is not None, "\n".join(warnings)
    view.show()
    QTest.qWait(100)

    def button(text):
        return next(item for item in ui.descendants(root)
                    if item.metaObject().indexOfProperty("pressed") >= 0
                    and item.property("text") == text)

    def named(name):
        item = host.findChild(QObject, name)
        if item is None:
            item = next((child for child in ui.descendants(view.contentItem())
                         if child.objectName() == name), None)
        assert item is not None, name
        return item

    def click_item(item):
        if item.objectName() == "settingsButton":
            # The production rail ignores a reopen within 160 ms of onClosed.
            # Let that intentional click-through guard expire before clicking.
            QTest.qWait(180)
        if item.objectName() in ("cameraTab", "rangeTab", "timeTab", "controlTab"):
            navigation = named("settingsNavigationScroll")
            p = item.mapToItem(navigation.property("contentItem"), QPointF())
            navigation.setProperty("contentY", max(0, min(p.y() - 3,
                                     navigation.property("contentHeight") - navigation.height())))
            QTest.qWait(40)
        assert item.isEnabled(), item.objectName() or item.property("text")
        p = item.mapToScene(QPointF(item.width() / 2, item.height() / 2))
        assert 0 <= p.x() < view.width() and 0 <= p.y() < view.height(), (item.objectName(), p)
        QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(p.x()), int(p.y())))
        QTest.qWait(60)

    def click(text):
        click_item(button(text))

    def assert_action_frame(control, active):
        background = control.property("background")
        assert background.property("selected") == active, control.objectName()
        width = QQmlExpression(view.engine().rootContext(), background, "border.width").evaluate()
        width = width[0] if isinstance(width, tuple) else width
        assert (width >= 2) == active, (control.objectName(), width)

    def press_action(control):
        assert control.isEnabled() and control.isVisible()
        point = control.mapToScene(QPointF(control.width() / 2, control.height() / 2)).toPoint()
        QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, point)
        QTest.qWait(130)
        assert control.property("down")
        assert_action_frame(control, True)
        assert control.property("background").property("color").name() == "#cbd2d7"
        QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, point)
        QTest.qWait(60)

    def assert_status_indicator(control_name, succeeded):
        # Allow visual bindings to settle after the synchronous result capture.
        QTest.qWait(20)
        control = named(control_name)
        assert control.property("showApplyIndicator"), control_name
        assert control.property("iconName") != "apply", "Apply must not retain its checkmark"
        assert control.property("applySucceeded") == succeeded, control_name
        assert_action_frame(control, succeeded or control.property("waitingForResult"))
        dot = next(item for item in ui.descendants(control.property("contentItem"))
                   if item.objectName() == "applyIndicator")
        assert dot.property("color").name() == ("#23835f" if succeeded else "#a3afb8"), control_name

    def assert_apply_indicator(key, succeeded):
        assert_status_indicator("apply_" + key, succeeded)

    def invoke(item, method):
        assert QMetaObject.invokeMethod(item, method), method
        QTest.qWait(80)

    def scroll_to(flick, item):
        # Keep the actual editor/action visible before sending mouse events.
        content = flick.property("contentItem")
        y = item.mapToItem(content, QPointF(0, 0)).y()
        flick.setProperty("contentY", max(0, min(y - 24,
                            flick.property("contentHeight") - flick.height())))
        QTest.qWait(60)

    def type_value(item, text):
        click_item(item)
        QTest.keyClick(view, Qt.Key_A, Qt.ControlModifier)
        for character in text:
            QTest.keyClick(view, ord(character.upper()))
        QTest.qWait(40)

    def assert_left_aligned(item):
        # Keep QQuickText/QQuickTextInput's unregistered enum inside QML.
        expression = QQmlExpression(view.engine().rootContext(), item, "horizontalAlignment === Qt.AlignLeft")
        result = expression.evaluate()
        if isinstance(result, tuple):
            result = result[0]
        assert not expression.hasError() and result is True, item.objectName()

    def assert_input_fits(item):
        usable_width = item.width() - item.property("leftPadding") - item.property("rightPadding")
        assert item.property("contentWidth") <= usable_width + 1, (
            "Numeric value must remain fully visible", item.objectName(), item.property("text"),
            view.width(), view.height(), style.scale_value, item.width(), usable_width,
            item.property("contentWidth"))
        for child in ui.descendants(item):
            if child.isVisible() and child.property("text") in ("m", "cm"):
                assert child.property("paintedWidth") <= child.width() + 1
                assert child.x() >= 0 and child.x() + child.width() <= item.width() + 1
                assert_left_aligned(item)
                assert abs(item.width() - child.x() - child.width() - item.property("leftPadding")) <= 1, (
                    "Unit stays at the right inset", item.objectName(), view.width(), style.scale_value)
                assert item.property("leftPadding") + item.property("contentWidth") <= child.x() + 1, (
                    "Numeric text must not overlap its unit", item.objectName())
                parameter = named("parameter_" + item.objectName().removeprefix("editor_"))
                for bound in (parameter.property("minimum"), parameter.property("maximum")):
                    assert QFontMetricsF(item.property("font")).horizontalAdvance(str(bound)) <= usable_width + 1, (
                        "Each field reserves its own valid range beside the unit", item.objectName(), bound,
                        view.width(), style.scale_value, item.width(), usable_width)

    def assert_tof_value_layout(distance):
        surface = named("tofDistanceSurface")
        value = named("tofDistanceValue")
        unit = named("tofDistanceUnit")
        assert value.property("text") == str(distance)
        assert unit.isVisible() and unit.property("text") == "m"
        assert_left_aligned(value)
        assert abs(value.x() - (surface.width() - unit.x() - unit.width())) <= 1, (
            "TOF uses matching left numeric and right unit insets", view.width(), style.scale_value)
        assert value.x() >= 0 and value.x() + value.width() <= unit.x() + 1
        assert unit.x() >= 0 and unit.x() + unit.width() <= surface.width() + 1
        for text in (value, unit):
            assert text.property("paintedWidth") <= text.width() + 1, (
                "TOF telemetry must fit", distance, view.width(), view.height(), style.scale_value,
                text.objectName(), text.property("paintedWidth"), text.width())
            assert text.property("paintedHeight") <= text.height() + 1

    def settings_geometry(tab_name, flick):
        """Capture laid-out controls only after their StackLayout page is active."""
        fields, actions = [], []
        keys = camera_keys if tab_name == "cameraTab" else range_keys if tab_name == "rangeTab" else ()
        for key in keys:
            parameter = named("parameter_" + key)
            fields.append(named(("choice_" if parameter.property("hasOptions") else "editor_") + key))
            if parameter.property("hasOptions"):
                label = fields[-1].property("contentItem")
                usable = label.width() - label.property("leftPadding") - label.property("rightPadding")
                assert QFontMetricsF(label.property("font")).horizontalAdvance(str(label.property("text"))) <= usable + 1, (
                    "Selected option must fit without ellipsis", key, label.property("text"), usable)
            action = named("apply_" + key)
            actions.append(action)
            badge = named("confirmed_" + key)
            for item in (fields[-1], action, badge):
                point = item.mapToItem(parameter, QPointF())
                assert point.x() >= -1 and point.x() + item.width() <= parameter.width() + 1, (
                    "Parameter controls remain inside their compact row", key, item.objectName(), point, item.width())
            field_pos, action_pos = fields[-1].mapToItem(parameter, QPointF()), action.mapToItem(parameter, QPointF())
            assert abs(action_pos.x() + action.width() - (parameter.width() - parameter.property("horizontalInset"))) <= 1, (
                "Apply ends at the parameter content right edge", key, view.width(), view.height(), style.scale_value,
                action_pos.x(), action.width(), parameter.width(), parameter.property("horizontalInset"))
            read_action = named("read_" + key)
            if read_action.isVisible():
                read_pos = read_action.mapToItem(parameter, QPointF())
                assert read_pos.x() >= -1 and read_pos.x() + read_action.width() <= parameter.width() + 1, (
                    "The status-row Read action stays inside its parameter", key, read_pos.x(), read_action.width())
                assert read_pos.y() >= max(field_pos.y() + fields[-1].height(), action_pos.y() + action.height()) - 1, (
                    "Read belongs below the input/action row", key, read_pos.y(), field_pos.y(), action_pos.y())
            if abs(field_pos.y() - action_pos.y()) < min(fields[-1].height(), action.height()):
                assert field_pos.x() + fields[-1].width() <= action_pos.x() + 1, "Editor and Apply must not overlap"
                assert abs(action_pos.x() - field_pos.x() - fields[-1].width() - parameter.property("columnGap")) <= 1, (
                    "Apply stays adjacent to its value field", key, field_pos.x(), fields[-1].width(), action_pos.x())
        if tab_name == "rangeTab":
            value = named("tofDistanceSurface")
            label = named("tofDistanceLabel")
            fields.append(value)
            assert value.width() > 0 and label.width() > 0
        elif tab_name == "timeTab":
            actions.extend(named("syncTime_" + target) for target in ("osdk", "psdk"))
        elif tab_name == "controlTab":
            fields.extend(named("editor_speed_" + axis) for axis in ("yaw", "pitch", "roll"))
            actions.extend(named("apply_speed_" + axis) for axis in ("yaw", "pitch", "roll"))
            actions.append(named("exitPayloadProgramButton"))
        for action in actions:
            assert_action_label_fits(action)
        if tab_name in ("cameraTab", "rangeTab"):
            reference = fields[0]
            reference_x = reference.mapToScene(QPointF()).x()
            for field in fields[1:]:
                assert abs(field.mapToScene(QPointF()).x() - reference_x) <= 1, (
                    "Parameter value fields share one left edge", tab_name,
                    view.width(), view.height(), style.scale_value,
                    reference.objectName(), reference_x, field.objectName(), field.mapToScene(QPointF()).x())
                assert abs(field.width() - reference.width()) <= 1 and abs(field.height() - reference.height()) <= 1, (
                    "Parameter value fields share one size", tab_name,
                    view.width(), view.height(), style.scale_value,
                    reference.objectName(), reference.width(), reference.height(),
                    field.objectName(), field.width(), field.height())

        def measurements(items, right_edge):
            return [(item.objectName(), item.width(), item.height(),
                     item.mapToItem(flick, QPointF()).x() + (item.width() if right_edge else 0))
                    for item in items]

        return measurements(fields, False), measurements(actions, True)

    def assert_action_label_fits(action):
        labels = [item for item in ui.descendants(action.property("contentItem"))
                  if item.isVisible() and item.metaObject().indexOfProperty("paintedWidth") >= 0]
        assert labels, action.objectName()
        for label in labels:
            assert label.property("paintedWidth") <= label.width() + 1, (
                "Action text must fit the shared button width", action.objectName(), action.property("text"),
                view.width(), style.scale_value, label.property("paintedWidth"), label.width())
            assert label.property("paintedHeight") <= label.height() + 1, (
                "Action text must fit the shared button height", action.objectName(), action.property("text"),
                view.width(), style.scale_value, label.property("paintedHeight"), label.height())
            position = label.mapToItem(action, QPointF())
            assert position.x() >= -1 and position.x() + label.width() <= action.width() + 1, (
                "Action label must stay inside the button horizontally", action.objectName(), action.property("text"),
                view.width(), style.scale_value, position.x(), label.width(), action.width())
            assert position.y() >= -1 and position.y() + label.height() <= action.height() + 1, (
                "Action label must stay inside the button vertically", action.objectName(), action.property("text"),
                view.width(), style.scale_value, position.y(), label.height(), action.height())

    def assert_shared_settings_geometry(page_geometry):
        fields = [entry for page_fields, _ in page_geometry for entry in page_fields]
        actions = [entry for _, page_actions in page_geometry for entry in page_actions]
        # Camera/ranging values share one compact column; other pages can
        # size their local controls to the displayed data.
        for entry in fields + actions:
            assert entry[1] > 0 and entry[2] >= 32 * style.scale_value - 1, entry
        assert abs(fields[0][2] - actions[0][2]) <= 1, "Fields and actions share one row height"

    def assert_popup_layout(popup):
        x, y = popup.property("x"), popup.property("y")
        width, height = popup.property("width"), popup.property("height")
        assert x >= 0 and y >= 0
        assert x + width <= view.width() + 1 and y + height <= view.height() + 1
        assert width <= 384 * style.scale_value + 1, "Settings should retain the compact width"
        assert height <= 480 * style.scale_value + 1, "Long forms scroll inside the compact panel"
        anchor = root.property("settingsAnchorItem")
        anchor_top = anchor.mapToScene(QPointF()).y()
        margin = popup.property("edgeMargin")
        bounds = popup.property("availableBounds")
        assert y >= bounds.top() - 1 and y + height <= bounds.bottom() + 1
        if anchor_top >= bounds.top() and bounds.bottom() - anchor_top - margin >= popup.property("minimumUsableHeight"):
            assert -1 <= y - anchor_top <= margin + 1, ("Settings align inside the safe top margin", y, anchor_top)
        else:
            assert y <= max(margin, anchor_top) + 1, "Constrained pages may shift upward to stay usable"

    assert not button("Focus").isEnabled() and not named("viewButton").isEnabled()
    assert named("focusModeButton").property("caption") == "MF"
    assert named("viewButton").property("caption") == "LR1"
    assert not button("Take Photo").isEnabled(), "Offline UI must not offer local-only photography"
    assert manager.actions == []

    def assert_offline_dispatch_disabled():
        commands = [item for item in host.findChildren(QObject)
                    if item.objectName().startswith(("read_", "apply_"))
                    and not item.objectName().startswith("apply_speed_")]
        assert commands, "Parameter command controls must be present"
        for item in commands:
            expected = (item.objectName().startswith("read_")
                        and manager.values["controlAvailable"] and not manager.values["pending"])
            assert item.isEnabled() == expected, ("Offline GET/write gate", item.objectName())

    def click_disabled(item):
        assert not item.isEnabled(), item.objectName()
        point = item.mapToScene(QPointF(item.width() / 2, item.height() / 2))
        QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(point.x()), int(point.y())))
        QTest.qWait(40)

    # Offline navigation and draft editing do not depend on a payload reply.
    click_item(named("settingsButton"))
    QTest.qWait(160)  # Popup.opened follows its entrance transition.
    assert manager.refresh_requests == 0, "Opening settings only presents cached values"
    offline_popup = named("settingsPopup")
    assert offline_popup.property("visible") and offline_popup.property("selectedPage") == 0
    assert_control_fonts(named)
    assert_popup_layout(offline_popup)
    # Exercise a host-supplied anchor, including a low rail and a moved anchor
    # while the popup remains open. The form must shrink/scroll, not center
    # vertically around the rail or escape the window.
    root.setProperty("settingsAnchorItem", loader)
    for rail_top in (120, 620, 16):
        host.setProperty("railTop", rail_top)
        QTest.qWait(100)
        assert_popup_layout(offline_popup)
        assert named("cameraSettingsScroll").height() > 80
    root.setProperty("settingsAnchorItem", root)
    camera_keys = ("iso", "whiteBalance", "shutterSpeed", "aperture", "focusMode", "focusValue", "imageQuality", "imageSize")
    range_keys = ("photoMode", "triggerPhoto", "distanceThreshold")
    for key in camera_keys + range_keys:
        assert "Set only; no read command." not in named("hint_" + key).property("text"), key
    for key in ("focusValue", "photoMode", "triggerPhoto"):
        assert named("hint_" + key).property("text") == "", "Rows without a defined index range omit supplementary notes"
    assert named("hint_distanceThreshold").property("text") == "Index > 20 m"
    camera_index_ranges = (("iso", "0–34"), ("whiteBalance", "0–14"),
                           ("shutterSpeed", "52–54"), ("aperture", "0–22"),
                           ("focusMode", "0–4"), ("imageQuality", "1–4"), ("imageSize", "0–3"))
    for key, bounds in camera_index_ranges:
        assert named("hint_" + key).property("text") == "Index " + bounds, (key, bounds)
    option_labels = {
        "shutterSpeed": (52, ("1/4000", "1/6000", "1/8000")),
        "aperture": (0, ("F/1.8", "F/2", "F/2.2", "F/2.5", "F/2.8", "F/3.2", "F/3.5",
                         "F/4", "F/4.5", "F/5", "F/5.6", "F/6.3", "F/7.1", "F/8", "F/9",
                         "F/10", "F/11", "F/13", "F/14", "F/16", "F/18", "F/20", "F/22")),
        "focusMode": (0, ("AF-S", "AF-A", "AF-C", "DMF", "MF")),
        "imageQuality": (1, ("Light", "Standard", "Fine", "Extra fine")),
        "imageSize": (0, ("Large", "Medium", "Small", "VGA")),
        "photoMode": (0, ("Manual capture", "TOF capture")),
        "triggerPhoto": (0, ("Off", "On")),
    }
    for key, (first_value, labels) in option_labels.items():
        options = named("parameter_" + key).property("options")
        if hasattr(options, "toVariant"):
            options = options.toVariant()
        assert options == [{"text": label, "value": value} for value, label in enumerate(labels, first_value)], (
            "Options show names while retaining numeric protocol values", key, options)
    presets = {"shutterSpeed": (52, "1/4000"), "aperture": (6, "F/3.5"),
               "focusMode": (4, "MF"), "photoMode": (0, "Manual capture"),
               "triggerPhoto": (0, "Off"), "distanceThreshold": (8000, "80")}
    for key in camera_keys + range_keys:
        parameter = named("parameter_" + key)
        assert not parameter.property("known"), key
        if key in presets:
            value, label = presets[key]
            assert parameter.property("draftValue") == value, key
            assert parameter.property("valid") and not parameter.property("dirty"), key
            if key in option_labels:
                assert named("choice_" + key).property("currentIndex") == value - option_labels[key][0]
                assert named("choice_" + key).property("displayText") == label
            else:
                assert named("editor_" + key).property("text") == label
                assert parameter.property("unit") == "m"
            assert named("confirmed_" + key).property("text") == "Not confirmed"
            assert_apply_indicator(key, False)
            continue
        assert not named("parameter_" + key).property("valid"), key
        assert named("editor_" + key).property("placeholderText") == "", key
        if key in option_labels:
            assert named("choice_" + key).property("currentIndex") == -1, key
            assert named("choice_" + key).property("contentItem").property("text") == "", key
        else:
            assert named("editor_" + key).property("text") == "", key
    # A zero in the GET request is a placeholder; a zero in its reply is a valid setting.
    assert named("editor_whiteBalance").property("text") == ""
    for key, value in (("whiteBalance", 0), ("whiteBalance", 14), ("whiteBalance", 5), ("focusValue", 1200)):
        manager.acknowledge(key, value)
        assert named("editor_" + key).property("text") == str(value), "Confirmed raw values populate untouched editors"
        assert named("parameter_" + key).property("draftValue") == value
        assert not named("parameter_" + key).property("dirty")
    manager.acknowledge("distanceThreshold", 3050)
    assert named("editor_distanceThreshold").property("text") == "30.5"
    assert named("confirmed_distanceThreshold").property("text").endswith("30.5 m")
    for key, value, label in (("shutterSpeed", 54, "1/8000"), ("aperture", 0, "F/1.8"),
                              ("focusMode", 2, "AF-C"), ("imageQuality", 3, "Fine"),
                              ("imageSize", 0, "Large"), ("photoMode", 1, "TOF capture"),
                              ("triggerPhoto", 0, "Off")):
        manager.acknowledge(key, value)
        assert named("choice_" + key).property("displayText") == label, "Confirmed indices select their names"
        assert named("confirmed_" + key).property("text").endswith(f"{value} · {label}"), key
        assert not named("parameter_" + key).property("dirty")
    assert named("read_iso").isVisible(), "Unknown parameters retain a read action"
    # Reported ISO and its setting code are independent domains, even when
    # the reported number happens to fit the editor's 0..34 range.
    assert named("editor_iso").property("text") == ""
    manager.acknowledge("iso", 1600)
    assert named("parameter_iso").property("confirmedValue") == 1600
    assert named("editor_iso").property("text") == ""
    manager.acknowledge("iso", 20)
    assert named("parameter_iso").property("confirmedValue") == 20
    assert named("editor_iso").property("text") == ""
    manager.update(cameraParameters={})
    assert named("editor_whiteBalance").property("text") == ""
    assert named("choice_shutterSpeed").property("displayText") == "1/4000"
    assert named("choice_aperture").property("displayText") == "F/3.5"
    assert named("editor_distanceThreshold").property("text") == "80"
    type_value(named("editor_iso"), "12")
    assert named("parameter_iso").property("draftValue") == 12
    assert_offline_dispatch_disabled()
    click_disabled(named("read_iso"))
    click_disabled(named("apply_iso"))
    click_item(named("rangeTab"))
    range_drafts = named("rangeSettingsScroll")
    assert not any(item.objectName() == "parameter_shootingDistance"
                   for item in ui.descendants(view.contentItem())), "Shooting distance remains removed"
    tof_value = named("tofDistanceValue")
    assert tof_value.property("text") == "", "Unreceived TOF telemetry is blank, including the unit"
    assert not named("tofDistanceUnit").isVisible()
    assert named("editor_distanceThreshold").width() <= named("parameter_distanceThreshold").width()
    assert not named("parameter_photoMode").property("known")
    assert named("parameter_photoMode").property("valid")
    assert named("choice_photoMode").property("currentIndex") == 0
    assert not named("read_photoMode").isVisible(), "Photo mode has no documented GET command"
    scroll_to(range_drafts, named("choice_photoMode"))
    click_item(named("choice_photoMode"))
    QTest.keyClick(view, Qt.Key_Home)
    QTest.keyClick(view, Qt.Key_Return)
    QTest.qWait(60)
    assert named("parameter_photoMode").property("draftValue") == 0, (
        named("parameter_photoMode").property("draftValue"), named("choice_photoMode").property("currentIndex"),
        named("choice_photoMode").property("highlightedIndex"), named("options_photoMode").property("visible"), warnings)
    assert named("choice_photoMode").property("displayText") == "Manual capture"
    click_disabled(named("apply_photoMode"))
    assert named("parameter_triggerPhoto").property("valid")
    assert named("choice_triggerPhoto").property("currentIndex") == 0
    assert named("choice_triggerPhoto").property("displayText") == "Off"
    assert not named("parameter_triggerPhoto").property("known")
    scroll_to(range_drafts, named("choice_triggerPhoto"))
    click_item(named("choice_triggerPhoto"))
    QTest.keyClick(view, Qt.Key_End)
    QTest.keyClick(view, Qt.Key_Return)
    QTest.qWait(60)
    assert named("parameter_triggerPhoto").property("draftValue") == 1
    click_disabled(named("apply_triggerPhoto"))
    scroll_to(range_drafts, named("editor_distanceThreshold"))
    type_value(named("editor_distanceThreshold"), "30.5")
    assert named("parameter_distanceThreshold").property("draftValue") == 3050
    assert_offline_dispatch_disabled()
    assert manager.actions == [], "Offline editing must not read, write, or enable capture"
    click_item(named("cameraTab"))
    assert named("parameter_iso").property("draftValue") == 12
    manager.update(controlAvailable=True, sdkResponding=True)
    assert offline_popup.property("visible") and manager.actions == [], "Reconnect must not apply drafts automatically"
    click_item(named("rangeTab"))
    manager.update_tof(0)
    assert_tof_value_layout(0)
    assert named("tofDistanceSurface").width() >= named("tofDistanceValue").width(), "Live value stays within its measured field"
    manager.update(pending=True, pendingParameter="iso", lastError="Existing command error")
    before_tof = dict(manager.values["cameraParameters"])
    for distance in (1, 37, 120):
        manager.update_tof(distance)
        assert_tof_value_layout(distance)
        assert manager.values["pending"] and manager.values["pendingParameter"] == "iso"
        assert manager.values["lastError"] == "Existing command error"
        assert manager.values["cameraParameters"] == before_tof
        assert named("parameter_iso").property("draftValue") == 12
        assert named("parameter_distanceThreshold").property("draftValue") == 3050
    manager.update_tof(None)
    assert tof_value.property("text") == "", "An expired measurement clears the complete value"
    assert not named("tofDistanceUnit").isVisible()
    manager.update_tof(25)
    manager.update(sdkResponding=False)
    assert tof_value.property("text") == "", "Disconnect clears the live measurement"
    assert not named("tofDistanceUnit").isVisible()
    manager.update(sdkResponding=True, pending=False, pendingParameter="", lastError="")
    assert manager.actions == [], "Live measurements never issue reads or writes"
    click_item(named("cameraTab"))
    type_value(named("editor_iso"), "13")
    manager.update(sdkResponding=False)  # Endpoint may remain writable despite no recent payload reply.
    assert offline_popup.property("visible"), "A disconnect must leave the settings page open"
    assert named("parameter_iso").property("draftValue") == 13
    assert named("editor_iso").isEnabled()
    assert_offline_dispatch_disabled()
    type_value(named("editor_iso"), "14")
    assert named("parameter_iso").property("draftValue") == 14
    assert manager.actions == []
    assert manager.refresh_requests == 0, "Navigation and draft edits do not request automatic reads"
    click_item(named("read_iso"))
    assert manager.actions == [("get", "iso")], "Offline configured endpoints allow a read-only probe"
    assert not named("apply_iso").isEnabled() and not named("read_iso").isEnabled()
    manager.update(pending=False, pendingParameter="", lastError="No response to read-only probe")
    assert named("parameter_iso").property("draftValue") == 14, "A failed read preserves the draft"
    type_value(named("editor_iso"), "14")
    manager.update(sdkResponding=True)
    assert named("parameter_iso").property("draftValue") == 14
    assert manager.actions == [("get", "iso")], "A returning endpoint must not apply the draft"
    cancellations_before = manager.refresh_cancellations
    invoke(root, "closeTransientUi")
    assert manager.refresh_cancellations == cancellations_before, "Closing must not cancel backend event reads"
    QTest.qWait(350)
    manager.actions.clear()
    manager.update(sdkResponding=False, lastError="")
    manager.update(localMediaStorageEnabled=False)
    assert not button("Take Photo").isEnabled()
    manager.update(controlAvailable=True, sdkResponding=True)
    click("Take Photo")
    assert manager.actions == ["photo"]
    assert root.findChild(QObject, "stopButton") is None, "Recording has one toggle, not a separate stop control"
    click_item(named("recordButton"))
    assert manager.actions[-1] == "start" and named("recordButton").property("iconName") == "recordStop"
    assert named("recordButton").isEnabled(), "A pending start must remain stoppable"
    click_item(named("recordButton"))
    assert manager.actions[-1] == "stop", "The second click stops even before the start ACK"
    manager.finish_recording_stop()
    assert named("focusModeButton").property("caption") == "MF"
    click_disabled(named("focusButton"))
    manager.acknowledge("focusMode", 0)
    click("Focus")
    click("Center")
    switch = named("viewButton")
    assert switch.property("caption") == "LR1" and not manager.values["viewKnown"]
    click_item(switch)
    click_disabled(switch)
    assert manager.actions == ["photo", "start", "stop", "focus", "center", 4]
    assert switch.property("caption") == "LR1"
    manager.update(pending=False, viewKnown=True, viewType=4)
    click_item(switch)
    assert manager.actions[-1] == 5 and switch.property("caption") == "LR1"
    manager.update(pending=False, viewType=5, recordingKnown=True,
                   recording=True, recordingSessionActive=True, recordingSessionCapturing=True,
                   recordingStopRequired=True, localRecording=True)
    assert switch.property("caption") == "OV"
    click_item(switch)
    assert manager.actions[-3:] == [4, 5, 4] and switch.property("caption") == "OV"
    manager.update(pending=False, viewType=4)
    assert switch.property("caption") == "LR1"
    invoke(root, "closeTransientUi")
    assert named("recordButton").isEnabled()
    manager.update(pending=True)
    assert not button("Focus").isEnabled() and named("recordButton").isEnabled()
    click_item(named("recordButton"))  # A parameter ACK must not block the recording toggle's stop direction.
    assert manager.actions[-1] == "stop"
    click("Center")  # A camera ACK must not block the independent gimbal action.
    manager.update(gimbalCenterPending=True)
    assert not button("Center").isEnabled(), "A pending center must not be sent twice"
    manager.finish_recording_stop()
    assert button("Focus").isEnabled(), "Gimbal centering must not block camera actions"
    manager.update(gimbalCenterPending=False)
    manager.update(pending=False, sdkResponding=True, cameraParameters={})
    mode_button = named("focusModeButton")
    focus_button = named("focusButton")
    save_button = named("saveFocusValueButton")
    saved_indicator = named("focusSavedIndicator")
    def top(item):
        return item.mapToItem(root, QPointF()).y()

    assert top(mode_button) == top(named("viewButton")) and mode_button.x() > named("viewButton").x()
    assert top(named("centerButton")) == top(named("settingsButton")) < top(named("photoButton"))
    assert named("centerButton").x() < named("settingsButton").x() and top(mode_button) < top(named("centerButton"))
    assert focus_button.property("caption") == "Focus" and save_button.property("caption") == "Save"
    assert_rouke_action_rows(root, named)
    assert mode_button.property("caption") == "MF" and not focus_button.isEnabled()
    click_item(mode_button)
    assert manager.actions[-1] == "toggle-focus-mode" and mode_button.property("caption") == "MF"
    click_disabled(mode_button)
    click_disabled(save_button)
    manager.acknowledge("focusMode", 0)
    assert mode_button.property("caption") == "AF-S" and focus_button.isEnabled()
    assert named("choice_focusMode").property("displayText") == "AF-S"
    click_item(mode_button)
    assert mode_button.property("caption") == "AF-S"
    manager.acknowledge("focusMode", 4)
    assert mode_button.property("caption") == "MF"
    click_disabled(focus_button)
    before_save = list(manager.actions)
    click_item(save_button)
    click_disabled(save_button)
    assert manager.actions == before_save + ["save-focus-value"]
    assert not saved_indicator.isVisible()
    manager.update(pending=False, lastError="Rejected")
    assert not saved_indicator.isVisible()
    click_item(save_button)
    manager.update(pending=False, lastError="")
    manager.focusValueSaved.emit()
    assert saved_indicator.isVisible()
    QTest.qWait(1650)
    assert not saved_indicator.isVisible()
    click_item(mode_button)
    manager.acknowledge("focusMode", 0)
    assert mode_button.property("caption") == "AF-S" and focus_button.isEnabled()
    for mode, caption in ((1, "AF-A"), (2, "AF-C"), (3, "DMF")):
        manager.acknowledge("focusMode", mode)
        assert mode_button.property("caption") == caption
        assert focus_button.isEnabled() == (mode != 3)
    manager.update(cameraParameters={})

    # Opening, closing and switching pages only present the cache and drafts.
    previous_actions = list(manager.actions)
    refreshes_before = manager.refresh_requests
    click_item(named("settingsButton"))
    QTest.qWait(150)
    popup = named("settingsPopup")
    camera_scroll = named("cameraSettingsScroll")
    range_scroll = named("rangeSettingsScroll")
    assert popup.property("visible") and popup.property("selectedPage") == 0
    click_item(named("settingsButton"))
    QTest.qWait(150)
    assert not popup.property("visible"), "Repeating the settings action must close it"
    QTest.qWait(300)
    click_item(named("settingsButton"))
    QTest.qWait(150)
    assert not named("parameter_iso").property("known")
    assert named("parameter_photoMode").property("draftValue") == 0, "Reopen preserves an unsent mode selection"
    assert not named("parameter_photoMode").property("known")
    assert named("parameter_triggerPhoto").property("draftValue") == 1, "Reopen preserves an unsent selection"
    assert named("parameter_iso").property("draftValue") == 14, "Reopen preserves an unsent numeric edit"
    assert not named("parameter_triggerPhoto").property("known")
    assert manager.actions == previous_actions
    assert manager.refresh_requests == refreshes_before, "Close/reopen must not repeat event-driven reads"
    iso_editor = named("editor_iso")
    assert iso_editor.width() < camera_scroll.width() * 0.65, "Desktop inputs should not fill the entire row"
    input_edge = iso_editor.mapToScene(QPointF(iso_editor.width(), 0)).x()
    read_button, apply_button = named("read_iso"), named("apply_iso")
    apply_start = apply_button.mapToScene(QPointF()).x()
    assert abs(apply_start - input_edge - popup.property("settingsColumnGap")) <= 1, "Apply stays next to the value field"
    assert read_button.mapToScene(QPointF()).y() >= max(
        iso_editor.mapToScene(QPointF()).y() + iso_editor.height(),
        apply_button.mapToScene(QPointF()).y() + apply_button.height()) - 1, "Read is in the status row below the input"
    iso_action_geometry = (iso_editor.mapToScene(QPointF()).x(), iso_editor.width(), apply_start, apply_button.width())
    badge = named("confirmed_iso")
    assert badge.property("paintedWidth") <= badge.width() + 1, "The compact confirmation line remains readable"

    # Device acknowledgements have a short status; protocol diagnostics remain
    # available to logs instead of filling the settings footer.
    footer = named("settingsStatusText")
    for status, message in (("pending", "Waiting for acknowledgement…"),
                            ("timeout", "No center acknowledgement"),
                            ("failed", "Center command not confirmed"),
                            ("success", "Center command acknowledged")):
        manager.update(gimbalCenterStatus=status)
        assert footer.property("text") == message, (status, footer.property("text"))
    assert footer.property("color") == QColor("#23835f")
    manager.update(lastError="Rouke command gimbal_center has an earlier timeout or partial send.")
    assert footer.property("text") == "Command not confirmed"
    assert "gimbal_center" not in footer.property("text")
    manager.update(lastError="", pending=True)
    assert footer.property("text") == "Waiting for acknowledgement…", "An earlier ACK must not mask a current request"
    manager.update(pending=False, sdkResponding=False)
    assert footer.property("text") == "Awaiting payload response", "An old center ACK must not imply an online payload"
    manager.update(gimbalCenterStatus="idle", sdkResponding=True)
    assert footer.property("text") == "Payload connected"

    # An ISO SET reads back the physical ISO without comparing it with the
    # submitted setting code or silently settling the editor's draft.
    type_value(named("editor_iso"), "20")
    assert_apply_indicator("iso", False)
    press_action(named("apply_iso"))
    assert named("apply_iso").property("waitingForResult")
    assert_apply_indicator("iso", False)
    assert manager.actions[-1] == ("set", "iso", 20)
    assert "Applying" in named("confirmed_iso").property("text")
    assert named("read_iso").isVisible() and not named("read_iso").isEnabled()
    manager.accept_write("iso")
    assert named("apply_iso").property("waitingForResult")
    assert_apply_indicator("iso", False)
    assert "Verifying" in named("confirmed_iso").property("text")
    apply_position = named("apply_iso").mapToScene(QPointF()).x()
    manager.acknowledge("iso", 1600, "reported")
    assert_apply_indicator("iso", True)
    assert named("parameter_iso").property("confirmedValue") == 1600
    assert named("parameter_iso").property("draftValue") == 20
    assert named("parameter_iso").property("dirty")
    assert named("parameter_iso").property("statusText") == "Read back"
    assert not named("parameter_iso").property("verificationFailed")
    assert named("confirmed_iso").property("text") == "Read back · Confirmed: 1600"
    assert not named("read_iso").isVisible(), "Confirmed online reports hide their refresh button"
    assert abs(named("apply_iso").mapToScene(QPointF()).x() - apply_position) <= 1, "Hiding refresh must not shift Apply"
    assert all(abs(actual - expected) <= 1 for actual, expected in zip(
        (iso_editor.mapToScene(QPointF()).x(), iso_editor.width(),
         apply_button.mapToScene(QPointF()).x(), apply_button.width()), iso_action_geometry)), (
        "Hiding Read must not shift or resize the value field or Apply")
    manager.update(sdkResponding=False)
    assert_apply_indicator("iso", False)
    assert named("read_iso").isVisible(), "A stale offline report must permit an explicit read probe"
    click_item(named("read_iso"))
    assert "Waiting for payload" in named("confirmed_iso").property("text")
    manager.acknowledge("iso", 20, "reported")
    assert named("parameter_iso").property("draftValue") == 20
    assert named("parameter_iso").property("dirty"), "Equal digits do not make an ISO value a setting code"
    manager.update(sdkResponding=True)
    assert_apply_indicator("iso", False)
    assert not named("read_iso").isVisible()
    manager.update(sdkResponding=False)
    click_item(named("read_iso"))
    manager.acknowledge("iso", 1600, "reported")
    manager.update(sdkResponding=False)
    assert named("confirmed_iso").property("text") == "Read back · Last confirmed: 1600"
    manager.update(sdkResponding=True)

    # SET acceptance is distinct from GET verification. A differing or failed
    # verification leaves the draft available beside the device's actual value.
    previous_actions = list(manager.actions)
    scroll_to(camera_scroll, named("editor_whiteBalance"))
    type_value(named("editor_whiteBalance"), "12")
    assert manager.actions == previous_actions
    click_item(named("apply_whiteBalance"))
    assert_apply_indicator("whiteBalance", False)
    assert manager.actions[-1] == ("set", "whiteBalance", 12)
    assert not named("parameter_whiteBalance").property("known")
    assert not named("apply_whiteBalance").isEnabled()
    assert "Applying" in named("confirmed_whiteBalance").property("text")
    manager.accept_write("whiteBalance")
    assert_apply_indicator("whiteBalance", False)
    assert "Verifying" in named("confirmed_whiteBalance").property("text")
    assert not named("parameter_whiteBalance").property("known"), "SET ACK must not invent a readback value"
    manager.acknowledge("whiteBalance", 10, "mismatch")
    assert_apply_indicator("whiteBalance", False)
    assert named("parameter_whiteBalance").property("confirmedValue") == 10
    assert named("parameter_whiteBalance").property("draftValue") == 12
    assert "Value differs" in named("confirmed_whiteBalance").property("text")
    assert named("read_whiteBalance").isVisible(), "A mismatched readback retains its retry action"
    type_value(named("editor_whiteBalance"), "14")
    manager.update(photoCount=3)
    assert named("parameter_whiteBalance").property("draftValue") == 14
    assert named("parameter_whiteBalance").property("confirmedValue") == 10
    click_item(named("read_whiteBalance"))
    assert manager.actions[-1] == ("get", "whiteBalance")
    manager.acknowledge("whiteBalance", 6, "mismatch")
    assert named("parameter_whiteBalance").property("draftValue") == 14, "Manual reads do not discard edits"
    type_value(named("editor_whiteBalance"), "12")
    click_item(named("read_whiteBalance"))
    manager.acknowledge("whiteBalance", 6, "mismatch")
    assert named("parameter_whiteBalance").property("draftValue") == 12
    type_value(named("editor_whiteBalance"), "12")
    click_item(named("apply_whiteBalance"))
    manager.accept_write("whiteBalance")
    assert "Last confirmed: 6" in named("confirmed_whiteBalance").property("text")
    manager.update(pending=False, pendingParameter="", cameraParameterVerification={"iso": "reported", "whiteBalance": "unverified"},
                   lastError="Readback timed out")
    assert_apply_indicator("whiteBalance", False)
    assert named("parameter_whiteBalance").property("draftValue") == 12
    assert named("parameter_whiteBalance").property("confirmedValue") == 6
    assert "Not verified" in named("confirmed_whiteBalance").property("text")
    assert named("read_whiteBalance").isVisible(), "A failed readback retains its retry action"
    manager.update(sdkResponding=False)
    assert "Last confirmed: 6" in named("confirmed_whiteBalance").property("text")
    assert not named("apply_whiteBalance").isEnabled()
    manager.update(sdkResponding=True, lastError="")
    click_item(named("read_whiteBalance"))
    manager.acknowledge("whiteBalance", 12, "verified")
    assert_apply_indicator("whiteBalance", False)  # A later GET is not a new successful Apply.
    assert named("parameter_whiteBalance").property("draftValue") == 12
    assert not named("parameter_whiteBalance").property("dirty"), "Matching GET completes the submitted draft"
    assert not named("read_whiteBalance").isVisible(), "Verified readback hides refresh"
    manager.update(sdkResponding=False)
    assert named("confirmed_whiteBalance").property("text") == "Last confirmed: 12"
    assert named("read_whiteBalance").isVisible()
    manager.update(sdkResponding=True)
    type_value(named("editor_whiteBalance"), "12")
    click_item(named("apply_whiteBalance"))
    assert_apply_indicator("whiteBalance", False)
    manager.accept_write("whiteBalance")
    assert_apply_indicator("whiteBalance", False)
    manager.acknowledge("whiteBalance", 12, "verified")
    assert_apply_indicator("whiteBalance", True)
    click_item(named("apply_whiteBalance"))  # Resubmitting an unchanged value clears the old success.
    assert_apply_indicator("whiteBalance", False)
    assert named("read_whiteBalance").isVisible() and not named("read_whiteBalance").isEnabled()
    manager.update(pending=False, pendingParameter="", cameraParameterVerification={"iso": "reported", "whiteBalance": "unverified"},
                   lastError="Payload rejected white balance")
    assert_apply_indicator("whiteBalance", False)
    assert named("parameter_whiteBalance").property("draftValue") == 12, "Rejected input remains editable"
    assert named("parameter_whiteBalance").property("confirmedValue") == 12
    manager.update(lastError="")
    assert_apply_indicator("whiteBalance", False)

    # Reach lower camera cards through the actual scrollable viewport and
    # open an enum menu so delegate/binding failures cannot remain hidden.
    camera_scroll.setProperty("contentY", 0)
    point = camera_scroll.mapToScene(QPointF(camera_scroll.width() / 2, camera_scroll.height() / 2))
    QTest.wheelEvent(view, point, QPoint(0, -720))
    QTest.qWait(150)
    view.grabWindow().save(str(output / "camera-scroll-check.png"))
    assert camera_scroll.property("contentY") > 0, (
        "Camera page must scroll", camera_scroll.width(), camera_scroll.height(),
        camera_scroll.property("contentHeight"), point, popup.property("visible"))
    def check_aperture_menu():
        editor = named("choice_aperture")
        options = named("options_aperture")
        assert options.property("visible")
        items = options.property("contentItem")
        top = items.mapToItem(camera_scroll, QPointF()).y()
        bottom = editor.mapToItem(camera_scroll, QPointF(0, editor.height())).y()
        assert top >= bottom, ("Aperture list must open below its field", top, bottom)
        assert top + items.height() <= camera_scroll.height() + 1
        row_height = options.property("rowHeight")
        if camera_scroll.height() >= editor.height() + row_height * 3 + 8:
            assert abs(items.height() - row_height * 3) <= 1, (items.height(), row_height)
        else:
            assert 0 < items.height() <= row_height * 3

    # Browsing a long menu must leave the page and its draft in place.
    before_exposure = list(manager.actions)
    scroll_to(camera_scroll, named("choice_aperture"))
    page_y = camera_scroll.property("contentY")
    click_item(named("choice_aperture"))
    check_aperture_menu()
    menu = named("options_aperture")
    items = menu.property("contentItem")
    assert items.property("contentHeight") > items.height()
    list_y = items.property("contentY")
    touch = QTest.createTouchDevice()
    gesture = QTest.touchEvent(view, touch, False)
    start = items.mapToScene(QPointF(items.width() / 2, items.height() * 0.8)).toPoint()
    gesture.press(0, start, view).commit()
    for step in range(1, 6):
        QTest.qWait(30)
        point = start - QPoint(0, round(step * items.height() * 0.1))
        gesture.move(0, point, view).commit()
    QTest.qWait(120)
    gesture.release(0, point, view).commit()
    QTest.qWait(180)
    assert menu.property("visible") and items.property("contentY") > list_y
    assert abs(camera_scroll.property("contentY") - page_y) < 1
    assert named("choice_aperture").property("currentIndex") == 6
    items.setProperty("contentY", list_y)
    QTest.qWait(80)
    point = items.mapToScene(QPointF(items.width() / 2, items.height() / 2))
    QTest.wheelEvent(view, point, QPoint(0, -480))
    QTest.qWait(280)
    assert menu.property("visible") and items.property("contentY") > list_y
    assert abs(camera_scroll.property("contentY") - page_y) < 1
    QTest.keyClick(view, Qt.Key_Escape)
    QTest.qWait(120)
    assert not menu.property("visible") and named("apply_aperture").isEnabled()
    assert manager.actions == before_exposure
    for key in ("shutterSpeed", "aperture"):
        value, label = presets[key]
        scroll_to(camera_scroll, named("choice_" + key))
        assert named("choice_" + key).property("displayText") == label
        assert_apply_indicator(key, False)
        click_item(named("apply_" + key))
        before_exposure.append(("set", key, value))
        assert manager.actions == before_exposure
        assert_apply_indicator(key, False)
        manager.acknowledge(key, value)
        assert_apply_indicator(key, True)

    for key, label, value in (("shutterSpeed", "1/8000", 54), ("shutterSpeed", "1/6000", 53),
                              ("aperture", "F/22", 22), ("aperture", "F/3.5", 6),
                              ("focusMode", "MF", 4), ("imageQuality", "Extra fine", 4)):
        before_choice = list(manager.actions)
        scroll_to(camera_scroll, named("choice_" + key))
        click_item(named("choice_" + key))
        first_value, labels = option_labels[key]
        if value == first_value + len(labels) - 1:
            QTest.keyClick(view, Qt.Key_End)
        else:
            QTest.keyClick(view, Qt.Key_Home)
            for _ in range(value - first_value):
                QTest.keyClick(view, Qt.Key_Down)
        QTest.qWait(70)
        option_list = named("options_" + key).property("contentItem")
        current = option_list.property("currentItem")
        top = current.mapToItem(option_list, QPointF()).y()
        assert top >= -1 and top + current.height() <= option_list.height() + 1, (key, value, top)
        QTest.keyClick(view, Qt.Key_Return)
        QTest.qWait(60)
        assert named("choice_" + key).property("displayText") == label
        assert manager.actions == before_choice
        click_item(named("apply_" + key))
        assert manager.actions == before_choice + [("set", key, value)]
        manager.acknowledge(key, value)
        assert named("confirmed_" + key).property("text") == f"Confirmed: {value} · {label}"
        if key == "focusMode":
            assert mode_button.property("caption") == label and not focus_button.isEnabled()
        assert_apply_indicator(key, True)
    scroll_to(camera_scroll, named("editor_focusValue"))
    type_value(named("editor_focusValue"), "2147483647")
    assert named("parameter_focusValue").property("valid")
    assert_input_fits(named("editor_focusValue"))
    scroll_to(camera_scroll, named("choice_imageSize"))
    click_item(named("choice_imageSize"))
    QTest.keyClick(view, Qt.Key_Home)
    QTest.keyClick(view, Qt.Key_Return)
    QTest.qWait(60)
    click_item(named("apply_imageSize"))
    assert manager.actions[-1] == ("set", "imageSize", 0), "Large uses wire value 0"
    manager.accept_write("imageSize")
    manager.acknowledge("imageSize", 0, "verified")
    assert named("choice_imageSize").property("displayText") == "Large"
    assert named("confirmed_imageSize").property("text") == "Confirmed: 0 · Large"
    assert_apply_indicator("imageSize", True)

    previous_actions = list(manager.actions)
    click_item(named("rangeTab"))
    assert popup.property("selectedPage") == 1
    assert manager.actions == previous_actions
    scroll_to(range_scroll, named("choice_photoMode"))
    click_item(named("choice_photoMode"))
    QTest.keyClick(view, Qt.Key_End)
    QTest.keyClick(view, Qt.Key_Return)
    QTest.qWait(60)
    assert named("parameter_photoMode").property("draftValue") == 1
    assert_apply_indicator("photoMode", False)
    assert manager.actions == previous_actions, "Choosing TOF mode must not dispatch a command"
    click_item(named("apply_photoMode"))
    assert_apply_indicator("photoMode", False)
    assert manager.actions == previous_actions + [("set", "photoMode", 1)]
    assert not named("parameter_photoMode").property("known"), "Only an ACK confirms the selected mode"
    assert not named("apply_photoMode").isEnabled()
    manager.acknowledge("photoMode", 1)
    assert_apply_indicator("photoMode", True)
    assert_apply_indicator("triggerPhoto", False)
    assert named("parameter_photoMode").property("confirmedValue") == 1
    assert named("choice_photoMode").property("displayText") == "TOF capture"
    assert named("confirmed_photoMode").property("text") == "Confirmed: 1 · TOF capture"
    assert not named("parameter_photoMode").property("dirty")
    assert not named("parameter_triggerPhoto").property("known"), "Mode ACK must not confirm or apply the trigger switch"
    assert manager.actions == previous_actions + [("set", "photoMode", 1)], "Set-only mode must not request a readback"
    click_item(named("apply_photoMode"))
    assert_apply_indicator("photoMode", False)
    manager.values.update(pending=False, pendingParameter="", lastError="Mode rejected")
    manager.changed.emit()
    manager.stateChanged.emit()
    # A subsequent command may clear the shared error in the same event-loop turn.
    manager.update(lastError="")
    assert_apply_indicator("photoMode", False)
    threshold = named("editor_distanceThreshold")
    scroll_to(range_scroll, threshold)
    for invalid in ("19.99", "20", "20.001", "150.01"):
        # Set the whole string to test even values the input method rejects during typing.
        threshold.setProperty("text", invalid)
        assert not named("apply_distanceThreshold").isEnabled(), invalid
    for metres, centimetres in (("80", 8000), ("20.01", 2001), ("149.99", 14999), ("150", 15000)):
        type_value(threshold, metres)
        assert_input_fits(threshold)
        assert named("parameter_distanceThreshold").property("draftValue") == centimetres
        click_item(named("apply_distanceThreshold"))
        assert manager.actions[-1] == ("set", "distanceThreshold", centimetres)
        assert_apply_indicator("distanceThreshold", False)
        manager.acknowledge("distanceThreshold", centimetres)
        assert named("confirmed_distanceThreshold").property("text") == f"Confirmed: {metres} m"
        assert threshold.property("text") == metres
        assert_apply_indicator("distanceThreshold", True)
    scroll_to(range_scroll, named("choice_triggerPhoto"))
    previous_actions = list(manager.actions)
    click_item(named("choice_triggerPhoto"))
    QTest.keyClick(view, Qt.Key_End)
    QTest.keyClick(view, Qt.Key_Return)
    QTest.qWait(60)
    assert named("parameter_triggerPhoto").property("draftValue") == 1
    assert manager.actions == previous_actions, "Changing a draft must not enable capture"
    click_item(named("apply_triggerPhoto"))
    assert manager.actions[-1] == ("set", "triggerPhoto", 1)
    assert not named("parameter_triggerPhoto").property("known")
    manager.acknowledge("triggerPhoto", 1)
    assert_apply_indicator("triggerPhoto", True)
    assert named("choice_triggerPhoto").property("displayText") == "On"
    assert named("confirmed_triggerPhoto").property("text") == "Confirmed: 1 · On"
    assert named("parameter_photoMode").property("confirmedValue") == 1
    assert manager.actions == previous_actions + [("set", "triggerPhoto", 1)], "Trigger switch must not resend the mode"

    # Simulate payload failure: the acknowledged value remains authoritative.
    click_item(named("choice_triggerPhoto"))
    QTest.keyClick(view, Qt.Key_Home)
    QTest.keyClick(view, Qt.Key_Return)
    QTest.qWait(60)
    assert_apply_indicator("triggerPhoto", False)
    click_item(named("apply_triggerPhoto"))
    assert_apply_indicator("triggerPhoto", False)
    manager.update(pending=False, pendingParameter="", lastError="Payload rejected the parameter")
    assert_apply_indicator("triggerPhoto", False)
    assert named("parameter_triggerPhoto").property("confirmedValue") == 1
    manager.update(lastError="")
    assert_apply_indicator("triggerPhoto", False)

    click_item(named("choice_triggerPhoto"))
    combo_popup = next(child for child in named("choice_triggerPhoto").findChildren(QObject)
                       if child.metaObject().indexOfProperty("closePolicy") >= 0)
    assert combo_popup.property("visible")
    invoke(root, "closeTransientUi")
    QTest.qWait(350)
    assert not popup.property("visible")
    assert not combo_popup.property("visible"), "Nested choice menus must close with their parent"
    assert manager.values["cameraParameters"]["photoMode"] == 1
    assert manager.values["cameraParameters"]["triggerPhoto"] == 1
    assert not manager.values["localMediaStorageEnabled"]
    previous_actions = list(manager.actions)
    click_item(named("photoButton"))
    assert manager.actions == previous_actions + ["photo"], "TOF mode and enabled trigger must keep manual photo dispatch available"
    click_item(named("settingsButton"))
    assert popup.property("selectedPage") == 0, "Reopening defaults to camera parameters"
    assert camera_scroll.property("contentY") == 0
    manager.update(enabled=False)
    QTest.qWait(140)
    assert not root.isVisible() and not popup.property("visible")
    manager.update(enabled=True)

    # Time sync uses two independent endpoint actions, including an onboard computer
    # when the payload has not responded. Page lifecycle never sends a sync.
    time_scroll = named("timeSettingsScroll")
    before_time_sync = list(manager.actions)
    manager.update(controlAvailable=False, sdkResponding=False)
    click_item(named("settingsButton"))
    click_item(named("timeTab"))
    assert popup.property("selectedPage") == 2
    assert not named("cameraSettingsScroll").isVisible()
    assert not named("rangeSettingsScroll").isVisible()
    assert time_scroll.isVisible()
    assert not named("syncTime_osdk").isEnabled() and not named("syncTime_psdk").isEnabled()
    assert_status_indicator("syncTime_osdk", False)
    assert_status_indicator("syncTime_psdk", False)
    assert manager.actions == before_time_sync
    manager.update(controlAvailable=True, pending=True)
    assert named("syncTime_osdk").isEnabled() and named("syncTime_psdk").isEnabled()
    # The computer waits for the Controller's cached route. This does not gate
    # the payload button or cause a request when detection finishes.
    manager.update(timeSyncStates={"osdk": {"routeReady": False, "routePort": 0}})
    assert not named("syncTime_osdk").isEnabled() and named("syncTime_psdk").isEnabled()
    assert named("timeSyncStatus_osdk").property("text") == "Checking payload connection…"
    assert manager.actions == before_time_sync
    view.grabWindow().save(str(output / "rouke-time-sync-checking.png"))
    manager.update(controlAvailable=False)
    assert not named("syncTime_osdk").isEnabled() and not named("syncTime_psdk").isEnabled()
    assert named("timeSyncStatus_osdk").property("text") == "Not synchronized"
    manager.update(controlAvailable=True)
    assert named("timeSyncStatus_osdk").property("text") == "Checking payload connection…"
    manager.update(timeSyncStates={"osdk": {"routeReady": True, "routePort": 14603}})
    assert not manager.values["sdkResponding"]
    assert named("syncTime_osdk").isEnabled() and named("syncTime_psdk").isEnabled()
    assert manager.actions == before_time_sync
    scroll_to(time_scroll, named("syncTime_osdk"))
    clock_button = named("syncTime_osdk")
    clock_label = clock_button.property("text")
    press_action(clock_button)
    assert clock_button.property("text") == clock_label
    assert clock_button.property("waitingForResult") and not named("syncTime_psdk").property("waitingForResult")
    assert manager.actions[-1] == ("time-sync", "osdk")
    assert not named("syncTime_osdk").isEnabled() and named("syncTime_psdk").isEnabled()
    assert_status_indicator("syncTime_osdk", False)
    assert_status_indicator("syncTime_psdk", False)
    scroll_to(time_scroll, named("syncTime_psdk"))
    click_item(named("syncTime_psdk"))
    assert manager.actions[-1] == ("time-sync", "psdk")
    assert not named("syncTime_osdk").isEnabled() and not named("syncTime_psdk").isEnabled()
    states = dict(manager.values["timeSyncStates"])
    states["osdk"] = dict(states["osdk"], status="success", message="Time synchronized.")
    manager.update(timeSyncStates=states)
    assert named("syncTime_osdk").isEnabled() and not named("syncTime_psdk").isEnabled()
    assert_status_indicator("syncTime_osdk", True)
    assert_status_indicator("syncTime_psdk", False)
    assert named("timeSyncStatus_osdk").property("text") == "Time synchronized."
    assert "2026-11-14 09:30:10" in named("timeSyncSent_osdk").property("text")
    states["psdk"] = dict(states["psdk"], status="timeout", message="No response. Try again.")
    manager.update(timeSyncStates=states)
    assert named("syncTime_psdk").isEnabled()
    assert_status_indicator("syncTime_osdk", True)
    assert_status_indicator("syncTime_psdk", False)
    states["psdk"] = dict(states["psdk"], status="success", message="Time synchronized.")
    manager.update(timeSyncStates=states)
    assert_status_indicator("syncTime_osdk", True)
    assert_status_indicator("syncTime_psdk", True)
    scroll_to(time_scroll, named("syncTime_osdk"))
    click_item(named("syncTime_osdk"))
    assert manager.actions[-1] == ("time-sync", "osdk")
    assert_status_indicator("syncTime_osdk", False)
    assert_status_indicator("syncTime_psdk", True)
    states = dict(manager.values["timeSyncStates"])
    states["osdk"] = dict(states["osdk"], status="failed", message="Time sync rejected.")
    manager.update(timeSyncStates=states)
    assert_status_indicator("syncTime_osdk", False)
    assert_status_indicator("syncTime_psdk", True)
    states["osdk"] = dict(states["osdk"], status="success", message="Time synchronized.")
    manager.update(timeSyncStates=states)
    assert_status_indicator("syncTime_osdk", True)
    actions_after_sync = list(manager.actions)
    invoke(root, "closeTransientUi")
    QTest.qWait(150)
    click_item(named("settingsButton"))
    QTest.qWait(1100)
    assert manager.actions == actions_after_sync, "Reopening and clock ticks must never send time sync"
    assert named("timeSyncStatus_osdk").property("text") == "Time synchronized."
    invoke(root, "closeTransientUi")
    manager.update(sdkResponding=True, pending=False)

    # Device control is browsable offline; page lifecycle never sends commands.
    control_scroll = named("controlSettingsScroll")
    before_exit = list(manager.actions)
    manager.update(controlAvailable=False, sdkResponding=False, pending=False)
    click_item(named("settingsButton"))
    click_item(named("controlTab"))
    assert popup.property("selectedPage") == 3 and control_scroll.isVisible()
    assert manager.actions == before_exit

    # Both UI entries share the production settings Facts. Changes received
    # through the other entry update this page; local applies update that same
    # object even while no payload is connected, without camera commands.
    yaw_fact = core.gimbal["roukeYawSpeedLimit"]
    pitch_fact = core.gimbal["roukePitchSpeedLimit"]
    roll_fact = core.gimbal["roukeRollSpeedLimit"]
    original_speeds = (yaw_fact.get_value(), pitch_fact.get_value(), roll_fact.get_value())
    assert roll_fact.get_value() == 350, "CH13 roll defaults to protocol speed 350 (level 10)"
    assert "10" in named("level_speed_roll").property("text")
    for axis, fact in (("yaw", yaw_fact), ("pitch", pitch_fact), ("roll", roll_fact)):
        assert named("editor_speed_" + axis).property("text") == str(fact.get_value())
        assert named("editor_speed_" + axis).isEnabled()
        assert not named("apply_speed_" + axis).isEnabled()
        assert_apply_indicator("speed_" + axis, False)
    yaw_fact.set_value(420)
    QTest.qWait(40)
    assert named("editor_speed_yaw").property("text") == "420"
    assert "12" in named("level_speed_yaw").property("text")
    assert not named("apply_speed_yaw").isEnabled()
    assert pitch_fact.get_value() == original_speeds[1]
    yaw_editor, yaw_apply = named("editor_speed_yaw"), named("apply_speed_yaw")
    scroll_to(control_scroll, yaw_editor)
    for invalid in ("0", "34", "526", "", "35.5"):
        # Programmatic replacement exercises the submit guard as well as the
        # native validator, which prevents typing some invalid strings.
        yaw_editor.setProperty("text", invalid)
        QTest.qWait(30)
        assert not yaw_apply.isEnabled(), invalid
        invoke(yaw_editor, "accepted")
        assert yaw_fact.get_value() == 420, invalid
    type_value(yaw_editor, "35")
    click_item(yaw_apply)
    assert yaw_fact.get_value() == 35
    assert_apply_indicator("speed_yaw", True)
    assert not yaw_apply.isEnabled()
    assert "1" in named("level_speed_yaw").property("text")
    type_value(yaw_editor, "139")
    assert_apply_indicator("speed_yaw", False)
    click_item(yaw_apply)
    assert_apply_indicator("speed_yaw", True)
    assert yaw_fact.get_value() == 139
    assert "3" in named("level_speed_yaw").property("text"), "Protocol levels use integer division by 35"
    pitch_editor = named("editor_speed_pitch")
    scroll_to(control_scroll, pitch_editor)
    type_value(pitch_editor, "525")
    QTest.keyClick(view, Qt.Key_Return)
    QTest.qWait(60)
    assert pitch_fact.get_value() == 525, "Enter applies the same Fact as the button"
    assert_apply_indicator("speed_pitch", True)
    assert "15" in named("level_speed_pitch").property("text")
    assert not named("apply_speed_pitch").isEnabled()
    assert yaw_fact.get_value() == 139
    roll_fact.set_value(490)
    QTest.qWait(40)
    assert named("editor_speed_roll").property("text") == "490"
    assert "14" in named("level_speed_roll").property("text")
    assert not named("apply_speed_roll").isEnabled()
    roll_editor, roll_apply = named("editor_speed_roll"), named("apply_speed_roll")
    scroll_to(control_scroll, roll_editor)
    for invalid in ("0", "34", "526", "", "35.5"):
        roll_editor.setProperty("text", invalid)
        QTest.qWait(30)
        assert not roll_apply.isEnabled(), invalid
        invoke(roll_editor, "accepted")
        assert roll_fact.get_value() == 490, invalid
    type_value(roll_editor, "70")
    click_item(roll_apply)
    assert roll_fact.get_value() == 70
    assert_apply_indicator("speed_roll", True)
    assert "2" in named("level_speed_roll").property("text")
    type_value(roll_editor, "315")
    QTest.keyClick(view, Qt.Key_Return)
    QTest.qWait(40)
    assert roll_fact.get_value() == 315
    assert_apply_indicator("speed_roll", True)
    assert yaw_fact.get_value() == 139 and pitch_fact.get_value() == 525
    assert manager.actions == before_exit, "Speed limits are local settings, not camera SET commands"
    invoke(root, "closeTransientUi")
    click_item(named("settingsButton"))
    click_item(named("controlTab"))
    assert named("editor_speed_yaw").property("text") == "139"
    assert named("editor_speed_pitch").property("text") == "525"
    assert named("editor_speed_roll").property("text") == "315"
    yaw_fact.set_value(original_speeds[0])
    pitch_fact.set_value(original_speeds[1])
    roll_fact.set_value(original_speeds[2])
    QTest.qWait(40)
    assert named("editor_speed_yaw").property("text") == str(original_speeds[0])
    assert named("editor_speed_pitch").property("text") == str(original_speeds[1])
    assert named("editor_speed_roll").property("text") == str(original_speeds[2])
    assert_apply_indicator("speed_yaw", False)
    assert_apply_indicator("speed_pitch", False)
    assert_apply_indicator("speed_roll", False)
    assert manager.actions == before_exit

    exit_button = named("exitPayloadProgramButton")
    exit_status = named("programExitStatus")
    assert not any(item.objectName() in ("restartPayloadProgramButton", "programRestartStatus")
                   for item in ui.descendants(view.contentItem())), "Control page must only offer exit"
    assert not exit_button.isEnabled() and not exit_status.isVisible()
    manager.update(controlAvailable=True)
    assert exit_button.isEnabled(), "An enabled endpoint permits manual exit without a prior heartbeat"
    manager.update(pending=True)
    assert not exit_button.isEnabled(), "An in-flight camera command must complete first"
    manager.update(pending=False)
    click_item(exit_button)
    assert manager.actions == before_exit + [("program-exit", "psdk")]
    assert not exit_button.isEnabled() and exit_button.property("text") == "Exiting…"
    p = exit_button.mapToScene(QPointF(exit_button.width() / 2, exit_button.height() / 2))
    QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(p.x()), int(p.y())))
    assert manager.actions == before_exit + [("program-exit", "psdk")], "A pending exit cannot be resubmitted"
    for status, expected in (("success", "Exit command acknowledged"),
                             ("failed", "Exit command failed"),
                             ("timeout", "No response received. Check the device backend."),
                             ("uncertain", "Exit result unconfirmed. Check the device backend.")):
        manager.update(programExitStatus=status, pending=False)
        assert exit_button.isEnabled() and exit_status.property("text") == expected
    after_exit = list(manager.actions)
    click_item(named("timeTab"))
    click_item(named("controlTab"))
    invoke(root, "closeTransientUi")
    click_item(named("settingsButton"))
    click_item(named("controlTab"))
    assert manager.actions == after_exit and control_scroll.property("contentY") == 0
    manager.update(programExitStatus="idle", sdkResponding=True)
    invoke(root, "closeTransientUi")

    translator = QTranslator()
    if args.translation:
        assert translator.load(args.translation)
        app.installTranslator(translator)
        view.engine().retranslate()
        QTest.qWait(30)
        assert button("拍照").isEnabled()
        assert exit_button.property("text") == "退出程序"
        for key in camera_keys + range_keys:
            assert "仅支持设置，协议无读取命令。" not in named("hint_" + key).property("text"), key
        for key, bounds in camera_index_ranges:
            assert named("hint_" + key).property("text") == "索引：" + bounds, (key, bounds)
        assert named("hint_focusValue").property("text") == ""
        assert named("hint_distanceThreshold").property("text") == "索引 > 20 m"
        for key, value, label in (("shutterSpeed", 53, "1/6000"), ("aperture", 6, "F/3.5"),
                                  ("focusMode", 4, "MF"), ("imageQuality", 4, "超精细"), ("imageSize", 0, "大")):
            assert named("choice_" + key).property("displayText") == label
            assert named("confirmed_" + key).property("text") == f"已确认：{value} · {label}"
        assert named("choice_photoMode").property("displayText") == "TOF 触发拍照"
        assert named("tofDistanceLabel").property("text") == "TOF 实时测距"
        assert named("syncTime_osdk").property("text") == "校时"
        assert named("syncTime_psdk").property("text") == "校时"
        assert named("confirmed_photoMode").property("text") == "已确认：1 · TOF 触发拍照"
        assert named("confirmed_triggerPhoto").property("text") == "已确认：1 · 开启"
        assert named("choice_triggerPhoto").property("displayText") == "关闭", "Retranslation must retain the unsent draft"
        assert named("parameter_triggerPhoto").property("draftValue") == 0
        manager.update(sdkResponding=False)
        assert "上次确认：12" in named("confirmed_whiteBalance").property("text")
        assert "尚未完成核对" in named("confirmed_whiteBalance").property("text")
        assert "已读回" in named("confirmed_iso").property("text")
        assert "上次确认：1600" in named("confirmed_iso").property("text")
        assert named("hint_iso").property("text") == "索引：0–34"
        assert_control_fonts(named)
        manager.update(sdkResponding=True)
    view.grabWindow().save(str(output / "rouke-panel.png"))
    click_item(named("settingsButton"))
    QTest.qWait(160)
    view.grabWindow().save(str(output / "rouke-camera-settings.png"))
    click_item(named("rangeTab"))
    QTest.qWait(100)
    view.grabWindow().save(str(output / "rouke-range-settings.png"))
    click_item(named("controlTab"))
    QTest.qWait(100)
    view.grabWindow().save(str(output / "rouke-control-settings.png"))
    # Reset the range page to its initial drafts without submitting any settings.
    invoke(root, "closeTransientUi")
    QTest.qWait(350)
    parameters = dict(manager.values["cameraParameters"])
    for key in ("photoMode", "triggerPhoto"):
        named("parameter_" + key).setProperty("dirty", False)
    parameters.pop("photoMode", None)
    parameters.pop("triggerPhoto", None)
    parameters.pop("distanceThreshold", None)
    manager.update(cameraParameters=parameters)
    click_item(named("settingsButton"))
    click_item(named("rangeTab"))
    assert named("editor_distanceThreshold").property("text") == "80"
    assert not named("parameter_distanceThreshold").property("known")
    assert_apply_indicator("distanceThreshold", False)
    for key in ("photoMode", "triggerPhoto"):
        assert not named("parameter_" + key).property("known")
        assert named("parameter_" + key).property("valid")
        assert named("choice_" + key).property("currentIndex") == 0
        assert named("parameter_" + key).property("draftValue") == 0
        assert_apply_indicator(key, False)
    QTest.qWait(160)
    view.grabWindow().save(str(output / "rouke-range-default.png"))

    # Resize an open popup, including a large-font small-screen case. Neither
    # page may escape the viewport or compress its editors to fit all cards.
    previous_actions = list(manager.actions)
    for width, height, scale in ((360, 640, 1.0), (800, 600, 1.0), (800, 700, 1.5),
                                 (320, 640, 1.5), (731, 411, 1.0),
                                 (731, 411, 1.5), (800, 480, 1.5)):
        style.scale_value = scale
        style.changed.emit()
        view.resize(width, height)
        QTest.qWait(160)
        assert_popup_layout(popup)
        fixed_page_geometry = tuple(popup.property(key) for key in ("x", "y", "width", "height"))
        page_geometry = []
        assert abs(named("cameraTab").height() - named("rangeTab").height()) < 1, (
            "Page tabs must align", width, height, scale,
            named("cameraTab").height(), named("rangeTab").height())
        for name in ("cameraTab", "rangeTab", "timeTab", "controlTab"):
            content = named(name).property("contentItem")
            labels = [item for item in [content, *ui.descendants(content)]
                      if item.metaObject().indexOfProperty("paintedWidth") >= 0 and item.isVisible()]
            assert labels or popup.property("iconOnlyNavigation"), ("Tab must retain its label except in icon-only narrow mode", name)
            for label in labels:
                assert label.property("paintedWidth") <= label.width() + 1, (
                    "Tab text must fit horizontally", name, width, scale)
                assert label.property("paintedHeight") <= label.height() + 1, (
                    "Tab text must fit vertically", name, width, scale)
        for tab_name, flick in (("cameraTab", camera_scroll), ("rangeTab", range_scroll),
                               ("timeTab", time_scroll), ("controlTab", control_scroll)):
            click_item(named(tab_name))
            assert all(abs(popup.property(key) - expected) <= 1 for key, expected in zip(
                ("x", "y", "width", "height"), fixed_page_geometry)), "Settings pages share one fixed outer frame"
            page_geometry.append(settings_geometry(tab_name, flick))
            if tab_name == "cameraTab":
                named("editor_focusValue").setProperty("text", "2147483647")
                assert_input_fits(named("editor_focusValue"))
                index_starts = []
                for key, _ in camera_index_ranges:
                    row = named("parameter_" + key)
                    badge = named("confirmed_" + key)
                    hint = named("hint_" + key)
                    assert_left_aligned(badge)
                    assert_left_aligned(hint)
                    inset = row.property("horizontalInset")
                    assert abs(badge.mapToItem(row, QPointF()).x() - inset) <= 1, key
                    pos = hint.mapToItem(row, QPointF())
                    assert abs(pos.x() + hint.width() - (row.width() - inset)) <= 1, (key, pos, hint.width(), row.width())
                    index_starts.append(hint.mapToScene(QPointF()).x())
                    for item in (badge, named("read_" + key)):
                        if not item.isVisible():
                            continue
                        origin = item.mapToItem(row, QPointF())
                        assert origin.x() + item.width() <= pos.x() + 1 or origin.y() + item.height() <= pos.y() + 1, key
                assert max(index_starts) - min(index_starts) <= 1, ("Index labels must share a left edge", index_starts)
                # Start with the aperture near the bottom so the page must make room below it.
                aperture = named("choice_aperture")
                y = aperture.mapToItem(flick.property("contentItem"), QPointF()).y()
                flick.setProperty("contentY", max(0, y + aperture.height() + 5 - flick.height()))
                QTest.qWait(70)
                click_item(aperture)
                check_aperture_menu()
                QTest.keyClick(view, Qt.Key_Escape)
                QTest.qWait(100)
                flick.setProperty("contentY", 0)
            elif tab_name == "rangeTab":
                assert_input_fits(named("editor_distanceThreshold"))
                if range_scroll.property("contentHeight") > range_scroll.height():
                    scroll_to(range_scroll, named("choice_photoMode"))
                    saved_draft = named("parameter_photoMode").property("draftValue")
                    click_item(named("choice_photoMode"))
                    options = named("options_photoMode")
                    assert options.property("visible")
                    menu_content = options.property("contentItem")
                    menu_point = menu_content.mapToScene(QPointF())
                    assert menu_point.y() >= popup.property("y") - 1
                    assert menu_point.y() + menu_content.height() <= popup.property("y") + popup.property("height") + 1
                    original_scroll = range_scroll.property("contentY")
                    range_scroll.setProperty("contentY", original_scroll + 8)
                    QTest.qWait(60)
                    assert not options.property("visible"), "Moving the outer form must close its child menu"
                    assert named("parameter_photoMode").property("draftValue") == saved_draft
                    range_scroll.setProperty("contentY", original_scroll)
                scroll_to(range_scroll, tof_value)
                for distance in (0, 2147483647):
                    manager.update_tof(distance)
                    assert_tof_value_layout(distance)
                    settings_geometry(tab_name, flick)
                    for name in ("tofDistanceLabel", "tofDistanceSurface"):
                        item = named(name)
                        position = item.mapToItem(range_scroll, QPointF())
                        assert position.x() >= -1 and position.x() + item.width() <= range_scroll.width() + 1, (name, width, scale)
                manager.update_tof(37)
            elif tab_name == "controlTab":
                for axis in ("yaw", "pitch", "roll"):
                    editor = named("editor_speed_" + axis)
                    action = named("apply_speed_" + axis)
                    scroll_to(control_scroll, editor)
                    assert_input_fits(editor)
                    for item in (editor, action):
                        position = item.mapToItem(control_scroll, QPointF())
                        assert position.x() >= -1 and position.x() + item.width() <= control_scroll.width() + 1, (
                            "Speed controls must fit the page width", axis, width, scale)
                        assert item.width() >= 32 * scale and item.height() >= 32 * scale
                    label = named("level_speed_" + axis)
                    assert label.property("paintedWidth") <= label.width() + 1
                    assert label.property("paintedHeight") <= label.height() + 1
                exit_size = (exit_button.width(), exit_button.height())
                manager.update(programExitStatus="pending")
                assert_action_label_fits(exit_button)
                assert exit_button.height() == exit_size[1], "Busy labels preserve the compact row height"
                manager.update(programExitStatus="uncertain")
                scroll_to(control_scroll, exit_button)
                position = exit_button.mapToItem(control_scroll, QPointF())
                assert position.y() >= -1 and position.y() + exit_button.height() <= control_scroll.height() + 1
                assert exit_button.width() >= 32 * scale and exit_button.height() >= 32 * scale
                assert exit_status.property("paintedWidth") <= exit_status.width() + 1
                assert exit_status.property("paintedHeight") <= exit_status.height() + 1
                view.grabWindow().save(str(output / f"rouke-control-results-{width}x{height}-{scale}.png"))
                manager.update(programExitStatus="idle")
                control_scroll.setProperty("contentY", 0)
                QTest.qWait(40)
            view.grabWindow().save(str(output / f"rouke-{tab_name}-{width}x{height}-{scale}.png"))
            if tab_name == "timeTab":
                saved_states = manager.values["timeSyncStates"]
                sync_sizes = {target: (named("syncTime_" + target).width(), named("syncTime_" + target).height())
                              for target in ("osdk", "psdk")}
                manager.update(timeSyncStates={target: dict(saved_states.get(target, {}), status="pending")
                                               for target in ("osdk", "psdk")})
                for target in ("osdk", "psdk"):
                    action = named("syncTime_" + target)
                    assert_action_label_fits(action)
                    assert action.height() == sync_sizes[target][1], "Busy labels preserve the compact row height"
                manager.update(timeSyncStates=saved_states)
                scroll_to(time_scroll, named("syncTime_psdk"))
                for target in ("osdk", "psdk"):
                    scroll_to(time_scroll, named("syncTime_" + target))
                    action = named("syncTime_" + target)
                    position = action.mapToItem(time_scroll, QPointF())
                    assert position.y() >= -1 and position.y() + action.height() <= time_scroll.height() + 1
                    assert action.width() >= 32 * scale and action.height() >= 32 * scale
                    for status_name in ("timeSyncStatus_", "timeSyncSent_"):
                        status = named(status_name + target)
                        assert status.property("paintedWidth") <= status.width() + 1
                        assert status.property("paintedHeight") <= status.height() + 1
                view.grabWindow().save(str(output / f"rouke-time-sync-{width}x{height}-{scale}.png"))
            assert flick.height() > 80 * scale, (
                "Parameter viewport must remain usable", width, height, scale, flick.height())
            assert flick.property("contentHeight") > 0
            if flick.property("contentHeight") > flick.height():
                origin = flick.property("contentY")
                flick.setProperty("contentY", 0)
                point = flick.mapToScene(QPointF(flick.width() / 2, flick.height() / 2))
                QTest.wheelEvent(view, point, QPoint(0, -360))
                QTest.qWait(80)
                assert flick.property("contentY") > 0, "Overflowing forms must scroll"
                flick.setProperty("contentY", origin)
            assert abs(flick.property("contentWidth") - flick.width()) < 1
            for child in ui.descendants(flick):
                if child.isVisible() and child.objectName().startswith(("editor_", "choice_", "apply_")):
                    assert child.width() > 30 and child.height() >= 32 * scale, child.objectName()
                if child.isVisible() and child.objectName().startswith(("hint_", "confirmed_")):
                    assert child.property("paintedWidth") <= child.width() + 1, (
                        "Parameter hint/status must wrap within its row", child.objectName(), width, scale)
                    assert child.property("paintedHeight") <= child.height() + 1, (
                        "Parameter hint/status must retain every line", child.objectName(), width, scale)
        assert_shared_settings_geometry(page_geometry)
        invoke(root, "closeTransientUi")
        QTest.qWait(350)
        assert named("cameraActionsGrid").property("columns") == 2
        # Whole-column overflow is tested through the production native entry
        # in CameraControlPreviewTest, above the compass reservation.
        click_item(named("settingsButton"))
        QTest.qWait(160)
        assert popup.property("visible")
    assert manager.actions == previous_actions, "Layout changes must not send writes or manual commands"

    # The primary shortcuts and detailed settings share confirmed parameters.
    # The public transaction flag must gate UI even between two wire commands.
    invoke(root, "closeTransientUi")
    style.scale_value = 1.0
    style.changed.emit()
    view.resize(1200, 850)
    manager.update(enabled=True, controlAvailable=True, sdkResponding=True,
                   pending=False, pendingParameter="", photoCaptureModePending=False,
                   cameraParameters={}, lastError="")
    QTest.qWait(180)
    record_action = named("recordButton")
    record_bottom = record_action.mapToItem(root, QPointF(0, record_action.height())).y()
    for name in ("tofPhotoModeButton", "manualPhotoModeButton"):
        action = named(name)
        position = action.mapToItem(root, QPointF())
        assert position.y() > record_bottom, "Photo mode section belongs below the existing actions"
        assert position.y() + action.height() <= root.height() + 1
        assert abs(action.width() - record_action.width()) <= 1

    def assert_capture_mode(expected):
        assert named("tofPhotoModeButton").property("checked") == (expected == "tof"), expected
        assert named("manualPhotoModeButton").property("checked") == (expected == "manual"), expected

    def capture_parameters(mode=None, trigger=None):
        values = dict(manager.values["cameraParameters"])
        for key, value in (("photoMode", mode), ("triggerPhoto", trigger)):
            if value is None:
                values.pop(key, None)
            else:
                values[key] = value
        manager.update(cameraParameters=values)

    for mode, trigger, expected in ((None, None, None), (1, None, None),
                                   (None, 1, None), (1, 0, None), (0, 1, None),
                                   (0, 0, "manual"), (1, 1, "tof")):
        capture_parameters(mode, trigger)
        assert_capture_mode(expected)
    before_selected_mode = list(manager.actions)
    click_item(named("tofPhotoModeButton"))
    assert manager.actions == before_selected_mode, "An already confirmed mode needs no repeated write"
    verification = dict(manager.values["cameraParameterVerification"])
    for state in ("applying", "verifying", "unverified", "mismatch"):
        manager.update(cameraParameterVerification=dict(verification, photoMode=state))
        assert_capture_mode(None)
    manager.update(cameraParameterVerification=verification)
    assert_capture_mode("tof")
    manager.update(sdkResponding=False)
    assert_capture_mode(None)
    before_offline_mode = list(manager.actions)
    for name in ("tofPhotoModeButton", "manualPhotoModeButton"):
        click_disabled(named(name))
    assert manager.actions == before_offline_mode
    manager.update(sdkResponding=True)
    assert_capture_mode("tof")

    before_mode = list(manager.actions)
    click_item(named("manualPhotoModeButton"))
    assert manager.actions == before_mode + [("capture-mode", False)]
    assert_capture_mode(None)
    manager.update(pending=False, pendingParameter="")  # Between the two SETs.
    for name in ("tofPhotoModeButton", "manualPhotoModeButton"):
        click_disabled(named(name))
    assert manager.actions == before_mode + [("capture-mode", False)]
    capture_parameters(0, 1)
    assert_capture_mode(None)
    # The backend keeps its general busy flag set throughout the transaction.
    manager.update(pending=True, pendingParameter="triggerPhoto")
    click_item(named("settingsButton"))
    click_item(named("rangeTab"))
    for key in ("photoMode", "triggerPhoto", "distanceThreshold"):
        assert not named("apply_" + key).isEnabled(), key
    capture_parameters(0, 0)
    assert_capture_mode(None)
    manager.update(photoCaptureModePending=False, pending=False, pendingParameter="")
    assert_capture_mode("manual")
    assert named("parameter_photoMode").property("confirmedValue") == 0
    assert named("parameter_triggerPhoto").property("confirmedValue") == 0
    assert named("choice_photoMode").property("displayText") == ("手动拍照" if args.translation else "Manual capture")
    invoke(root, "closeTransientUi")
    click_item(named("tofPhotoModeButton"))
    assert manager.actions[-1] == ("capture-mode", True)
    capture_parameters(1, 0)
    manager.update(pending=False, pendingParameter="", photoCaptureModePending=False,
                   lastError="Trigger SET rejected")
    assert_capture_mode(None)
    click_item(named("tofPhotoModeButton"))
    capture_parameters(1, 1)
    manager.update(pending=False, pendingParameter="", photoCaptureModePending=False, lastError="")
    assert_capture_mode("tof")

    click_item(named("settingsButton"))
    click_item(named("rangeTab"))
    assert named("parameter_photoMode").property("confirmedValue") == 1
    assert named("parameter_triggerPhoto").property("confirmedValue") == 1
    # One 3.1.30 push ends the batch. Only the trigger switches off.
    before_completion = list(manager.actions)
    capture_parameters(1, 0)
    manager.photoCaptureCompleted.emit()
    assert_capture_mode(None)
    assert named("choice_photoMode").property("currentIndex") == 1
    assert named("choice_triggerPhoto").property("currentIndex") == 0
    assert named("confirmed_triggerPhoto").property("text") == (
        "已确认：0 · 关闭" if args.translation else "Confirmed: 0 · Off")
    assert_apply_indicator("triggerPhoto", False)
    assert manager.actions == before_completion
    invoke(root, "closeTransientUi")
    click_item(named("tofPhotoModeButton"))
    assert manager.actions == before_completion + [("capture-mode", True)]
    capture_parameters(1, 1)
    manager.update(pending=False, pendingParameter="", photoCaptureModePending=False)
    assert_capture_mode("tof")
    click_item(named("settingsButton"))
    click_item(named("rangeTab"))
    assert named("choice_triggerPhoto").property("currentIndex") == 1
    # Selecting a detailed-page draft never changes primary selection.
    scroll_to(range_scroll, named("choice_triggerPhoto"))
    click_item(named("choice_triggerPhoto"))
    QTest.keyClick(view, Qt.Key_Home)
    QTest.keyClick(view, Qt.Key_Return)
    QTest.qWait(60)
    assert named("parameter_triggerPhoto").property("draftValue") == 0
    assert_capture_mode("tof")
    capture_parameters(1, 1)
    assert named("parameter_triggerPhoto").property("draftValue") == 0, "External confirmations preserve unsent drafts"
    click_item(named("apply_triggerPhoto"))
    assert manager.actions[-1] == ("set", "triggerPhoto", 0)
    assert_capture_mode(None)
    manager.acknowledge("triggerPhoto", 0)
    assert_capture_mode(None)
    scroll_to(range_scroll, named("choice_photoMode"))
    click_item(named("choice_photoMode"))
    QTest.keyClick(view, Qt.Key_Home)
    QTest.keyClick(view, Qt.Key_Return)
    QTest.qWait(60)
    click_item(named("apply_photoMode"))
    assert manager.actions[-1] == ("set", "photoMode", 0)
    assert_capture_mode(None)
    manager.acknowledge("photoMode", 0)
    assert_capture_mode("manual")
    manager.update(sdkResponding=False)
    assert_capture_mode(None)
    manager.update(enabled=False)
    QTest.qWait(150)
    assert not root.isVisible()
    assert not popup.property("visible")
    view.setSource(QUrl())
    QTest.qWait(30)
    assert_no_qml_warnings(warnings)
    print("PASS: primary photo-mode transactions with confirmed-pair selection, pending/failure/offline gating, two-way detailed-settings synchronization and draft retention; single-click LR1/OV selection, camera actions, cache-only page lifecycle, offline GET-only probe, SET/readback states, separate ISO report/setting domains, retained drafts, explicit parameter dispatch, independent photo mode/trigger with manual capture available, unconfirmed shutter/aperture/focus/distance presets, scrollable aperture scale, metre-to-centimetre threshold conversion, compact range page with mode/trigger/threshold and push-only TOF display with left values/right units and blank unknown state, "
          "range validation, index-only camera hints and name-only options with encoded dispatch, indexed confirmation badges and confirmed-value editor synchronization, confirmed refresh hiding and recovery, apply status dots after successful confirmation/local save with pending/failure/edit resets, independent time-sync actions/status, shared yaw/pitch/roll speed Facts with bounded apply/Enter and offline editing, payload exit action/results with pending-request gating and no restart control, four-page navigation with content-sized fields and readable controls, scrolling, compact top-aligned popup/low-anchor fallback, popup lifecycle, resize/font layouts, bundled control glyphs; no QML warnings")
    view.close()


if __name__ == "__main__":
    main()
