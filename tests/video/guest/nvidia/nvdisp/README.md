# nvdisp

Guest programs that drive the display, pointer and power paths of NVIDIA's drivers through ordinary OS calls,
so that the driver, not the program, programs the chip. The host takes screenshots and the emulator's
`NV4_TRACE` shows the register writes. Each program covers gap rows of the NVIDIA gap list.

| Program | Guest | What it asks for |
| --- | --- | --- |
| `gsys-cur.exe` | Windows | I-beam and a 32x32 pointer with inverting, black and clear rows, over white and black (V1) |
| `gsys-dpm.exe` | Windows | `SC_MONITORPOWER` off and low power; the first `DM_INTERLACED` mode, if the driver lists one (V3) |
| `gsys-ovl.exe` | Windows | DirectDraw YUY2 overlay at 2x with a pointer over it, from source line 1, bob even and odd fields, `IDirectDrawColorControl` brightness 750 and 10000 (V4), and keyed to a destination colour |
| `gsys-mode.exe` | Windows | mode sets at 8, 16 and 32 bits, the palette and a gamma ramp under a pointer, a double-scanned mode with a pointer, 1280x1024, the EDID the system stored |
| `gsys-flip.exe` | Windows | DirectDraw page flips through a chain of three buffers, one with `DDFLIP_NOVSYNC` |
| `gsys-pwr.exe` | Windows | `SetSuspendState` (XP) or `SetSystemPowerState` (98) standby and the resume (F2) |
| `gsys-desk.exe`, `gsys-vbe.com` | Windows | a YV12 overlay, 1600x1200, a full-screen DOS box in which `gsys-vbe.com` (16-bit DOS) asks the video BIOS's VBE for a 1024-pixel line and a display start of (3, 2), and a 1280x720 YUY2 overlay |
| `gsys-lx-job.sh`, `gsys-lx-x.sh`, `gsys-xv.c` | Linux, NVIDIA 71.86 | `xrandr` mode sets and a VT switch (V5), `xset dpms force` (V3), an interlaced mode line, the EDID the X driver logs (in hex, at log level 6), an `xgamma` ramp, Xv YUY2 at four scales (V4), with the BT.709 matrix and from a YV12 image, `echo standby > /sys/power/state` (F2) |
| `gsys-lx-ctl.sh` | Linux | the same standby with NVIDIA's module not loaded: the control for F2 |
| `gsys-lx-nv.sh` | Linux, X.Org `nv` | the same X client on the RIVA 128, which no NVIDIA Linux driver lists, through NVIDIA's open `nv` driver; then a shot of the text console after X |

The Windows programs are C without a C library (`user32`, `gdi32`, `kernel32`, DirectDraw and `advapi32` found
at run time), so one binary runs on Windows 98 and XP. `gsys-vbe.com` is built with `gcc -m16` and calls only the
BIOS and DOS. `gsys-xv.c` is built in the guest against `libX11` and `libXv`. Build with `sh build.sh OUTDIR` (needs `i686-w64-mingw32-gcc`).

## Steps

Each Windows program shows a full-screen window with a marker at the top left: four 16x16 squares, magenta,
then program, step and action, each one of eight colours (black, red, green, blue, yellow, cyan, magenta,
white). It then waits for F9. Actions: 1 take a screenshot, 2 the program turns the monitor off after F9 and
back on after the next F9, 3 the program asks for standby after F9. The program logs `STEP p.s.a` lines to
`gsys-NAME.log` in the folder given with `-o`.

    gsys-cur.exe -o E:\GSYS\OUT\

The Linux job reports on port E9: `PHASE name`, `SHOT what` (the host pauses and saves a screenshot) and
`SLEEP what` (the host waits for the guest to sleep, saves a screenshot and wakes it). Before each `SHOT` the job
runs `gsys-xv settle`, which returns once X has finished drawing and three vertical retraces have begun, so the
last frame scanned shows the new state.

## Running

The runners sit next to the NVIDIA class-test tools in the shared test library: `gsys-cell.py` (Windows: one
boot, programs in order, `gsys-win.py` reads the markers and presses F9), `gsys-lx.py` (Linux) and
`gsys-check.py` (verdict lines from the screenshots and the trace lines the gaps are about). Screenshots hold
the hardware cursor and the overlay: both are composed into the output lines the screenshot reads.
`gsys-desk.exe` starts `GSYS-VBE.COM` from its own folder, so the boot needs both there; `gsys-vbe.com` draws its
own marker (7.3.1) in the VBE mode and writes `GSYS-VBE.LOG` next to the programs' logs.

Sources: Microsoft's Win32 pointer (AND/XOR mask), `SC_MONITORPOWER`, DirectDraw overlay and power
documentation; the X `xrandr`, `xset` and Xv client libraries; the names of NVIDIA driver functions the gaps
are about come from the gap list.
