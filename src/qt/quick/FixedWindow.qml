// A window that takes the size of what it shows and keeps it: the system
// offers no resizing and no maximise, as for About and a message on every
// system. Every other window can be sized and maximised. AboutWindow and
// MessageWindow are ones.
import QtQuick
import QtQuick.Window

Window {
    minimumWidth: width
    maximumWidth: width
    minimumHeight: height
    maximumHeight: height
}
