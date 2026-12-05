// A small uppercase heading over a group, such as "Hardware" or "Drives".
import QtQuick
import Beigebox.Ui

Label {
    font.pixelSize: Theme.tinySize
    font.weight: Theme.weightSemiBold
    font.capitalization: Font.AllUppercase
    font.letterSpacing: Theme.tinySize * 0.06
    color: Theme.fg3
}
