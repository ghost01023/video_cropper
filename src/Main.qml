import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

ApplicationWindow {
    id: windowRoot

    visible: true
    width: 1440
    height: 900
    minimumWidth: 900
    minimumHeight: 600
    title: "Video Cropper"
    color: "#171a20"

    property bool frameKeyMode: true
    property bool timelineFocus: false
    property string countBuffer: ""
    property int frameSelectorFrame: 0

    Timer {
        id: countResetTimer
        interval: 1800
        onTriggered: windowRoot.countBuffer = ""
    }

    function openFrameSelector() {
        if (backend.frameCount === 0)
            return;
        frameSelectorFrame = backend.currentFrame;
        frameSelector.open();
        backend.requestFramePreview(frameSelectorFrame);
        frameList.positionViewAtIndex(frameSelectorFrame, ListView.Contain);
        frameList.forceActiveFocus();
    }

    function moveFrameSelector(delta) {
        if (backend.frameCount === 0)
            return;
        frameSelectorFrame = Math.max(0, Math.min(backend.frameCount - 1,
                                                  frameSelectorFrame + delta));
        frameList.positionViewAtIndex(frameSelectorFrame, ListView.Contain);
        backend.requestFramePreview(frameSelectorFrame);
    }

    function seekToSelectedFrame() {
        backend.seekToFrame(frameSelectorFrame);
        frameSelector.close();
        videoRenderer.requestFrameUpdate();
    }

    function pushDigit(digit) {
        if (countBuffer.length < 9)
            countBuffer += String(digit);
        countResetTimer.restart();
    }

    function takeCount() {
        const count = countBuffer.length > 0 ? Math.max(1, Number(countBuffer)) : 1;
        countBuffer = "";
        countResetTimer.stop();
        return count;
    }

    function seekRelativeFrames(direction, count) {
        const nextFrame = Math.max(0, Math.min(backend.frameCount - 1,
                                                backend.currentFrame + direction * count));
        backend.seekToFrame(nextFrame);
    }

    function handleHorizontal(direction, modifiers) {
        if (frameSelector.opened) {
            moveFrameSelector(direction);
            return;
        }
        const shift = (modifiers & Qt.ShiftModifier) !== 0;
        const control = (modifiers & Qt.ControlModifier) !== 0;
        const hasPrefix = countBuffer.length > 0;
        const count = takeCount();

        if (timelineFocus) {
            backend.moveBarSelection(direction * count, shift);
            return;
        }

        if (frameKeyMode && hasPrefix) {
            seekRelativeFrames(direction, count);
            return;
        }

        if (!frameKeyMode) {
            const seconds = control ? 10 : (shift ? 5 : 1);
            seekRelativeFrames(direction, Math.round(seconds * backend.frameRate * count));
            return;
        }

        if (control)
            selectCropEdge(direction < 0 ? "left" : "right");
        else {
            const amount = (shift ? 10 : 1) * count;
            for (let i = 0; i < amount; ++i)
                direction < 0 ? cropper.moveLeft() : cropper.moveRight();
        }
    }

    function handleVertical(direction, modifiers) {
        if (frameSelector.opened) {
            moveFrameSelector(direction);
            return;
        }
        if (timelineFocus)
            return;
        const shift = (modifiers & Qt.ShiftModifier) !== 0;
        const control = (modifiers & Qt.ControlModifier) !== 0;
        const count = takeCount();
        if (control) {
            selectCropEdge(direction < 0 ? "top" : "bottom");
            return;
        }
        const amount = (shift ? 10 : 1) * count;
        for (let i = 0; i < amount; ++i)
            direction < 0 ? cropper.moveTop() : cropper.moveBottom();
    }

    function moveCrop(direction, large) {
        if (direction === "left")
            cropper.moveLeft(!large);
        else if (direction === "right")
            cropper.moveRight(!large);
        else if (direction === "up")
            cropper.moveTop(!large);
        else if (direction === "down")
            cropper.moveBottom(!large);
    }

    function selectCropEdge(edge) {
        if (edge === "left")
            cropper.selectLeft();
        else if (edge === "right")
            cropper.selectRight();
        else if (edge === "top")
            cropper.selectTop();
        else if (edge === "bottom")
            cropper.selectBottom();
    }

    Shortcut {
        sequence: "F11"
        onActivated: windowRoot.visibility = windowRoot.visibility === Window.FullScreen
                     ? Window.Windowed : Window.FullScreen
    }
    Shortcut { sequence: "Space"; onActivated: backend.togglePause() }
    Shortcut { sequence: ","; onActivated: backend.framePrevious() }
    Shortcut { sequence: "."; onActivated: backend.frameNext() }
    Shortcut { sequence: "Shift+,"; onActivated: backend.keyedFramePrevious() }
    Shortcut { sequence: "Shift+."; onActivated: backend.keyedFrameNext() }
    Shortcut { sequence: "0"; onActivated: windowRoot.pushDigit(0) }
    Shortcut { sequence: "1"; onActivated: windowRoot.pushDigit(1) }
    Shortcut { sequence: "2"; onActivated: windowRoot.pushDigit(2) }
    Shortcut { sequence: "3"; onActivated: windowRoot.pushDigit(3) }
    Shortcut { sequence: "4"; onActivated: windowRoot.pushDigit(4) }
    Shortcut { sequence: "5"; onActivated: windowRoot.pushDigit(5) }
    Shortcut { sequence: "6"; onActivated: windowRoot.pushDigit(6) }
    Shortcut { sequence: "7"; onActivated: windowRoot.pushDigit(7) }
    Shortcut { sequence: "8"; onActivated: windowRoot.pushDigit(8) }
    Shortcut { sequence: "9"; onActivated: windowRoot.pushDigit(9) }
    Shortcut { sequence: "g"; onActivated: {
        if (windowRoot.countBuffer.length === 0) {
            backend.setStatus("Enter a frame number before pressing g.");
            return;
        }
        const frame = Number(windowRoot.countBuffer);
        windowRoot.countBuffer = "";
        countResetTimer.stop();
        if (backend.frameCount > 0)
            backend.seekToFrame(frame);
    } }
    Shortcut { sequence: "Ctrl+f"; onActivated: windowRoot.openFrameSelector() }
    Shortcut { sequence: "+"; onActivated: if (!frameSelector.opened) backend.addCropKeyframeAtCurrentFrame() }
    Shortcut { sequence: "-"; onActivated: if (!frameSelector.opened) backend.removeCropKeyframeAtCurrentFrame() }
    Shortcut { sequence: "Return"; onActivated: if (frameSelector.opened) windowRoot.seekToSelectedFrame() }
    Shortcut { sequence: "Enter"; onActivated: if (frameSelector.opened) windowRoot.seekToSelectedFrame() }
    Shortcut { sequence: "h"; onActivated: windowRoot.handleHorizontal(-1, 0) }
    Shortcut { sequence: "l"; onActivated: windowRoot.handleHorizontal(1, 0) }
    Shortcut { sequence: "Shift+h"; onActivated: windowRoot.handleHorizontal(-1, Qt.ShiftModifier) }
    Shortcut { sequence: "Shift+l"; onActivated: windowRoot.handleHorizontal(1, Qt.ShiftModifier) }
    Shortcut { sequence: "Ctrl+h"; onActivated: windowRoot.handleHorizontal(-1, Qt.ControlModifier) }
    Shortcut { sequence: "Ctrl+l"; onActivated: windowRoot.handleHorizontal(1, Qt.ControlModifier) }
    Shortcut { sequence: "j"; onActivated: windowRoot.handleVertical(1, 0) }
    Shortcut { sequence: "k"; onActivated: windowRoot.handleVertical(-1, 0) }
    Shortcut { sequence: "Shift+j"; onActivated: windowRoot.handleVertical(1, Qt.ShiftModifier) }
    Shortcut { sequence: "Shift+k"; onActivated: windowRoot.handleVertical(-1, Qt.ShiftModifier) }
    Shortcut { sequence: "Ctrl+j"; onActivated: windowRoot.handleVertical(1, Qt.ControlModifier) }
    Shortcut { sequence: "Ctrl+k"; onActivated: windowRoot.handleVertical(-1, Qt.ControlModifier) }
    Shortcut { sequence: "s"; onActivated: {
        if (!timelineFocus) {
            frameKeyMode = !frameKeyMode;
            backend.setStatus(frameKeyMode ? "Frame key consume mode." : "Player key consume mode.");
        }
    } }
    Shortcut { sequence: "Ctrl+b"; onActivated: {
        timelineFocus = !timelineFocus;
        countBuffer = "";
        backend.setStatus(timelineFocus ? "Timeline focus. H/L select bars; Shift+H/L extends selection."
                                        : (frameKeyMode ? "Frame key consume mode." : "Player key consume mode."));
    } }
    Shortcut { sequence: "i"; onActivated: if (!timelineFocus) backend.beginBar() }
    Shortcut { sequence: "e"; onActivated: if (!timelineFocus) backend.endBar() }
    Shortcut { sequence: "o"; onActivated: backend.loopCurrentBar() }
    Shortcut { sequence: "Shift+o"; onActivated: backend.loopMarkedSequence() }
    Shortcut { sequence: "m"; onActivated: if (timelineFocus) backend.toggleSelectedMarks() }
    Shortcut { sequence: "Ctrl+i"; onActivated: if (timelineFocus) backend.invertSelectedMarks() }
    Shortcut { sequence: "Ctrl+s"; onActivated: {
        if (timelineFocus)
            backend.joinSelectedBars();
        else if (frameKeyMode)
            backend.splitBarAtCurrentFrame();
    } }
    Shortcut { sequence: "QuoteLeft"; onActivated: shortcutLegend.open() }

    FileDialog {
        id: openDialog
        title: "Open Video"
        nameFilters: ["Videos (*.mp4 *.mkv *.avi *.mov *.webm)", "All files (*)"]
        onAccepted: backend.openVideo(selectedFile)
    }

    FolderDialog {
        id: exportFolderDialog
        title: "Choose an export folder"
        onAccepted: backend.exportVideos(selectedFolder)
    }

    Backend {
        id: backend
    }

    Popup {
        id: shortcutLegend
        anchors.centerIn: Overlay.overlay
        width: 520
        height: 430
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            radius: 10
            color: "#20242c"
            border.color: "#53b9e8"
        }
        contentItem: ColumnLayout {
            anchors.fill: parent
            anchors.margins: 24
            spacing: 12
            Label {
                text: "SHORTCUTS"
                color: "#e5ebf4"
                font.bold: true
                font.pixelSize: 18
            }
            Label {
                Layout.fillWidth: true
                text: "General\n0-9 then g  seek to frame number\n0-9 then h/l  move by that many frames in frame mode\ns  switch frame/player key consume\nCtrl+B  focus timeline\nCtrl+F  browse frames\n`  shortcut legend\nSpace  play / pause\n\nFrame key consume\nH/J/K/L  move crop 1 px\nShift+H/J/K/L  move crop 10 px\nCtrl+H/J/K/L  select crop edge\n+ / -  mark / unmark crop keyframe\nCtrl+S  split bar at playhead\nI  start bar; E  finish bar\n, / .  previous / next frame\nShift+, / .  previous / next crop key\n\nPlayer key consume\nH/L  seek 1 second\nShift+H/L  seek 5 seconds\nCtrl+H/L  seek 10 seconds\n\nTimeline focus\nH/L  select previous / next bar\nShift+H/L  extend contiguous selection\nM  mark / unmark selected bars\nCtrl+I  invert selected marks (all if none selected)\nCtrl+S  join two adjacent bars\n\nO  loop current bar; Shift+O  loop marked sequence."
                color: "#b1bdcd"
                wrapMode: Text.Wrap
                font.pixelSize: 13
            }
            Item { Layout.fillHeight: true }
            Button {
                Layout.alignment: Qt.AlignRight
                text: "Close"
                onClicked: shortcutLegend.close()
            }
        }
    }

    Popup {
        id: frameSelector
        anchors.centerIn: Overlay.overlay
        width: Math.min(windowRoot.width * 0.9, 1180)
        height: Math.min(windowRoot.height * 0.86, 760)
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        background: Rectangle {
            radius: 10
            color: "#171c25"
            border.color: "#8e79d8"
            border.width: 2
        }
        contentItem: ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: "FRAME SELECTOR"
                    color: "#f0e9ff"
                    font.bold: true
                    font.pixelSize: 17
                }
                Label {
                    Layout.fillWidth: true
                    text: "j/k or h/l browse   ·   Enter seeks   ·   Esc closes"
                    color: "#b1a3e6"
                    font.pixelSize: 12
                }
                Label {
                    text: backend.frameRate > 0
                          ? "%1 ms".arg(Math.round(frameSelectorFrame / backend.frameRate * 1000))
                          : ""
                    color: "#ffcf70"
                    font.bold: true
                    font.pixelSize: 14
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 14

                Rectangle {
                    Layout.preferredWidth: 250
                    Layout.fillHeight: true
                    radius: 6
                    color: "#10141b"
                    border.color: "#343b49"

                    ListView {
                        id: frameList
                        anchors.fill: parent
                        anchors.margins: 6
                        clip: true
                        model: backend.frameCount
                        currentIndex: frameSelectorFrame
                        delegate: Rectangle {
                            required property int index
                            width: frameList.width
                            height: 34
                            radius: 4
                            color: index === frameSelectorFrame ? "#634e9c" : "transparent"
                            border.color: index === frameSelectorFrame ? "#c4adff" : "transparent"
                            Label {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                verticalAlignment: Text.AlignVCenter
                                text: backend.frameRate > 0
                                      ? "%1 ms".arg(Math.round(index / backend.frameRate * 1000))
                                      : "Frame %1".arg(index)
                                color: index === frameSelectorFrame ? "white" : "#b1bdcd"
                                font.bold: index === frameSelectorFrame
                                font.pixelSize: 12
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    frameSelectorFrame = index;
                                    frameList.forceActiveFocus();
                                    backend.requestFramePreview(index);
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    radius: 6
                    color: "#0d1117"
                    border.color: "#343b49"

                    Image {
                        id: framePreviewImage
                        anchors.fill: parent
                        anchors.margins: 10
                        source: backend.previewImageUrl
                        fillMode: Image.PreserveAspectFit
                        cache: false
                        asynchronous: true
                    }
                    Label {
                        anchors.centerIn: parent
                        visible: framePreviewImage.status !== Image.Ready
                        text: framePreviewImage.status === Image.Error
                              ? "Frame preview unavailable"
                              : "Extracting frame preview…"
                        color: "#8f99a9"
                    }
                    Label {
                        anchors.left: parent.left
                        anchors.bottom: parent.bottom
                        anchors.margins: 12
                        text: backend.previewImageUrl.toString().length > 0
                              ? "Frame %1  ·  %2 ms".arg(backend.previewFrame)
                                    .arg(Math.round(backend.previewFrame / backend.frameRate * 1000))
                              : ""
                        color: "#f5d485"
                        font.bold: true
                    }
                }
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 16

        ColumnLayout {
            id: workspace
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12

            Item {
                id: videoSurface
                Layout.fillWidth: true
                Layout.fillHeight: true

                Item {
                    id: videoContent
                    anchors.centerIn: parent
                    width: backend.sourceWidth > 0 && backend.sourceHeight > 0
                           ? Math.min(videoSurface.width,
                                      videoSurface.height * backend.sourceWidth / backend.sourceHeight)
                           : videoSurface.width
                    height: backend.sourceWidth > 0 && backend.sourceHeight > 0
                            ? Math.min(videoSurface.height,
                                       videoSurface.width * backend.sourceHeight / backend.sourceWidth)
                            : videoSurface.height

                    MpvVideoItem {
                        id: videoRenderer
                        anchors.fill: parent
                        Component.onCompleted: setPlayer(backend)
                    }

                    CropCanvas {
                        id: cropper
                        anchors.fill: parent
                        hasKeyframe: backend.currentHasKeyframe
                        outlineColor: frameKeyMode ? "#53c7ef" : "#f4f6fb"
                        property bool applyingBackendCrop: false
                        function applyBackendCrop() {
                            applyingBackendCrop = true;
                            setCropRect(Qt.rect(backend.currentCrop.x * width,
                                                backend.currentCrop.y * height,
                                                backend.currentCrop.width * width,
                                                backend.currentCrop.height * height));
                            applyingBackendCrop = false;
                        }
                        onWidthChanged: applyBackendCrop()
                        onHeightChanged: applyBackendCrop()
                        onCropRectChanged: rect => {
                            if (!applyingBackendCrop)
                                backend.setCropForCurrentFrame(
                                    Qt.rect(rect.x / Math.max(1, width),
                                            rect.y / Math.max(1, height),
                                            rect.width / Math.max(1, width),
                                            rect.height / Math.max(1, height)));
                        }
                    }

                    Connections {
                        target: backend
                        function onCurrentCropChanged() { cropper.applyBackendCrop(); }
                        function onCurrentFrameChanged() { videoRenderer.requestFrameUpdate(); }
                    }
                    Component.onCompleted: cropper.applyBackendCrop()
                }
            }

            Rectangle {
                id: timelinePanel
                Layout.fillWidth: true
                Layout.preferredHeight: 146
                radius: 8
                color: "#20242c"
                border.color: "#303641"

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: "TIMELINE"
                            color: "#dce2ec"
                            font.bold: true
                            font.pixelSize: 12
                        }
                        Label {
                            Layout.fillWidth: true
                            text: "%1 key consume    %2    I / E mark a bar"
                                  .arg(frameKeyMode ? "Frame" : "Player")
                                  .arg(timelineFocus ? "Timeline focus" : "Ctrl+B timeline")
                            color: "#8f99a9"
                            font.pixelSize: 11
                        }
                        Label {
                            text: backend.frameCount > 0
                                  ? "Frame %1 / %2".arg(backend.currentFrame)
                                         .arg(backend.frameCount - 1)
                                  : "No video loaded"
                            color: "#dce2ec"
                            font.pixelSize: 12
                        }
                    }

                    Item {
                        id: timelineTrack
                        Layout.fillWidth: true
                        Layout.preferredHeight: 38
                        Rectangle {
                            anchors.fill: parent
                            radius: 4
                            color: "#12151a"
                            border.color: "#343b47"
                        }

                        Repeater {
                            model: backend.timelineBars
                            delegate: Rectangle {
                                id: barDelegate
                                required property var modelData
                                required property int index
                                x: backend.frameCount > 1
                                   ? modelData.start / (backend.frameCount - 1) * timelineTrack.width : 0
                                width: backend.frameCount > 1
                                       ? Math.max(4, (modelData.end - modelData.start + 1)
                                                  / backend.frameCount * timelineTrack.width) : 0
                                y: 4
                                height: timelineTrack.height - 8
                                radius: 4
                                color: modelData.marked ? "#a66b26" : "#286b91"
                                border.color: modelData.selected ? "#fff0a6"
                                                                : (modelData.marked ? "#ffcb5c" : "#53b9e8")
                                border.width: modelData.selected ? 2 : 1

                                Repeater {
                                    model: modelData.keyframes
                                    delegate: Rectangle {
                                        required property var modelData
                                        width: 2
                                        height: parent.height - 8
                                        y: 4
                                        x: parent.width > 0
                                           ? (modelData - barDelegate.modelData.start)
                                             / Math.max(1, barDelegate.modelData.end
                                                        - barDelegate.modelData.start)
                                             * parent.width : 0
                                        color: "#ffd34e"
                                    }
                                }

                                Text {
                                    anchors.centerIn: parent
                                    visible: barDelegate.modelData.marked
                                    text: "M"
                                    color: "#fff2ce"
                                    font.bold: true
                                    font.pixelSize: 10
                                }
                            }
                        }

                        Rectangle {
                            visible: backend.frameCount > 0
                            x: backend.frameCount > 1
                               ? backend.currentFrame / (backend.frameCount - 1) * timelineTrack.width : 0
                            y: 0
                            width: 2
                            height: timelineTrack.height
                            color: "#ffcb5c"
                            z: 2
                        }

                        MouseArea {
                            anchors.fill: parent
                            enabled: backend.frameCount > 0
                            onClicked: mouse => {
                                const frame = Math.round(mouse.x / width
                                                         * (backend.frameCount - 1));
                                const bars = backend.timelineBars;
                                for (let i = 0; i < bars.length; ++i) {
                                    if (frame >= bars[i].start && frame <= bars[i].end) {
                                        const base = backend.selectedBar >= 0
                                                     ? backend.selectedBar : 0;
                                        backend.moveBarSelection(i - base,
                                                                 (mouse.modifiers & Qt.ShiftModifier) !== 0);
                                        break;
                                    }
                                }
                                backend.seekToFrame(frame);
                            }
                            onPositionChanged: mouse => {
                                if (pressed)
                                    backend.seekToFrame(Math.round(mouse.x / width
                                                                  * (backend.frameCount - 1)));
                            }
                        }
                    }

                    Slider {
                        id: frameSlider
                        Layout.fillWidth: true
                        from: 0
                        to: Math.max(1, backend.frameCount - 1)
                        value: backend.currentFrame
                        enabled: backend.frameCount > 0
                        onMoved: backend.seekToFrame(Math.round(value))
                    }
                }
            }
        }

        Rectangle {
            id: controlsPanel
            Layout.preferredWidth: 230
            Layout.fillHeight: true
            radius: 8
            color: "#20242c"
            border.color: "#303641"

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 16
                spacing: 12

                Label {
                    text: "VIDEO CROPPER"
                    color: "#e5ebf4"
                    font.bold: true
                    font.pixelSize: 15
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 54
                    radius: 8
                    color: timelineFocus ? "#503493"
                                         : (frameKeyMode ? "#12647a" : "#965622")
                    border.color: timelineFocus ? "#b99bff"
                                                 : (frameKeyMode ? "#68d8f2" : "#ffbd68")
                    border.width: 2
                    Column {
                        anchors.centerIn: parent
                        spacing: 3
                        Label {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: timelineFocus ? "TIMELINE FOCUS"
                                                : (frameKeyMode ? "FRAME KEY CONSUME"
                                                                : "PLAYER KEY CONSUME")
                            color: "white"
                            font.bold: true
                            font.pixelSize: 14
                        }
                        Label {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: "Loop: " + backend.loopMode
                            color: "#f0e9ff"
                            font.pixelSize: 11
                        }
                    }
                }

                Button {
                    Layout.fillWidth: true
                    text: "Open video"
                    onClicked: openDialog.open()
                }
                Button {
                    Layout.fillWidth: true
                    text: "Play / Pause   Space"
                    onClicked: backend.togglePause()
                }
                Button {
                    Layout.fillWidth: true
                    text: "Mark bar start   I"
                    enabled: backend.frameCount > 0
                    onClicked: backend.beginBar()
                }
                Button {
                    Layout.fillWidth: true
                    text: "Finish bar   E"
                    enabled: backend.hasPendingBar
                    onClicked: backend.endBar()
                }
                Button {
                    Layout.fillWidth: true
                    text: "Export both display formats"
                    enabled: backend.frameCount > 0 && !backend.exporting
                    onClicked: exportFolderDialog.open()
                }
                Label {
                    Layout.fillWidth: true
                    text: "10-second checkpoints are saved in the output folder. Repeat export there to resume."
                    color: "#78d8a4"
                    wrapMode: Text.Wrap
                    font.pixelSize: 11
                }
                Button {
                    Layout.fillWidth: true
                    text: timelineFocus ? "Leave timeline   Ctrl+B" : "Focus timeline   Ctrl+B"
                    onClicked: timelineFocus = !timelineFocus
                }
                Button {
                    Layout.fillWidth: true
                    text: "Play / Pause   Space"
                    enabled: backend.frameCount > 0
                    onClicked: backend.togglePause()
                }
                Button {
                    Layout.fillWidth: true
                    text: "Shortcut legend   `"
                    onClicked: shortcutLegend.open()
                }

                Rectangle {
                    Layout.fillWidth: true
                    height: 1
                    color: "#343b47"
                }

                Label {
                    Layout.fillWidth: true
                    text: (countBuffer.length > 0 ? "Count: " + countBuffer + "\n" : "")
                          + (backend.status.length > 0 ? backend.status
                             : "Mark bars to create animated crop ranges. Crop changes inside a bar interpolate; bars remain hard cuts.")
                    color: "#aeb8c7"
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                }

                ProgressBar {
                    Layout.fillWidth: true
                    visible: backend.exporting
                    from: 0
                    to: 100
                    value: backend.exportProgress
                }
                Label {
                    Layout.fillWidth: true
                    visible: backend.exporting
                    text: "Export progress: %1%".arg(backend.exportProgress)
                    color: "#78d8a4"
                    font.bold: true
                    font.pixelSize: 13
                }

                Item { Layout.fillHeight: true }

                Label {
                    Layout.fillWidth: true
                    text: "Current mode: %1\n0-9 then g: seek frame\nCtrl+B: timeline focus\nH/L in timeline: select bars"
                          .arg(frameKeyMode ? "frame key consume" : "player key consume")
                    color: "#8f99a9"
                    wrapMode: Text.Wrap
                    font.pixelSize: 11
                }
            }
        }
    }
}
