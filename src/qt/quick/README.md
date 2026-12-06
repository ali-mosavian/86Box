# Beigebox.Ui

The Qt Quick UI: QML for the looks and the behaviour, C++ for the logic. The
QML knows the app only through interfaces such as `Library`, `RomSet` and
`Devices`, so the tests run it on fakes.

`qt_quick.cpp` in `src/qt` opens its windows; `qt_main.cpp` runs it as the
VM manager unless `BEIGEBOX_CLASSIC_UI` is set. A machine's window is the Qt
Quick one on Linux and the BSDs, where `qt_machine_*` take its keys and
mouse; the emulator's `ui_*` and `plat_*` hooks reach it through
`MachineHost`, and the device strip in its foot through `StripSink`.
`BEIGEBOX_UI_GALLERY=1` shows the controls' gallery,
`BEIGEBOX_UI_GALLERY=devices` the device strip on sample machines.

## Layers

- QML here holds the looks and the behaviour. It knows the app only through
  abstract QObject interfaces declared here (`Library`, `RomSet`, ...).
- `src/qt` holds the app: it implements those interfaces over the emulator
  and the VM manager, without widgets. The tests implement fakes.
- Each area has its own folder: the Library at the top, `machine/` for a
  running machine's window, `hardware/` for the Hardware page and its
  dialogs, `preferences/` for Preferences and About, `tools/` for the
  developer windows. Shared controls stay at the top.

## Processes

- The Library runs in the VM manager's process; Preferences and About open
  there.
- Each machine runs in a process of its own. Its window, Hardware page and
  tool windows open in it; `--settings` opens the Hardware page alone.

## Rules

- A Repeater's items go in a positioner (`Column`, `Row`, `Grid`, `Flow`),
  never straight in a Layout. A hidden Layout in Qt 6.4 keeps the items a
  Repeater deletes, and a later layout pass reads them and crashes.
- A Repeater's delegates size themselves from the positioner's id, not from
  `parent`, which is null while a delegate goes.
