// Text in the UI's type: IBM Plex Sans, or Plex Mono for specs, paths and
// keys. Every text of the UI is one.
import QtQuick
import Beigebox.Ui

Text {
    property bool mono: false

    font.family: mono ? Theme.mono : Theme.sans
    font.pixelSize: Theme.textSize
    color: Theme.fg
    textFormat: Text.PlainText
    elide: Text.ElideRight
    verticalAlignment: Text.AlignVCenter
}
