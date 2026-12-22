import QtQuick
import QtQuick.Controls
import QtMultimedia

ApplicationWindow {
    id: root
    visible: true
    property bool quiet: false

    MediaPlayer {
        id: player
        source: "song.mp3"
        loops: MediaPlayer.Infinite
        audioOutput: AudioOutput {
            volume: 0.5
            muted: root.quiet
        }
        onPlaybackStateChanged: label.text = player.playbackState === MediaPlayer.PlayingState ? "playing" : "stopped"
    }

    SoundEffect { id: click; source: "click.wav" }

    Column {
        Label { id: label; text: "stopped" }
        Button { text: "Play"; onClicked: { click.play(); player.play() } }
    }
}
