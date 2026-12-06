// The QML modules the Qt Quick UI loads at run time, where a scan of its
// imports misses them: the file and folder dialogs are made in code, and
// their Qt Quick implementation needs Qt.labs.folderlistmodel without
// saying so (Qt 6.4 crashes opening one without it). The deployment tools
// (windeployqt and macdeployqt with -qmldir, linuxdeploy's Qt plugin with
// QML_SOURCES_PATHS, qt_import_qml_plugins for a static Qt) scan the
// UI's folder for imports, so they ship these too. Nothing loads this file.
import QtQml
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Templates
import QtQuick.Window
import Qt.labs.folderlistmodel

QtObject {}
