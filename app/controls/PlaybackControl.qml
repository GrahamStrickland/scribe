// Contains the transport bar: seek row with time labels, then file/record, playback, and
// volume/mute controls.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia

import ScribeUI

Item {
    id: playbackControl

    required property MediaPlayer mediaPlayer
    required property RecordingController recorder

    property alias muted: audioControl.muted
    property alias volume: audioControl.volume

    readonly property bool hasMedia: mediaPlayer.mediaStatus !== MediaPlayer.NoMedia && mediaPlayer.mediaStatus !== MediaPlayer.InvalidMedia
    readonly property bool playbackEnabled: hasMedia && !recorder.recording

    signal openRequested

    implicitHeight: 168

    function skipBy(milliseconds) {
        const position = mediaPlayer.position + milliseconds;
        mediaPlayer.setPosition(Math.max(0, Math.min(position, mediaPlayer.duration)));
    }

    function rewindToStart() {
        mediaPlayer.setPosition(0);
    }

    function fastForwardToEnd() {
        mediaPlayer.setPosition(mediaPlayer.duration);
    }

    function stop() {
        if (recorder.recording) {
            recorder.stopRecording();
        } else {
            mediaPlayer.stop();
        }
    }

    component TransportButton: RoundButton {
        Layout.preferredWidth: 40
        Layout.preferredHeight: 40
        radius: 20
        icon.width: 24
        icon.height: 24
        icon.color: palette.buttonText
    }

    Frame {
        anchors.fill: parent
        padding: 32
        topPadding: 28
        background: Rectangle {
            color: "transparent"
            radius: 0
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 16

            PlaybackSeekControl {
                Layout.fillWidth: true
                mediaPlayer: playbackControl.mediaPlayer
                enabled: playbackControl.playbackEnabled
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                implicitHeight: 40

                RowLayout {
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 12

                    TransportButton {
                        icon.source: "../images/folder-open.svg"
                        enabled: !playbackControl.recorder.recording
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Open")
                        onClicked: playbackControl.openRequested()
                    }

                    TransportButton {
                        icon.source: playbackControl.recorder.recording ? "../images/circle-stop-solid-full.svg" : "../images/dot-circle.svg"
                        ToolTip.visible: hovered
                        ToolTip.text: playbackControl.recorder.recording ? qsTr("Stop Recording") : qsTr("Record")
                        onClicked: playbackControl.recorder.toggleRecording()
                    }
                }

                RowLayout {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 16
                    enabled: playbackControl.playbackEnabled

                    TransportButton {
                        icon.source: "../images/backward-step-solid-full.svg"
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Rewind to start")
                        onClicked: playbackControl.rewindToStart()
                    }

                    TransportButton {
                        icon.source: "../images/backward-solid-full.svg"
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Back 10s")
                        onClicked: playbackControl.skipBy(-10000)
                    }

                    TransportButton {
                        readonly property bool playing: playbackControl.mediaPlayer.playbackState === MediaPlayer.PlayingState
                        icon.source: playing ? "../images/circle-pause-solid-full.svg" : "../images/circle-play-solid-full.svg"
                        ToolTip.visible: hovered
                        ToolTip.text: playing ? qsTr("Pause") : qsTr("Play")
                        onClicked: playing ? playbackControl.mediaPlayer.pause() : playbackControl.mediaPlayer.play()
                    }

                    TransportButton {
                        enabled: !playbackControl.recorder.recording
                        icon.source: "../images/circle-stop-solid-full.svg"
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Stop")
                        onClicked: playbackControl.stop()
                    }

                    TransportButton {
                        icon.source: "../images/forward-solid-full.svg"
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Forward 10s")
                        onClicked: playbackControl.skipBy(10000)
                    }

                    TransportButton {
                        icon.source: "../images/forward-step-solid-full.svg"
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Fast-forward to end")
                        onClicked: playbackControl.fastForwardToEnd()
                    }
                }

                // Shortcuts section
                Shortcut {
                    sequences: [StandardKey.Open, "Ctrl+O"]
                    onActivated: playbackControl.openRequested()
                }

                Shortcut {
                    sequences: ["Media Record", "R"]
                    onActivated: playbackControl.recorder.toggleRecording()
                }

                Shortcut {
                    sequences: ["Home", "Ctrl+Left", "Media Previous"]
                    onActivated: playbackControl.rewindToStart()
                    enabled: playbackControl.playbackEnabled
                }

                Shortcut {
                    sequences: ["Left", "Audio Rewind"]
                    onActivated: playbackControl.skipBy(-10000)
                    enabled: playbackControl.playbackEnabled
                }

                Shortcut {
                    readonly property bool playing: playbackControl.mediaPlayer.playbackState === MediaPlayer.PlayingState
                    sequences: ["Space", "Media Toggle Play Pause", "Media Play", "Media Pause"]
                    onActivated: playing ? playbackControl.mediaPlayer.pause() : playbackControl.mediaPlayer.play()
                    enabled: playbackControl.playbackEnabled
                }

                Shortcut {
                    sequences: ["Return", "Media Stop", "Ctrl+."]
                    onActivated: playbackControl.stop()
                }

                Shortcut {
                    sequences: ["Right", "Audio Forward"]
                    onActivated: playbackControl.skipBy(10000)
                    enabled: playbackControl.playbackEnabled
                }

                Shortcut {
                    sequences: ["End", "Ctrl+Right", "Media Next"]
                    onActivated: playbackControl.fastForwardToEnd()
                    enabled: playbackControl.playbackEnabled
                }

                Shortcut {
                    sequences: ["M", "Media Mute"]
                    onActivated: audioControl.toggleMute()
                    enabled: playbackControl.playbackEnabled
                }

                AudioControl {
                    id: audioControl
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    enabled: !playbackControl.recorder.recording
                }
            }
        }
    }
}
