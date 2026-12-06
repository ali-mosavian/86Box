# Setups

The ready-made machines a new machine can start from, listed in
`qt_vmmanager_setups.cpp` and built into the app under `:/setups`. Each has
two files, named by its id:

- `<id>.cfg`: the configuration the new machine starts with. A hard disk it
  names in the machine's folder is made blank with the machine.
- `<id>.svg`: the picture of its screen in the first run and the new
  machine dialog.
