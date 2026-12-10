# ATI Radeon R100 driver behaviour

[Overview](ati-radeon.md) · [Bus and memory](ati-radeon-bus.md) · [Display](ati-radeon-display.md) ·
[CP](ati-radeon-cp.md) · [2D](ati-radeon-2d.md) · [3D](ati-radeon-3d.md) · [TCL](ati-radeon-tcl.md) ·
Drivers · [Validation](ati-radeon-validation.md) · [Glossary](ati-radeon-glossary.md)

This chapter records, per driver and OS, how each driver programs the Radeon 7000 PCI (RV100) and the Radeon 7200
AGP (R100): the order it writes the chip in, the packets and formats it sends, how it waits, what it probes and what
it relies on, its bugs, and the speed it reaches on the 86Box model. An emulator author reads it for what each driver
needs; a driver author reads it for how ATI did it. Register meaning lives in the block chapters and is not repeated:
PCI, memory controller, GART, surfaces and POST in [Bus and memory](ati-radeon-bus.md); CRTC, PLLs, cursor, DDC and
the OV0 overlay in [Display](ati-radeon-display.md); ring, indirect buffers, packet headers, WAIT_UNTIL and scratch in
[CP](ati-radeon-cp.md); the 2D packets and GMC in [2D](ati-radeon-2d.md); setup, pixel pipe, depth and textures in
[3D](ati-radeon-3d.md); the transform and lighting engine in [TCL](ati-radeon-tcl.md). Facts come from bus traces of
each driver on the model (`BOX_VIDEO_TRACE`), from disassembly ("RE" and an address or file), and, for paths not
traced, from driver source, each cited inline.

## Drivers at a glance

| Driver | OS | Board traced | Version, files | Workloads traced |
| --- | --- | --- | --- | --- |
| Video BIOS 113-85534-101 | POST | Radeon 7000 PCI | 45056-byte image, 2006-06-09 | POST to the system BIOS's boot failure |
| Video BIOS 113-70702-100 | POST | Radeon 7200 AGP | 65536 bytes, retail Radeon 64MB DDR VIVO | POST to the boot failure |
| Catalyst 6.2 | Windows 98 SE | Radeon 7000 PCI | display driver 4.15.1.9165, `C5_30314.INF` | boot, 2D desktop work, Quake III demo four, 3DMark99 Max |
| ATI 4.13.7189 | Windows 98 SE | Radeon 7200 AGP | 4.13.7189, ICD `ATIO9XXX.DLL` 4.13.2356 | boot, new-hardware wizard, Quake III, 3DMark 2000, DirectDraw overlay |
| XP in-box | Windows XP SP3 | both | `ati2mtag.sys`/`ati2dvag.dll` 6.14.10.6462 | first and second boot, desktop, DxDiag, modes, 3DMark 2000 |
| Catalyst 6.11 | Windows XP SP3 | both | 8.252, `ati2mtag.sys` 6.14.10.6614 | install, desktop, DxDiag, modes, 3DMark 2000 |
| ATI 6.13.3276 | Windows XP SP3 | Radeon 7200 AGP | 6.13.3276, `atiixpag.inf` | install, desktop, DxDiag, modes, 3DMark 2000 |
| Linux radeon DRM (KMS) | Debian 6.0 | both | kernel 2.6.32, `R100_cp.bin` | X, Composite, Xv, Quake III, Enemy Territory, glxgears, x11perf |
| xf86-video-ati | Debian 6.0 | both | 6.13.1 (X.Org 7.5) | EXA 2D, Composite, textured Xv |
| Mesa r100 classic DRI | Debian 6.0 | both | 7.7.1, DRI2 | Quake III and Enemy Territory timedemos, glxgears |

Linux UMS (`radeon.modeset=0`) and the DDX's overlay Xv run on the model (validation page); their sections come from
source, except the interrupt use, which is traced.

## Video BIOS

### Identification

| | Radeon 7000 PCI | Radeon 7200 AGP |
| --- | --- | --- |
| Part | 113-85534-101 | 113-70702-100, retail |
| Dump | 131072-byte flash, one 45056-byte image, built 2006-06-09 | 65536 bytes |
| Subsystem (ROM strap 74h-77h) | 1002:013B | 1002:001A |
| PLL table | 27.00 MHz reference; reference divider 60 (trace) | 27.00 MHz reference, MCLK/SCLK 183/183 MHz |
| Connector table | VGA on the primary DAC, DDC on GPIO_VGA_DDC; DVI-I on the TV DAC, DDC on GPIO_DVI_DDC (model, from the table at header + 50h) | CRT on GPIO_VGA_DDC (model); a multimedia table (Rage Theater, decoder 66h) and a TV table (XP miniport RE) |
| Delay routine | RE c000:6ef9 | RE c000:62b7 |
| Memory script | interpreter c000:6a10, script at ROM 3D5h | interpreter c000:5e59; channel sizing c000:a216 |

### Init and mode set (POST, Radeon 7000 PCI)

Traced on an i440BX board from power-on to the system BIOS's "DISK BOOT FAILURE".

| Step | What it writes or waits for | Source |
| --- | --- | --- |
| 1 | BIOS_1_SCRATCH gets the ROM segment and 0048h | RE c000:0470 |
| 2 | Clocks, in order: SCLK_CNTL, MCLK_CNTL, VCLK_ECP_CNTL, PIXCLKS_CNTL, PPLL_REF_DIV (60), X_MPLL_REF_FB_DIV, MPLL_CNTL, XDLL_CNTL, PPLL_CNTL, the MDLL registers, PLL_PWRMGT_CNTL, PPLL_DIV_0 to _3, CLK_PIN_CNTL | trace |
| 3 | Memory script from ROM 3D5h; opcode 0Fh waits up to 8000h reads for MC_STATUS [1:0] (power-up complete on both channels); other opcodes write SDRAM_MODE_REG | RE c000:6a10 |
| 4 | MEM_CNTL, MEM_TIMING_CNTL, MEM_INTF_CNTL, MC_FB_LOCATION FFFF0000h, MEM_INIT_LAT_TIMER | trace |
| 5 | Sizes video memory, then writes CONFIG_MEMSIZE's high word: 0200h for 32 MB, 0400h for 64 MB | trace |
| 6 | Reads EDID by bit-banging GPIO_DVI_DDC, not GPIO_VGA_DDC | trace |

The delay routine (RE c000:6ef9) counts the reference clock: TEST_DEBUG_MUX TEST_CLK0 = 1, PLL_TEST_CNTL
PLL_MASK_READ_B cleared, TEST_COUNT = 0, then polls TEST_COUNT up to 27 (at most 160 reads) or 135 (at most 800),
1 µs or 5 µs at 27 MHz, BX times. Linux's `radeon_wait_pll_lock` is the same loop. The POST tables also write
RBBM_CNTL, MEM_IO_CNTL_A0/A1/B0/B1, MEM_IO_OE_CNTL, FCP_CNTL, TMDS_PLL_CNTL, BUS_CNTL (through I/O) and PLL 0Ah-15h,
and read SDRAM_MODE_REG, PAD_CTLR_STRENGTH, MC_DEBUG, DISP_MISC_CNTL, DISP_TEST_DEBUG_CNTL, FP_GEN_CNTL,
TV_MASTER_CNTL, TV_DAC_CNTL, DISP_OUTPUT_CNTL and CRTC2_GEN_CNTL, as read-modify-write of their init tables (trace).

### Init (POST, Radeon 7200 AGP)

Traced on an i440BX board with the card in the AGP slot. It differs from the 7000's:

- The delay routine is the same counter loop (c000:62b7), about 235 ms of 1 µs waits per POST (trace).
- The memory script (c000:5e59) has two wait opcodes on PLL CLK_PWRMGT_CNTL, each up to CX reads: 3 waits while
  MC_BUSY [16] is set, 4 until DLL_READY [19] is set (RE). With [19] reading 0, opcode 4 ran out after 999 reads and
  POST went on (trace).
- It sizes each channel alone (c000:a216): MEM_CNTL |= 20002000h, then for channel A (byte 141h) and, with
  MEM_USE_B_CH_ONLY, channel B (byte 143h) it walks (2 MB count, mapping) pairs at c000:0349: 64 MB 2Eh, ADh; 32 MB
  2Dh, A9h, 8Dh; 16 MB 29h, A5h, 25h, 0Dh, 89h; 8 MB 09h. Each candidate gets AAAAAAAAh + n·11111111h every 2 MB
  through MM_INDEX; the first whose patterns all read back wins. CONFIG_MEMSIZE's high word = (count A + count B) ·
  20h; MEM_CNTL bit 0 is set when both channels have memory (RE). A 64 MB board writes 0400h.
- It probes for a Rage Theater on the VIP bus: VIPH_REG_ADDR (MMIO 80h) = 2000h, a VIPH_REG_DATA (MMIO 84h) read,
  VIPH_CONTROL and VIPH_TIMEOUT_STAT (XP Catalyst trace).

### INT 10h

- The system BIOS sets modes 3 and 12h only; POST makes no VBE call (trace).
- Catalyst 6.2 sets its modes through the video BIOS; the PPLL sequence is under Catalyst 6.2 below (trace).
- Under XP the VESA 4F00h and 4F01h calls come from `vga.sys` (VgaSave), not ATI's miniport (XP trace, miniport RE).
- The 7000's ROM holds a VBE 2.0 information block at 4A38h, OEM string "ATI RADEON VE", and AH = A0h extended
  services (read from the ROM image, not traced).

### VBE 2.0 (DOS, traced)

Both BIOSes report VBE 2.0 and the same 56 modes, 53 of them graphics: 4 and 8 bpp, 15, 16, 24 and 32 bpp from
320x200 to 1280x1024; 320x200, 320x240 and 400x300 are double scanned. The 7000 reports "ATI RADEON VE" and
32 MB, the 7200 "ATI RAGE128" and 64 MB. Traced under X-VESA, Quake and PC Player.

- 4F02h (7000 c000:4dd9) first sets internal VGA mode 62h, runs the CR12 probe below, clears video memory through
  the banked window (pages 2N and 2N+1 per 64 KB; the 7000 about two pages of the mode, the 7200 the first 8 MB,
  [Bus](ati-radeon-bus.md#vga-window-pages)), then programs the extended CRTC, sets CRTC_EXT_DISP_EN and loads
  the palette (RE, trace). Each set's registers match the mode on both boards; the 7200 sets 1280x1024 interlaced
  at 43 Hz, the 7000 at 60 Hz, as their tables give.
- 4F05h pages through MEM_VGA_WP_SEL and _RP_SEL: window N is pages 2N and 2N+1 with VGA_ATI_LINEAR set, 8N and
  8N+4 with it clear (7000 c000:4fca, 7200 c000:4789).
- 4F09h and the mode set's palette load write PALETTE_DATA with DAC_8BIT_EN clear: the 7000's shifted to 8 bits in
  extended modes, the 7200's as 6 bits ([Display](ati-radeon-display.md#palette)).
- INT 10h AH = 00h ends with the probe (7000 c000:2192, 7200 c000:52da): CR12 = V_DISP − 1, then CRTC_V_TOTAL_DISP
  read back. A mirror that does not follow sets BIOS_0_SCRATCH bit 7, and the BIOS then leaves CRTC_EXT_DISP_EN set
  on a return to a text mode and skips its VGA window setup.

What it relies on: the CR00-CR12 mirror bits ([Display](ati-radeon-display.md#vga-crtc-mirror-bits)), the page
selects at A0000h, and the RV100's PALETTE_DATA width.

### What it relies on

| Needs | Without it, in the emulator | Source |
| --- | --- | --- |
| The PLL test counter counting the reference clock | each poll runs to its limit: about 117,000 timeouts, POST slow but complete | trace |
| MC_STATUS [1:0] set after the SDRAM reset | 458,738 polls at c000:57f9 | trace |
| CLK_PWRMGT_CNTL MC_BUSY clear and DLL_READY set (7200) | opcode 4 runs to its count | trace |
| MEM_CNTL bit 0: one channel reaches half the memory (7200) | both channels size the whole 64 MB, CONFIG_MEMSIZE 0800h (128 MB), and the 7189 driver puts textures past the memory (E6xxxxxxh) | trace |
| PCI configuration mechanism 1 (7000): before each register access it re-reads vendor, device and BAR1 at the bus and device kept at shadow offset 11Eh | a mismatch sends it scanning the bus; a POST makes about 4,600 lookups | RE c000:5687 |
| The I/O BAR (7000): registers below 100h directly, the rest through MM_INDEX/MM_DATA; never the register BAR | no register access | trace |

## Windows 98 SE: Catalyst 6.2 on the Radeon 7000 PCI

### Identification

- Package `6-2_wme_dd_cp_30314.exe` (15,171,672 bytes), display driver 4.15.1.9165, DirectX 9 required (`LDXV=9`).
- `C5_30314.INF` binds 5159h by 13 subsystems, 013B among them, plus generic DEV_5159 and DEV_515A; `C9_30314.inf`
  binds 5144h by subsystem (001A "RADEON 7200 SERIES" among them) plus generic DEV_5144. Not traced on the 7200.
- Files: `ATI2DRAG.DRV` (16-bit display driver), `ATI2VXAG.VXD` (mini-VDD), `ATI2I9AG.DLL` (16-bit DAL core),
  `ATI2CQAG.DLL` (queue server, holds a CP microcode copy), `ATI3D1AG.DLL` 4.14.01.4075 and `ATI3DUAG.DLL`
  4.14.01.0512 (DirectDraw/Direct3D), `ATIO9XXX.DLL` 4.14.10.4454 (OpenGL ICD).
- The 6.2 VXD has no ASIC revision table, only range compares 4C59h-4C5Ah and 5159h-515Ah (read from the file).

### Init and mode set

- The VXD maps video memory at MC E0000000h (MC_FB_LOCATION E3FFE000h, DISPLAY_BASE_ADDR and DISPLAY2_BASE_ADDR
  E0000000h) and a PCI GART window at E4000000h-E7FFFFFFh, page table in system memory, AIC_CNTL 2 then 3 (trace).
- It programs the eight SURFACE ranges. The desktop is macro tiled: 640x480x8 at VRAM 118000h, 768-byte pitch
  (CRTC_PITCH 60h), SURFACE0 118000h-171FFFh with PITCHSEL 30h and SURFACE_CNTL 0, so CPU writes land as rows (trace).
- CRTC: CRTC_OFFSET_CNTL 80008000h (CRTC_OFFSET_LOCK, CRTC_TILE_EN), then CRTC_OFFSET 118000h, which clears the lock;
  border one character wide and 8 lines high (OVR_WID_LEFT_RIGHT 10001h, OVR_WID_TOP_BOTTOM 80008h); each palette
  entry written through PALETTE_30_DATA and read back (trace).
- Mode set through the video BIOS. For 640x480: VCLK_ECP_CNTL 80h (pixel clock from the bus clock), PPLL_CNTL 1A701h
  (atomic update on), PPLL_REF_DIV 5, PPLL_DIV_3 38038h then 78038h, PPLL_REF_DIV 8005h to request the update, then
  PPLL_REF_DIV polled until bit 15 reads 0; bit 15 of the PPLL_DIV_3 writes requests too. 27 MHz · 38h / 5 / 12 =
  25.2 MHz (trace).
- Cursor: 64x64 colour with an AND bit (CUR_MODE 1) at VRAM 14000h, 18000h and 1C000h, CUR_HORZ_VERT_OFF 200020h.
  Each change clears CRTC_CUR_EN, writes CUR_HORZ_VERT_POSN, CUR_HORZ_VERT_OFF and CUR_OFFSET, and sets CRTC_CUR_EN;
  the boot's busy cursor cycles the three images (trace).

### Command submission

CP start, all in the GART window (trace; model `vid_ati_radeon_cp.c`):

| Step | Write |
| --- | --- |
| 1 | RBBM_SOFT_RESET 25h, then 0 |
| 2 | CP_RB_BASE MC E4100000h, CP_RB_CNTL 80F11h (1 MB ring, read-pointer copy on), CP_RB_RPTR_ADDR E4000020h |
| 3 | SCRATCH_ADDR E4000000h, SCRATCH_UMSK FFh |
| 4 | CP_CSQ_CNTL CSQ_MODE [31:28] 8 (ring and indirect buffers bus master, M6 RRG p. 2-129), CP_ME_CNTL 401F0000h |
| 5 | Micro-engine RAM loaded from address 0 |
| 6 | SCRATCH_REG3, 2, 1, 0 = 0, 1, 0, 1; ISYNC_CNTL 3 |
| 7 | CP_RB_WPTR 1Ch, then the memory copies polled, no register reads |

From then on it draws only through the ring. Type-0 packets write SCRATCH_REG5, WAIT_UNTIL and RB3D_DSTCACHE_CTLSTAT
during 2D work; outside the ring it writes only CP_RB_WPTR, the palette, the cursor and CRTC registers (trace).

### 2D use

- Type-0 packets set DEFAULT_PITCH_OFFSET 43380460h (macro tiled, 768 bytes a line, MC E0118000h) and
  DEFAULT_SC_BOTTOM_RIGHT 01E00280h; then PAINT_MULTI (9Ah) and BITBLT_MULTI (9Bh) with GMC [3:0] mostly clear, so the
  defaults apply. The first fill is GMC 72F032D0h, colour 06060606h (trace).
- Under menus, Notepad, Explorer and a keyboard window move: PAINT_MULTI (9Ah), PAINT (91h), BITBLT (92h), SMALLTEXT
  (93h), HOSTDATA_BLT (94h), POLYSCANLINES (98h), POLYLINE (95h). A window's drag outline is PAINT_MULTI with ROP 5Ah
  and a halftone brush (trace).
- SMALLTEXT glyphs have one header dword each, as on the Rage 128: its microcode build (hash BC295A5Ah) takes one,
  where 7189's takes two ([CP chapter](ati-radeon-cp.md#microcode-builds); trace).
- DST_OFFSET advances in 32-byte steps on uploads, as under the 7189 driver (trace).

### 3D use

| | OpenGL (Quake III demo four) | Direct3D (3DMark99) |
| --- | --- | --- |
| Draw packet | 3D_DRAW_IMMD_2 (25h) only | 3D_DRAW_IMMD (29h); LOAD_VBPNTR (2Fh) sent, no vertex-buffer draw |
| VTX_FMT | 80004087h (X, Y, Z, W, RGBA floats, S, T, Q); 80004387h adds S1, T1, Q1; 80000001h for Z-only quads | 800005C9h (X, Y, Z, RHW, packed diffuse and specular, three S, T) |
| VF_CNTL low half | 0174h | 01B4h (packed B, G, R, A) |
| Coordinates | clip space, SE_COORD_FMT 04010000h, viewport Z scale and offset 0.5 | screen, SE_COORD_FMT 3 |
| SE_CNTL | 1B00AAC7h or 1B00AADFh (GL pixel centres, round mode 1, CCW fronts, fronts culled for its mirrored view) | 2000AA3Eh (D3D centres, round to even, no culling) |
| Blend factors | GL encoding, 27260000h, 21240000h | D3DBLEND encoding, 01020000h, 06050000h |
| Textures | DXT1, RGB565, ARGB4444; micro, or macro and micro tiled; levels of one texture in both tilings; lightmaps on unit 1 from set 1 (ST_ROUTE 1); PERSPECTIVE_ENABLE in every TXFORMAT with Q 1; uploaded by 2D blits (DST_TILE 2 or 3, DXT as 32 bpp) | PERSPECTIVE_ENABLE in every TXFORMAT |
| Fog | — | specular alpha, PP_FOG_COLOR 06808080h |
| Colour buffers | — | three, macro tiled, COLORPITCH 10380h (896 pixels) |
| Depth clear | CLEAR_ZMASK (32h) (0, 300h, 0): 32x24 tiles for 512x384, the size SCISSOR_BR_0 017F01FFh gives under AUX_SCISSOR_CNTL 10000000h | CLEAR_ZMASK (0, 7B8h, 0): 52x38 tiles for an 832-pixel depth pitch; also a mask of FFFFFFFFh over a whole buffer, which keeps its depth |

TCL: none; the RV100 has no TCL. Vertex W in Quake III runs near 1200, so textures need the per-pixel divide
(traces). Catalyst 6.2 writes the depth clear value at 1C30h and at 3230h alike (trace). Not used by either API:
unit and stage 2, ROPs, colour keys, non-power-of-two textures, stipple, ZPASS (traces).

### Synchronisation

- Before starting the engines the VXD waits for both DMA channels idle: DTAQ_AVAIL 2 on DMA_GUI_STATUS, 8 on
  DMA_VID_STATUS. The registry value `EnableUseGUIForVIDDMA` (key MMLIB) moves video DMA to the GUI channel (RE
  `ATI2VXAG.VXD`).
- On an R100 (5144h), not on an RV100 or M6, it then waits for MMIO A10h [15:0] to read 3333h (RE; not run on the
  7000).
- Its fence is SCRATCH_REG5 written through the ring (trace), which SCRATCH_UMSK FFh copies to the GART.

### What it probes

- A board id on AMCGPIO: AMCGPIO_A_MIR = 0, AMCGPIO_Y_MIR = FFFFFFFFh, then Y's low byte compared with 5Ah (RE).
- The display configuration from the VDD (PM API function 85h, a DISPLAYINFO) at ENABLE (RE `ATI2I9AG.DLL`).

### Driver bugs and quirks

- It refuses 16 colours: ENABLE fails when DISPLAYINFO's diBpp is below 8 (RE `ATI2I9AG` segment 2 02F6h) or the
  mini-VDD did not load, and Windows reports a display-settings problem. After install Windows is still at the VGA
  driver's 16 colours, so the first boot shows the error until 256 colours are set and the machine restarts; real
  boards behave the same (trace, RE).
- The CP start polls memory copies with no time-out and no register reads: without a working CP and scratch
  write-back it hangs on the boot logo (trace).
- The 3DMark99 state also writes 1D38h and 1D3Ch, the texture colour key and mask (decompiled on XP), 1DBCh, the W
  range (traced with WDEPTH.EXE), and 1D60h, 2D64h and 3260h, whose meaning is unknown (trace).
- Its cursors are CUR_MODE 1, colour with an AND bit. The model drew only modes 0 and 2 until e3562b68f5, so the
  cursor was invisible.
- From a550e0d178 to 127eebf9c2 the model read two SMALLTEXT headers a glyph on every R100, as 7189 sends them; under
  this driver the desktop labels and taskbar text showed as stray marks.

### Performance on the model

3DMark99 Max: 2041 3DMarks, 2596 CPU 3DMarks with gfx3d's span compiler on (2038 / 2593 with it off); the run is
about 400 emulated seconds. Before engines took time the driver never waited and the intro ran at about 0.3 % of real
time (model, engine time). 3DMark 2000 at 1024x768x16: 964 3DMarks, its Adventure High Detail scene whole since
40621c0a11 (mostly black from scene time 5 s before, under Catalyst 6.11 on XP too). Quake III demo four 29.1 fps.

## Windows 98 SE: ATI 4.13.7189 on the Radeon 7200 AGP

### Identification

- Package `wmeradeon4137189.exe` (13,610,180 bytes, posted 2001-10-15), DirectX 8.0a required.
- The INF binds by subsystem only, no generic IDs: 5144h 0008, 0009, 000A, 001A, 0038, 0039, 008A, 00BA, 0139, 028A,
  053A, All-in-Wonder 0029 and 02AA; 5159h 000A, 0038, 003A, 00BA, 013A. It does not install on the 013B Radeon 7000
  PCI.
- Files: `ATI2VXAG.VXD` 4.13.7189 (197,685 bytes, revision table at file offset 7F60h), `ATI2I9AG.DLL` 4.13.7189
  (holds a CP microcode copy), `ATI2Q9AG.DLL` ("ATI Queue Server" 4.13.6033), `ATI3D1AG.DLL` and `ATI3D2AG.DLL`
  4.13.01.3109, `ATIO9XXX.DLL` 4.13.2356 (internal name `atioglaa.dll`).
- The OpenGL ICD names a 5144h-5147h board "Radeon" plus a suffix from a revision the display driver passes it
  (escape 7): below 3 " Prototype", 3 " LE", 4 none, above 4 " SE"; then " DDR" or " SDR". The VXD builds that
  revision from PCI revision << 8 | CFG_ATI_REV_ID, taking the nearest table entry at or below: 0-3 give 1-4, 100h
  gives 5. With PCI revision 0, CFG_ATI_REV_ID 2 (A13) reads "Radeon LE DDR" and 3 "Radeon DDR". From revision 3 up
  the ICD also takes another packet path, with a type-3 NOP (C00A1000h) ahead of the state (RE of the VXD and ICD).

### Init

At start-up the mini-VDD stops the multimedia I2C bus with byte writes: I2C_CNTL_1+2 03h then 02h (I2C_SEL and
I2C_EN, then I2C_EN alone), I2C_CNTL_0 A7h (status cleared, soft reset), A0h, then I2C_CNTL_0+1 18h (I2C_ABORT,
I2C_GO). It polls I2C_CNTL_0+1 until I2C_GO reads 0, with no time-out (trace).

### 2D use

GDI text is SMALLTEXT (93h) into an 8 bpp off-screen surface (DST_PITCH_OFFSET 013804D4h, 256 bytes wide at VRAM
135000h), GMC 73CC12F8h or 73CC12FAh, one packet per string with the scissor round it; 1234 packets in the
new-hardware wizard. Each glyph has two header dwords before its rows: the geometry (dX [7:0], ascent [15:8], width
[23:16], height [31:24]), then the same with dX and the ascent swapped. A leading space has dX -1 in the first and +1
in the second; only the first's -1 keeps the string inside its exclusive-right scissor, so the first is taken as the
one the chip reads (trace; see [Model choices](#model-choices)). The second header is this driver's microcode's: its
build (hash 0A478540h) is the only one traced that takes it. Catalyst 6.2 sends one, as the Rage 128 does
([CP chapter](ati-radeon-cp.md#microcode-builds)).

### 3D use: OpenGL (Quake III demo four)

Everything goes through the TCL (trace):

| Item | Value |
| --- | --- |
| Draws | 157010 of 3D_DRAW_VBUF (28h) by 16-bit indices; 4584 of 25h without the TCL |
| VF_CNTL | 3D4h: triangle list, indexed, RGBA, MAOS, Radeon mode, TCL_ENABLE |
| Arrays | LOAD_VBPNTR: position (3 dwords), PKCOLOR (1), ST0 (2), ST1 for a second texture |
| Input VTX_FMT | 80000088h, 80000188h |
| SE_COORD_FMT | 04010000h |
| OUTPUT_VTX_SEL | 32100001h |
| OUTPUT_VTX_FMT | 80000089h, 80000189h with ST1; 00000089h, no Z, only with RB3D_CNTL Z_ENABLE clear |
| MATRIX_SELECT_0, _1 | EB85FC96h, 3210DA74h (MODELPROJECT_0 in slot 4) |
| UCP_VERT_BLEND_CTL | 10000000h |
| LIGHT_MODEL_CTL, PER_LIGHT_CTL | 140h (lighting off), 0 |
| Scalars | 48 to 51 = 1.0 (SCALAR_INDX 00010030h): the guard band |
| Vectors | projection at octword 16, texture matrices 0 and 1 at octwords 0 and 4 (VECTOR_INDX 00010010h, 00010000h, 00010004h), each 16 dwords through a one-register PACKET0 |
| 2D projection | maps pixels to z = -w, on the near plane |
| Viewport | z -1 to 1 onto depth 0 to 1 (ZSCALE, ZOFFSET 0.5) |

Depth (trace):

- A whole-buffer clear is 3D_CLEAR_ZMASK (0, 600h, 3FC03FC0h): 1536 entries of two 8x8 tiles for 512x384, the HiZ
  data at the top of each half and the state bits 00.
- The clear value goes with every state block to MMIO 1C30h (FFFFh), and 0 to 1C34h, after ZSTENCILCNTL. It never
  writes 3230h.
- A box's depth (the status bar's heads) is cleared with a draw: ZSTENCILCNTL C0000070h (ALWAYS, Z written),
  RB3D_PLANEMASK 0, a 25h rectangle list (VTX_FMT 80000006h, VF_CNTL 30138h) at z 1.0 with corners (0, 0), (0, h),
  (w, 0), the right angle first, inside the box's RE_WIDTH_HEIGHT.
- The world then draws with LEQUAL (C0000020h) and later passes with EQUAL (80000030h), each with
  Z_DECOMPRESSION_ENABLE.

Pixel formats: the ICD (`ATIO9XXX.DLL`) offers four at 16 and at 32 bpp, from fixed tables chosen by the Z format,
none at 8 bpp; it takes the depth from a 1x1 compatible bitmap's DIB header. Windows 98's opengl32 reads the screen's
format through DCI once, when it loads, and later accepts a new primary only of the same depth. A program that loads
it and then changes the depth gets its generic window formats back empty (error 50), and ChoosePixelFormat returns 0,
under Catalyst 6.2 too; ATI's formats still describe and work, as Quake III chooses them itself (ICD and opengl32
decompiled; GLSTATE).

### 3D use: Direct3D (3DMark 2000 Game 1, hardware T&L)

| Item | Value (trace) |
| --- | --- |
| Draws | 3D_DRAW_INDX (2Ah); 59959 of 80040088h (position, normal, colour, ST0), plus 80040080h and 80040180h |
| MATRIX_SELECT_0, _1 | 76543210h, FEDCBA98h: MODELVIEW_0, IT_MODELVIEW_0, MODELPROJECT_0 in slots 0, 4, 8 |
| Projection | also at octword 112 |
| VS_EYE_VECTOR | (0, 0, 1) |
| LIGHT_MODEL_CTL | 20Dh (lighting, local viewer, normalised normals, every source STATE_PREMULT); 20Ch off; 225h with D3D specular |
| Lights | two directional, PER_LIGHT_CTL 27h (26h off), colours premultiplied (diffuse up to 3.5) |
| Specular exponent | TCL scalar 60; never SHININESS (MMIO 2250h), which Mesa writes instead |
| Fog | the TCL's: UCP_VERT_BLEND_CTL 80408301h (LINEAR), VS_FOG_PARAM (0, 3, -1/150) for fog from 300 to 450, PP_FOG_COLOR 06B0B0B0h by the specular alpha, OUTPUT_VTX_SEL 5 (COMPUTE_SPECULAR) with lighting off on the commonest draws |
| Shadow blend | DESTCOLOR by ZERO (01090000h) |

Environment bump mapping (the Direct3D 7 bump probe): the same caps, the same single bump format (V8U8) and the same
PP_CNTL, TXFORMAT_2, PP_ROT_MATRIX and PP_LUM_MATRIX values as XP's 6.13.3276 ([XP](#3d-use-2)) (traces).

At the probe's 640x480x16 full-screen mode set the driver loads a ramp of its own through PALETTE_30_DATA, only at
every fourth entry: the 5-6-5 pixel's channels indexed as DAC_EXPAND_MODE clear widens them (red and blue n·8,
green m·4), each entry the bit-replicated channel scaled to reach 3FFh at red code 24 (of 31) and green and blue
codes 53 and 26: linear, clipped, red steeper. Its full-screen frames are brighter than XP's, which loads an identity
ramp (entry i = 4i on every channel) at every entry (traces). The 8 bpp desktop before it uses the palette as colours.

Texture uploads use register host data at each level's own DST_OFFSET and DST_PITCH: the shadow (RGB565, micro tiled,
DST_TILE 2, TXOFFSET E309F008h) at E309F000h with 32 bytes a line, then levels at E309F200h, F280h, F2C0h and F2E0h
with 16. Of its DST_OFFSET writes 351 are 1 KB aligned and 87 only 32-byte aligned; 364 DST_PITCH writes are 10h
(trace). See [2D](ati-radeon-2d.md) for the byte units.

### Overlay and video

DirectDraw offers YUY2 and UYVY overlays; off-screen YUV surfaces fail with 88760096h (probe program). The OV0
sequence, traced with a 320x240 YUY2 overlay at 640x480x8, unkeyed and with a destination key:

| Item | Value (trace) |
| --- | --- |
| OV0_BASE_ADDR | E0000000h, the frame buffer's start; buffer offsets from it |
| OV0_LIN_TRANS_A to _F | 12700000h, 1946191Ah, 1270F9CAh, F31E0431h, 12701FF2h, 176Fh: BT.601 at a contrast of 0.99 |
| Gamma | OV0_GAMMA_SEL 2 (1.1); the six programmable segments from OV0_GAMMA_0_F hold the DDX's values for 1.1: 01800000h, 013C0030h, 013C0057h, 012300A5h, 00EA0116h, 00EA0116h |
| DISP_MERGE_CNTL | FF000000h (overlay alpha FFh, graphics alpha 0, key mode) |
| OV0_SCALE_CNTL | 41000B40h (YUY2, double buffered, on, gamma 1.1); hiding writes 01000B40h and a window of 0 |
| OV0_DEINTERLACE_PATTERN | 000AAAAAh |
| OV0_PIPELINE_CNTL | left at its reset value 8 |
| Window | the destination rectangle less one at its right and bottom |
| Keys | OV0_KEY_CNTL 10h (no key, graphics true), or 20h (graphics in range) with OV0_GRPH_KEY_CLR_LOW 0 and _HIGH FF000000h for key index 0 at 8 bpp |
| Update | lock OV0_REG_LOAD_CNTL, write the scaler, toggle OV0_SOFT_EOF_TOGGLE, unlock |

### What it relies on

| Needs | Without it, in the emulator | Source |
| --- | --- | --- |
| A multimedia I2C master whose GO bit falls | boot hangs on the Windows 98 logo | trace |
| SMALLTEXT's two header dwords a glyph under its microcode build | GDI text as stray marks | trace |
| The TCL, guard band in scalars 48-51, z at ±w | Quake III runs (41 fps) but draws no 3D | trace |
| The R100 Z-mask layout (two 8x8 tiles an entry, cleared while state bits are 00) | the whole-buffer Z clear does nothing; the world fails the Z test | trace; Linux `radeon_cp_dispatch_clear` |
| RB3D_DEPTHCLEARVALUE readable at 1C30h | depth cleared to 0, every LEQUAL draw fails | trace; Linux commit d524c813 |
| The fourth corner of a rectangle list mirrors the right angle, whichever vertex has it | the status bar's heads and box clears missing | trace |
| TCL fog in the computed specular alpha | 3DMark 2000 Game 1 drawn grey | trace |
| TCL lighting on Mesa's register layout | lit draws take the input colour; black polygons | trace |
| DST_OFFSET and DST_PITCH in bytes ([3:0] clear) | mip levels draw nowhere, Game 1's shadows black | trace; M6 RRG DST_OFFSET note |
| RE_TOP_LEFT ignored while SCISSOR_ENABLE is clear | see [Shared by ATI's Windows drivers](#shared-by-atis-windows-drivers) | trace |

### Performance on the model

Quake III demo four at 512x384, the size its depth clear covers: 1260 frames at 67.4-67.6 fps when Quake III's own
DirectSound start fails, 40.7-40.9 when it starts (CL_InitCGame 14.4 s against 17.1 s), on one binary and on builds
back to bcfa1a3711; what makes the guest's sound start is not known. 3DMark 2000 at 1024x768x16 with hardware T&L:
3295 3DMarks. 3DMark99 Max: 2237 3DMarks with the span compiler on (2233 off).

## Windows XP SP3: in-box driver 6.14.10.6462

### Identification

`ati2mtag.sys` (miniport) and `ati2dvag.dll` (display driver) 6.14.10.6462, DDI version 9. Plug and
Play installs it on both boards; its INF was not read. DxDiag names the 7000 "Radeon 7000 / Radeon VE (Microsoft
Corporation)", chip type RADEON 7000 (0x5159), Internal DAC (350 MHz), 32 MB, and AGP texture acceleration Not
Available; on the 7200 AGP texture acceleration is enabled (traces).

### Init and mode set

- The 7000 switches to the driver in its first boot. The desktop is 640x480 at 32 bpp, macro tiled at VRAM 34000h with
  a 2560-byte pitch (DST_PITCH_OFFSET 4A3800D0h) (trace).
- On the 7200, Plug and Play installs the driver during the first boot (from `services.exe`), but that boot stays on
  VGA at the welcome screen: `ati2dvag` never touches the chip after the install and the miniport only powers the CRT
  off (CRTC_EXT_CNTL 18000800h, sync tristate and CRT off; DAC_CNTL FF60C002h, DAC_PDWN), so the screen goes black,
  as the model blanks a powered-down DAC. Before that the miniport enumerates the BIOS multimedia table's Rage Theater children, whose start fails
  (CM_PROB_FAILED_START), and the install chain runs about two minutes longer. The second boot comes up as "Default
  Monitor on RADEON 7200 (Microsoft Corporation)", 640x480 at 32 bpp (trace, miniport RE, setup log). Since
  44acba3a7e (the PLL registers the guide names) the first boot reaches the desktop in about 115 emulated seconds;
  which PLL register the miniport reads is not traced.
- The miniport's HwInitialize runs to the interrupt enable and stores its registry values (CRT connected, 640x480x16
  default) the same on both boards (trace, RE).
- EDID by bit-banging GPIO_VGA_DDC (MMIO 60h) (trace).
- On the 7200 it opens the AGP window at MC E8000000h (MC_AGP_LOCATION EBFFE800h, AGP_BASE E8000000h) and runs its
  indirect buffers from it (MC E81xxxxxh) (trace).
- Cursor: premultiplied ARGB (CRTC_GEN_CNTL 03210600h, CUR_MODE 2). The busy arrow cycles frames 16 KB apart from
  VRAM 4000h; each step writes CUR_OFFSET and CUR_HORZ_VERT_POSN with CUR_LOCK set, then CRTC_GEN_CNTL, then
  CUR_HORZ_VERT_OFF unlocked. The arrow's shadow is translucent (trace).

### Command submission

Ring plus indirect buffers. It reads no register while it draws; its fences are the scratch copies, and it starts a
GUI DMA table after each one (trace).

### 2D use

| Packet | Use (trace) |
| --- | --- |
| PAINT_MULTI (9Ah), BITBLT_MULTI (9Bh) | fills and copies |
| HOSTDATA_BLT (94h) | uploads; glyph runs start with one carrying no data |
| NEXT_CHAR (19h) | glyphs after that empty HOSTDATA_BLT; HOST_PATH_CNTL 0 written outside the ring before each run |
| SET_SCISSORS (1Eh) | round off-screen icons |
| LOAD_PALETTE (2Ch) | the source CLUT for 8 bpp uploads |
| TRANS_BITBLT (9Ch) | copies with the compare off (GMC 52CC36FFh, a source scissor): 3262 in one DxDiag session; a few keyed ones as Catalyst 6.11's (CLR_CMP_CNTL 01000004h) |

At 32 bpp GDI renders the taskbar band and sends it as colour HOSTDATA_BLT uploads (GMC 54CC36F2h, byte-aligned host
data, GMC_DST_CLIPPING clear) to the tiled desktop, 256 by 15 pixels at most; at 16 bpp GDI writes the band into the
frame buffer itself. The shutdown dialog greys the desktop in 16 steps, each a re-upload of the desktop around the
dialog in HOSTDATA_BLT strips (trace).

### 3D use

- Direct3D runs full screen at 16 bpp: 640x480 for DxDiag's Direct3D 7 and 8 cubes, 800x600 for the 9 cube. Two
  macro-tiled colour buffers, the second right behind the first at VRAM 34000h; an 800x600 buffer has an 896-pixel
  pitch (CRTC_PITCH 70h, COLORPITCH 10380h). No depth buffer (RB3D_CNTL 9016h). It draws with 3D_DRAW_IMMD (29h),
  seven dwords a vertex (X, Y, Z, RHW, colour, S, T; VTX_FMT 80000089h), and clears with the 2D PAINT (91h) (trace).
- Textures are macro and micro tiled (TXOFFSET bits 2 and 3). The Direct3D 7 cube's palettized 256x256 texture is
  filled by the 2D engine: one LOAD_PALETTE (2Ch) of 256 entries, then five HOSTDATA_BLT (94h) of 8 bpp indices, 63
  rows each and 4 in the last, GMC 5CCC14F2h (source datatype 5, byte-aligned host data, destination datatype 4,
  RGB565), into DST_PITCH_OFFSET C2387B8Ch (macro and micro tiled, 512-byte pitch). SURFACE1 is set over the texture
  (TILE_MODE 1) and cleared again with no CPU write between. The 256x256 RGB565 cube texture shows no surface write and no blit
  (trace).
- On the 7200 the Direct3D 7 cube's texture sits in the AGP aperture, in rows: 1781 TXOFFSET writes of E884D000h,
  TXFORMAT 80008803h (256x256 ARGB1555), from indirect buffers at MC E81xxxxxh (trace).
- 3DMark 2000 runs its hardware T&L mode on the 7200 (trace); its packets were not decoded.
- There is no OpenGL ICD: Quake III stops at "could not load OpenGL subsystem" on both boards, as it turns down the
  unaccelerated pixel formats of Microsoft's GDI OpenGL (sessions on the model).

### Synchronisation

- 2D batches end with RB2D_DSTCACHE_CTLSTAT Fh, WAIT_UNTIL for 2D idle, and a counter in SCRATCH_REG4 (trace).
- Flips go through the ring: CRTC_OFFSET_CNTL, WAIT_UNTIL for 2D and 3D idle, then CRTC_OFFSET. Each frame's
  indirect buffer starts with WAIT_UNTIL WAIT_CRTC_PFLIP (PACKET0 header 000005C8h, then 1), which must hold the CP
  until the new CRTC_OFFSET is taken at vertical sync (trace; M6 RRG p. 2-82).

### What it relies on

| Needs | Without it, in the emulator | Source |
| --- | --- | --- |
| WAIT_CRTC_PFLIP holding the CP after a ring CRTC_OFFSET | the Direct3D 9 cube torn into stripes: the next frame clears and draws the buffer on show | trace |
| GMC source datatype 5 (8 bpp through the source CLUT) | the Direct3D 7 texture is noise | trace; M6 RRG DP_DATATYPE p. 2-117 |
| GMC_DST_CLIPPING clear taking the default scissor | taskbar missing at 32 bpp; black blocks on it after the Direct3D tests | trace; M6 RRG pp. 2-92-2-93 |
| Textures sampled from the AGP aperture (7200) | the Direct3D 7 test black | trace |
| The cursor blended over a fresh copy of each line every frame | the arrow's translucent shadow darkens frame by frame over a line not redrawn | trace |

## Windows XP SP3: Catalyst 6.11 and ATI 6.13.3276

### Identification

| | Catalyst 6.11 (pre-R300 legacy) | ATI 6.13.3276 |
| --- | --- | --- |
| Package | `6-11-pre-r300_xp-2k_dd_ccc_wdm_38185.exe`, 50,523,920 bytes, driver 8.252 | `wxpradeon6133276.exe`, 11,133,176 bytes, ReleaseVersion 7.60-010914b-1461C |
| Miniport | `ati2mtag.sys` 6.14.10.6614 (trace) | `ati2mtag.sys` |
| INF IDs | `CX_38185.inf`: generic DEV_5159 and DEV_515A "RADEON 7000 SERIES", DEV_5144 "RADEON 7200 SERIES" | `atiixpag.inf`: 5144h by subsystem (001A among them), 5159h 013A, 00BA, 003A, 0038, 000A; not 013B |
| Other files | `ati2dvag.dll`, `ati2cqag.dll`, `ati3duag.dll`, `atioglxx.dll`, `atioglx1.dll` | `ati2dvag.dll`, `ati3d1ag.dll`, `ati3d2ag.dll`, `atioglxx.dll` |
| Boards | installs on both; on the 7200 also the WDM MVD codec and Rage Theater video devices; both come up at 800x600 | matches the 7200 by SUBSYS_001A1002 only; comes up at 640x480 |

### Init and mode set

The miniport saves CONFIG_XSTRAP, BUS_CNTL1, TEST_DEBUG_CNTL, AGP_CNTL, MPP_TB_CONFIG, MPP_GP_CONFIG,
MEDIA_0_SCRATCH, CRTC_MORE_CNTL, FP_HORZ_STRETCH, FP_VERT_STRETCH and DISP_PWR_MAN at start, on the 7000 also the
TMDS, LVDS, CRTC2, OVR2 and TV_PRE_DAC_MUX_CNTL registers. It writes GRPH_BUFFER_CNTL 20007F7Fh (display FIFO), on
the 7200 CRTC2_GEN_CNTL 04000000h (CRTC2 off) and VIPH_DV_LAT, DISPLAY2_BASE_ADDR E0000000h, and MMIO A0h = 0 and
A4h = FFFFFFFFh, which are in neither the M6 RRG nor `radeon_reg.h` (traces).

### 2D use

The in-box driver's packets plus TRANS_BITBLT (9Ch, GMC 02CC36FBh) for GDI's transparent blits: CLR_CMP_MSK
00FFFFFFh written in the ring, then CLR_CMP_CNTL 01000004h with the transparent colour as the source key, so function
4 skips the key, the reverse of the Rage 128's RRG (traces; [2D chapter](ati-radeon-2d.md#colour-compare)). Indirect
buffers are padded with NOP (10h) packets of up to 1567 dwords. `ati2dvag` writes DSTCACHE_CTLSTAT at MMIO 1714h (Fh),
the 2D engine's register for the destination cache, not RB2D_DSTCACHE_CTLSTAT at 342Ch, and reads MMIO 3268h
(traces; [2D chapter](ati-radeon-2d.md#host-data-line-clut-and-cache-registers)).

### 3D use

- The menu fade (GDI AlphaBlend) goes through the 3D engine: one textured quad a step (25h, 14 dwords) from an
  ARGB8888 NON_POWER2 texture (TXFORMAT 86h, TEX_SIZE 017Fh x 006Fh) onto the desktop with blending (RB3D_CNTL
  1801h, PP_CNTL 1012h). The constant alpha is PP_TFACTOR_0 [31:24], one step a frame from 01h up (trace).
- Environment bump mapping (6.13.3276, 7200): the HAL reports BUMPENVMAP but not BUMPENVMAPLUMINANCE, enumerates
  V8U8 as its only bump format, and puts the bump map on unit 2 as format 20 with BUMPED_MAP naming the unit of the
  next stage's texture; blend stage 0 stays off. It converts BUMPENVMAT into PP_ROT_MATRIX's shared-exponent pairs
  and LSCALE and LOFFSET into PP_LUM_MATRIX even for plain BUMPENVMAP, and re-sends the whole state with each draw
  (traces; [registers](ati-radeon-3d.md#bump-mapping-registers)). 3DMark 2000's bump test draws with its bump map
  on unit 2 and BUMPED_MAP 1 (PP_CNTL 0C002070h). Its surface table maps L6V5U5 and X8L8V8U8 to formats 21 and 22.
  For those formats its state emit turns blend stage 0 on as the bumped unit's colour times T2's alpha (decompiled,
  as the Windows 98 driver's). No trace reaches that path, because V8U8 is the only bump format it enumerates.
- Cube maps (6.13.3276, 7200): the HAL reports CUBEMAP and the TEXGEN vertex-processing cap; a cube map of six faces
  goes on unit 0 with CUBIC_MAP_ENABLE, faces 0-4 at CUBIC_OFFSET_T0_0-4 and face 5 at TXOFFSET_0, clamped to the
  last texel on both axes. Pre-transformed vertices carry the direction in ST0 and Q0. Direct3D's camera-space normal
  and reflection vector go through the TCL's texture generation (TEXTURE_PROC_CTL 00060011h, 00070011h) with an
  identity TEXMAT_0 and output set 0 from computed set 0; ValidateDevice passes every case (traces;
  [registers](ati-radeon-3d.md#cube-maps-and-border-colour), [TCL](ati-radeon-tcl.md#texture-coordinates)). The
  model draws each case as a reference renders it from Direct3D's rules, but for samples exactly on a texel or face
  boundary ([validation](ati-radeon-validation.md)). The Windows 98 driver (4.13.7189) reports the same caps and
  writes the same values, but lays the faces out ascending, 8 KB apart, face 5 at TXOFFSET the highest; its frames
  pass through its 16 bpp gamma ramp (traces).
- Vertex blending (6.13.3276, 7200): the HAL reports four blend matrices and blends on the chip. World matrix n goes
  to MODELPROJECT_n and, when lit, MODELVIEW_n and IT_MODELVIEW_n; the vertices go as the application gave them, the
  weights after Z, with BLEND_OP_COUNT as many as the weights and WGT_MINUS_ONE. D3DVBLEND_DISABLE with weights in
  the vertices keeps them and blends nothing. ValidateDevice passes every case (traces;
  [TCL](ati-radeon-tcl.md#vertex-blending)). The model draws every case as a reference renders it from Direct3D's
  rules ([validation](ati-radeon-validation.md)). The Windows 98 driver (4.13.7189) reports the same and writes the
  same values for every draw (traces).
- Tweening (6.13.3276 and 4.13.7189, 7200): both report D3DVTXPCAPS_TWEENING, no indexed blending and eight streams,
  and tween on the chip the same way. The factor goes first as the one weight of a six-vertex TCL draw at one point
  (VTX_FMT 00008000h), clamped (1 and 1.5 both go as 0.99999994); the tween draw (D8040008h) loads stream 0 and stream
  1 as two arrays and blends two matrices with VERTEX_BLEND_SRC_0 (80479001h), so the chip's kept weight gives
  POSITION2 t and POSITION 1 − t (traces; [TCL](ati-radeon-tcl.md#vertex-blending)). The model draws every case as
  the reference renders it.
- 3DMark 2000's multi-texturing fill rate test puts one RGB565 256x256 texture on all three units over coordinate
  sets 0, 1 and 2 (TXFORMAT 80008804h, 81008804h, 82008804h), stage 0 0081300Ah (T0 + T1) and stage 1 0081080Eh
  (T2 + current), PP_CNTL 00003070h, drawn opaque (RB3D_BLENDCNTL 01020000h); two passes of one unit (00001010h,
  0081000Ah) follow each, added (02020000h) (traces). Its frames brighten by the third layer once unit 2 is drawn;
  the emboss test's do not change.
- Texture stages (6.13.3276 and 4.13.7189, 7200): both put Direct3D's stages on the blend units alike (traces of a
  probe of 34 three-stage cases; 6.13.3276's `ati3d1ag.dll` decompiled). Colour and alpha take units apart, and
  PP_CNTL enables as many as the longer needs, the shorter's spare units passing on (TXCBLEND 00800800h, TXABLEND
  00800100h). A colour stage reading CURRENT folds into the unit before where the pair allows: after SELECTARG(X)
  nearly any op, X in CURRENT's place; after MODULATE(a, b) an ADD, ADDSIGNED or SUBTRACT(CURRENT, x) as a·b + x
  (0080308Ah: T0 × diffuse + T1); after MODULATE2X only ADDSIGNED2X. A SELECTARG of CURRENT takes no colour unit.
  Alpha folds the same pairs but skips no stage, so three stages ending in a select of current alpha (00810001h)
  take three alpha units and two colour units. With stage 2 BLENDCURRENTALPHA, colour unit 1 (008C0DC2h) then blends
  by alpha unit 0's output, stage 0's alpha, where Direct3D wants stage 1's. DOTPRODUCT3 is DOT3 at ×4 (00D0004Eh)
  with TXABLEND bit 12 in its alpha unit; BLENDFACTORALPHA is BLEND by TFACTOR alpha (008C25C2h). TEXTUREFACTOR goes
  to all three PP_TFACTOR_n. ValidateDevice gives one pass or an error: it rejects MULTIPLYADD, LERP and
  PREMODULATE, and counts SUBTRACT(x, CURRENT) after an unfolded stage twice, so DOTPRODUCT3, ADDSIGNED, SUBTRACT
  fails with TOOMANYOPERATIONS though the driver draws it on three units (traces). Read in the decompile, not
  traced: a change of COLORARG0 alone marks nothing to resend; MODULATE2X then ADDSIGNED2X folds to
  2(a·b + c − ½), Direct3D's being 2(2a·b + c − ½); the fix-up for vertices without diffuse or specular scrambles
  the alpha units' B and C.
- DxDiag's DirectDraw and Direct3D 7, 8 and 9 tests pass on both boards under 6.11 and on the 7200 under 6.13.3276;
  so do modes 1024x768 and 800x600 at 16 and 32 bpp on the 7200 under both and under the in-box driver (traces).
- Texture addressing and fog (TEXSTATE.EXE, Direct3D 8): 6.13.3276 and 4.13.7189 list every address mode; Catalyst
  6.11 and 6.2 and the in-box driver list no BORDER. D3DTADDRESS_MIRRORONCE goes as CLAMP 3 and BORDER as CLAMP 6
  under BORDER_MODE, the colour in PP_BORDER_COLOR_0; ANISOTROPIC as MIN_FILTER 9 with MAX_ANISO 1 for 2:1 and 2 for
  4:1. No driver lists table fog for Direct3D 8: 6.13.3276 loads its table (SetupFogTable) and sets the cap only under
  the registry defaults vSetD3DRegistryDefaults gives one chip family, and ignores FOGTABLEMODE otherwise (traces,
  decompiled).
- OpenGL (GLSTATE.EXE): the in-box driver has no ICD (GDI Generic). 6.11 and 6.13.3276 draw into a macro-tiled back
  buffer (RB3D_COLORPITCH 00010100h for 256 pixels). 6.11 reads it back with a 2D blit, once a glReadPixels
  (DST_OFFSET EEFFF000h on the 7200). 6.13.3276 reads it on the CPU through its own tile address function
  (`sub_69063D20`): 2 KB tiles of 256 bytes by 8 lines, and on odd bands the tiles of each pair swapped when a band
  holds an even number of tiles (the guide's 16-line checkerboard; [3D](ati-radeon-3d.md#colour-buffer-tiling)). On
  the RV100 family its depth address function hands the depth buffer to the colour one, macro, micro or both by the
  buffer's flags (traces, decompiled).
- Depth on the 7000: Catalyst 6.2, Catalyst 6.11 and the XP in-box driver set RB3D_DEPTHPITCH's bits 16 and 17, the
  depth buffer macro and micro tiled as a colour buffer: 30200h in Quake III, 30280h in Direct3D 8 (TEXSTATE.EXE),
  30100h in OpenGL (GLSTATE.EXE, 6.11); DxDiag writes 0. 6.13.3276's OpenGL driver sets the bits on the RV100's
  device IDs alone (traces, decompiled; [3D](ati-radeon-3d.md#depth-buffer-tiling)). The 7200's drivers set neither.

### DirectX VA (decompiled, traced)

6.13.3276's `ati2dvag.dll` decodes MPEG-2 for DirectX VA clients on the chip's IDCT and motion-compensation engine
([3D](ati-radeon-3d.md#mpeg-2-motion-compensation)). ATI's DVD player (Multimedia Center 7, from the retail CD) was
traced on the 7200 under XP: it plays a test DVD with every macroblock on the engine, its frames as ffmpeg decodes
them (`drv-dxva-macroblocks`, `drv-dxva-auth`).

- Registry DXVA, default 1, installs the motion-compensation callbacks. They offer DXVA_ModeMPEG2_C and _D only (no
  MoComp-only or VLD mode); _D adds the DVD subpicture buffers. The accepted configuration is raster-order
  macroblocks, off-host IDCT and grouped coefficients.
- RenderMoComp builds one indirect buffer from the macroblock-control and residual buffers: the family prefix
  (R100, RV100 and M6 one form, R200 another), a frame preamble per picture, one 31h packet per macroblock and a
  trailer. DXVA_MacroBlockPerBuffer (400) and DXVA_PM4Size (256 KB) size the buffers.
- Encryption only when the client asks with ATI's protocol GUID. Then RenderMoComp fails until a session on the
  authentication port is open, the handshake running through Locks of an `M2IA` surface. The RV200 and M7, or
  registry DVD_SWDECRYPT, use a software copy of the port; only on the RV200 and M7 does the driver also descramble.
- A private FOURCC `MIAM` surface hands ATI's own player the buffers; its packets are built in the player.
- ATI's player asks for encryption: it opens a session on the port (STATUS 4, then 0, the challenge from DATA)
  and sends scrambled coefficients. A 20 s 720x480 disc took 815,038 31h packets, about 1,350 a frame, and 2,313
  buffer prefixes; in emulated time it keeps up, about 30 frames a second (trace).
- Its setup warns "No Sound Card" and the player says it needs one; with an ES1371 both are quiet.

### Stipple, line patterns, colour keys and ROPs (decompiled)

6.13.3276's Direct3D and OpenGL drivers both load the polygon stipple RAM ([3D](ati-radeon-3d.md#stipple-and-line-pattern)).
The Direct3D paths were traced with a render state probe, on Windows 98's 4.13.7189 and XP's 6.13.3276 alike: the
same registers in every case, and every frame as the rules below draw it. The OpenGL paths are decompiled only.

- Direct3D: D3DRS_STIPPLEDPOLYGON sets PP_CNTL bit 0. STIPPLEPATTERN00-31 go to RE_STIPPLE_ADDR 0, then 32 single
  writes to RE_STIPPLE_DATA. RE_MISC is never written, so the rows are read in little bit order.
- OpenGL: one type-0 packet writes RE_MISC at 1CC4h with RE_STIPPLE_ADDR; a ONE_REG_WR burst sends the rows. 26C4h
  is never written. Rows are packed big-endian under big bit order, the offsets negated.
- glPolygonStipple turns the rows over and offsets them by the window's left and bottom.
- glBitmap draws as a stippled quad. The bitmap's top row goes at RAM row 0, offset by its left and top; an active
  glLogicOp also sets RB3D_ROPCNTL.
- Line patterns: OpenGL puts glLineStipple's pattern and factor in RE_LINE_PATTERN and, before each line
  primitive, sends it with RE_LINE_STATE in one packet: auto reset for GL_LINES alone, pointer 0, count 1.
  Direct3D writes D3DRS_LINEPATTERN's pattern and repeat alone, never RE_LINE_STATE, under the auto reset its init
  sets, so each of its lines, strips' too, starts the pattern again
  ([3D](ati-radeon-3d.md#stipple-and-line-pattern)).
- Direct3D's plane mask: D3DRS_PLANEMASK's ARGB8888 bytes, a channel written whole where its byte is not 0, to
  RB3D_PLANEMASK in the target's format ([3D](ati-radeon-3d.md#rop-plane-mask-and-dither)).
- Direct3D colour keys: init writes PP_MISC CHROMA_FUNC 3 and FFFFFFFFh to 1D3Ch. D3DRS_COLORKEYENABLE with a
  keyed texture sets TXFORMAT bit 29 on its unit and sends the surface's key to 1D38h and its format's colour masks
  to 1D3Ch in one state block ([3D](ati-radeon-3d.md#pp_misc-and-pp_fog_color)).
- ROPs: OpenGL maps glLogicOp's sixteen to RB3D_ROPCNTL [11:8] as Mesa does (GL_COPY 12, GL_XOR 6) and sets
  RB3D_CNTL bit 6 while GL_COLOR_LOGIC_OP is on. Direct3D maps D3DRS_ROP2 through a table to the same field and
  clears bit 6 for R2_COPYPEN: XORPEN 600h, NOT 500h, MERGEPEN E00h, COPYPEN C00h (traces;
  [3D](ati-radeon-3d.md#rop-plane-mask-and-dither)).

### W buffer (traced)

Direct3D's D3DZB_USEW, decompiled on XP (Rend2Reg_ZENABLE, ComputeWBufferDepth) and traced with a W buffer probe
on Windows 98's 4.13.7189 and XP's 6.13.3276: the same registers on both
([3D](ati-radeon-3d.md#depth-and-stencil)).

- Depth formats offered: 16 bits, 24 bits, and 24 bits with 8 of stencil; no 32-bit one.
- ZENABLE TRUE picks DEPTH_FORMAT 0 or 2, and USEW picks 7 or 9 (11 for a 32-bit buffer without stencil).
- SE_W0_RANGE (1DBCh) gets the runtime's W far as it comes (42C8003Fh for 100, 447A000Ah for 1000), or W far/256
  (407A000Ah) for 16 bits when W far > 256. SE_COORD_FMT's W0_NORMALIZE is set then and for 24 bits, and clear for
  16 bits with W far ≤ 256.
- The clear writes W far in the buffer's format to RB3D_DEPTHCLEARVALUE, then a Z-mask clear: D900h, FFFFh (1000
  in 16 bits) or 4242C800h.
- Table fog by W (decompiled only): SetupFogTable turns ZENABLE TRUE into USEW (on all but one ASIC class of
  vSetAsicFeatures) and fills entry i for W = i/255 of W far; Rad1SetRenderStateToHw then writes W far to SE_W0_RANGE
  and sets W0_NORMALIZE at any depth size. Fog by Z turns USEW back into TRUE
  ([3D](ati-radeon-3d.md#pp_misc-and-pp_fog_color)).

### What it probes

- Panel (FP, LVDS, TMDS), CRTC2 and TV-out registers, which the CRT-only boards lack; they read 0, as off (traces).
- Capture: CAP_INT_CNTL, CAP_INT_STATUS, CAP0_TRIG_CNTL, CAP0_CONFIG (6.13.3276); FP_GEN_CNTL, FP2_GEN_CNTL,
  VIDEOMUX_CNTL and MMIO A1Ch (traces).
- The 7200's Rage Theater over VIP, through its video BIOS (see [Video BIOS](#video-bios)).
- No ATI driver touches the DVI I2C copy at MMIO 2E0h-2E8h on either board (traces).

## Shared by ATI's Windows drivers

| Behaviour | Drivers | Source |
| --- | --- | --- |
| DST_OFFSET and DST_PITCH written in bytes, uploads only 32-byte aligned | 7189, Catalyst 6.2 | traces |
| PERSPECTIVE_ENABLE in every TXFORMAT | Catalyst 6.2 OpenGL and Direct3D, 7189 | traces |
| Blend factors in D3DBLEND encoding from Direct3D, GL encoding from OpenGL | Catalyst 6.2, 7189 | traces |
| PP_CNTL SCISSOR_ENABLE cleared with a small draw's corner left in RE_TOP_LEFT, the scene drawn after it | 3DMark 2000 Game 2 under the XP in-box driver, Catalyst 6.11 and 6.13.3276 on the 7200, and 7189 on Windows 98 (7200) | traces |
| 3D_CLEAR_ZMASK (32h) sent with the last frame's scissored draw still in PP_CNTL, RE_TOP_LEFT and RE_WIDTH_HEIGHT, the whole depth buffer expected cleared | 3DMark 2000 Game 2 under Catalyst 6.2 (Windows 98) and 6.11 (XP) on the 7000 | traces |
| Depth clear value at 1C30h | 7189 (only there), Catalyst 6.2 (also 3230h) | traces |
| Overlay gamma 1.1 and DISP_MERGE_CNTL FF000000h | 7189 | trace |
| Transparent blits keyed with colour compare function 4 (CLR_CMP_CNTL 01000004h) | XP in-box, Catalyst 6.11 | traces |

The Game 2 trace: PP_CNTL 1032h (SCISSOR_ENABLE) with RE_TOP_LEFT and RE_WIDTH_HEIGHT an 81x81 square, then PP_CNTL
1030h with RE_TOP_LEFT unchanged and RE_WIDTH_HEIGHT 2FF03FFh (1024x768). If the chip clipped at RE_TOP_LEFT without
SCISSOR_ENABLE, the scene would draw only below and right of that corner; it did so in the model, 34-47 frames in each
run, until RE_TOP_LEFT applied only under SCISSOR_ENABLE. The DDX relies on the same rule: xf86-video-ati commit
9243791322 clears SCISSOR_ENABLE so as not to write RE_TOP_LEFT, and its R100 EXA and textured-video paths write
RE_TOP_LEFT 0 with PP_CNTL lacking SCISSOR_ENABLE (DDX `radeon_exa_render.c`, `radeon_textured_videofuncs.c`).

On the 7000 Catalyst ends each Game 2 frame with seven draws under PP_CNTL 3032h and a window that moves with the
scene (e.g. RE_TOP_LEFT 01C70000h, RE_WIDTH_HEIGHT 020F0015h: x 0-21, y 455-527), then flips and sends the next
frame's 32h (0, C00h, 0) before it writes the window again. The in-box driver's clear comes after PP_CNTL 3030h and
RE_WIDTH_HEIGHT 02FF03FFh. While the model clipped the clear to the window, the Adventure scene drew mostly black from
4 s on under both Catalyst releases and right under the in-box driver; the Z-mask clear has no window
([HyperZ](ati-radeon-3d.md#hyperz)).

Speed: 3DMark 2000 at 1024x768x16 with hardware T&L scores 2650 3DMarks on the 7200 under Catalyst 6.11 (462
emulated seconds), 2530 under 6.13.3276 (466) and 2663 under the in-box driver (462); on the 7000, software T&L, 929
under Catalyst 6.11 (538) and 1056 under the in-box driver (520) (sessions on ec81a1a878). Catalyst 6.11 keeps
its vertex arrays in video memory; on the model each draw's first vertex read then waits for the previous draw's
rendering, so vertex work and rasterization do not overlap.

## Linux (Debian 6.0)

Debian 6.0 ships kernel 2.6.32, X.Org 7.5, xserver-xorg-video-ati 6.13.1, Mesa 7.7.1 and `R100_cp.bin` in
firmware-linux-nonfree. The traces ran under KMS.

### Kernel DRM: KMS (source; draws traced)

| Step | Write | Source |
| --- | --- | --- |
| 1 | Microcode: CP_ME_RAM_ADDR 0, then 256 DATAH/DATAL pairs | Linux `r100.c` |
| 2 | CP_RB_WPTR_DELAY 64, then CP_RB_CNTL BUFSZ 17, BLKSZ 9, MAX_FETCH 1 with RB_NO_UPDATE, CP_RB_BASE, RPTR reset through RB_RPTR_WR_ENA | Linux 6.12 `r100.c` |
| 3 | Write-back off on chips before R300: RB_NO_UPDATE kept, SCRATCH_UMSK 0 | Linux 6.12 `r100.c`, `radeon_device.c` |
| 4 | CP_CSQ_MODE (MMIO 744h, the queue split) 80 \| 16 << 8, CP_RB_WPTR_DELAY 0, CP_CSQ_MODE 4D4Dh, then CP_CSQ_CNTL 40000000h (CSQ_MODE 4, both streams bus master) | Linux 2.6.32 and 6.12 `r100.c` |
| 5 | Ring: PACKET0 ISYNC_CNTL 33h | Linux `r100.c` `r100_ring_start` |
| 6 | Ring test: SCRATCH = CAFEDEADh by MMIO, then PACKET0 SCRATCH DEADBEEFh through the ring, polled by MMIO | Linux 6.12 `r100.c` |

Ring commits pad with PACKET2 to a multiple of 16 dwords. Indirect buffers run by PACKET0 CP_IB_BASE (two
registers): address, length. The KMS command-stream checker accepts 3D_RNDR_GEN_INDX_PRIM (23h), and Mesa's
relocations reach the ring as a one-dword NOP (10h) after each packet, holding the relocation index (trace). Fences
in 2.6.32: WAIT_UNTIL with 2D and 3D idle-clean (bits 16, 17), the fence value to a scratch register, and
GEN_INT_STATUS SW_INT_FIRE (bit 26) through the ring (Linux 2.6.32 `r100.c`). The 7000 PCI uses the PCI GART (AIC);
the 7200 the AGP aperture (Linux `r100.c`).

### Kernel DRM: UMS, `radeon.modeset=0`

CP init (Linux 2.6.32 `radeon_cp.c`): CP_RB_WPTR_DELAY 0; CP_RB_CNTL 00040911h (1 MB ring, read-pointer write-back
on); SCRATCH_ADDR = CP_RB_RPTR_ADDR (read back) + 32, SCRATCH_UMSK 7; ISYNC_CNTL 33h by MMIO. A write-back test sets
SCRATCH_REG1 to DEADBEEFh by MMIO and polls the memory copy; on failure it sets RB_NO_UPDATE, SCRATCH_UMSK 0 and
reads registers instead. CP start writes CP_CSQ_CNTL (the DRM accepts only 20000000h or 40000000h; X passes
40000000h), then rings ISYNC_CNTL 33h, RB3D_DSTCACHE_CTLSTAT Fh, RB3D_ZCACHE_CTLSTAT 5h and WAIT_UNTIL 70000h. The
interrupt emit is PACKET0 SCRATCH_REG3 = sequence, then GEN_INT_STATUS SW_INT_FIRE. UMS allows 23h only with R100
microcode (Linux 2.6.32 `radeon_state.c`).

Traced on the 7000 when X opens DRI, in the source's order: the eight surfaces cleared, then SURFACE0 over the GART
table (bounds 0EED8000h-0EEE0000h); the PCI GART on (AIC_CNTL 3, AIC_PT_BASE 0EED8000h in video memory, AIC_LO_ADDR
E4000000h, AIC_HI_ADDR E47FFFFFh, MC_AGP_LOCATION FFFFFFC0h, AGP_COMMAND 0); RB3D_DSTCACHE_CTLSTAT Fh, polled; the
microcode; CP_RB_BASE E4000000h, CP_RB_WPTR_DELAY 0, CP_RB_WPTR from CP_RB_RPTR, CP_RB_RPTR_ADDR E4101000h,
CP_RB_CNTL 00040911h, SCRATCH_ADDR E4101020h, SCRATCH_UMSK 7, SCRATCH_REG0-2 cleared. The first boot's KMS driver
differs (Linux 2.6.32 `r100.c` r100_cp_init): CP_RB_WPTR_DELAY 40h, CP_RB_CNTL 08040911h (RB_NO_UPDATE), the
pointers zeroed under RB_RPTR_WR_ENA, CP_CSQ_MODE 1050h then 4D4Dh, CP_CSQ_CNTL 40000000h (trace).

Interrupts (trace, Debian 6.0 on the 7000): the DRM's install writes GEN_INT_CNTL 0, writes GEN_INT_STATUS back as
read (00080007h) to clear it, then enables SW_INT (02000000h). When X asks for vertical blanks it adds CRTC_VBLANK
(02000001h). Its handler reads GEN_INT_STATUS and writes back only the SW_INT and VBLANK bits it found. X re-POSTs
the board through the video BIOS (int10), which sets only the VGA CRTC, then selects the extended CRTC with it off
(CRTC_GEN_CNTL 05000000h, CRTC_EXT_CNTL 700h) while the timing registers hold their reset zeros, with that interrupt
still enabled. A CRTC that kept raising vertical blanks there would hold the CPU in the handler
([Display](ati-radeon-display.md#display-interrupts)).

### xf86-video-ati 6.13.1

- 2D through EXA. Composite at 16 bpp on the 7000, no window manager: the server redirects glxgears' depth-32 window.
  Each update is a 2D copy (GMC 12CC36F3h) of the GL buffer into the window's pixmap, then one 3D_DRAW_IMMD (29h)
  rectangle (VF_CNTL 000301B8h) sampling the 300x300 ARGB8888 pixmap in video memory (TXFORMAT C6h, NON_POWER2) onto
  the 16 bpp front buffer (trace).
- Under KMS the server sets up only "Radeon Textured Video", no overlay adaptor (Xorg log; DDX `radeon_video.c`
  RADEONInitVideo needs `!kms_enabled` for the overlay). YUY2 and UYVY use unit 0 alone: TXFORMAT 8Ah (VYUY422) and
  8Bh (YVYU422) with NON_POWER2 [7] and no log2 size, PP_TEX_SIZE (w - 1, h - 1), PP_TEX_PITCH bytes - 32, TXFILTER
  11100003h (linear, clamp to the last texel, YUV_TO_RGB), PP_CNTL 1010h. YV12 and I420 use three Y8 units, Y full size
  from coordinate set 0, U and V half size from set 1, PP_CNTL 00107070h (units and stages 0-2, PLANAR_YUV [20]), each
  stage passing T0's colour; the U plane follows Y, then V (trace; DDX `radeon_textured_videofuncs.c`).
- R100 Composite and textured video write RE_TOP_LEFT 0 and RE_WIDTH_HEIGHT from the drawable, with PP_CNTL lacking
  SCISSOR_ENABLE (DDX `radeon_exa_render.c`, `radeon_textured_videofuncs.c`).
- Xft text on 64 MB boards: each glyph's A8 coverage (TXFORMAT C0h) is added (RB3D_BLENDCNTL 21210000h) into an A8
  mask pixmap in COLOR_FORMAT 9 (RB3D_CNTL 2401h), TXCBLEND 0081000Bh routing its alpha into the colour; a solid
  source then goes over the target times the mask on unit 1 (TXFORMAT_1 010000C0h, TXCBLEND 008001AAh, 27210000h).
  A blend by an A8 target's alpha falls back to software. At 32 MB no mask is drawn so: KMS keeps EXA pixmaps out of
  video memory and UMS picks XAA (trace; DDX `radeon_exa_render.c`, `radeon_driver.c` RADEONPreInitAccel).

Overlay Xv under UMS (DDX `radeon_video.c`; traced on the 7000, every reset value as below):

| Item | DDX writes |
| --- | --- |
| Reset | OV0_KEY_CNTL GRAPHIC_KEY_FN_EQ \| VIDEO_KEY_FN_FALSE \| CMP_MIX_OR; OV0_TEST 0; FCP_CNTL FCP0_SRC_GND; CAP0_TRIG_CNTL 0 |
| OV0_LIN_TRANS, R100 | 12A00000h, 1990190Eh, 12A0F9C0h, F3000442h, 12A02040h, 175Fh |
| OV0_LIN_TRANS, RV100 and later | 12A20000h, 198A190Eh, 12A2F9DAh, F2FE0442h, 12A22046h, 175Fh |
| Gamma | 1.0 at reset (RADEONSetOverlayGamma 0); `gamma_curve_r100` holds the end segments per curve, its 1.1 entry equal to the 7189 trace |
| Window | x_off 8 added to OV0_Y_X_START and _END on R100 and RV100 (0 on R200 and later) |
| DISP_MERGE_CNTL | key mode with graphics and overlay alpha from the port attributes (default 255) |

In the trace the reset starts with OV0_SCALE_CNTL SOFT_RESET (80000000h), then OV0_AUTO_FLIP_CNTL, OV0_EXCLUSIVE_HORZ,
OV0_FILTER_CNTL and OV0_TEST 0, OV0_KEY_CNTL 20h, FCP_CNTL 4, CAP0_TRIG_CNTL 0, the colour key (OV0_GRPH_KEY_CLR_LOW
F0h, _HIGH FF0000F0h at 16 bpp), the RV100 LIN_TRANS set, gamma 1.0 (OV0_GAMMA_000_00F 01000000h: slope 100h,
offset 0) and DISP_MERGE_CNTL FFFF0000h. Each frame is one register set between OV0_REG_LOAD_CNTL 1 and 0: OV0_H_INC,
OV0_STEP_BY, the window with the x offset 8 (a 320x240 frame shown 640x480 at (100, 100) is OV0_Y_X_START 0064006Ch,
_END 024402ECh, OV0_H_INC 04000800h), the four-tap coefficients, OV0_V_INC, the accumulators, the pitches, the plane
extents and OV0_VID_BUF0-5_BASE_ADRS, then OV0_SCALE_CNTL; OV0_BASE_ADDR is written once a session. X powers the DAC
down around its mode sets (DAC_MACRO_CNTL 00070006h, then 6h) (trace).

### Mesa 7.7.1 r100 classic DRI

| | Radeon 7200 (R100) | Radeon 7000 (RV100) |
| --- | --- | --- |
| GL_RENDERER | "Mesa DRI R100 (R100 5144) 20090101 x86/MMX TCL DRI2", GL 1.3 | "Mesa DRI R100 (RV100 5159) 20090101 x86/MMX NO-TCL DRI2" |
| Draws | 194204 of 23h, none of 28h, 2Ah or 2Fh | 23h only |
| 23h dwords | [0] vertex buffer GART address, [1] 0, [2] VTX_FMT, [3] VF_CNTL with the index count in [31:16], then 16-bit indices two a dword | same, no indices |
| VF_CNTL | 354h: triangle list, indexed, RGBA, Radeon mode, TCL_ENABLE | 164h: triangle list walked as a vertex list, RGBA, Radeon mode, no TCL_ENABLE |
| VTX_FMT | 80000088h (145139 draws), 80000188h with ST1 (43221), 80000008h (5844) | 80000089h, 80000189h with ST1, 80000008h |
| TCL state | OUTPUT_VTX_SEL 02100001h; OUTPUT_VTX_FMT 80000089h, 80000189h or 80000009h; MATRIX_SELECT_0 00020001h, _1 05430000h; UCP_VERT_BLEND_CTL 30000001h or 10000001h; LIGHT_MODEL_CTL 00550162h (lighting off); PER_LIGHT_CTL 0; scalars 48-51 1.0 | written anyway: 4.1 M dwords at MMIO 2000h-2FFFh |

One interleaved vertex buffer a draw, where ATI's 7189 driver uses LOAD_VBPNTR arrays (traces). Mesa sends 23h because
`RADEON_OLD_PACKETS` is 1, and gives the RV100 no hardware TCL (chip_flags 0) (Mesa `radeon_context.h`,
`radeon_screen.c`). Every PP_CNTL it sends has SCISSOR_ENABLE set (trace; the initial state in Mesa
`radeon_state_init.c`), the scissor's corners inclusive; Mesa 20.3.5's `radeonEmitScissor` sets or clears the
bit. RB3D_CNTL is 9107h: blend, plane mask, DITHER_ENABLE, Z, RGB565 (trace).

### Mesa 7.7.1 under UMS (DRI1)

Under UMS the same driver runs as DRI1: X and each GL client take turns on one hardware lock in the DRM's shared
area, and the client's buffers are the ones the DDX laid out in video memory.

| Item | Behaviour | Source |
| --- | --- | --- |
| Visuals | Set by the screen depth: 16 bpp gives a 16-bit depth buffer and no stencil, 24 bpp 24-bit depth and 8-bit stencil. The DDX's DepthBits option does not reach them | Mesa `radeon_screen.c` radeonInitScreen |
| Stencil at 16 bpp | Asked for anyway, it is kept in software (swStencil): each stencilled span is read back from the colour buffer | Mesa `radeon_screen.c` radeonCreateBuffer |
| Buffers | Front, back and depth sized for the virtual screen; textures get what is left. With no Virtual line the 7000 has 11776 KB of textures at 16 bpp and 2624 KB at 24 bpp; with Virtual 640 480, 25088 KB | Xorg logs |
| A frame (7200, Enemy Territory) | Draws are 23h from vertex buffers in the AGP aperture; one PAINT_MULTI (9Ah) colour clear and about two 3D_DRAW_IMMD (29h) depth-clear rectangles (VTX_FMT 80000008h, VF_CNTL 000301B8h); the swap is a register blit ending in DST_HEIGHT_WIDTH, not timed to the vertical blank | trace |
| Scratch registers | SCRATCH_REG0 the frame count, REG1 the dispatch count, REG2 the clear count, REG3 the interrupt sequence, about nine a frame | trace; Linux 2.6.32 `radeon_drv.h` |

### Driver bugs and quirks

- Mesa leaves GL_DITHER on, and a blended pixel is dithered again: Enemy Territory's crosshair, whose texels outside
  its lines have alpha 0, lifts the light sky behind it a step in the dither's pattern, a faint box, as ATI's Radeon
  SDK note on dithering describes for blended pixels (trace).
- Mesa writes the TCL state on the RV100, which has none (trace).
- The relocation NOP after each packet stays in the stream (trace).
- UMS, 16 bpp: the visual's stencil is in software, so a client that enables GL_STENCIL_TEST draws through Mesa's
  software rasterizer (RADEON_FALLBACK_STENCIL, Mesa `radeon_state.c`). Its blending reads the colour buffer through
  `_generic_read_RGBA_span_RGB565_MMX`, which uses PSHUFW, an instruction SSE added, behind a check for MMX alone
  (Mesa `drivers/dri/common/spantmp2.h`, `x86/read_rgba_span_x86.S`). A Pentium II faults on it: SIGILL, trap 6, at
  `radeon_dri.so` + 17D854h, under `_swrast_blend_span` (Quake III, libSegFault backtrace).
- UMS: Quake III 1.32b's signal handler calls GLimp_Shutdown, whose X requests wait on an X server blocked in
  DRM_IOCTL_LOCK on the lock the faulting client holds: both wait, the screen stays black, and the board sees no
  further access (id's Quake III 1.32b source, `linux_signals.c`; guest `/proc` state). r_stencilbits 0 or X at 24
  bpp avoid the fault.
- UMS: when one command buffer's textures do not fit the texture heap, validating a later one evicts one validated
  earlier in the same buffer, whose offset is already patched into the packets, so its draws sample the newcomer's
  texels (Mesa `radeon_cs_legacy.c` cs_process_relocs, `radeon_bo_legacy.c` bo_vram_validate). Quake III on the 7000
  at 24 bpp with no Virtual line (2624 KB of textures) shows other textures on walls by demo frame 400; with Virtual
  640 480 every frame compared equals KMS's (frame-matched screenshots). The wrong frames are the same, bit for bit,
  on one thread with `RADEON_JIT=verify`.
- UMS: when radeon_cs_space_check_with_bo flushes the command buffer inside radeonRefillCurrentDmaRegion, the
  function allocates again into the DMA record the flush has already moved to the wait list; with the GART heap full
  the record is left with no buffer, and the next flush reads its size through NULL (Mesa `radeon_dma.c`). Enemy
  Territory on the 7000 (software TCL) dies so at the demo's start at 16 and 24 bpp: SIGSEGV, CR2 0Ch, in
  radeonReleaseDmaRegions under rcommonFlushCmdBuf (libSegFault backtrace). The 7200 (hardware TCL) runs in the same
  5 MB of GART textures, and the 7000 runs with Option "GARTSize" "32" (29 MB).

### Performance on the model

| Workload, 640x480x16 | Radeon 7000 | Radeon 7200 |
| --- | --- | --- |
| Quake III demo four | 31.2 fps (31.5 at earlier builds) | 37.6 fps (38.0), 1260 frames, traced or not |
| Enemy Territory timedemo | 17.2 fps (17.3) | 23.1 fps (23.3) |

- glxgears on the 7000: 397 fps at 16 bpp with Composite off (393 under LXDE); with Composite on it gets the depth-32
  ARGB visual, 380 fps bare and 104 under LXDE; 300 fps at 24 bpp with Composite (traces). The 24 bpp figure was 393
  before the model held WAIT_UNTIL's WAIT_CRTC_VLINE (d5c834dd87): the DDX sends a vline wait with every DRI2 swap
  copy, CRTC_GUI_TRIG_VLINE with the window's rows, INV and STALL, then WAIT_UNTIL 8 (`radeon_dri2.c`,
  `RADEONWaitForVLine` in `radeon_commonfuncs.c`; Linux 2.6.33 `r100_cs_packet_parse_vline` passes it), and the CP
  waits while the raster is inside those rows (M6 RRG pp. 2-82, 2-201). About 0.8 ms a frame for gears' window; a
  full-screen game waits for the blank on each swap.
- The KMS kernel sets RB_NO_UPDATE and reads CP_RB_RPTR by MMIO (`radeon_ring_free_size`), so the RPTR copy rule
  (written per RB_BLKSZ block and when the ring empties; M6 RRG p. 2-125, R5xx guide pp. 20-21) never shows under it.
- x11perf on the 7000: 500x500 copywinwin 2370/s at 16 bpp, 1180/s at 24; fills 4730/s and 2360/s, about 2.4 GB/s of
  pixel traffic at both depths (traces).
- Textured Xv: 320x240 frames shown at 640x480 run at 46-55 fps at 16 and 24 bpp (trace).
- Under UMS (DRI1), 640x480: Quake III 37.1 fps on the 7000 at 16 bpp (r_stencilbits 0) and 36.5 at 24 bpp, 46.7 on
  the 7200 at both; Enemy Territory 18.8 fps on the 7000 (GARTSize 32) at 16 bpp and 18.7 at 24, 26.3 and 23.2 on the
  7200 (timedemos).

## Untraced open-source drivers

From source reading only; listed for what they need that the traced drivers do not.

| Driver | Differs from the traced drivers | Source |
| --- | --- | --- |
| NetBSD radeonfb (trunk 5c3499d0b59f) | own POST-table interpreter, reading the table revision at header + 0 where xf86 reads header + 4; CLOCK_CNTL_INDEX written as a whole dword and cleared after each PLL write, so it programs PPLL_DIV_0 with DIV_SEL 0; refuses to attach unless BIOS_0_SCRATCH keeps 55555555h and AAAAAAAAh; SURFACE_CNTL SURF_TRANSLATION_DIS; never sets the GMC pitch-offset bits, relying on DEFAULT_PITCH_OFFSET; spins on RB2D_DSTCACHE_CTLSTAT bit 31 with no time-out; TMDS_PLL_CNTL A27h on RV100; AGP_CNTL 00100000h; BUS_CNTL1 F0h | `radeonfb.c`, `radeonfb_bios.c` |
| Haiku radeon | ring and indirect buffers in PCI GART memory (VRAM gave "serious coherency problems"); RPTR write-back at page + 0, SCRATCH_ADDR page + 32, SCRATCH_UMSK 3Fh; TV-out through a Rage Theater found by VIP ID 4D541002h on channels 0-3; TV FIFO handshake waits for ACK = 1; video DMA through DMA_VID_TABLE_ADDR | Haiku `CP_setup.c`, `theatre_out.c`, `DMA.c` |
| X.Org kdrive | feeds the primary queue by PIO through the MMIO 1000h-11FCh window, CP_CSQ_CNTL 10000000h (PRIPIO_INDDIS) | kdrive ati driver |
| Linux 2.4 radeonfb 0.1.4 | PLL programmed by rewriting PPLL_REF_DIV and PPLL_DIV_3 until they read back, no atomic-update handshake; hangs if a field does not read back | `radeonfb.c` |
| QEMU ati-vga (9751c62358) | RV100 2D only; EDID on GPIO_DVI_DDC; MC_STATUS 5 and RBBM_STATUS 64 where hardware reads 7 and 140h; no PLL, so an ATI x86 BIOS does not POST. A pending CP series needs SCRATCH_REG0-5 ("Xorg starts but quickly hangs" without them) and logs type-3 packets only, so glyphs do not draw; tested on Debian 6.0 with `radeon.modeset=0` | QEMU `hw/display/ati*.c`; "ati-vga: Implement r100 CP engine" |

## Driver flows

| Block | Catalyst 6.2 (98) | 4.13.7189 (98) | XP in-box | Catalyst 6.11, 6.13.3276 (XP) | Linux KMS + Mesa 7.7.1 |
| --- | --- | --- | --- | --- | --- |
| CP | PCI GART ring, CSQ_MODE 8, scratch copies | CP packets | ring and IBs, in the AGP window on the 7200 | ring and IBs, NOP padding | ring and IBs, CSQ_MODE 4, CP_CSQ_MODE 4D4Dh |
| Fences | SCRATCH_REG5 | — | SCRATCH_REG4, WAIT_UNTIL 2D idle | — | scratch, SW_INT_FIRE |
| 2D | 9Ah, 91h, 92h, 93h, 94h, 95h, 98h | 93h with two glyph headers, register host data | 9Ah, 9Bh, 94h, 19h, 1Eh, 2Ch | as in-box plus 9Ch | EXA |
| 3D draw | 25h (GL), 29h (D3D) | 28h by index (GL TCL), 2Ah (D3D TCL), 25h | 29h | 25h menu fade | 23h |
| TCL | none (RV100) | GL and D3D, D3D fog and lights | hardware T&L on the 7200 (3DMark 2000) | hardware T&L on the 7200 (3DMark 2000) | 7200 only |
| Depth clear | 32h, value at 1C30h and 3230h | 32h with 3FC03FC0h, value at 1C30h only | — | — | — |
| Flip | — | — | ring CRTC_OFFSET, WAIT_CRTC_PFLIP | — | — |
| Overlay | — | OV0, gamma 1.1, range keys | — | — | textured Xv |

## Verify

The ctest `ATI.Radeon` runs `ati_radeon_tests` from `tests/video/ati/vid_ati_radeon_test.c`. Functions that hold a
driver's traced behaviour:

| Test function | Driver behaviour it checks |
| --- | --- |
| `config_tests`, `r100_agp_tests` | the 7000's configuration space; CFG_ATI_REV_ID 3 under PCI revision 0 on the 7200 |
| `mc_channel_tests`, `memory_tests` | the 7200 BIOS's per-channel sizing; MC_STATUS and CONFIG_MEMSIZE as POST reads them |
| `clock_tests`, `clk_pwrmgt_tests`, `ppll_tests` | the BIOS delay routine c000:6ef9; the 7200 BIOS's memory opcodes 3 and 4; Catalyst 6.2's 640x480 PPLL update |
| `ddc_tests`, `i2c_tests` | EDID on the VGA pads; the 7189 I2C stop sequence |
| `config_block_tests`, `dma_tests` | the CONFIG block and DTAQ_AVAIL as the Catalyst 6.2 VXD reads them |
| `surface_tests`, `display_tests` | Catalyst 6.2's desktop surface and CRTC |
| `overlay_tests` (with `overlay_gamma_tests`) | the 7189 DirectDraw overlay and its gamma values |
| `irq_tests` | Linux `r100_irq_set` |
| `cp_tests`, `cp_wait_tests` | Catalyst's CP start; XP's WAIT_CRTC_PFLIP after a ring flip |
| `twod_tests`, `clut_tests`, `hostdata32_tests`, `smalltext_tests` | the 7189 mip upload at E309F200h with a 16-byte pitch; XP's LOAD_PALETTE + GMC 5CCC14F2h; XP's GMC 54CC36F2h taskbar; SMALLTEXT as Catalyst 6.2 (one header) and 7189 (headers 07080901h/07080109h) send it |
| `trans_blit_tests` | Catalyst 6.11's keyed TRANS_BITBLT (CLR_CMP_CNTL 01000004h, key 005A7EDCh, mask 00FFFFFFh) |
| `threed_depth_tests`, `threed_rect_tests`, `threed_pixel_tests` | Z-mask layouts, the 1C30h alias, R100 3FC03FC0h; rectangle corner orders of the 7189, XP and DRM; blend encodings, auxiliary scissors, RE_TOP_LEFT under SCISSOR_ENABLE |
| `threed_route_tests`, `threed_perspective_tests`, `threed_level_tests`, `threed_dxt_tiled_tests` | Catalyst Quake III's ST_ROUTE, PERSPECTIVE_ENABLE, level tilings and DXT |
| `threed_bus_texture_tests` | textures outside video memory (XP on the 7200) |
| `threed_npot_texture_tests`, `threed_yuv_texture_tests`, `threed_planar_yuv_texture_tests` | X's Composite and textured video |
| `threed_vertex_buffer_tests` | Mesa's and the DRM's draw packets |
| `tcl_port_tests`, `tcl_draw_tests`, `tcl_clip_tests`, `tcl_guard_tests`, `tcl_fog_tests`, `tcl_light_tests` | the 7189 TCL: ports, Quake III's 2D draw at z = -w, clipping, guard band, Direct3D fog and lights |
| `engine_time_tests`, `trace_tests` | engines taking time; `BOX_VIDEO_TRACE` |

Environment switches: `BOX_VIDEO_TRACE` logs every register and PLL access (with `fb` in its value, video memory
too); `RADEON_GFX3D` names the gfx3d backend (default auto, a host GPU (Metal, Vulkan, OpenGL) else `software`); `RADEON_JIT` sets the span compiler (`1`, `0` or
`verify`).

## Open hardware checks

| Area | Evidence needed |
| --- | --- |
| SMALLTEXT | What 7189's microcode takes from a glyph's second header dword. |
| Scissor | That the R100 ignores RE_TOP_LEFT while PP_CNTL SCISSOR_ENABLE is clear, and keeps RE_WIDTH_HEIGHT. |
| Depth clear value | Whether 1C30h/1C34h and 3230h/3234h are one register pair on an R100 and an RV100. |
| Overlay merge | What DISP_MERGE_CNTL FF000000h (graphics alpha 0, key mode) shows on hardware: the guide reads it as graphics blanked where the key is false. |
| Overlay gamma | The fixed segments of OV0_GAMMA_SEL 2 between the programmable ends. |
| R100 revision | CFG_ATI_REV_ID of a retail Radeon 7200; whether its ICD reads "Radeon DDR". |
| Rage Theater | The 7200's VIP answer, and whether a Theater ID lets XP's first boot switch from VGA. |
| CLK_PWRMGT_CNTL | MC_BUSY and DLL_READY after POST on an R100 (an M6 reads 00113400h: MC_BUSY 1, DLL_READY 0). |
| A10h | What MMIO A10h is and when [15:0] reads 3333h on an R100; whether the 7189 driver waits on it. |
| AMCGPIO | What Catalyst 6.2's 5Ah board id on AMCGPIO selects. |
| Microcode | Whether any ATI driver reads the CP microcode back. |
| Unknown registers | Catalyst 6.2's 1D60h, 2D64h, 3260h; XP's 3268h, A0h, A4h, A1Ch. |
| Composite | The 16 bpp Composite path once drew black; it was not seen again, and the change that fixed it is not known. |
| XP hardware T&L | Where 3DMark 2000's time goes on the 7200 under XP. |

## Model choices

- CFG_ATI_REV_ID 3 on the R100: no public R100 register dump; 3 makes the 7189 ICD name a retail board "Radeon DDR",
  and Linux `radeon_clocks.c` expects an R100 above A13. The RV100 reads 1, from a hardware dump.
- SMALLTEXT reads as many header dwords a glyph as the loaded microcode build takes, one for a build not traced, and
  takes the geometry from the first.
- RE_TOP_LEFT applies only while SCISSOR_ENABLE is set; RE_WIDTH_HEIGHT always.
- 1C30h and 1C34h reach RB3D_DEPTHCLEARVALUE and ZMASKOFFSET, as before HyperZ moved them (Linux commit d524c813).
- DISP_MERGE_CNTL key mode is a plain key mix; the global alphas are left out.
- The overlay gamma curve is 1023 · (x / 1023)^(1/γ), as the DDX's segments fit.
- Neither board carries a Rage Theater, tuner or other multimedia part: I2C address bytes go unacknowledged and the
  VIP reads ID 0, where the retail 7200 VIVO's Theater would answer 4D541002h.
- CLK_PWRMGT_CNTL reads MC_BUSY 0 and DLL_READY 1.
- DMA channels run a table as soon as it is queued: DTAQ_AVAIL reads the queue depth, 2 and 8.
- Panel, CRTC2, TV-out, capture and undeclared registers keep what is written and read 0 at reset.
- Cursor mode 1's AND bit XORs the colour onto the screen, as a Windows colour cursor's masks do.
- Textures outside video memory (AGP, PCI GART) are copied in at each draw packet that samples them.

## Sources

- ATI drivers traced on the model: Catalyst 6.2 for Windows 98/ME (`6-2_wme_dd_cp_30314.exe`,
  https://drivers.amd.com/drivers/6-2_wme_dd_cp_30314.exe); ATI Radeon 4.13.7189 for Windows 98/ME
  (https://drivers.amd.com/drivers/old/wmeradeon4137189.exe); Windows XP SP3's in-box `ati2mtag`/`ati2dvag`
  6.14.10.6462; Catalyst 6.11 pre-R300 legacy for XP/2000
  (https://drivers.amd.com/drivers/6-11-pre-r300_xp-2k_dd_ccc_wdm_38185.exe); ATI Radeon 6.13.3276 for XP
  (https://drivers.amd.com/drivers/old/wxpradeon6133276.exe). AMD's server needs a Referer header; The Retro Web holds
  copies (https://theretroweb.com/chips/4060, https://theretroweb.com/chips/4061). Traces, and RE of `ATI2VXAG.VXD`,
  `ATI2I9AG.DLL`, `ATIO9XXX.DLL` and `ati2mtag.sys`.
- Video BIOSes: Radeon 7000 PCI 113-85534-101 (https://archive.org/details/ati-7000-pci-w-25-p-10-soic-8); Radeon
  64MB DDR VIVO 113-70702-100
  (https://theretroweb.com/expansioncard/bios/retail-70702-6a33f02cd3bcf613909629.BIN). Traces and RE.
- ATI Technologies, "Mobility M6 Register Reference Guide", RRG-216M6-00-01OEM Rev 0.01, August 2000: CSQ_MODE, the
  WAIT_UNTIL conditions, DP_DATATYPE, DST_OFFSET notes, OV0 and DISP_MERGE_CNTL.
- ATI Radeon SDK: the note on dithering blended pixels. Rage 128 SDK 6.5.1: SMALLTEXT (pp. F-21-F-22).
- Linux radeon DRM, v2.6.32 (`radeon_cp.c`, `radeon_state.c`, `radeon_irq.c`, `r100.c`) and v6.12 (`r100.c`,
  `radeon_device.c`): CP start, fences, interrupts, Z-mask clears (https://git.kernel.org); commit d524c813 "drm:
  radeon hyperz support.." for the clear value's old offsets.
- xf86-video-ati 6.13.1 (https://xorg.freedesktop.org/releases/individual/driver/): `radeon_video.c`,
  `radeon_exa_render.c`, `radeon_textured_videofuncs.c`; commit 9243791322 "r200: fixup scissors for DDX".
- Mesa 7.7.1 (traced) and 20.3.5 (read), classic r100 driver `src/mesa/drivers/dri/radeon/`
  (https://archive.mesa3d.org/).
- NetBSD `sys/dev/pci/radeonfb.c` (5c3499d0b59f); Haiku radeon accelerant and kernel driver; X.Org kdrive ati
  driver; Linux 2.4 radeonfb 0.1.4 (Ani Joshi); QEMU `hw/display/ati.c` (9751c62358) and the unmerged "ati-vga:
  Implement r100 CP engine" series.
- Debian 6.0 package versions: https://archive.debian.org/debian/dists/squeeze/.
- Repository: `src/video/ati/vid_ati_radeon*.c` (the model, with the driver notes in its file headers),
  `tests/video/ati/vid_ati_radeon_test.c`.
