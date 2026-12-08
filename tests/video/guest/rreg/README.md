# rreg

Register-level guest cases for ATI's Radeon R100 family. The boards are the Radeon 7000 PCI (RV100) and the
Radeon 7200 AGP (R100). `rreg` is a static Linux i386 program with no C library. It maps BAR0 (video memory) and
BAR2 (registers) through the board's sysfs `resource0` and `resource2`, and drives the chip with no driver bound. It
uses MMIO, and PM4 packets on a ring and indirect buffers in video memory. It reads registers and video memory back
against CPU references. Build with `sh build.sh OUTDIR`, which needs `gcc -m32`.

    rreg DEVICE [-fw R100_cp.bin] [-o LOG] [-only PREFIX] [-dump DIR]

- `DEVICE` is `/sys/bus/pci/devices/<slot>`.
- `-fw` loads the CP microcode as Linux does.
- `-only` runs the cases whose id starts with PREFIX.
- `-dump` is where the BMPs of failed image checks go.

## Files

| File | Holds |
| --- | --- |
| `rreg.h`, `rreg_regs.h` | The API the cases use; the register names more than one block uses |
| `rreg_2d.h` | The 2D register names, GMC fields, brush types, packet opcodes and helpers the 2d and 2dpkt blocks share |
| `rreg_linux.c` | System calls, mapping, the log (file, stdout, port E9h), `SHOT` requests, the entry point; configuration space through the sysfs `config` file, BARs from `resource`, physical memory through `/dev/mem` |
| `rreg_core.c` | Formatting, cases and results, video memory, locked system memory and its bus addresses, idle and reset, the CP ring and IBs, image checks |
| `rreg_core_cases.c` | `rreg-core-*`: the board as POST left it, BAR0, system memory, the ring and an IB |
| `rreg_blocks.c` | The blocks in the order they run |
| `rreg_<block>.c` | One block's cases (`rr_cases_<block>`) |
| `rreg_bus.c` | `rreg-bus-*`, `rreg-pm-*`: configuration space, apertures, clocks, MC, GART, surfaces, DMA, interrupts, power management |
| `rreg_tcl.c` | `rreg-t-*`: the R100 TCL: its ports and memories, transform, lighting, fog, texgen, clipping and culling, the RV100's lack of one |
| `rreg_mpeg.c` | `rreg-m-*`: the MPEG-2 engine as ATI's DirectX VA driver drives it: packet 31h, its records and launches, the IDCT, the row orders and scans, motion compensation, the slots, pitches and base, the trailer, the authentication port and scrambled runs |
| `rreg_disp.c` | `rreg-disp-*`, `rreg-pm-dpms`: CRTC1, the DAC and palette, the PPLL, DDC, the cursor, display triggers and DPMS; it saves the VGA console and puts it back |
| `rreg_mode.h` | The display set-up the display and overlay blocks share: CRTC1, DAC and PLL names, raster waits, the DAC CRC of a frame, the mode set and the saved console state |
| `rreg_ovl.c` | `rreg-ov0-*`, `rreg-ov1-regs`: the OV0 overlay (latch, flips, window, buffers, formats, scaling, taps, colour transform, gamma, keys and merge), the DVD subpicture, OV0_CRTC_SEL and OV1; shots decided by the ATI test library's `rregshots/ovl.py` |
| `job.sh` | The body of a job CD for the ATI Linux images |

## Running

Make the job CD with the ATI Linux tooling's `mkjob.sh NAME job.sh OUTDIR/rreg`. Then run it on a copy of the
Debian squeeze base with a results disk (`vmrun.py --results-mb 32`).

- On a base where radeon still binds the board, the first boot blacklists radeon and radeonfb, then reboots.
- Then `rreg` runs on the board as its video BIOS POSTed it. A base made with radeon already blacklisted skips the
  first boot.
- Put `RREG_ONLY=prefix` in the job body to run some of the cases.
- The cp block's microcode cases also read ATI 4.13.7189's CP microcode from `/tmp/rreg-ucode-7189.bin` (2048
  bytes, the CP_ME_RAM writes of that driver's Windows 98 boot trace). A job body that has the image on its CD
  copies it there; without it those cases SKIP.

Run the emulator with `BOX_VIDEO_TRACE=1` for trace proof. Each case opens with a write of `5252nnnnh` to
BIOS_7_SCRATCH (MMIO 2Ch), where n is the case number, so the trace splits by case.

## Output

The log has `BOARD`, then `BLOCK name` before each block. Each case writes:

- `CASE id n source`;
- its detail lines, indented;
- `RESULT id PASS|FAIL|INFO|SKIP|STUCK what expected got`. An image check's expected and got are counts of
  differing pixels.

The log ends with `SUMMARY`. Every line also goes to port E9h with the prefix `rreg `.

- `INFO`: the source leaves the outcome open, so the value is only logged.
- `STUCK`: an engine or the CP did not go idle within 2 s of guest time.
