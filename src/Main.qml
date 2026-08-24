// Main.qml
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

// import VideoCropper 1.0

ApplicationWindow {
    id: window_root

    visible: true
    width: screen.width
    height: screen.height

    function toggleFullScreen() {
        if (visibility === Window.FullScreen) {
            visibility = Window.Windowed;
        } else {
            visibility = Window.FullScreen;
        }
    }

    // Global keyboard shortcut that works anywhere in the window
    Shortcut {
        sequence: "F11"
        onActivated: window_root.toggleFullScreen()
    }

    Shortcut {
        sequence: "StandardKey.FullScreen"
        onActivated: window_root.toggleFullScreen()
    }

    FileDialog {
        id: openDialog
        title: "Open Video"

        nameFilters: ["Videos (*.mp4 *.mkv *.avi *.mov *.webm)", "All files (*)"]
	onAccepted: {
    backend.openVideo(selectedFile);
    video_renderer.focus = true;
}

	    //    onAccepted: {
	    //        // backend.openVideo(selectedFile, video_section);
	    // backend.openVideo(selectedFile);
	    //        video_renderer.setPlayer(backend)
	    //        video_renderer.focus = true;
	    //    }
    }
    Row {
        id: main_row
        spacing: 5
        anchors.fill: parent
        Item {
            width: parent.width * 0.85
            height: parent.height
            id: video_section
            Backend {
                id: backend
                title: "Backend"
                // anchors.fill: parent
            }
            MpvVideoItem {
                id: video_renderer
                anchors.fill: parent
                focus: true
                Keys.onSpacePressed: {
                    backend.togglePause();
                }
                Keys.onPressed: event => {
                    // 44 -> ,
                    // 46 -> .
                    // 60 -> < = five frames
                    // 62 -> > = five frames
		    // ctrl + < = 50 frames
		    // ctrl + > = 50 frames
                    if (event.modifiers & Qt.ControlModifier) {
                        switch (event.key) {
                        case 72:
                            {
                                cropper.selectLeft();
                                break;
                            }
                        case 74:
                            {
                                cropper.selectBottom();
                                break;
                            }
                        case 75:
                            {
                                cropper.selectTop();
                                break;
                            }
                        case 76:
                            {
                                cropper.selectRight();
                                break;
                            }
                        }
                    } else if (event.modifiers & Qt.ShiftModifier) {
                        if (event.key == 72) {
                            cropper.moveLeft(false);
                        } else if (event.key == 74) {
                            cropper.moveBottom(false);
                        } else if (event.key == 75) {
                            cropper.moveTop(false);
                        } else if (event.key == 76) {
                            cropper.moveRight(false);
                        }
                    } else {
                        if (event.key == 72) {
                            cropper.moveLeft();
                        } else if (event.key == 74) {
                            cropper.moveBottom();
                        } else if (event.key == 75) {
                            cropper.moveTop();
                        } else if (event.key == 76) {
                            cropper.moveRight();
                        }
                        if (event.key == 46) {
                            console.log("Frame next");
                            backend.frameNext();
                        } else if (event.key == 44) {
                            console.log("Frame previous");
                            backend.framePrevious();
                        } else if (event.key == 60) {
                            console.log("Keyed Frame previous");
                        } else if (event.key == 62) {
                            console.log("Keyed Frame next");
                        }
                        console.log("pressed key", event.key);
                    }
                }

                Component.onCompleted: {
                    // Register the player object context immediately upon creation
                    video_renderer.setPlayer(backend);
                }
            }
             CropCanvas {
                id: cropper
                anchors.fill: parent
                hasKeyframe: false
                onCropRectChanged: rect => {
                    console.log("Crop rect updated:", rect.x, rect.y, rect.width, rect.height);
                }
            }
        }

        Rectangle {
            id: func_pane
            width: parent.width - video_section.width
            height: parent.height

            Column {
                width: parent.width
                height: parent.height
                Button {
                    id: open_video
                    objectName: "new_btn"
                    contentItem: Text {
                        id: open_video_text
                        text: "Open Video"
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.verticalCenter: parent.verticalCenter
                        color: open_video_tap_handler.pressed ? "grey" : "white"
                    }
                    TapHandler {
                        id: open_video_tap_handler
                        objectName: "open_video_tap_handler"
                        onTapped: () => {
                            // backend.openVideo();
                            openDialog.open();
                            console.log("Hello from the tap handler!");
                        }
                    }
                }
            }
        }
    }
}
