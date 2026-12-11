# Lag meter

A developer switch that times the way from the emulator to the screen, for every frame and for each key or mouse
button press.

## Running it

Start a machine from a terminal with the switch set; a `[lag]` line goes to standard error every two seconds.

```
BEIGEBOX_LAG_METER=1 86Box --vmpath <machine folder>
```

`BEIGEBOX_LAG_METER=press` also presses Space once a second, for runs nobody types into.

For press times, run `LAGTEST.COM` in the guest. It fills the screen black or white and turns it over at each key or
mouse button press; Esc quits. It runs under DOS and in a Windows 9x DOS box (the mouse needs a mouse driver, which
Windows gives a DOS box). Build it from `tools/lagtest/lagtest.asm` with `nasm -f bin -o LAGTEST.COM lagtest.asm`.

## Reading a line

| Field | From | To |
| --- | --- | --- |
| speed | | the emulation speed |
| frames made, drawn, swaps | | frames the emulator published, the ones the window drew, and its swaps, also of a frame drawn already |
| to draw | the emulator publishing a frame | the window taking it |
| to swap | the same | the window's swap |
| to screen | the same | the frame on the screen; macOS only |
| input wait | an event sent to the window's thread | that thread taking it, as it takes input |
| presses, answered | | presses the guest got, and the ones its screen answered within a second |
| press to frame | a key or button press reaching the emulator | the first frame that answers it |
| press to swap, press to screen | the same | that frame's swap, and its time on the screen |

Times are in milliseconds: average, median (p50), 95th percentile and maximum.

## How it measures

- The emulator calls `input_press_hook` when a key goes down or a mouse button is newly pressed, whichever UI path
  sent it.
- Frames are numbered as the emulator publishes them. The window reports the number it draws and each swap. On macOS,
  each Metal drawable of the watched window reports when it was presented, through the hook on the layer's
  `nextDrawable` that a window drawing at once also paces its frames by.
- Another thread sends the window's thread an event every 5 ms; how long each waits there is how long input waits
  before the emulator gets it.
- A press is answered by the first frame that differs from the frame shown at the press at its middle and four points
  around it, so a screen caught halfway through a redraw does not count.
- It watches the first monitor. All times are on one clock: on macOS, the one Core Animation uses.

## Limits

- Screen times are measured on macOS only; elsewhere the swap is the last step timed.
- Press times start at the emulator; input wait times the window's thread, but the keyboard and the system before it
  are left out, and so is the display's own delay after the screen time. To check the whole way once, film a key press and the screen together at 240 fps and count the
  video frames.
- Mouse movement is not timed, only button presses.
