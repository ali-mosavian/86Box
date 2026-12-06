// The words that say a newer version is out, such as "Beigebox 1.1 is out",
// or a build for builds by number. AboutCard, UpdateCard and the library's
// foot say it with the same words.
import QtQml
import Beigebox.Ui

QtObject {
    required property AboutInfo about
    property Updates updates: null

    readonly property string title: !updates ? ""
                                    : updates.builds ? qsTr("Build %1 is out").arg(updates.latest)
                                                     : qsTr("%1 %2 is out").arg(about.productName).arg(updates.latest)
}
