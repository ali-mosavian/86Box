# Beigebox.Ui

The Qt Quick UI: QML for the looks and the behaviour, C++ for the logic. The
QML knows the app only through the `Library` and `RomSet` interfaces, so the
tests run it on fakes.

## Rules

- A Repeater's items go in a positioner (`Column`, `Row`, `Grid`, `Flow`),
  never straight in a Layout. A hidden Layout in Qt 6.4 keeps the items a
  Repeater deletes, and a later layout pass reads them and crashes.
- A Repeater's delegates size themselves from the positioner's id, not from
  `parent`, which is null while a delegate goes.
