# Icons

Line icons of the Qt Quick UI, drawn by the `Icon` item.

- One file per icon, named as QML asks for it (`iconName: "eject"`).
- Shapes only, on a 24 by 24 grid, with no fill: the `Icon` replaces the
  root `<svg>` element and strokes every shape in its color, 1.6 units
  wide (2 units for 12 px icons), with round caps and joins.
- The root element's attributes are there so the file shows the icon when
  opened on its own.
