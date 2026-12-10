# NV15 display

[Overview](nvidia-nv15.md) · [Bus and memory](nvidia-nv15-bus.md) ·
[PFIFO](nvidia-nv15-pfifo.md) · [PGRAPH](nvidia-nv15-pgraph.md) ·
[2D](nvidia-nv15-2d.md) · [Celsius](nvidia-nv15-celsius.md) · Display ·
[Validation](nvidia-nv15-validation.md) · [Bring-up](nvidia-nv15-bringup.md)

This chapter covers everything between a framebuffer in VRAM and the VGA
connector of the ASUS AGP-V7700/32M TVR: the VGA register set, the NVIDIA
extended CRTC registers, the PCRTC scanout block, the PRAMDAC clock and DAC
block, the hardware cursor, DDC and the PVIDEO video overlay. It is enough
to write a mode-setting driver or the display half of an emulator. The
[bus chapter](nvidia-nv15-bus.md) gives BAR0, the PMC interrupt and enable
registers, PFB tile regions, the strap register, the RMA window and the
VBIOS. The [PGRAPH chapter](nvidia-nv15-pgraph.md) gives the hardware flip
queue. The board's TV encoder and video-in chips are outside the NV15 and
out of scope; this page only names the NV15 registers that face them.

NV15 has one display head: one CRTC, one RAMDAC and one DAC. Registers that
the sources list for a second head (`PCRTC2`, `PRAMDAC2`, `VPLL2`, `CR44`)
belong to NV11 and later chips. Offsets are hexadecimal with an `h` suffix.
R is read, W is write, RW is read/write and W1C clears the bits written as
one. A reset value of "?" has not been measured on an NV15.

## Concepts

### Terms

| Term | Meaning |
| --- | --- |
| CRTC | The VGA timing generator. Its registers are `CR00`–`CR18` (VGA) and `CR19` and up (NVIDIA), reached through ports `3D4h`/`3D5h`. |
| PCRTC | NVIDIA's CRTC control block at `MMIO 600000h`: vblank interrupt, scanout start address, raster position and cursor address and format. |
| PRAMDAC | NVIDIA's RAMDAC block at `MMIO 680000h`: cursor position, the three PLLs, DAC control, and flat-panel and TV timing registers. |
| PRMVIO, PRMCIO, PRMDIO | MMIO aliases of the VGA I/O ports: general and sequencer/graphics ports (`MMIO 0C0000h`), CRTC and attribute ports (`MMIO 601000h`), DAC ports (`MMIO 681000h`). "PRM" stands for real mode. |
| PRMVGA | The legacy VGA memory window `A0000h`–`BFFFFh`, also reachable at `MMIO 0A0000h`. |
| PVIDEO | The video overlay engine at `MMIO 008000h`. Haiku calls it the back-end scaler (BES). |
| NVPLL, MPLL, VPLL | The core, memory and pixel (video) clock PLLs. |
| PNVM | NVIDIA's name for local VRAM as a cursor address space. |
| RMA | Real-mode access: a window onto BAR0 through ports `3D0h`–`3D3h`, selected by `CR38`. See the [bus chapter](nvidia-nv15-bus.md). |
| BMP | The VBIOS information structure that starts with the bytes `FFh 7Fh 'N' 'V' 00h`. |
| Character clock | Eight pixels. Horizontal CRTC values count character clocks; vertical values count lines. |
| Strap | `MMIO 101000h` (PEXTDEV_BOOT_0). Bit 6 selects the reference crystal. |

### Display path

```text
 VRAM (32 MiB)             NV15 display
 +------------------+   +-----------+   +--------------+   +----------------+
 | framebuffer      |-->| PFB tile  |-->| PCRTC fetch  |-->| overlay where  |
 | cursor image     |   | regions   |   | START, pitch |   | the key        |
 | overlay buffers  |   | 100240h   |   | depth CR28   |   | matches, then  |
 +------------------+   +-----------+   +------+-------+   | cursor on top  |
                                               ^           +-------+--------+
                         CRTC timing ----------+                   |
                         CR00-CR18, CR19-CR41                      v
                                                          +----------------+
 crystal 13.5 or 14.318 MHz --> VPLL 680508h -- pixel --->| PRAMDAC:       |
                            --> NVPLL 680500h (core)      | palette, DAC   |--> VGA
                            --> MPLL 680504h (memory)     | GENERAL 680600h|
                                                          +----------------+
 monitor EDID <---- I2C: CR3F drives the lines, CR3E senses them
```

PCRTC reads one line at a time from VRAM, starting at the scanout start
address and stepping by the pitch. PFB tile regions translate the
addresses when the framebuffer is tiled. The overlay and the cursor are
mixed into the pixel stream, the palette maps each value or colour
component, and the DAC drives the analog outputs at the VPLL rate.

### Two scanout models

`CR28` bits 1:0 choose the model.

- `CR28` = 0: standard VGA. The sequencer, graphics controller and
  attribute controller format text and planar modes exactly as a VGA does.
  The start address comes from `CR0C`/`CR0D` (and `CR19` bits 4:0).
- `CR28` = 1, 2 or 3: extended packed-pixel modes with 8, 16 or 32 bits per
  pixel. Pixels are read linearly from VRAM, whatever the word and dword
  modes of `CR17` and `CR14` say (Detonator 6.50 leaves `CR17` = `A3h`,
  word mode, at 32 bpp). The pitch is the offset field
  (`CR13`, `CR19` bits 7:5) times 8 bytes. Drivers place the whole byte
  start address in PCRTC START (`MMIO 600800h`) and keep `CR0C`, `CR0D` and
  `CR19` bits 4:0 at zero. Timing still comes from `CR00`–`CR18`, widened
  by the overflow bits in `CR25`, `CR2D` and `CR41`.

In the 16-bit format `GENERAL_CONTROL` bit 12 picks RGB565 (set) or
RGB555 (clear). The 32-bit format is XRGB8888, blue in the lowest byte.
Pixels are little-endian; an 8-bit pixel is a palette index.

```text
 RGB565 (CR28 = 2, GENERAL bit 12 = 1)    RGB555 (CR28 = 2, bit 12 = 0)
  15      11 10         5 4       0        15 14     10 9      5 4      0
 +----------+------------+---------+      +--+---------+--------+--------+
 |   red    |   green    |  blue   |      |- |   red   | green  |  blue  |
 +----------+------------+---------+      +--+---------+--------+--------+

 XRGB8888 (CR28 = 3)
  31       24 23       16 15        8 7         0
 +-----------+-----------+-----------+-----------+
 |  unused   |    red    |   green   |   blue    |
 +-----------+-----------+-----------+-----------+
```

### Register access paths

The CPU reaches the display registers in three ways:

- VGA I/O ports `3B0h`–`3DFh` (decoded when PCI command bit 0 is set).
  `MISC` bit 0 selects colour (`3Dx`) or mono (`3Bx`) CRTC ports.
- BAR0 MMIO: PCRTC, PRAMDAC and PVIDEO registers, and byte aliases of the
  VGA ports (next section).
- The RMA window, which lets real-mode VBIOS code reach any BAR0 register.

### Frame timing

```text
 one line, in character clocks (8 pixels each)
 0              HDE+1   HBS        HRS     HRE          HBE     HT+5
 |<-- active -->|<----->|<----- horizontal blank ------>|<----->|
                 border            |<----->|             border
                                     sync

 one frame, in lines
 0              VDE+1   VBS        VRS     VRE          VBE     VT+2
 |<-- active -->|<----->|<------ vertical blank ------->|<----->|
                 border            |<----->|             border
                                     sync
 HDE = display end, HBS/HBE = blank start/end, HRS/HRE = retrace
 (sync) start/end, HT = total; the vertical names follow the same
 pattern.
```

The register value conventions are those of the VGA: total minus 5
character clocks horizontally, total minus 2 lines vertically, display
end minus 1. The end fields (`HBE`, `HRE`, `VRE`, `VBE`) hold only the low
bits of the position at which the period ends.

A vertical total written below the current line does not end the frame:
the line counter runs on to 2047 and wraps, as on the VGA. The model does
the same, so the first frame of a shorter mode can begin up to 2048 lines
later. Linux 71.86 leaving X for the text console writes the text mode's
total (449 lines) at line 786 of the 1024x768 frame: no vblank for about
50 ms.

## Standard VGA registers

### Ports and MMIO aliases

| Port | MMIO alias | Access | Register |
| --- | --- | --- | --- |
| `3C0h` | `6013C0h` | W | Attribute index and data (flip-flop, see below) |
| `3C1h` | `6013C1h` | R | Attribute data read |
| `3C2h` | `0C03C2h` | W | MISC output |
| `3C2h` | `6013C2h` | R | Input status 0 (INP0) |
| `3C3h` | `0C03C3h` | RW | VGA enable (VSE2), bit 0 |
| `3C4h`/`3C5h` | `0C03C4h`/`0C03C5h` | RW | Sequencer index/data |
| `3C6h` | `6813C6h` | RW | DAC pixel mask |
| `3C7h` | `6813C7h` | W/R | DAC read index / DAC state |
| `3C8h` | `6813C8h` | RW | DAC write index |
| `3C9h` | `6813C9h` | RW | DAC data |
| `3CAh` | `6013CAh` | R | Feature control read |
| `3CCh` | `0C03CCh` | R | MISC output read |
| `3CEh`/`3CFh` | `0C03CEh`/`0C03CFh` | RW | Graphics controller index/data |
| `3D4h`/`3D5h` | `6013D4h`/`6013D5h` | RW | CRTC index/data (colour) |
| `3B4h`/`3B5h` | `6013B4h`/`6013B5h` | RW | CRTC index/data (mono) |
| `3DAh` | `6013DAh` | R/W | Input status 1 (INP1) / feature control (colour) |
| `3BAh` | `6013BAh` | R/W | Input status 1 / feature control (mono) |

The alias groups are PRMVIO at `MMIO 0C0000h` (ports `3C2h`–`3CFh`),
PRMCIO at `MMIO 601000h` (ports `3B0h`–`3DFh`) and PRMDIO at
`MMIO 681000h` (ports `3C6h`–`3C9h`). In each, the low 12 bits of the
MMIO offset are the port number. Use byte accesses. The legacy VGA memory
window is mirrored at `MMIO 0A0000h`–`0BFFFFh` (PRMVGA).

### General registers

| Register | Bits |
| --- | --- |
| MISC (`3C2h` write, `3CCh` read) | 0: CRTC at `3Dx` (1) or `3Bx` (0). 1: enable CPU access to VGA memory. 3:2: VGA clock select (0 = 25.175 MHz, 1 = 28.322 MHz, 2 and 3 = extended); drivers rely on it only while PLL_COEFF_SELECT bit 9 is clear ([pixel clock source](#pixel-clock-source)). 5: odd/even page. 6: HSYNC negative. 7: VSYNC negative. |
| INP0 (`3C2h` read) | 4: DAC comparator sense: 0 once the DAC output level reaches the comparator's trigger, 1 below it ([monitor detection](#monitor-detection)). 7: vertical retrace interrupt pending. |
| INP1 (`3DAh` read) | 0: display disabled (in a horizontal or vertical blank). 3: vertical retrace active. Reading it also resets the attribute flip-flop to "index". |
| VSE2 (`3C3h`) | 0: VGA subsystem enable. |

### Sequencer

| Index | Name | Fields |
| --- | --- | --- |
| `SR00` | Reset | 0: asynchronous reset (0 = reset). 1: synchronous reset (0 = reset). Drivers write `01h` to hold the sequencer and `03h` to run it. |
| `SR01` | Clocking mode | 0: 8-dot characters (1) or 9-dot (0). 2: shift/load rate. 3: dot clock divided by 2. 4: shift four. 5: screen off. |
| `SR02` | Map mask | 3:0: planes enabled for CPU writes. |
| `SR03` | Character map select | Font selection for text modes. |
| `SR04` | Memory mode | 1: extended memory. 2: odd/even disable. 3: chain 4. |

In extended scanout (CR28 bits 1:0 set) a character clock is 8 pixels at the
VPLL's rate whatever `SR01` bit 3 says. ASUS's TNT2 and GeForce2 BIOSes set
`SR01` = `09h` in their 320- and 400-wide VBE modes (`10Eh`, `10Fh`,
`130h`–`136h`) and program the VPLL at half the 640-wide modes' rate: mode
`10Eh` runs 12.59 MHz over 50 characters, 31.5 kHz. Counting 16 pixels, the
model showed 640 pixels a line, two rows of the picture side by side.

### CRTC `00h`–`18h`

| Index | Name | Fields |
| --- | --- | --- |
| `CR00` | Horizontal total | Total minus 5, bits 7:0. |
| `CR01` | Horizontal display end | Display minus 1, bits 7:0. |
| `CR02` | Horizontal blank start | Bits 7:0. |
| `CR03` | Horizontal blank end | 4:0: blank end bits 4:0. 6:5: display enable skew. 7: enable vertical retrace access (keep 1). |
| `CR04` | Horizontal retrace start | Bits 7:0. |
| `CR05` | Horizontal retrace end | 4:0: retrace end bits 4:0. 6:5: retrace skew. 7: blank end bit 5. |
| `CR06` | Vertical total | Total minus 2, bits 7:0. |
| `CR07` | Overflow | 0: VT bit 8. 1: VDE bit 8. 2: VRS bit 8. 3: VBS bit 8. 4: line compare bit 8. 5: VT bit 9. 6: VDE bit 9. 7: VRS bit 9. |
| `CR08` | Preset row scan | 4:0: preset row scan. 6:5: byte panning. |
| `CR09` | Maximum scan line | 4:0: scan lines per character row minus 1. 5: VBS bit 9. 6: line compare bit 9. 7: double scan. |
| `CR0A`/`CR0B` | Text cursor start/end | 4:0: start/end line. `CR0A` bit 5: cursor off. `CR0B` 6:5: skew. |
| `CR0C`/`CR0D` | Start address high/low | VGA start address bits 15:8 and 7:0. |
| `CR0E`/`CR0F` | Text cursor location | High and low bytes. |
| `CR10` | Vertical retrace start | Bits 7:0. |
| `CR11` | Vertical retrace end | 3:0: retrace end bits 3:0. 4: write 0 to clear the vertical interrupt. 5: disable the vertical interrupt. 6: memory refresh bandwidth. 7: write-protect `CR00`–`CR07` (except `CR07` bit 4). |
| `CR12` | Vertical display end | Bits 7:0. |
| `CR13` | Offset | Pitch bits 7:0. In extended modes the unit is 8 bytes. |
| `CR14` | Underline location | 4:0: underline line. 5: count by 4. 6: double-word mode. |
| `CR15` | Vertical blank start | Bits 7:0. |
| `CR16` | Vertical blank end | Bits 7:0. |
| `CR17` | Mode control | 0: CGA address map (0 substitutes). 1: Hercules map (0 substitutes). 2: line counter divided by 2. 3: count by 2. 5: address wrap. 6: byte mode. 7: sync enable. |
| `CR18` | Line compare | Bits 7:0. Set all line-compare bits to disable the split screen. |

### Timing fields across registers

Each timing value is split across a VGA register and NVIDIA overflow
registers. The NVIDIA bits are the high bits.

| Field | Width | Bits, low to high |
| --- | --- | --- |
| Horizontal total − 5 | 9 | `CR00`[7:0], `CR2D`[0] |
| Horizontal display end − 1 | 9 | `CR01`[7:0], `CR2D`[1] |
| Horizontal blank start | 9 | `CR02`[7:0], `CR2D`[2] |
| Horizontal blank end (compared bits) | 7 | `CR03`[4:0], `CR05`[7], `CR25`[4] |
| Horizontal retrace start | 9 | `CR04`[7:0], `CR2D`[3] |
| Horizontal retrace end (compared bits) | 5 | `CR05`[4:0] |
| Vertical total − 2 | 12 | `CR06`[7:0], `CR07`[0], `CR07`[5], `CR25`[0], `CR41`[0] |
| Vertical display end − 1 | 12 | `CR12`[7:0], `CR07`[1], `CR07`[6], `CR25`[1], `CR41`[2] |
| Vertical retrace start | 12 | `CR10`[7:0], `CR07`[2], `CR07`[7], `CR25`[2], `CR41`[4] |
| Vertical retrace end (compared bits) | 4 | `CR11`[3:0] |
| Vertical blank start | 12 | `CR15`[7:0], `CR07`[3], `CR09`[5], `CR25`[3], `CR41`[6] |
| Vertical blank end (compared bits) | 8 | `CR16`[7:0] |
| Line compare | 10 | `CR18`[7:0], `CR07`[4], `CR09`[6] |
| Offset (pitch / 8) | 11 | `CR13`[7:0], `CR19`[7:5] |
| VGA start address (DWORD units) | 21 | `CR0D`[7:0], `CR0C`[7:0], `CR19`[4:0] |
| Interlace half-line position | 9 | `CR39`[7:0], `CR2D`[4] |

The 11-bit offset allows a pitch of up to 2047 × 8 = 16376 bytes. That
matches xf86-video-nv's NV10-class limit of 4096 pixels, or 4080 pixels
above 16 bits per pixel. NVIDIA's NV4 reference places offset bit 11 in
`CR25` bit 5, and nouveau places it in `CR42` bit 6 on later chips; no
source places it on NV15.

### Graphics controller

| Index | Name | Fields |
| --- | --- | --- |
| `GR00` | Set/reset | 3:0: plane values for write mode 0. |
| `GR01` | Enable set/reset | 3:0. |
| `GR02` | Colour compare | 3:0. |
| `GR03` | Data rotate | 2:0: rotate count. 4:3: logical operation (0 copy, 1 AND, 2 OR, 3 XOR). |
| `GR04` | Read map select | 1:0: plane read in read mode 0. |
| `GR05` | Mode | 1:0: write mode. 3: read mode. 4: host odd/even. 5: shift register interleave. 6: 256-colour shift. |
| `GR06` | Miscellaneous | 0: graphics mode. 1: chain odd/even. 3:2: memory map (0 = `A0000h` 128 KiB, 1 = `A0000h` 64 KiB, 2 = `B0000h` 32 KiB, 3 = `B8000h` 32 KiB). |
| `GR07` | Colour don't care | 3:0. |
| `GR08` | Bit mask | 7:0. |

`CR1D` and `CR1E` (below) bank the `A0000h` window for CPU writes and
reads.

### Attribute controller

Port `3C0h` alternates between index and data. Read INP1 (`3DAh`) to set
it to "index". The index byte holds the register number in bits 4:0 and
PAS (palette address source) in bit 5: write it as 0 while loading
`AR00`–`AR0F` and as 1 for normal display. Read data at `3C1h`.

| Index | Name | Fields |
| --- | --- | --- |
| `AR00`–`AR0F` | Palette | 5:0: palette index for each 4-bit text or planar colour. |
| `AR10` | Mode control | 0: graphics. 1: monochrome. 2: line graphics. 3: blink. 5: pixel panning compatibility. 6: 8-bit colour (256-colour mode). 7: select bits 5:4 from `AR14`. |
| `AR11` | Overscan colour | 7:0. |
| `AR12` | Colour plane enable | 3:0. |
| `AR13` | Horizontal pixel panning | 3:0. |
| `AR14` | Colour select | 1:0: colour bits 5:4. 3:2: colour bits 7:6. |

The model pans VGA scanout by `AR13`. In extended scanout (CR28 bits 1:0
set) each frame starts (`AR13` >> 1) & 3 bytes past the start address,
which counts dwords; the pixels themselves are not panned. `AR13` reads back
as written. rivafb (Linux 2.4.18) and xf86-video-nv 2.1.17 write the start's
low two bits there (`riva_hw.c`, `SetStartAddress`: `(start & 3) << 1`). The NV4 BIOS's VBE display start writes 2 × (x mod 4) in
its 8 bpp modes and 4 × (x mod 2) in its 16 bpp modes. NVIDIA's Linux 71.86
leaves 8, from text mode, which moves nothing. Through a tile region the CRTC
still fetches whole dwords, each through the tile map, and drops the pan's
bytes: the model keeps the frame's start in its dword and has the svga core
pan each line by the pan's whole pixels, drawn left of the screen. The
cursor and the overlay stay where they are on the screen. Before, it read
four bytes through the tile map from the panned byte, and the last one to
three pixels before each 256-byte block came from the wrong place.

The TNT and GeForce BIOSes do the same for a VBE display start (`4F07h`)
in a full-screen DOS box, with `CR0C`–`0D` for the dwords (gsys-desk: mode
`101h`, a 1024-pixel line, (3, 2)). Windows 98 71.84 writes CONFIG 0 before
it hands the chip to the BIOS, so the whole start reaches scanout. 3.68,
5.32 and the XP drivers (29.57, 6.50, 71.89) leave CONFIG 1 and the BIOS
never writes it, so its extended mode scans out from START and only the
byte pan moves the picture (traced, all four chips): gsys-desk shows the two
hidden lines at the top and the picture two lines down, driver state.

`CR1A` bits 7:6 turn the horizontal and vertical syncs off: DPMS standby
(`80h`), suspend (`40h`) and off (`C0h`), as nouveau's `nv_crtc_dpms` and
rivafb write them. With either sync off the model shows a black frame of the
screen's last size (the svga core's DPMS state). With the screen off (`SR01`
bit 5) or the CRTC stopped (`CR17` bit 7 clear) the frame is black at the
mode's width, whose timing the monitor still sees: 9 or 8 pixels a
character in text modes (`SR01` bit 0), 8 in graphics and extended modes,
twice that with `SR01` bit 3. NVIDIA's Linux 71.86 leaves its text mode so
through ACPI standby (gsys-lx), where the model's frame was 80 pixels wide.

Detonator 6.50 for Windows 2000 and XP turns the monitor off but never to low
power. Its miniport (no symbols; addresses at its image base `10000h`) answers
`HwGetPowerState` (`9333Fh`) with success for every monitor state, while
`HwSetPowerState` (`933C5h`) hands the state to a per-head routine (`11E78h`)
that powers a head on for VideoPowerOn and Hibernate and off for VideoPowerOff
(`1D43Dh`: `CR1A` = `FCh`, `SR01` bit 5, `680608h` bit 16) and does nothing
for StandBy and Suspend, answering ERROR_INVALID_PARAMETER. So
`SC_MONITORPOWER` 1 leaves the screen lit: on the TNT, the TNT2 Ultra, the
GeForce 256 and the GeForce2 GTS the `NV4_TRACE` from that request to the next
"on", over a minute later, has no CRTC, sequencer, PRAMDAC or `1864h` write,
only the vblank service, the `CR1F` lock and drawing; `SC_MONITORPOWER` 2 in
the same run writes `CR1A` = `FCh` and goes black. 29.57 (TNT) and 71.89
(GeForce 256) write `CR1A` = `BCh` for it. Found by decompiling the miniport
(IDA) and gsys-dpm on all four boards.

### DAC ports and palette

The palette holds 256 entries of red, green and blue. Write the entry
number to `3C8h`, then three bytes (red, green, blue) to `3C9h`; the index
advances after each blue. Write `3C7h` and read `3C9h` to read entries.
`3C7h` read returns 0 after a write index and 3 after a read index. The
pixel mask at `3C6h` is ANDed with each 8-bit pixel (write `FFh`).
`GENERAL_CONTROL` bit 20 selects 8-bit components; when clear, components
are 6 bits wide. PRMDIO (`MMIO 6813C6h`–`6813C9h`) reaches the same
palette state as the ports.

In 8-bit modes each pixel indexes the palette. In 15-, 16- and 32-bit
modes drivers load it as a per-component table (identity for linear
output), which pixels pass through while `GENERAL_CONTROL` bits 5:4 are 3.
A 5- or 6-bit component indexes it widened to 8 bits by repeating its top
bits (`MAKE_INDEX`, xf86-video-nv `nv_dac.c`). The same on NV3 to NV15:

| Writer | `GENERAL_CONTROL`, 15/16 bpp | 32 bpp | Table |
| --- | --- | --- | --- |
| Video BIOSes, VBE modes | bits 5:4 clear | clear | identity |
| NV3: 3.37 | `00100100h` (`00101100h` first) | `00100100h` | identity, then the gamma ramps |
| NV3: XP's in-box driver | `00100000h`, with a ramp `00100030h` | `00100100h`, with a ramp `00100130h` | identity, then the ramps |
| NV4/NV5: 3.68, 29.57, 72.14 | `00101130h` | `00100130h` (3.68 `00101130h`) | identity, then the ramps; 72.14 starts with one a level under it in places |
| NV10/NV15: 45.23 to 71.89 | `x0101130h` | `x0100130h` | as 72.14 |
| xf86-video-nv ("DirectColor"), nouveau | `00101130h` | `00100130h` | ramps; xf86-video-nv's NV3 path: `00100100h`, no palette above 8 bpp |
| rivafb 2.4 | `00101100h` | `00100100h` | none: true colours, over the text mode's palette |
| rivafb, nvidiafb 2.6 | `00101130h` (NV3 `00100100h`) | `00100130h` (NV3 `00100100h`) | the console's 16 colours; on NV3 rivafb draws true colours |

rivafb's change to bits 5:4 says that with them clear the hardware was in
"Truecolor (CLUT cannot be altered)". NVIDIA's XP driver for the RIVA 128
sets them before every ramp: `nv3_disp.dll`'s gamma-ramp entry sends the
private IOCTL `232050h`, whose `nv3_mini` handler ORs `30h` into
`GENERAL_CONTROL`, then loads the ramp. 3.37's `nv3rm.vxd` sets bit 4 only
at 8 bpp and in VGA modes, and never bit 5, so the ramps it loads (768 bytes
through PRMDIO for each `SetDeviceGammaRamp`) do not show. Found with
`NV_TRACE_RECORD` recordings of `SetDeviceGammaRamp` at each depth and
decompiles of both drivers (IDA).

## NVIDIA extended CRTC registers

### Lock

Extended registers (`CR19` and up) ignore writes until `CR1F` is
unlocked.

| `CR1F` write | Effect |
| --- | --- |
| `57h` | Unlock read and write. |
| `75h` | Unlock read only (NVIDIA NV4 reference). |
| `99h` (or any other value) | Lock. |

Reading `CR1F` returns 0 while locked and a non-zero value (envytools: 3)
while unlocked. NVIDIA's drivers (45.23 XP) decode a read of 0 as `99h`,
1 as `75h` and 3 as `57h`, pass other values through, and write the
result back to restore the lock; other paths relock with `99h` only when
the read was 0. `CR11` bit 7 separately protects `CR00`–`CR07`, and
`CR21` gates the "shadow" copies of the timing registers (below).

### Register table

"NV15" says whether a source shows the register in use on NV10-class
chips. "panel" means flat-panel setups only. Registers marked "later" are
documented for other chips only.

| Index | Name | Access | Reset | NV15 | Fields and behaviour |
| --- | --- | --- | --- | --- | --- |
| `CR19` | REPAINT0 | RW | ? | yes | 4:0: VGA start address bits 20:16 (DWORD units). 7:5: offset bits 10:8. |
| `CR1A` | REPAINT1 | RW | ? | yes | 7: HSYNC off. 6: VSYNC off. 4: compatible text (NV4 reference). 2: LARGE_SCREEN, 0 = enabled for widths of 1280 or more; drivers write 1 below 1280. 1: palette width, 0 = 8 bits, 1 = 6 bits (NV4 reference). NVIDIA's drivers write `3Ch` below 1280. |
| `CR1B` | FIFO_CONTROL | RW | ? | yes | 2:0: scanout FIFO burst length, encoded as log2(bytes) − 4 (3 = 128, 4 = 256, 5 = 512 as NVIDIA's drivers write it). 7: underflow warning (NV4 reference). See [FIFO arbitration](#fifo-arbitration). |
| `CR1C` | ENH | RW | ? | yes | Not documented. Drivers save it and clear bit 5 during a mode set; NVIDIA's drivers write `1Ch`. Bit 7: writes to the `A0000h` window go to instance memory (the ROM's POST copy; [bus chapter](nvidia-nv15-bus.md#what-post-does)). |
| `CR1D` | WRITE_BANK | RW | ? | yes | Bank for CPU writes through the VGA window, in 32 KiB units. |
| `CR1E` | READ_BANK | RW | ? | yes | Bank for CPU reads through the VGA window, in 32 KiB units. |
| `CR1F` | LOCK | RW | ? | yes | See [Lock](#lock). |
| `CR20` | FIFO_LWM | RW | ? | yes | Scanout FIFO low-water mark in 8-byte units. The NV4 reference gives bits 5:0 and a FIFO reset in bit 7; NV10 drivers write a full byte. |
| `CR21` | Shadow lock | RW | ? | yes | Connects the shadow timing registers to the real ones. 7: unlocks HT, HBS, HBE, HRS, HRE and `CR2D`. 6: affects `CR09`. 5: unlocks HDE. 4: unlocks VDE. 3: unlocks VT, `CR07`, VRS, VRE, VBS, VBE, `CR25`, `CR41`. 2: mirrors PCRTC CONFIG bit 1. 0: mirrors CONFIG bit 0. nouveau ORs in `FAh` ("unlock all"); xf86-video-nv writes `FAh` only for flat panels; NVIDIA's drivers write `FAh` in every mode set, CRT included. They also write it while CONFIG is 1 or 2 and leave CONFIG so (XP 71.89 and 6.50 eight or nine times in nvdisp's gsys run on NV10 and NV15, Windows 98 7184, 5.32 and 3.68 at most once a boot; traced), so a write to bits 2 and 0 cannot clear CONFIG; whether a read shows CONFIG is not known. |
| `CR22` | MEM_LATCH | R | ? | yes | Memory latch (envytools name); no fields documented. |
| `CR24` | AR_STATE | R | ? | yes | 7: attribute flip-flop, 0 = next write is an index. |
| `CR25` | EXTRA (LSR) | RW | ? | yes | 0: VT bit 10. 1: VDE bit 10. 2: VRS bit 10. 3: VBS bit 10. 4: HBE bit 6. 5: offset bit 11 on NV4 (NV4 reference). |
| `CR26` | ARX | R | ? | yes | Copy of the attribute index: 4:0 index, 5 PAS. |
| `CR27` | CHIP_ID | R | ? | yes | Chip revision. |
| `CR28` | PIXEL | RW | ? | yes | 1:0: format, 0 = VGA, 1 = 8 bpp, 2 = 15/16 bpp, 3 = 32 bpp. 5:3: TV horizontal adjust. 6: TV standard, 0 = NTSC, 1 = PAL. 7: slaved mode: timing comes from the TV encoder or flat-panel path. |
| `CR2B` | Scratch | W; read ? | ? | yes | No fields documented. The board VBIOS writes `00h` in init script 0. nouveau's comment on `CR4B` says `CR2A`–`CR2C` and `CR3A`–`CR3C` hold BIOS patterns, so it takes them for scratch. Read-back is unknown. NVIDIA's drivers never access it. |
| `CR2C` | Scratch | RW | ? | yes | As `CR2B`. During POST the VBIOS keeps the extended-register lock state in bit 0 and later reads it back to restore `CR1F` ([bus chapter](nvidia-nv15-bus.md#what-post-does)); init script 0 writes `00h` in between. Windows 98 45.23 sets bit 1 by read-modify-write after a mode set. Other bits unknown. |
| `CR2D` | HORIZ_EXTRA (HEB) | RW | ? | yes | 0: HT bit 8. 1: HDE bit 8. 2: HBS bit 8. 3: HRS bit 8. 4: interlace half-line bit 8. On NV4, bits 6:5 hold start address bits 24:23 (Haiku, nouveau). |
| `CR2E` | Dummy | W | ? | yes | nouveau writes it to make earlier writes take effect. |
| `CR2F` | HCUR_ADDR2 | RW | ? | yes | Cursor address bits 31:24. |
| `CR30` | HCUR_ADDR0 | RW | ? | yes | 6:0: cursor address bits 23:17. 7: address space, 1 = VRAM, 0 = instance memory. |
| `CR31` | HCUR_ADDR1 | RW | ? | yes | 0: cursor enable. 1: cursor double scan. 7:2: cursor address bits 16:11. |
| `CR33` | LCD | RW | ? | yes | 0: LCD select. xf86-video-nv reads it on single-head chips when `CR28` bit 7 is set: 1 = flat panel, 0 = TV. |
| `CR36` | I2C bus 1 read | R | ? | yes | 2: SCL. 3: SDA. The board BMP lists this pair. |
| `CR37` | I2C bus 1 write | RW | ? | yes | 5: SCL. 4: SDA. 0: keep set. |
| `CR38` | RMA | RW | ? | yes | Selects the RMA register behind ports `3D0h`–`3D3h`. See the [bus chapter](nvidia-nv15-bus.md). |
| `CR39` | INTERLACE | RW | ? | yes | Half-line position in character clocks, bits 7:0 (bit 8 in `CR2D` bit 4). `FFh` = interlace off; NVIDIA's drivers and the BIOSes write `FFh` (with `CR2D` bit 4 set, `1FFh`). Any other value interlaces: the vertical timings stay a frame's and each field scans half. nouveau, xf86-video-nv and rivafb write half the horizontal total; 29.57's `ActivateInterlacedStereo` writes it and doubles every vertical timing; Linux 71.86's 1200×900i writes `3Ah` with VT `3FFh` (1025 lines) and VDE `383h` (traced). NVIDIA's Windows drivers offer no interlaced mode (nvdisp's gsys-dpm: none of 25 to 391 modes). |
| `CR3A` | Scratch | W; read ? | ? | yes | As `CR2B`: init script 0 writes `00h`; no fields documented. NVIDIA's drivers never access it. |
| `CR3B`, `CR3C` | Scratch | RW | ? | yes | VBIOS scratch. |
| `CR3D` | TREG | RW | ? | yes | TV-related (Haiku). NVIDIA's drivers set it to `01h` while they read `CR21` in a mode set, then write `00h`. |
| `CR3E` | I2C bus 0 read | R | ? | yes | 2: SCL. 3: SDA. |
| `CR3F` | I2C bus 0 write | RW | ? | yes | 5: SCL. 4: SDA. 0: keep set. |
| `CR41` | EXTRA (EBR) | RW | ? | yes | 0: VT bit 11. 2: VDE bit 11. 4: VRS bit 11. 6: VBS bit 11. NVIDIA's drivers read it with `CR06`, `CR07` and `CR25` to decode the current timing; no traced mode set writes it. |
| `CR42` | | RW | ? | later | 6: offset bit 11. |
| `CR44` | OWNER | RW | ? | later | Selects which head the VGA ports reach (two-head chips). |
| `CR45` | CSB | RW | ? | later | Colour saturation boost. |
| `CR46` | RCR | RW | ? | yes | 7: big-endian framebuffer access. |
| `CR47` | FIFO LWM high | RW | ? | later | Low-water mark bit 8 (NV30 and later). |
| `CR49` | I2C lock | RW | ? | later | (Haiku). |
| `CR4A` | | RW | ? | yes | Not documented. Windows 98 45.23 writes `01h` and later `00h`. |
| `CR4B` | Scratch | RW | ? | yes | NVIDIA's drivers write `00h`. |
| `CR50`, `CR51` | I2C bus 2 read/write | RW | ? | later | (Haiku). |
| `CR52` | TV-out latency | RW | ? | later | |
| `CR53`, `CR54` | FP timing | RW | ? | panel | Flat-panel horizontal and vertical timing. xf86-video-nv writes them, with `CR21` = `FAh`, for flat panels on NV10-class chips. |
| `CR57`, `CR58` | Index, data | RW | ? | later | Indirect register pair. |
| `CR59`, `CR5B`, `CR85`, `CR86`, `CR9F` | | RW | ? | later | Digital output and NV30/NV40 controls. |

envytools' PCRTC page lists `CR25` bit 2 as VBS, bit 3 as VRS and bit 4
as horizontal total bit 8. nouveau, xf86-video-nv, Haiku and NVIDIA's NV4
reference all use the layout in the table, so this page follows them.

### Bit layouts

```text
 CR19 REPAINT0                     CR1A REPAINT1
   7       5 4               0       7     6    5   4    3   2     1     0
 +----------+-----------------+    +-----+-----+---+----+---+-----+-----+---+
 | off10:8  | VGA start 20:16 |    |HSOFF|VSOFF| - |TEXT| - |LARGE|PAL6 | - |
 +----------+-----------------+    +-----+-----+---+----+---+-----+-----+---+

 CR25 EXTRA                        CR2D HORIZ_EXTRA
   7   6   5     4     3     2     1     0       7   5    4    3    2    1    0
 +-------+-----+-----+-----+-----+-----+-----+ +-------+----+----+----+----+---+
 |   -   |OFF11|HBE6 |VBS10|VRS10|VDE10|VT10 | |   -   |IL8 |HRS8|HBS8|HDE8|HT8|
 +-------+-----+-----+-----+-----+-----+-----+ +-------+----+----+----+----+---+

 CR41 EXTRA                        CR28 PIXEL
   7    6    5    4    3    2    1   0           7    6   5      3  2   1  0
 +---+-----+---+-----+---+-----+---+----+     +-----+----+--------+---+------+
 | - |VBS11| - |VRS11| - |VDE11| - |VT11|     |SLAVE|PAL |TV adj. | - |format|
 +---+-----+---+-----+---+-----+---+----+     +-----+----+--------+---+------+

 CR3F / CR37 I2C write             CR3E / CR36 I2C read
   7   6   5   4   3     1   0       7      4   3   2   1    0
 +-------+---+---+---------+---+   +---------+---+---+--------+
 |   -   |SCL|SDA|    -    | 1 |   |    -    |SDA|SCL|   -    |
 +-------+---+---+---------+---+   +---------+---+---+--------+
```

The cursor address registers are shown in [Hardware cursor](#hardware-cursor).

## PCRTC registers

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `600100h` | INTR_0 | W1C | ? | 0: VBLANK, set once per frame at vertical blank. Drives PMC_INTR bit 24 while also enabled in `600140h`. NVIDIA's interrupt handler writes 1 here without reading it once PMC_INTR bit 24 is set. |
| `600140h` | INTR_EN_0 | RW | ? | 0: VBLANK interrupt enable. |
| `600800h` | START | RW | ? | Scanout start byte address in VRAM. Bits 1:0 are ignored (DWORD aligned). The value passes through the PFB tile regions. |
| `600804h` | CONFIG | RW | ? | 0: START_ADDRESS_NON_VGA. 1: START_ADDRESS_HSYNC on NV10 and later: a START written during blanking is sampled before the next active line. On NV4 nouveau's header puts it at bit 2, but NVIDIA's TNT drivers (71.84, XP's 5.6.7.3, 72.14) and nouveau 2.6.32 write 2 there too, and 71.84 scans its desktop out from START with it: the model keeps bits 0–2 on NV4, any of them selecting START for extended scanout; a VGA mode starts at CR0C–0D (3.68's shutdown splash on the TNT2, which leaves 1 here). nouveau writes 1 (NON_VGA) before a mode set and 2 (HSYNC) after it. NVIDIA's drivers write 1 after a mode set and 0 when restoring state; their DirectDraw and Direct3D drivers set 2 (71.84 first waits for RASTER bit 16). |
| `600808h` | RASTER | R | ? | Bits 11:0 (Haiku masks 10:0): current scanline. 16: in vertical blank. NVIDIA's XP display driver (45.23) masks the line with `7FFh` and busy-waits on bit 16. |
| `60080Ch` | CURSOR | RW | ? | Cursor image address in VRAM. Haiku writes it 2 KiB aligned. |
| `600810h` | CURSOR_CONFIG | RW | ? | See below. |
| `600818h` | GPIO | RW | ? | Not present on NV10: the address aliases `600810h` (nouveau, Linux 6.12 `dispnv04/nvreg.h` line 168). NVIDIA's drivers (66.94, 71.84 for Windows 98, 71.86 for Linux, 71.89) set bit 16 here once at start-up, before any CURSOR_CONFIG write, and clear it by read-modify-write later. On NV10 every traced write lands while CURSOR_CONFIG bit 0 is clear and is followed by a full CURSOR_CONFIG write before the cursor is enabled. Which bits are lines, directions or inputs is not documented for NV15. |
| `60081Ch` | GPIO_EXT | RW | ? | nouveau saves it from NV30 on and drives bits 1:0 for the backlight of Apple's NV17, NV18 and NV34 panels; Haiku calls it panel power. 29.57 reads and writes it in its mobile-panel, stereo-adapter and L3/L7 power functions. No NV10 or NV15 driver traced writes it (Windows 98 5.32 and 71.84, XP 6.50 and 71.89, Linux 71.86, nouveau). Unknown on NV15; the model has no handler and reads 0. |
| `600830h` | (830) | RW | ? | NV10-class drivers write vertical display − 3. Meaning undocumented. NVIDIA's drivers write `1DDh` for 480 lines from a 3D software method, and 0 when restoring state. |
| `600834h` | (834) | RW | ? | NV10-class drivers write vertical display − 1 (NVIDIA's: `1DFh` for 480 lines). Meaning undocumented. |
| `600860h` | ENGINE_CTRL | RW | ? | Two-head chips only: 4 routes I2C, 12 routes the overlay to this head. |
| `600868h` | Raster position | R | ? | nouveau's NV4–NV40 path reads bits 15:0 as the scanline and 31:16 as the horizontal position. Modelled so on every chip; unconfirmed on NV15. |

PCRTC sits behind PMC_ENABLE bit 24 and raises PMC_INTR bit 24.

```text
 600810h CURSOR_CONFIG
  31    29 28  27      24 23  17 16 15  13 12 11   9 8 7    5 4 3     1 0
 +--------+---+----------+------+--+------+--+------+-+------+-+-------+--+
 |   -    |BLD|  lines   |  -   |64|  -   |32|  -   |V|  -   |D|   -   |EN|
 +--------+---+----------+------+--+------+--+------+-+------+-+-------+--+
 EN = enable        D = double scan        V = image in VRAM (PNVM)
 32 = 32-bit pixels 64 = 64 pixels wide    lines: 2 = 32, 4 = 64
 BLD = alpha blend (non-premultiplied alpha, per nouveau)
```

## PRAMDAC registers

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `680300h` | CU_START_POS | RW | ? | Cursor position. X in bits 11:0, Y in bits 27:16, each a 12-bit two's-complement value (nouveau declares 16-bit fields). The position is the cursor image's top-left pixel. |
| `680404h` | NV10_CURSYNC | RW | ? | 25: apply cursor updates in vertical retrace. NV10-class Linux drivers set it; NVIDIA's drivers never write it. |
| `680500h` | NVPLL_COEFF | RW | ? | Core clock. M 7:0, N 15:8, P 18:16. |
| `680504h` | MPLL_COEFF | RW | ? | Memory clock. Same layout. |
| `680508h` | VPLL_COEFF | RW | ? | Pixel clock. Same layout. |
| `68050Ch` | PLL_COEFF_SELECT | RW | ? | See [PLL_COEFF_SELECT](#pll_coeff_select). |
| `680510h` | PLL_SETUP_CONTROL | RW | ? | Not documented. |
| `680514h` | PLL lock | R | ? | Lock bits: 31 VPLL, 30 MPLL, 29 NVPLL, 27 VPLL2 (two heads). After a PLL change NVIDIA's drivers wait for the PLL's bit to read set twice running, up to 100 reads (29.57's `nvHalDacProgramPClk_NV10`, `MClk_NV10`, `NVClk_NV10`). Not in nouveau or envytools. The model's PLLs lock at once: it reads `E0000000h` (`pll_locked`). On NV10 and NV15 5.32 (Windows 98) and 6.50 (XP) read it in their mode sets; 71.84, 71.89 and 3.68 never do (traced, nvdrv `drv-pll-lock`). |
| `680520h` | VPLL2_COEFF | RW | ? | Second head; NV11 and later. |
| `680524h` | SEL_CLK | RW | ? | Two-head chips. |
| `680528h` | DITHER_NV11 | RW | ? | NV11 flat-panel dither. |
| `68052Ch` | DACCLK | RW | ? | 0: DAC clock select. Bit 8 selects the head on two-head chips. nouveau uses it only on NV17 and later (DAC load detection, TV-out); 29.57 reaches it from its mode set, DAC reset and power functions. No NV10 or NV15 driver traced writes it (as `60081Ch`). Unknown on NV15; the model has no handler and reads 0. |
| `680600h` | GENERAL_CONTROL | RW | ? | See [GENERAL_CONTROL](#general_control). |
| `680608h` | TEST_CONTROL | RW | ? | 12: test point insert enable. 16: DAC power down. 28: sense, all comparators high (read). |
| `680610h` | TESTPOINT_DATA | RW | ? | 31: not blank. 29:20, 19:10, 9:0: red, green, blue test levels (10 bits each). |
| `680630h`, `680634h` | | RW | ? | NV17 and NV30 and later. |
| `680700h`–`680738h` | TV_SETUP, TV_VTOTAL, TV_VSKEW, TV_VSYNC_DELAY, TV_HTOTAL, TV_HSKEW, TV_HSYNC_DELAY, TV_HSYNC_DELAY2 | RW | ? | Timing for a TV encoder slaved to this head. Use on NV15 unknown. |
| `680800h`–`680818h` | FP_VDISPLAY_END, FP_VTOTAL, FP_VCRTC, FP_VSYNC_START, FP_VSYNC_END, FP_VVALID_START, FP_VVALID_END | RW | ? | Flat-panel vertical timing in lines. |
| `680820h`–`680838h` | FP_HDISPLAY_END, FP_HTOTAL, FP_HCRTC, FP_HSYNC_START, FP_HSYNC_END, FP_HVALID_START, FP_HVALID_END | RW | ? | Flat-panel horizontal timing in pixels. |
| `68083Ch` | FP_DITHER | RW | ? | |
| `680840h`, `680844h` | FP_CHKSUM, FP_TST_CTRL | RW | ? | (Haiku). |
| `680848h` | FP_TG_CONTROL | RW | ? | Flat-panel timing generator. 1:0 VSYNC and 5:4 HSYNC (1 = positive, 2 = disabled). 9:8 mode (0 scale, 1 centre, 2 native). 20: READ_PROG. 24: 12-bit width. 29:28 display enable (1 = positive, 2 = disabled). `20000022h` turns the digital sync and display enable off. |
| `68084Ch` | FP_MARGIN_COLOR | RW | ? | |
| `680880h` | FP_DEBUG_0 | RW | ? | 0: X scale. 4: Y scale. 7: TMDS enabled. 8, 12: X, Y bilinear. 20, 24: X, Y weight rounding. 28: power the panel clock down. |
| `680884h` | FP_DEBUG_1 | RW | ? | 11:0: X scale value. 12: X scale test mode. 27:16: Y scale value. 28: Y test mode. |
| `680888h`, `68088Ch` | FP_DEBUG_2, FP_DEBUG_3 | RW | ? | |
| `6808B0h`, `6808B4h` | FP_TMDS_CONTROL, FP_TMDS_DATA | RW | ? | Indirect TMDS transmitter registers. 16 of control: write disable. |

The TVR board's VGA and TV outputs do not use the flat-panel path. Drivers
still write FP_TG_CONTROL `20000022h`, and the VBIOS sets FP_DEBUG_0 bit
28. NV3, NV4 and NV5 had a video overlay at `MMIO 680140h`–`68028Ch`; NV10 and
later use PVIDEO instead.

### PLLs

```text
 680500h NVPLL, 680504h MPLL, 680508h VPLL
 31              19 18  16 15          8 7           0
+------------------+------+-------------+-------------+
|        -         |  P   |      N      |      M      |
+------------------+------+-------------+-------------+
```

The output frequency is

```text
 f_vco = f_ref * N / M            f_out = f_vco / 2^P
```

`f_ref` is the crystal chosen by strap bit 6 (`MMIO 101000h`): 0 =
13.5 MHz, 1 = 14.31818 MHz. (Bit 22 selects 27 MHz only on two-head chips
other than NV11.) M must not be 0.

| Limit | Value | Source |
| --- | --- | --- |
| M | 7–13 with 13.5 MHz, 8–14 with 14.318 MHz | xf86-video-nv for all single-stage PLLs. nouveau uses these minimums only for chip numbers below `11h`, so it allows M from 1 on NV15; its comment says NV5 needs the minimum, NV11 does not, and NV10 is unknown. |
| N | 1–255 | Field width; nouveau |
| P | 0–4 | nouveau (max_p = 4 below NV17); xf86-video-nv |
| VCO | 250–500 MHz | Board VBIOS BMP version 5.6, maximum at BMP+`43h` and minimum at BMP+`47h`, as nouveau reads them |
| VCO | 128–350 MHz | xf86-video-nv's pixel-clock search |
| Pixel clock | 12–350 MHz | xf86-video-nv for single-stage NV10-class chips |
| In use | M 1–10, VCO 252–418.5 MHz | NVIDIA's drivers (45.23, 71.84, 71.89) with a 13.5 MHz crystal, for example VPLL `00031F01h` (M 1, N 31, P 3) |

nouveau changes a running single-stage PLL in two halves. If the new N/M
ratio is higher, it writes the new P with the old N and M first;
otherwise it writes the new N and M with the old P first. On chips before
NV17 other than NV11, which includes NV15, it then waits 64 ms. It reads
the register back and writes the full value. Bits 31:19 keep their old
value.

### PLL_COEFF_SELECT

| Bit | Name | Meaning |
| --- | --- | --- |
| 0 | VPLL_SOURCE | VPLL reference: 0 = crystal, 1 = VIP (video input port). |
| 8 | MPLL_PROG | MPLL runs from MPLL_COEFF. |
| 9 | VPLL_PROG | VPLL runs from VPLL_COEFF. |
| 10 | NVPLL_PROG | NVPLL runs from NVPLL_COEFF. |
| 16 | TV_VSCLK | TV encoder supplies the video scan clock. |
| 17 | TV_PCLK | TV encoder supplies the pixel clock. |
| 20 | TVCLK_SOURCE | 0 = external, 1 = VIP. |
| 24 | TVCLK_DB2 | TV clock divided by 2. |
| 28 | VCLK_DB2 | VCLK ratio: divide by 2. |

Bits 2, 4, 11, 18, 19 and 29 belong to NV11 and later. Analog modes use
`10000700h` (xf86-video-nv and nouveau): all three PLLs programmed and
VCLK_DB2 set. VPLL is still programmed to the dot clock itself; NVIDIA's
drivers do the same (VPLL 83.95 MHz for a GTF 800×600 120 Hz mode of
1088 × 643 pixels, 83.96 MHz) and set bits 10:8 before bit 28. Haiku
writes `00030700h` for TV-out, taking the pixel and scan clocks from the
TV encoder. The board VBIOS init script, decoded with nouveau's opcode
table, writes `00000700h` and later `00000500h` (VPLL_PROG clear) during
POST.

### Pixel clock source

Drivers choose the pixel clock with PLL_COEFF_SELECT bit 9 alone. All
three Linux and X drivers write PLL_COEFF_SELECT `10000700h` (bit 9 set)
but three different MISC clock selects for the same VPLL-timed mode:

| Driver | MISC for 640×480, negative syncs | Clock select |
| --- | --- | --- |
| nouveau | `E3h` (`23h` plus polarity) | 0 |
| nvidiafb | `EBh` | 2 |
| xf86-video-nv | `EFh` (the X server's VGA helper ORs in 3 for a programmable clock) | 3 |
| NVIDIA 45.23, 71.84, 71.89 | `EBh`, then `2Bh`, then `6Bh` or `EBh` (sync polarity) | 2 |

So while bit 9 is set, MISC bits 3:2 do not choose the clock. The VBIOS
init script clears bit 9 (`00000500h`). Bochs' GeForce model follows the
same rule: the VPLL while bit 9 is set, otherwise the standard VGA
clocks from MISC bits 3:2. The clocks that selects 2 and 3 give while
bit 9 is clear are not documented.

NVIDIA's own mode sets cannot tell the two rules apart. Every driver
mode set writes MISC with clock select 2 first, then the VPLL, then
PLL_COEFF_SELECT `10000700h`. The VBIOS writes `00000500h` in its VGA
mode sets and VPLL `0004B306h` (25.17 MHz) with `10000700h` in VBE mode
`101h`; its only 640×480 packed-pixel parameter entry has MISC `EBh`.
No driver mode set programs the VPLL with MISC bits 3:2 below 2.

### GENERAL_CONTROL

| Bits | Name | Behaviour |
| --- | --- | --- |
| 1:0 | FF_COEFF | NV4 reference. Drivers write 0. |
| 5:4 | PIXMIX | 3: 15-, 16- and 32-bit pixels pass through the [palette](#dac-ports-and-palette); 0: they do not. nouveau and envytools: 3 = on. The NV4 reference names bit 4 IDC_MODE (0 gamma, 1 index). xf86-video-nv and Haiku set 3 for 15/16/32-bit modes and 0 for 8-bit; nouveau always sets 3. |
| 8 | VGA_STATE_SEL | All drivers set it. |
| 12 | ALT_MODE_SEL | With `CR28` = 2: 1 = RGB565, 0 = RGB555. |
| 16 | BLK_PEDSTL | Blank pedestal (NV4 reference). Drivers write 0. |
| 17 | TERMINATION | 1 = 75 Ω, 0 = 37.5 Ω (NV4 reference; envytools gives bits 19:16 with 2 = 75 Ω). Drivers write 0. |
| 20 | BPC_8BITS | 1 = 8-bit palette components, 0 = 6-bit. |
| 24 | DAC_SLEEP | NV4 reference. |
| 28 | PALETTE_CLK | NV4 reference: 1 disables the palette clock. |
| 29 | PIPE_LONG | nouveau sets it on chips numbered `11h` and up, which includes NV15; xf86-video-nv sets it only with the NV11 alpha cursor. |

Values used: 8 bpp `00100100h` (xf86-video-nv) or `00101100h` (Haiku),
15 bpp `00100130h` (Haiku), 16 bpp `00101130h` (both), 32 bpp `00100130h`
(xf86-video-nv). NVIDIA's drivers write 16 bpp `20101130h` and 32 bpp
`20100130h` (PIPE_LONG set).

## Hardware cursor

The cursor is a small image in VRAM drawn over the screen, including over
the overlay. NV10-class chips support two pixel formats:

| Format | Size | Bytes | CURSOR_CONFIG |
| --- | --- | --- | --- |
| ARGB1555, 16 bits | 32 × 32 | 2048 | `02000100h` |
| ARGB1555, 16 bits | 64 × 64 | 8192 | `04010100h` (nouveau on NV10) |
| ARGB8888, 32 bits | 64 × 64 | 16384 | `04011100h` (xf86-video-nv and nouveau on NV15) |

xf86-video-nv enables the 32-bit cursor on every NV10-class chip except
GeForce 256 (`10DE:010x`); nouveau enables it on chips numbered `11h` and
up. Rows are stored top to bottom with no padding; pixels are
little-endian.

NVIDIA's XP drivers draw colour pointers in 32-bit format: 71.89
64 × 64 `04011101h` (`14011101h` on NV10; 32 × 32 `02001101h` at
start-up), enabled by CURSOR_CONFIG bit 0 with `CR31` = `00h`; 6.50
`04011100h` with `CR31` bit 0. A pointer with inverting pixels (AND = 1,
XOR = 1: the I-beam) goes to the 16-bit format: 71.89 64 × 64
`04010101h`, 6.50 32 × 32 `02000100h`, the inverting pixels `7FFFh`
(traced with nvdisp's gsys-cur; 6.50's I-beam read from a recording).
29.57's `NVSetPointerShapeOn32BppHwMode` does the same: AND = 0 pixels
become the colour with alpha `FFh`, transparent ones 0, and a pointer
with inverting pixels goes to `Nv1BppToHw16BppCursor`. 45.23 (XP, on
NV10) and the Windows 98 drivers (45.23, 66.94, 71.84) use 32 × 32
ARGB1555 (`02000100h` or `02000101h`) for every pointer and set `CR31`
bit 0 by read-modify-write. All of them write the image address only to
`MMIO 60080Ch`, never `CR2F` or `CR30`; 71.89 alternates between two
16 KiB images and parks the cursor at `0FC00FC0h` (−64, −64). Their
32-bit images hold no inverting pixels, so bit 28 decides only how alpha
blends.

```text
 16-bit cursor pixel
  15 14        10 9          5 4          0
 +--+------------+------------+------------+
 |A |    red     |   green    |    blue    |
 +--+------------+------------+------------+

 32-bit cursor pixel
  31       24 23       16 15        8 7         0
 +-----------+-----------+-----------+-----------+
 |   alpha   |    red    |   green   |   blue    |
 +-----------+-----------+-----------+-----------+
```

16-bit pixels: A = 1 replaces the screen pixel with the colour. A = 0
XORs the colour into the screen pixel, so `0000h` is transparent and
`7FFFh` inverts (Haiku's encoding; Bochs draws it the same way). 32-bit
pixels: with CURSOR_CONFIG bit 28 clear the image is premultiplied alpha,
and the colour components must not exceed alpha (nouveau). nouveau states
that bit 28 selects non-premultiplied alpha. xf86-video-nv premultiplies
when it sets bit 28 on NV11, which conflicts; see Open hardware checks.

```text
 Cursor address (VRAM byte offset, 2 KiB aligned)
  31         24 23         17 16          11 10        0
 +-------------+-------------+--------------+-----------+
 | CR2F[7:0]   | CR30[6:0]   | CR31[7:2]    |   zero    |
 +-------------+-------------+--------------+-----------+
 CR30 bit 7 = 1: VRAM (same as CURSOR_CONFIG bit 8)
 CR31 bit 0 = enable, CR31 bit 1 = double scan
```

The address can also be written whole to PCRTC CURSOR (`MMIO 60080Ch`).
xf86-video-nv and nouveau use the CRTC registers; Haiku uses `MMIO 60080Ch` on
NV10 and later. Which one wins when they differ is not documented;
NVIDIA's read-modify-write of `CR31` works either way. Enable the cursor
with `CR31` bit 0; CURSOR_CONFIG bit 0 also enables it, and NVIDIA's
drivers rely on each alone. Set `MMIO 680404h` bit 25 so that position and image
changes apply in vertical retrace. NV10-class chips update the position
during retrace in hardware (Haiku).

In a double-scanned mode (`CR09` bit 7) the cursor shows each image row on
two lines and its position's Y counts mode lines: set `CR31` bit 1 or
CURSOR_CONFIG bit 4. XP 71.89 on an NV10 writes `CR31` = `02h` for
320×240 and enables the cursor with CURSOR_CONFIG `101h` and `04010101h`,
bit 4 clear (traced, gsys-mode); nouveau sets both bits, 29.57's
`dacProgramCRTC` sets `CR31` bit 1, and xf86-video-nv gives the position
in mode lines. XP 6.50 leaves both bits clear there and gives the position
in frame lines (`00F000A0h` at the mode's centre), so its pointer covers
32 frame lines; Windows 98 71.84 lists no double-scanned mode (traced,
gsys-mode).

## DDC over I2C

DDC is I2C bit-banged through CRTC registers. The board VBIOS BMP lists
two port pairs at BMP+`3Ah`: write `3Fh`/read `3Eh` and write `37h`/read
`36h`. The monitor's EDID EEPROM answers at I2C address `50h` (bytes `A0h`
write, `A1h` read).

| Line state | `CR3F` value written |
| --- | --- |
| SCL high, SDA high | `31h` |
| SCL high, SDA low | `21h` |
| SCL low, SDA high | `11h` |
| SCL low, SDA low | `01h` |

Writing a 1 releases a line; the bus pull-up raises it. Writing 0 pulls
it low. Read `CR3E` and test bit 2 (SCL) and bit 3 (SDA) for the real
line levels, which a slave may hold low. nouveau always sets bit 0 when
writing and sets PMC_ENABLE bit 0 before using the buses ("make i2c
busses accessible"). Unlock `CR1F` first.

```text
 driver (CR3F write, CR3E read)           EDID EEPROM at 50h
 ------------------------------           ------------------
 START: SDA low while SCL high ---------> start
 A0h, MSB first; raise SCL per bit -----> address, write
 release SDA, clock 9th bit, read SDA <-- ACK (SDA low)
 00h (word offset) ---------------------> offset 0
 repeated START, A1h -------------------> address, read
 clock 8 bits per byte, ACK each <------- 128 EDID bytes
 last byte: NACK, then STOP ------------> idle
```

Hold each SCL phase at least 5 µs for 100 kHz operation. The board's TV
encoder also sits on an I2C bus; it is out of scope.

Every driver traced reads the EDID this way: XP 71.89, 6.50, 29.57 and the
NV3 in-box driver store it in the registry, the Windows 98 ones too, and
Linux 71.86 logs it at X log level 5 and up (traced: `CR3F` writes, the
monitor's 128 bytes with a good checksum; nvdisp gsys).

## PVIDEO overlay

PVIDEO scales a packed YUV image from VRAM into a screen rectangle and
mixes it with the graphics where the colour key matches. It has two
register banks, buffer 0 and buffer 1, so the driver can fill one while
the other is shown. Enable it with PMC_ENABLE bit 28; it raises PMC_INTR
bit 16.

```text
 008700h: submit buffer n (1 << 4n) --> latched at vblank --> scanned
                                                              |
 008100h bit for buffer n <---------- completion -------------+
 008704h STOP: bit 0 hides the overlay; drivers also write 11h
```

### Registers

Buffer `n` (0 or 1) uses the address shown plus `4n`. The per-buffer
fields are eight bytes apart, from BASE through LIMIT, LUMINANCE,
CHROMINANCE, OFFSET_BUFF, SIZE_IN, POINT_IN, DS_DX, DT_DY, POINT_OUT,
SIZE_OUT and FORMAT.

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `008088h` | | RW | ? | Not documented. NVIDIA's drivers set bits 10:5 and 26:21 to 16 (`00000200h`, `02000000h`) by read-modify-write in every traced mode set. |
| `00808Ch` | | RW | ? | Not documented. NVIDIA's drivers set bits 10:4 and 26:20 to 64 (`00000400h`, `04000000h`) the same way. |
| `008100h` | INTR | W1C | ? | 0: buffer 0 finished. 4: buffer 1 finished. nouveau acknowledges by writing back what it read. |
| `008140h` | INTR_EN | RW | ? | Bits 0 and 4 enable the matching interrupt. |
| `008700h` | BUFFER | RW | ? | Write 1 to bit 0 or 4 to queue buffer 0 or 1. xf86-video-nv reads it and treats a set bit as "buffer still in use". |
| `008704h` | STOP | RW | ? | Bit 0 or bit 4: stop (hide) the overlay. Write 0 before queueing a buffer. For STOP_OVERLAY data 0, 29.57 and 6.50 write 1 and Win98 3.68 writes `10h`; for other data all write `11h`. What bit 4 changes on hardware is undocumented; the model stops the same way for either. The buffers BUFFER shows, in use or queued, end at the next vblank with their INTR bits. NVIDIA's RMs write STOP only while BUFFER reads nonzero, then hold the overlay (`PvideoStopActive`) until that interrupt clears it and write STOP 0 (`videoStopOverlay_NV10`, `videoGetEventStatus_NV10`, `videoServiceEvent_NV10`, XP 29.57; the same code in Linux 71.86). XP 6.50 and Win98 5.32 write STOP 0, kick buffer 0 and stop it before the next vblank, so the queued buffer's bit is the one they wait on (nvclass 7A-stop-once, PVIDEO writes in the NV4_TRACE log). Before, the emulator dropped the buffer with no interrupt and the RM refused the overlay from the first stop on. |
| `008800h` | UVPLANE_BASE | RW | ? | Planar chroma base. Planar formats are not offered on NV15 by nouveau. |
| `008808h` | UVPLANE_LIMIT | RW | ? | Planar chroma limit. |
| `008820h` | UVPLANE_OFFSET_BUFF | RW | ? | Planar chroma offset. |
| `008900h` | BASE | RW | ? | Base address of the source buffer. |
| `008908h` | LIMIT | RW | ? | Last valid byte address. nouveau writes VRAM size − 1. |
| `008910h` | LUMINANCE | RW | ? | 15:0: contrast, `1000h` = 1.0 (range 0–8191). 31:16: brightness, signed, −512 to 512. |
| `008918h` | CHROMINANCE | RW | ? | 15:0: saturation × cos(hue). 31:16: saturation × sin(hue). Signed; saturation `1000h` = 1.0. |
| `008920h` | OFFSET_BUFF | RW | ? | Offset of the image from BASE. The source starts at BASE + OFFSET_BUFF. |
| `008928h` | SIZE_IN | RW | ? | 15:0 width, 31:16 height of the source in pixels. |
| `008930h` | POINT_IN | RW | ? | 15:0 X, 31:16 Y of the first source pixel, each in 12.4 fixed point, Y signed (xf86-video-nv and nouveau's X driver write `y << 4` in 31:16; 29.57 `class177aUpdatePointIn_NV10` a 12.3 Y at bit 17). XP 71.89 writes `FFFC0000h`, a quarter line up, for a 2× progressive scale and `00080000h` for an odd bob field (traced, gsys-ovl). |
| `008938h` | DS_DX | RW | ? | Source pixels per screen pixel, 12.20 fixed point: `(src_w << 20) / dst_w`. |
| `008940h` | DT_DY | RW | ? | Source lines per screen line: `(src_h << 20) / dst_h`. |
| `008948h` | POINT_OUT | RW | ? | 15:0 X, 31:16 Y of the screen rectangle. |
| `008950h` | SIZE_OUT | RW | ? | 15:0 width, 31:16 height of the screen rectangle. |
| `008958h` | FORMAT | RW | ? | See below. |
| `008B00h` | COLOR_KEY | RW | ? | 23:0: key, as a raw framebuffer pixel value. |

```text
 008958h FORMAT (+4 for buffer 1)
  31     25 24  23    21 20  19    17 16  15                 2 1   0
 +---------+---+--------+---+--------+---+--------------------+---+---+
 |    -    |709|   -    |KEY|   -    |YUY|   pitch / 4        | - |PL |
 +---------+---+--------+---+--------+---+--------------------+---+---+
 PL  = planar (NV12 with UVPLANE registers)
 YUY = 1: YUY2 byte order (Y0 U Y1 V); 0: UYVY (U Y0 V Y1)
 KEY = show the overlay only where the screen pixel equals COLOR_KEY
 709 = ITU-R BT.709 matrix; 0 = BT.601
```

The pitch field is the source pitch in bytes with bits 1:0 zero (mask
`0000FFFCh`). Drivers use multiples of 64 bytes. Linux 71.86 sets bit 24
for the Xv attribute `XV_ITURBT_709` = 1 (`01110100h`); the Windows
drivers traced never set it, not even for a 1280×720 YUY2 overlay
(`00010A00h`; traced, gsys-lx-xv, gsys-ovl and gsys-desk).

```text
 YUY2 (FORMAT bit 16 = 1), one DWORD = two pixels
  31        24 23       16 15        8 7         0
 +------------+-----------+-----------+-----------+
 |   V (Cr)   |    Y1     |  U (Cb)   |    Y0     |
 +------------+-----------+-----------+-----------+
 UYVY (bit 16 = 0): byte 0 = U, 1 = Y0, 2 = V, 3 = Y1
```

### Limits and rules

- Source size: up to 2046 × 2046; width even (xf86-video-nv).
- Downscaling: the screen rectangle may be no smaller than one eighth of
  the source in each direction (`dst ≥ src / 8`). Upscaling has no stated
  limit.
- Colour key: the key is compared with the framebuffer pixel in the
  framebuffer's own format. Drivers paint the key colour into the
  rectangle themselves. For a DirectDraw destination key, XP 71.89 and
  6.50 and Windows 98 71.84 set FORMAT bit 20 and write the key as given,
  the pixel GDI paints: teal is `8080h` at 32 bits and at 16 `0410h` under
  XP, `03EFh` under Windows 98 (traced, gsys-ovl). The TNT drivers write
  the same to KEY `680240h` with OVERLAY bit 4 (29.57 on the TNT2
  `FF008080h`).
- Formats: YUY2 and UYVY. nouveau offers NV12 only on NV17 and later; it
  lists NV15 (chipset `15h`) among the packed-only chips. Linux 71.86 takes
  YV12 and I420 on NV10 and NV15 but hands PVIDEO packed YUY2 (FORMAT bit 0
  clear, no UVPLANE write); no driver traced sets bit 0 (gsys-lx-xv).
  Windows 98 (3.68, 5.32, 71.84) and XP (6.50, 71.89) do the same with a
  DirectDraw YV12 overlay: FORMAT `00010100h`, a 256-byte packed pitch for
  128 pixels (gsys-desk).
- Double-scan modes: drivers double the destination Y coordinates and
  height before computing POINT_OUT, SIZE_OUT and DT_DY.
- Two-head chips route the overlay with PCRTC ENGINE_CTRL bit 12; NV15
  has one head.
- NVIDIA's drivers initialise PVIDEO with LUMINANCE and CHROMINANCE
  `1000h`, SIZE_IN `FFFFFFFFh`, POINT_IN 0, DS_DX and DT_DY `00100000h`
  (1.0), SIZE_OUT 0, and on restore LIMIT `01FFFFFFh` and FORMAT,
  COLOR_KEY and INTR_EN 0. Under nvdisp's gsys-ovl, XP 71.89 programs a
  buffer as COLOR_KEY, OFFSET_BUFF, SIZE_IN, POINT_IN, DS_DX, DT_DY,
  POINT_OUT, SIZE_OUT, FORMAT (YUY2, key), INTR_EN, BASE, LIMIT, then
  STOP 0 and BUFFER, alternating buffers 0 and 1; a 128×96 source at 2×
  takes DS_DX `7F7F7h`, DT_DY `7F547h` and POINT_IN `FFFC0000h`
  (traced).

## Scanout start, flips and vblank

### Start address

In extended modes write the byte address of the visible page to PCRTC
START (`MMIO 600800h`). It must be a multiple of 4. For a sub-DWORD
horizontal offset, Haiku puts `(start & 3) << 1` into `AR13`. With
CONFIG (`MMIO 600804h`) = 2 a START written during blanking is sampled
before the next active line, so the new page is shown from its first
line. The exact latch point in each mode is not documented.

```text
 time ------------------------------------------------------------------>
 scanout   .. active (buffer A) ..|blank|..... active (buffer B) ....|blank|
                                        ^ HSYNC mode samples START here
 CPU       START = B written anywhere in the blank before this point
```

### Vblank interrupt

PCRTC INTR_0 (`MMIO 600100h`) bit 0 is set at vertical blank. With
INTR_EN_0 bit 0 set it raises PMC_INTR bit 24 and, with PMC_INTR_EN bit
0, the PCI interrupt. Write 1 to clear it. RASTER (`MMIO 600808h`) shows
the current line and, in bit 16, whether the CRTC is in vertical blank.

NVIDIA's Windows 98 DirectDraw driver (45.23) queues a flip and writes
`CR13`, `CR19` and START from the vblank interrupt handler, before it
acknowledges INTR_0, so a START written just after the interrupt must
reach the next frame. Their Direct3D path (45.23) and XP 71.89 write
`CR13`, `CR19` and START at once from a software-method handler, with
CONFIG already 2 and no wait.

Windows 98 5.32 takes DirectDraw flips as software methods `300h`–`30Ch`
of its flip object (`nvcore` `sub_C002CA8F`). A flip with format bits
30:20 = 1 (no vsync) sets CONFIG 2 and writes START at once. Any other
sets CONFIG 1 and queues a callback that the vblank handler runs: it
writes the flip notifier, sets PGRAPH `40071Ch` bit 1 and writes START.
Freeing the object unlinks a queued callback (`sub_C00193CC`), so the
flip never happens. DirectDraw's release of a flip chain whose front is
not the GDI buffer queues the flip back to it and frees the object before
the next vblank (traced in gsys-flip on NV15: the object's RAMHT entry
is cleared an eighth of a frame after the flip to `0` is queued). The
display stays on the last back buffer at `8B4000h`; the release also
frees that buffer's tile region, so it scans as linear stripes, and GDI
draws unseen at `0`. A real board does the same unless a vblank falls in
that gap. 5.32's flip status (`nvdd32` `sub_B00C1290`) also reports a
vsync flip done at once unless a capability bit is set, so it cannot
tell when the flip is made: gsys-flip flips back to the first buffer
itself and waits for two vertical blanks after each flip.

### Tiled framebuffer

To show a tiled framebuffer, program a PFB tile region for it, set CONFIG
bit 1 and write START. For example, a page at `VRAM 168000h` with pitch
`0800h` uses one tile region at `MMIO 100240h` followed by CONFIG 2 and
START `168000h`. For a 600-line page the region is base `80168000h` (bit
31 enables it), limit `00293FFFh` (`168000h` + 600 × `800h` − 1) and pitch
`00000800h`. The [bus chapter](nvidia-nv15-bus.md) gives the tile region
format and masks. Program PGRAPH's tile regions with the same values so
that drawing and scanout agree.

## FIFO arbitration

The CRTC fetches pixels into a FIFO in bursts of `CR1B` size and requests
a refill when the FIFO falls to the `CR20` low-water mark. nouveau's
NV10-class calculation (single head) is:

```text
 fill   = MCLK_kHz * width / 8         drain = PCLK_kHz * bpp / 8
 fifo   = 1024 bytes                   burst_lat = 80
 mclks  = 18 + (type == 0 ? 2 : 1) * width / 32
 fill_lat  = mclks*10^6/MCLK_kHz + 9*10^6/NVCLK_kHz + 4*10^6/PCLK_kHz
 extra_lat = (4*page_miss + mclks + (bpp == 32 ? 8 : 4)) * 10^6 / MCLK_kHz
 burst  = min(1024, (1 + fifo - extra_lat*drain/10^6)
                    * (fill/1000) / ((fill - drain)/1000))
 burst  = largest power of two <= min(burst, burst_lat*fill/10^6)
 min_lwm = (fill_lat + extra_lat) * drain / 10^6 + 1
 max_lwm = fifo - burst + fill_lat*drain/10^6 + burst*drain/fill
 lwm    = min_lwm + 10 * (max_lwm - min_lwm) / 100
 CR1B = log2(burst) - 4                CR20 = lwm / 8
```

All divisions truncate. nouveau (`nv04_update_arb`) and xf86-video-nv
(`nv10UpdateArbitrationSettings`) read the inputs from the same places:

| Input | Read from | Notes |
| --- | --- | --- |
| `MCLK_kHz`, `NVCLK_kHz` | MPLL `MMIO 680504h`, NVPLL `MMIO 680500h` | Decoded with the crystal from strap bit 6 ([PLLs](#plls)). |
| `PCLK_kHz`, `bpp` | The new mode | |
| `type` | PFB CFG0 `MMIO 100200h` bit 0 | 1 = DDR. POST loads CFG0 from the ROM's memory table. |
| `width` | STRAPS `MMIO 101000h` bit 4: 1 = 128, 0 = 64 | NVIDIA's NV4 reference names this strap RAM_WIDTH. On NV10-class chips envytools places the board's RAMCFG index in bits 5:2, so bit 4 gives the bus width only if the board follows the NV4 wiring. The memory controller's own width is CFG0 bits 5:4 ([bus chapter](nvidia-nv15-bus.md#cfg0)); neither Linux driver reads it here, but NVIDIA's drivers do (below). |
| `page_miss` | PFB CFG1 `MMIO 100204h` bits 7:4, plus bit 31 | CFG1 is undocumented before NV20 and POST does not write it, so drivers get its reset value (unknown). For the nForce IGPs nouveau uses fixed values instead: page_miss 10, width 64, latency 3. NVIDIA's drivers never read CFG1. |
| latency | CFG1 bits 3:0 | Read, but unused by this calculation. |

xf86-video-nv runs its own simulation (`nv10CalcArbitration`) on these
inputs with the same register encoding.

NVIDIA's drivers (45.23 XP miniport; traces of 45.23, 71.84 and 71.89)
run the search that `nv10CalcArbitration` follows: a 1024-byte FIFO, a
first burst of 512 bytes, and a low-water mark of at least
1024 − burst + 8. They take the width from CFG0 bits 5:4 (`01b` = 128
bits, otherwise 64), not from the strap, and write `CR20` = lwm / 8,
then `CR1B` = log2(burst) − 4. Every traced mode (640×480 to 800×600,
16 and 32 bpp, 31.5–84 MHz) gets burst 512 and lwm 520: `CR1B` = `05h`,
`CR20` = `41h`. When the search fails they write `CR20` = `72h` and
`CR1B` = `05h`.

## Programming sequences

### Mode set

```text
 driver                                     VGA registers       PRAMDAC, PCRTC
 ------                                     -------------       --------------
 CR1F = 57h ------------------------------> unlocked
 SR00 = 01h, SR01 = 21h ------------------> screen off
 CR11 bit 7 = 0 --------------------------> CR00-CR07 open
 VPLL, then PLL_COEFF_SELECT ---------------------------------> pixel clock
 MISC, SR02-SR04 -------------------------> polarity, memory
 CR00-CR18, GR00-GR08, AR00-AR14 ---------> VGA timing
 CR19 CR1A CR25 CR28 CR2D CR41 CR39 ------> depth, overflow
 CR1B, CR20 ------------------------------> scanout FIFO
 GENERAL_CONTROL ---------------------------------------------> 565, 8-bit DAC
 CURSOR_CONFIG, 830h, 834h, CURSYNC --------------------------> cursor off
 CONFIG = 2, START = page ------------------------------------> scanout address
 palette via 3C6h, 3C8h, 3C9h ------------> identity ramp
 SR01 = 01h, SR00 = 03h, CR17, CR1A ------> picture, syncs
 INTR_0 = 1, INTR_EN_0 = 1 -----------------------------------> vblank IRQ
```

### Worked example: 640×480, 16 bpp, 60 Hz

The mode is the VESA 640×480 timing: 25.175 MHz, horizontal 640/656/752/
800 pixels, vertical 480/490/492/525 lines, both syncs negative. The
framebuffer is RGB565 at `VRAM 000000h` with a 1280-byte pitch (a multiple
of 64, as nouveau requires). The CRTC values follow nouveau's conversion:

```text
 HT  = 800/8 - 5 = 95 (5Fh)     HDE = 640/8 - 1 = 79 (4Fh)
 HBS = 79 (4Fh)                 HBE = 800/8 - 1 = 99 (63h)
 HRS = 656/8 + 1 = 83 (53h)     HRE = 752/8 + 1 = 95 (5Fh)
 VT  = 525 - 2 = 523 (20Bh)     VDE = 480 - 1 = 479 (1DFh)
 VBS = 479 (1DFh)               VBE = 525 - 1 = 524 (20Ch)
 VRS = 490 - 1 = 489 (1E9h)     VRE = 492 - 1 = 491 (1EBh)
 offset = 1280 / 8 = 160 (A0h)
```

xf86-video-nv uses `HRS = hsync_start/8 - 1` and Haiku uses
`hsync_start/8`; the other fields agree.

The pixel clock uses the board BMP's VCO range (250–500 MHz) and M 7–13:
P = 4 gives a VCO of 402.8 MHz, and the closest result is M = 7, N = 209:
13.5 × 209 / 7 = 403.07 MHz, divided by 16 = 25.192 MHz (0.07 % high).
xf86-video-nv's 128–350 MHz VCO window gives M = 12, N = 179, P = 3
(`0003B30Ch`, 25.172 MHz) instead.

The FIFO values are NVIDIA's: burst 512 and lwm 520, the result their
calculation gives every traced mode, all of which drain faster than this
one. nouveau's formula, with NVPLL 200 MHz and MPLL 166 MHz (the GeForce2
GTS nominal clocks), width 128, CFG0 bit 0 clear and CFG1 `00000020h`
(page_miss 2), gives burst 128 and lwm 118 (`CR1B` = `03h`, `CR20` =
`0Eh`) instead. Any page_miss from 0 to 16 and either memory type still
gives it burst 128 and `CR20` between `0Eh` and `10h`; width 64 gives
burst 64 (`CR1B` = `02h`) and `CR20` between `0Eh` and `11h`.

| Step | Register | Value | Purpose |
| --- | --- | --- | --- |
| 1 | `CR1F` (port `3D4h` = `1Fh`, `3D5h`) | `57h` | Unlock extensions |
| 2 | `SR00` | `01h` | Hold the sequencer |
| 3 | `SR01` | `21h` | 8-dot clock, screen off |
| 4 | `CR11` | `2Bh` | Clears bit 7 so `CR00`–`CR07` accept writes |
| 5 | `MMIO 680508h` VPLL | `0004D107h` | M 7, N 209, P 4; two-half write, see [PLLs](#plls) |
| 6 | `MMIO 68050Ch` | `10000700h` | PLLs from registers, VCLK_DB2 |
| 7 | MISC (`3C2h`) | `EFh` | Colour ports, RAM on, negative syncs, clock select 3 as xf86-video-nv writes it. Step 6 set PLL_COEFF_SELECT bit 9, so the VPLL drives the pixel clock whatever bits 3:2 hold; nouveau writes `E3h` ([pixel clock source](#pixel-clock-source)) |
| 8 | `SR02`, `SR03`, `SR04` | `0Fh`, `00h`, `0Eh` | Planes, font, chain 4 |
| 9 | `CR00`–`CR08` | `5F 4F 4F 83 53 9F 0B 3E 00` | Horizontal timing, overflow |
| 10 | `CR09`–`CR10` | `40 00 00 00 00 00 00 E9` | Max scan line, start 0, VRS |
| 11 | `CR11`–`CR18` | `2B DF A0 00 DF 0C 43 FF` | VRE, VDE, offset, VBS, VBE, mode (sync off), line compare off |
| 12 | `GR00`–`GR08` | `00 00 00 00 00 40 05 0F FF` | Graphics mode, 64 KiB map |
| 13 | `AR00`–`AR0F`, `AR10`–`AR14` | `00`–`0F`, `01 00 0F 00 00` | Identity, graphics |
| 14 | Port `3C0h` after reading `3DAh` | `20h` | PAS = 1, display on |
| 15 | `CR19`, `CR1A`, `CR25` | `00h`, `04h`, `10h` | Offset high, large-screen off, HBE bit 6 |
| 16 | `CR28`, `CR2D`, `CR41`, `CR39` | `02h`, `00h`, `00h`, `FFh` | 16 bpp, no overflow, interlace off (NVIDIA's drivers also set `CR2D` bit 4) |
| 17 | `CR20`, `CR1B` | `41h`, `05h` | lwm 520 bytes / 8 = 65; burst 512, as NVIDIA's drivers write them |
| 18 | `CR1C` | read, clear bit 5 | As drivers do |
| 19 | `MMIO 680600h` | `00101130h` | RGB565, 8-bit DAC, PIXMIX, VGA_STATE_SEL |
| 20 | `MMIO 600810h` | `02000100h` | 32×32 16-bit VRAM cursor format (off) |
| 21 | `MMIO 600830h`, `600834h` | `000001DDh`, `000001DFh` | Vertical display − 3, − 1 |
| 22 | `MMIO 680404h` | set bit 25 | Cursor updates in retrace |
| 23 | `MMIO 600804h` | `00000002h` | HSYNC start-address mode |
| 24 | `MMIO 600800h` | `00000000h` | Page at `VRAM 000000h` |
| 25 | `3C6h`; `3C8h`; `3C9h` × 768 | `FFh`; `00h`; entry i = i, i, i | Identity ramp |
| 26 | `SR01`, `SR00` | `01h`, `03h` | Screen on, run |
| 27 | `CR17` | `C3h` | Sync enable |
| 28 | `MMIO 600100h`, `600140h` | `1`, `1` | Clear stale vblank, enable |
| 29 | PMC_ENABLE bit 24, PMC_INTR_EN bit 0 | set | Route the interrupt ([bus chapter](nvidia-nv15-bus.md)) |
| 30 | `CR1F` | `99h` | Lock (optional) |

Check the result: the CRTC fields decode back to 800 × 525 total and
640 × 480 visible. The line rate is 25.192 MHz / 800 = 31.49 kHz and the
frame rate 59.98 Hz. RASTER counts lines 0–524 and sets bit 16 during the
vertical blank. `MMIO 600100h` bit 0 sets once per frame.

### Cursor setup

```text
 driver                                     VRAM, CRTC          PCRTC, PRAMDAC
 ------                                     ----------          --------------
 image to VRAM 100000h through BAR1 ------> 32x32 ARGB1555
 CR30 = 88h, CR31 = 00h, CR2F = 00h ------> address, VRAM
 CURSOR 60080Ch = 00100000h ----------------------------------> address
 CURSOR_CONFIG = 02000100h -----------------------------------> 32x32, 16-bit
 CU_START_POS 680300h = 00320064h ----------------------------> x 100, y 50
 CR31 = 01h ------------------------------> cursor on
```

Row `r` of the image is at `VRAM 100000h + 64r`. Pixel `8000h | rgb555`
is opaque, `0000h` transparent and `7FFFh` inverts the screen. For a 64 ×
64 32-bit cursor use `04011100h` and 16 KiB of ARGB8888 data. Negative
positions are allowed: `CU_START_POS = 0FFF0FF8h` places the image at
x = −8, y = −1.

### Overlay setup

The example shows a 320 × 240 YUY2 frame at `VRAM 200000h` (pitch 640)
scaled to 480 × 360 at (80, 60) on the 640×480 RGB565 desktop, keyed on
magenta `F81Fh`.

| Step | MMIO | Value | Purpose |
| --- | --- | --- | --- |
| 1 | `000200h` PMC_ENABLE | set bit 28 | Enable PVIDEO |
| 2 | `008910h`, `008914h` | `00001000h` | Brightness 0, contrast 1.0 |
| 3 | `008918h`, `00891Ch` | `00001000h` | Saturation 1.0, hue 0 |
| 4 | `008B00h` | `0000F81Fh` | Colour key |
| 5 | `008900h`, `008908h` | `00000000h`, `01FFFFFFh` | Base, limit |
| 6 | `008920h` | `00200000h` | Source offset |
| 7 | `008928h`, `008930h` | `00F00140h`, `00000000h` | 320 × 240 from (0, 0) |
| 8 | `008938h`, `008940h` | `000AAAAAh`, `000AAAAAh` | (320 << 20) / 480, (240 << 20) / 360 |
| 9 | `008948h`, `008950h` | `003C0050h`, `016801E0h` | At (80, 60), 480 × 360 |
| 10 | `008958h` | `00110280h` | Pitch 640, YUY2, colour key |
| 11 | `008140h` | `00000011h` | Both completion interrupts |
| 12 | `008704h`, `008700h` | `00000000h`, `00000001h` | Clear STOP, queue buffer 0 |

Fill the screen rectangle with `F81Fh` so that the overlay shows. For the
next frame write the image to a second buffer (for example
`VRAM 225800h`), program the buffer 1 registers (+4), and write
BUFFER = `10h`. When INTR bit 0 rises, buffer 0 is free: write
`008100h = 1` and reuse it. Write STOP = 1 to hide the overlay.

```text
 driver                         PVIDEO                     scanout
 ------                         ------                     -------
 fill buffer 1, regs +4 ------> bank 1 programmed
 BUFFER = 10h ----------------> buffer 1 queued
                                switch at vblank --------> buffer 1 shown
 IRQ: INTR bit 0 <------------- buffer 0 finished
 008100h = 01h ---------------> acknowledged; refill buffer 0
```

### Page flip

```text
 driver                         PGRAPH                     PCRTC
 ------                         ------                     -----
 draw next frame into B ------> render
 wait for notifier or idle <--- retired
 START 600800h = B --------------------------------------> held until latch
 wait for INTR_0 bit 0 <---------------------------------- vertical blank
 then RASTER bit 16 clear <------------------------------- B scanned from line 0
 600100h = 1; A is free ---------------------------------> acknowledged
```

Waiting for the vblank interrupt and then for the end of that blank is
safe whatever the exact latch point. PGRAPH can also hold drawing until a
flip with its flip index registers; see the
[PGRAPH chapter](nvidia-nv15-pgraph.md).

### Monitor detection

INP0 bit 4 is the output of a comparator on the DAC's analog output.
nouveau's comment: when the level triggers it, the sense is low. With the
pixel mask at 0 every pixel shows palette entry 0, so the level follows
that entry. nouveau's analog probe (`nv04_dac_detect`, head A) relies on
this:

1. Set `CR17` bit 7, clear `SR01` bit 5, and clear TEST_CONTROL bit 16
   (DAC powered); wait 10 ms.
2. Clear `CR28` bits 7 and 1:0 (VGA format, not slaved) and `CR1A`
   bits 7:6 (syncs on).
3. Set the pixel mask to 0. In GENERAL_CONTROL clear bits 20 (6-bit
   palette) and 17 (termination) and set PIXMIX (bits 5:4).
4. For blue from `08h` to `17h`: write entry 0 as (0, 0, blue) and take
   sample pairs until both samples agree, at most 10 pairs.
5. One sample: wait for INP1 bit 0 to read 0, then 1, then 0 (each wait
   times out after 10 ms), wait 100 µs, then read INP0 bit 4 every 100 µs
   until two reads agree; after 20 disagreements the sample is low.
6. If a level gives low (or no agreeing pair), stop: no monitor. If blue
   reaches `18h` with the sense high throughout, a monitor is present.
7. Restore every register.

So a model of a connected monitor returns 1 for entry 0 = (0, 0, `08h`–
`17h`), and a model of an open output returns 0 from some blue level
below `18h`. INP1 bit 0 must toggle, or every wait times out. The trigger
level and which channels the comparator watches are not documented.

nouveau uses TEST_CONTROL instead only on two-head chips other than NV11
(`nv_gf4_disp_arch`; `nv_two_heads` excludes device IDs `015xh`). It
writes TESTPOINT_DATA with bit 31 and a test level (default `140h` per
channel), sets TEST_CONTROL bit 12, waits 5 ms and reports a load when
bit 28 reads 1. NV15 uses the INP0 probe.

NVIDIA's XP resource manager (45.23) contains the same INP0 probe:
entry 0 = (0, 0, `08h`–`17h`), pixel mask 0, GENERAL bit 20 cleared and
bits 5:4 set (bit 17 left alone), `CR28` bits 7 and 1:0 and `CR1A` bits
7:6 cleared. A sample waits for INP1 bit 0 to read 0, 1, then 0, and then
reads INP0 bit 4 until two reads agree, polling every 100 µs at most 334
times per step. Each level takes up to six sample pairs; the scan stops
at the first low sample or timeout. It also contains a TESTPOINT_DATA
probe. No traced boot runs either probe: the drivers only write
TEST_CONTROL 0, or `00010000h` (DAC power-down) to blank the display.

## Verify

`tests/video/nv4_bios_smoke.py --nv15` with one of these flags boots the
real VBIOS and checks one display interface:

| Flag | Checks |
| --- | --- |
| `--vblank-irq` | PCRTC vblank interrupt, PMC routing and acknowledgement |
| `--raster-status` | RASTER tracks vertical blank |
| `--scanout-start` | START changes the visible framebuffer |
| `--scanout-hsync` | START in HSYNC mode (CONFIG = 2) |
| `--celsius-deferred-flip --celsius-hsync-flip` | A START written after retrace begins reaches the next frame |
| `--rgb555-scanout` | GENERAL bit 12 clear selects RGB555 |
| `--dac-alias` | PRMDIO reaches the VGA palette |
| `--dac-width` | GENERAL bit 20 gives 8-bit palette data |
| `--nv10-cursor` | 16-bit VRAM cursor through `CR31` and CURSOR_CONFIG |
| `--pvideo` | YUYV and UYVY overlay, colour key, scaling, buffer flip and STOP |
| `--pvideo-irq` | Buffer retirement, masked interrupt, W1C acknowledgement |
| `--ddc` | CRTC byte writes through PRMCIO and an ACK from the EDID at `50h` |
| `--tiled-scanout` | Scanout through a PFB tile region |

The display model is in [`vid_nv_vga.c`](../../src/video/nvidia/vid_nv_vga.c), [`vid_nv_pcrtc.c`](../../src/video/nvidia/vid_nv_pcrtc.c),
[`vid_nv_pramdac.c`](../../src/video/nvidia/vid_nv_pramdac.c), [`vid_nv_cursor.c`](../../src/video/nvidia/vid_nv_cursor.c) and
[`vid_nv_pvideo.c`](../../src/video/nvidia/vid_nv_pvideo.c) on top
of the shared [SVGA core](../../src/video/vid_svga.c).

## Model choices

The emulator makes these choices where no NV15 measurement exists:

- Pixel clock: VPLL at the crystal × N / (M × 2^P) when `MISC` bit 3 is set,
  otherwise the VGA clocks. PLL_COEFF_SELECT is ignored. Strap bit 6 picks
  the crystal, 14.318 MHz set and 13.5 MHz clear, for every PLL, PTIMER
  included; the boards' straps leave it clear (13.5 MHz), and an override
  can set it. Before, the crystal was fixed per chip. The PLL registers keep
  all 32 bits.
  This differs from the driver rule in [pixel clock
  source](#pixel-clock-source): nouveau's MISC `E3h` gets 25.175 MHz here.
  NVIDIA's drivers pair the VPLL with clock select 2, so they get the
  VPLL under either rule.
- Start address: in an extended pixel format (`CR28` bits 1:0 not 0) any
  non-zero CONFIG makes START the whole scanout address; with CONFIG = 0,
  and in every VGA mode, the start comes from `CR0C`/`CR0D`, `CR19` bits
  4:0, `CR2D` bits 6:5 and `CR08`'s byte pan. CONFIG keeps bits 1:0 on
  NV10 and NV15 (bits 2:0 on the TNT and TNT2). In HSYNC mode the display
  start latches before the first active line, and the host renderer
  synchronizes the latched buffer at that point. Otherwise it latches at
  vertical sync start.
- Vblank: INTR_0 bit 0 is set on the first line after the vertical display
  end, only while PMC_ENABLE bit 24 is set. PVIDEO latches at the same
  point.
- RASTER returns the line in bits 10:0 and sets bit 16 from vertical blank
  start to vertical blank end. `MMIO 600868h` returns the line in bits 15:0
  and the dot within the line in bits 31:16 (nouveau's rgpos, all chips).
  `680404h` (CURSYNC) is storage; the cursor already updates once a frame.
  `600830h` and `600834h` read 0 and ignore writes.
- Timing: `CR25` and `CR2D` extend the VGA timings, and `CR19` and `CR2D`
  the start address and offset (`crtc_timing_extensions`), as on NV4 to
  NV10. The ASUS V7700 BIOS (2.15.01.13) writes `CR25` = `15h` in its
  1280×1024 VBE modes (`106h`, `107h`, `11Ah`), `CR25` = `0Fh` and `CR2D` =
  `01h` in its 1600×1200 modes (`145h`, `146h`), and the offset's bits
  10:8 to `CR19` (`20h` at 1024×768×16, `40h` at 1024×768×32), as the
  GeForce 256's does (VBE probe under `NV4_TRACE=1`, the CRTC state at each
  mode set). Without the extensions those modes drew 1280×200 and
  1600×176. The start address bits are NV4's, not traced from this BIOS.
  `CR39` other than `FFh` interlaces (reset `FFh`): each field scans half
  the frame's vertical timings, the odd field a row on. `CR41` is stored
  but not applied; no NVIDIA driver traced writes it.
  `CR28` sets the depth.
- `CR1F` locks `CR19` and up against writes unless it was last written
  `57h`, and reads 3 after `57h`, 1 after `75h` and 0 after anything else
  ([Lock](#lock)). Reads are not locked: what a locked read returns is not
  documented. The power-on state is not documented either; the model
  starts unlocked. Before, `CR1F` locked nothing and read back the last
  value written (`greg-vga-cr1f-lock`).
  `CR1B`, `CR1C`, `CR20`, `CR21`, `CR27`, `CR2B`, `CR2C` and `CR3A`–`CR3C`
  are plain storage: all 8 bits read back. `CR24` bit 7 reads the attribute
  flip-flop and `CR26` the attribute index with PAS (envytools); `CR24`'s
  other bits read back. `CR22` reads back too: its latch byte is unknown.
  `CR1D`/`CR1E` bank the VGA window in 32 KiB units in
  chain-4 and planar modes alike (`vga_bank_planar_32k`): the ASUS V7700 BIOS steps them by 2 for each 64 KB window in
  its planar VBE modes (`102h`, `104h`, `106h`) as in its packed ones (VBE probe under `NV4_TRACE=1`). With 8 KiB units
  in planar modes, mode `104h` lost its bottom part.
- The MMIO aliases decode the whole ranges `MMIO 0C03C0h`–`0C03CFh`,
  `MMIO 6013B0h`–`6013DFh` and `MMIO 6813C6h`–`6813C9h` to the port with the same
  low 12 bits, including the `MISC` bit 0 colour/mono check. PRMVGA,
  `MMIO 0A0000h`–`0BFFFFh`, is the VGA memory window a byte at a time, as
  PRMFB on the RIVA 128 (envytools' MMIO map); before, it was not decoded
  and read 0 (`greg-vga-bar0-window`).
- GENERAL_CONTROL keeps the mask `201F1130h`. Bit 20 selects the 8-bit
  DAC and bit 12 selects RGB565 when `CR28` = 2. Bit 4 passes 15-, 16-
  and 32-bit pixels through the palette (NV3 to NV5 keep no bit 5: mask
  `11131113h`). Model choices: bit 4 alone decides (drivers write both or
  neither, and 3.68 writes back the one it read); the overlay and cursor go on top after the palette, the overlay's
  key as the palette shows it; an identity shows 15- and 16-bit pixels as
  the svga core's tables do, within one level of the widened component.
- The flat-panel registers keep their documented fields (FP_TG_CONTROL
  mask `31100333h`, FP_DEBUG_0 mask `11101191h`); scanout is analog.
- Registers whose effect is left out keep what is written: FP_DITHER,
  FP_CHKSUM, FP_TST_CTRL, FP_MARGIN_COLOR and FP_DEBUG_1-3, the TV block
  `680700h`–`68073Ch` (29.57's `initDac` sets `680714h` bits 31:30, no
  source names it), PLL_SETUP_CONTROL, TESTPOINT_DATA (mask `BFFFFFFFh`),
  PCRTC `830h`/`834h` and PVIDEO `8088h`/`808Ch`, which NVIDIA's drivers
  update by read-modify-write in every mode set. Before, they read 0.
- PCRTC GPIO (`600818h`) keeps every bit on NV15 and drives nothing; on
  NV10 the address reaches CURSOR_CONFIG, as nouveau says, so a write there
  also sets the cursor's double scan (bit 4) and width (bit 16). The drivers
  write it only with the cursor off and rewrite CURSOR_CONFIG before they
  enable it. Before, it read 0 on both.
- Cursor: drawn for images in VRAM (CURSOR_CONFIG bit 8), 32 or 64 pixels
  wide (bit 16) and high (bit 26), as 16-bit ARGB1555 or, on NV15, 32-bit
  premultiplied ARGB8888 (bit 12) on both chips (71.89 draws NV10's colour
  pointers so); bit 28 is ignored.
  It is enabled by CURSOR_CONFIG bit 0 or `CR31` bit 0, and double-scanned
  ([Hardware cursor](#hardware-cursor)) by CURSOR_CONFIG bit 4 or `CR31`
  bit 1, each row on two lines from twice the position's line; before,
  both bits were ignored. Where the svga core draws a 320-wide mode on 400
  lines or more twice as wide, the cursor and the overlay cover two columns
  a pixel from twice their X; before, XP's pointer in 320×240 showed half
  way across and half as wide. The address is `MMIO 60080Ch`'s with bit 0
  cleared; a `CR2F` or `CR30` write replaces it with the CRTC address
  (`CR31` alone leaves it). A 16-bit pixel with A = 0 XORs its colour onto
  the screen (`0000h` transparent, `7FFFh` inverts), as on NV4; drawn transparent,
  Windows' I-beam was invisible under every XP and Windows 98 driver
  above. The position keeps `0FFF0FFFh` and each half is sign-extended from 12 bits.
- PVIDEO draws packed YUV. Planar format bit 0 bypasses overlay drawing.
  A buffer's completion bit rises after it has been scanned, at the vblank
  that ends its first frame. Sampling is nearest-neighbour. POINT_IN is
  12.4 with Y signed, a row before the first held at it; three unsigned
  fraction bits had put 71.89's `FFFC0000h` 8191 lines down, and XP's
  progressive overlay was not drawn. The key
  is compared with the 24-bit RGB value of the rendered pixel. Colour
  conversion uses BT.601 or BT.709 integer coefficients after applying
  contrast and brightness to Y and the CHROMINANCE rotation to U and V.
  STOP bit 0 or bit 4 ends the buffers BUFFER shows, in use or queued, at
  the next vblank with their INTR bits and hides the overlay then; with
  none it hides at once. BUFFER reads the queued bits plus the bit
  of the buffer on screen. Clearing PMC_ENABLE bit 28 resets PVIDEO with
  LIMIT = VRAM size − 1 and LUMINANCE = CHROMINANCE = `1000h`.
- Load detection: INP0 bit 4 comes from the shared SVGA core. It reads 1
  while palette entry 0 has every component below `26h` and their sum
  below `4Eh`, else 0, so nouveau's probe always finds a monitor. The
  pixel mask and DAC width are not considered.
- TEST_CONTROL keeps bits 12 and 16. Bit 16 powers the DAC down: the
  screen goes black as with the syncs off, which NVIDIA's drivers use for
  standby and to turn the DAC off (29.57 `dacDisableDac`,
  `mcPowerEnterL1`; 71.84 traced). Bit 28 reads 0: the test-level
  comparator is not modelled. Before, TEST_CONTROL read 0 and the picture
  stayed.
- DDC: an EDID monitor sits on the `CR3F`/`CR3E` bus at `50h`. The
  `CR37`/`CR36` bus has no device. PMC_ENABLE bit 0 is not required.
  `CR3E` and `CR36` read only bits 2 and 3.

## Open hardware checks

| Area | Evidence needed |
| --- | --- |
| Reset values | Physical reset values of the extended CRTC, PCRTC, PRAMDAC and PVIDEO registers. |
| Start address | Meaning of CONFIG bits 0 and 1, whether `CR0C`/`CR0D`/`CR19` add to START, and the START latch point in each mode; whether a VBE mode the BIOS sets while a driver left CONFIG 1 (XP's full-screen DOS box) scans out from START. |
| Raster and vblank | Whether RASTER bit 11 exists (NVIDIA's drivers mask 10:0), whether `600868h` exists on NV15, and the line on which INTR_0 bit 0 sets. |
| Pixel clock | That `MISC` bits 3:2 have no effect while PLL_COEFF_SELECT bit 9 is set (Linux drivers imply it; NVIDIA's always select 2), and the clocks for selects 2 and 3 while it is clear; the meaning of VCLK_DB2; the VPLL VCO limits (NVIDIA's drivers use 252–418.5 MHz and M = 1); the board's crystal strap. |
| DAC and palette | GENERAL_CONTROL bits 5:4 at 1 and 2, and bits 8, 16–19, 24, 28 and 29; `CR1A` bit 1 against GENERAL bit 20; whether the overlay and the cursor pass through the palette. |
| Extended CRTC | The effect of `CR1A` bit 2 (envytools says it shifts the row offset); `CR1C`; `CR21` bits 7:3 (the shadow registers) and whether bits 2 and 0 read CONFIG; offset bit 11 location; `CR35`, which the VBIOS init script writes; whether `CR1F` reads 0, 1 and 3 as NVIDIA's drivers expect; read-back and reset values of `CR2B`, `CR2C` and `CR3A`; `CR3D`, `CR4A`, `MMIO 008088h` and `00808Ch`; what `CR22` (MEM_LATCH) returns: envytools names it only, and the model returns the value written. |
| Cursor | Legacy cursor address precedence between `CR2F`–`CR31` and `60080Ch`; XOR of 16-bit A = 0 pixels; 32-bit alpha mode and CURSOR_CONFIG bit 28; 64 × 64 16-bit cursors on NV15; CURSYNC timing; whether `CR31` bit 1 alone double-scans a GeForce cursor (71.89 relies on it, nouveau also sets CURSOR_CONFIG bit 4); where the image comes from with CURSOR_CONFIG bit 8 clear (instance memory, as with `CR30` bit 7 clear). envytools names the bit, nouveau always sets it (ADDRESS_SPACE_PNVM), and NVIDIA's 45.23 and 71.86 drivers take it from their caller. The model draws no cursor with it clear. |
| Flat panel | FP_TG_CONTROL bit 13 and whether the flat-panel registers affect an analog-only board. |
| GPIO, DAC clock | Whether GPIO_EXT (`60081Ch`) and DACCLK (`68052Ch`) exist on NV10 and NV15, and what they read. |
| DDC | The secondary connector and DDC: what sits on `CR37`/`CR36` on the TVR board, and whether PMC_ENABLE bit 0 gates the buses. |
| Overlay | Interrupt timing and completion semantics, STOP bit 4, POINT_IN bit 16 (29.57 never sets it) and a Y before the first row, colour-key comparison format, filtering, BASE versus OFFSET_BUFF versus LIMIT, and the conversion coefficients. FORMAT bit 0 (planar, with the UVPLANE registers): envytools' `nv10_pvideo.xml` names the bits, but nouveau, xf86-video-nv and the traced NVIDIA drivers send packed formats only, so nothing shows how a planar buffer is read; the model shows no overlay for it, and `7A-planar` checks only that the RM takes the kick. |
| FIFO | `CR1B` and `CR20` field widths on NV15 and the effect of underflow; CFG1's reset value and meaning on NV15 (only the Linux calculations read it). |
| Load detection | The INP0 bit 4 trigger level, which channels it compares and how termination moves it; whether TEST_CONTROL bit 28 and TESTPOINT_DATA work on NV15. |
| Engine enable | What PMC_ENABLE bit 24 does to scanout besides the interrupt. |
| VGA retrace interrupt | Whether the VGA vertical retrace interrupt (`CR11` bit 5 clear enables it, bit 4 clears it, INP0 bit 7 shows it pending) works and reaches PCI INTA. Only the IBM VGA definition describes it; the model never raises it. |
| Kept words | What PCRTC `830h`/`834h`, PLL_SETUP_CONTROL (`680510h`) and the TV block `680704h`–`68071Ch` do on NV15; 29.57's `initDac` sets `680714h` bits 31:30 on both heads, which no public source names. Searched: envytools rnndb, nouveau nvreg.h, xf86-video-nv, Haiku nv_macros.h. |
| GPIO | Which bits of `600818h` exist on NV15, which are inputs, and what bit 16 drives; whether NV10 aliases it to CURSOR_CONFIG as nouveau says (NVIDIA's drivers write it there only with the cursor off, before a full CURSOR_CONFIG write, which fits). |
| Interlace | `CR39` behaviour on NV15. |

## Sources

- [envytools PRAMDAC rnndb](https://github.com/envytools/envytools/blob/master/rnndb/display/nv3_pramdac.xml) — PLL layout, PLL_CONTROL bits per chip, GENERAL_CONTROL, FP registers, PRMDIO mapping.
- [envytools PCRTC rnndb](https://github.com/envytools/envytools/blob/master/rnndb/display/nv3_pcrtc.xml) — PCRTC and PRMCIO ranges, INTR and INTR_EN.
- [envytools PRMVIO rnndb](https://github.com/envytools/envytools/blob/master/rnndb/display/nv3_prmvio.xml) — PRMVIO range.
- [envytools VGA rnndb](https://github.com/envytools/envytools/blob/master/rnndb/display/nv_vga.xml) — VGA register fields, `CR1F`, `CR22`, `CR24`, `CR26`, port groups.
- [envytools PVIDEO rnndb](https://github.com/envytools/envytools/blob/master/rnndb/display/nv10_pvideo.xml) — PVIDEO register list and fields.
- [envytools PCRTC page](https://envytools.readthedocs.io/en/latest/hw/display/nv3/pcrtc.html) — `CR19`, `CR1A`, `CR1D`, `CR1E`, `CR25`, `CR28`, `CR38`, `CR3E`/`CR3F` descriptions.
- [NVIDIA nv4ref.h (Linux 2.6.15)](https://github.com/torvalds/linux/blob/v2.6.15/drivers/video/riva/nv4ref.h) — NV4 reference: CRTC field names, `CR1A`, `CR1B`, `CR20`, `CR25`, `CR28`, `CR2D`, `CR1F` values, GENERAL_CONTROL and strap fields.
- [nouveau nvreg.h](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/nvreg.h) — register offsets and field names for PCRTC, PRAMDAC, PVIDEO and extended CRTC registers; the `CR4B` note on scratch patterns; the note that `600818h` aliases CURSOR_CONFIG on NV10 (line 168 in Linux 6.12).
- [nouveau crtc.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/crtc.c) — mode-set register values (including MISC and PLL_COEFF_SELECT), DPMS bits, cursor upload and alpha modes.
- [nouveau hw.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/hw.c) and [hw.h](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/hw.h) — register save/load order, `CR21`, `CR11` lock, palette load, PVIDEO init, pitch alignment.
- [nouveau cursor.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/cursor.c) — cursor address split and position.
- [nouveau overlay.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/overlay.c) — overlay register programming, formats per chip, scaling limit, colour controls.
- [nouveau dac.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/dac.c) and [disp.h](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/disp.h) — analog load detection, sense polarity, sampling, which chips use TEST_CONTROL.
- [nouveau arb.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/arb.c) — FIFO arbitration and the registers its inputs come from.
- [Linux nvidiafb nvidia.c](https://github.com/torvalds/linux/blob/master/drivers/video/fbdev/nvidia/nvidia.c) and [nv_hw.c](https://github.com/torvalds/linux/blob/master/drivers/video/fbdev/nvidia/nv_hw.c) — MISC `EBh` with PLL_COEFF_SELECT `10000700h`.
- [X server vgaHW.c](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xorg-server/dist/hw/xfree86/vgahw/vgaHW.c) and [xf86Mode.c](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xorg-server/dist/hw/xfree86/common/xf86Mode.c) — MISC clock select 3 for programmable-clock drivers.
- [nouveau bios pll.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/bios/pll.c), [clk pllnv04.c](https://codebrowser.dev/linux/linux/drivers/gpu/drm/nouveau/nvkm/subdev/clk/pllnv04.c.html) and [devinit nv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/devinit/nv04.c) — PLL limits, M/N/P search and PLL write order.
- [nouveau I2C busnv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/i2c/busnv04.c) — DDC bit layout.
- [nouveau disp nv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/disp/nv04.c) — vblank enable and acknowledge, `MMIO 600868h`, PVIDEO interrupt acknowledge.
- [xf86-video-nv nv_hw.c](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xf86-video-nv/dist/src/nv_hw.c) — extended state load order, PLL search, PLL_COEFF_SELECT value, FIFO arbitration inputs, cursor registers, `830h`/`834h`.
- [xf86-video-nv nv_dac.c](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xf86-video-nv/dist/src/nv_dac.c) — CRTC field split, `CR25`, `CR2D`, `CR41`, `CR39`, cursor config.
- [xf86-video-nv nv_setup.c](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xf86-video-nv/dist/src/nv_setup.c) — crystal strap, clock limits, DDC ports.
- [xf86-video-nv nv_driver.c](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xf86-video-nv/dist/src/nv_driver.c) — alpha cursor chips, DPMS bits, mode limits, interlace support, programmable-clock flag.
- [xf86-video-nv nv_cursor.c](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xf86-video-nv/dist/src/nv_cursor.c) — cursor image formats and position.
- [xf86-video-nv nv_video.c](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xf86-video-nv/dist/src/nv_video.c) — overlay programming, limits, colour controls.
- [xf86-video-nouveau nv10_xv_ovl.c](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xf86-video-nouveau/dist/src/nv10_xv_ovl.c) — overlay POINT_IN units and register order.
- [Haiku nv_crtc.c](https://raw.githubusercontent.com/haiku/haiku/master/src/add-ons/accelerants/nvidia/engine/nv_crtc.c) — timing conversion, depth values, DPMS, start address, cursor encoding and retrace sync.
- [Haiku nv_macros.h](https://raw.githubusercontent.com/haiku/haiku/master/headers/private/graphics/nvidia/nv_macros.h) — register names and offsets.
- [Bochs GeForce model](https://github.com/bochs-emu/Bochs/blob/master/bochs/iodev/display/geforce.cc) — an emulator's decoding of timing, cursor and PLL registers, and its VPLL selection by PLL_COEFF_SELECT bit 9.
- [nouveau mailing list, 2010](https://lists.freedesktop.org/archives/nouveau/2010-December/007210.html) — RASTER scanline and vblank bits.
- [FreeVGA CRTC registers](https://web.stanford.edu/class/cs140/projects/pintos/specs/freevga/vga/crtcreg.htm) — standard VGA register semantics.
- [Board ROM dump](https://vccollection.ru/?page_id=7965) — BMP 5.6 VCO limits, I2C port pairs, init-script PLL writes and `CR2B`/`CR2C`/`CR3A` writes.
- [GeForce 2 series](https://en.wikipedia.org/wiki/GeForce_2_series) — GTS nominal clocks and memory width for the worked example.
- NVIDIA drivers 45.23 (Windows 98, XP), 66.94 and 71.84 (Windows 98), 71.89 (XP) — register writes in mode sets, cursor, flips and interrupts; the XP 45.23 miniport's FIFO calculation, `CR1F` decoding and load-detect code; the 6.50 (2000/XP) miniport's monitor power calls. Board VBIOS INT 10h mode sets.
- Repository: [`src/video/nvidia/`](../../src/video/nvidia/), [`vid_svga.c`](../../src/video/vid_svga.c), [`nv4_bios_smoke.py`](../../tests/video/nv4_bios_smoke.py) — emulator behaviour and probes.
