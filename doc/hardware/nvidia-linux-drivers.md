# NVIDIA Linux drivers: gaps against the Windows drivers

What the Linux drivers do on the RIVA 128 (NV3), RIVA TNT (NV4) and GeForce 256 (NV10) that NVIDIA's Windows drivers
do not, one entry per gap, for later bug reports and driver fixes. The Windows side comes from the Driver behaviour
sections of [nvidia-nv3.md](nvidia-nv3.md), [nvidia-nv4.md](nvidia-nv4.md) and [nvidia-nv10.md](nvidia-nv10.md). Each entry gives:

- **Linux**: what the Linux driver does.
- **Windows**: what NVIDIA's Windows drivers do on the same chip.
- **Hardware**: the effect on a real board, inferred from the sources, NVIDIA's `nv4ref.h` or the driver having shipped.
  Nothing here was run on a real board.
- **Evidence**: source file and line at the distribution's package version, or the trace lines.
- **Emulator**: whether the emulator tolerates it now, and since which commit.
- **Report**: where a bug report or fix would go.

Versions:

- Debian 3.0: Linux 2.4.18 (`kernel-source-2.4.18` 2.4.18-14.3, rivafb 0.9.2a), XFree86 3.3.6, Utah-GLX
  0.0-cvs-20010702-3.
- Debian 5: NVIDIA 71.86.15 on X.Org 1.4.2.
- Debian 6: Linux 2.6.32 (`linux-source-2.6.32` 2.6.32-48squeeze6), xf86-video-nv 2.1.17-3.
- Debian 7: Linux 3.2 (`linux-source-3.2` 3.2.78-1).

## xf86-video-nv (`nv`)

### Linear DMA objects without the PTE present bit

- **Linux:** writes its VRAM and pushbuffer DMA objects as linear, page table present, and their PTE as `…|2`:
  read-write, bit 0 (present) clear.
- **Windows:** sets the present bit in every PTE.
- **Hardware (inferred):** runs; the chip ignores bit 0 for a linear object.
- **Evidence:** `src/nv_hw.c:1083-1085` (`PRAMIN[0x0800..0x0802]` = `00003000h`, limit, `00000002h`) and
  `:1125-1128` (pushbuffer object `00003002h`, PTE `FbUsableSize | 2`).
- **Emulator:** the pusher accepts it since 0a7ed783a5 (it used to stop with DMA GET at 0, X hung in `NVSync`). Other
  DMA users accept it since f49709641c.
- **Report:** none needed: the hardware takes it.

### NV4 pushbuffer reached through the card's own BAR1

- **Linux:** on the TNT, the pushbuffer object targets PCI (`|= 00020000h`) at `FbAddress + FbUsableSize`. The
  pusher reads video memory through the board's own PCI aperture.
- **Windows:** not documented for NV4. NV3's 3.37 ICD puts its pushbuffers in system or AGP memory (DMA targets 2
  and 3).
- **Hardware (inferred):** runs.
- **Evidence:** `src/nv_hw.c:1144-1148`.
- **Emulator:** works since 0a7ed783a5.
- **Report:** none needed.

### Drawing on unbound surfaces

- **Linux:** binds no DMA object to its class 42h surface object (`PRAMIN[0x0804]` = `01008042h`). It marks the
  context valid in PGRAPH and draws on the surfaces' reset state.
- **Windows:** not documented whether NVIDIA's drivers bind them; XP draws through class 42h surface pairs (formats 6,
  10 and 11).
- **Hardware (inferred):** runs: `nv4ref.h` resets `BLIMIT` with `TYPE_NULL` (no limit).
- **Evidence:** `src/nv_hw.c:1087-1090` and `:1159` (`CTX_VALID`). Before the fix, NV4_TRACE=errors showed
  `PGRAPH BLOCKED class=4a sub=6 method=0404 data=04000300`: its 1024×768 clear, surface format 6, pitch 4096.
- **Emulator:** surface limits reset to `80FFFFFFh` since cff2170e5c.
- **Report:** none needed.

### The TNT's surface bit in NV10 objects

- **Linux:** on the GeForce 256 too, writes its drawing objects with the TNT's "2D surface bound" bit 24 set in word A
  (`0100804Ah`, class 4Ah) and binds no surface through the object.
- **Windows:** NVIDIA's NV10 drivers bind the surface with method `198h`/`19Ch`, which sets bit 25.
- **Hardware (inferred):** runs; the NV5 and later PGRAPH takes either bit.
- **Evidence:** NV4_TRACE=errors before the fix: `PGRAPH BLOCKED class=4a channel=0 subchannel=6 method=0404
  data=04000300 context=0100804a/00000e02/00000000 surface=00000077`; X hung at its first clear.
- **Emulator:** NV10 takes bit 24 since 14058c3e4c; NV15 since bc3d7b8f80 (there `nvidiafb`'s glyph blits, class
  `4Ah` method `0C00h`, and `nv`'s first rectangle, `0404h`, were refused: "DMA Wait Lockup", garbled console text, X
  hung).
- **Report:** none needed.

### Locks the chip on exit, so the next VBE user relies on the BIOS's unlock

- **Linux:** `RivaLeaveVT` and `RivaCloseScreen` restore the text mode and lock the extended CRTC (SR06 = `99h`).
- **Windows:** XP's `nv3` unlocks SR06 before its accesses, over a million times in a session, and never relies on
  the lock state another user left.
- **Hardware (inferred):** runs. The ELSA BIOS reads `3D0h` as `FFFFh` while the chip is locked and unlocks through
  SR06.
- **Evidence:** `src/riva_driver.c:233`, `:254`; `src/riva_hw.c:59-67`. Seen as `vesa` hanging in VBE `4F15h`
  (DDC) when it started after `nv` on the ELSA RIVA 128, with VBE memory reading 2048 kB.
- **Emulator:** the RMA ports read `FFh` while the chip is locked since 75c145fb28.
- **Report:** none needed.

### RIVA 128 console background after X: AR00 = 20h

- **Linux:** the RIVA path reaches the VGA ports at PRMCIO plus the X server's `IOBase`, which only the mode save
  sets. The first `vgaHWSave` saves the colormap first, so `RivaDisablePalette` reads `60100Ah`, not Input Status 1
  (`6013DAh`), then writes `20h` to the attribute port. The console left the flip-flop on data (its last write was
  index `20h`), so `20h` lands in AR00; X saves it and restores it at each VT switch and at exit. The console's
  background is then DAC entry `20h` (`15h,0,0`): dark red.
- **Windows:** no such path.
- **Hardware (inferred):** the same, unless a read of `60100Ah` resets the flip-flop (open: nvidia-nv3.md "Open
  hardware checks").
- **Evidence:** 2.1.17 `src/riva_setup.c:116-123`. `gsys-lx-nv.sh` on `nv3_pci`: the only `60100Ah` read, then
  `W 6013C0 20h`; the save reads AR00 as `20h`; shots `vt-text` and `x-exit` show the background (85,0,0).
- **Emulator:** a PRMCIO read outside `3B0h`-`3DFh` does nothing.
- **Report:** `nv`: call `vgaHWGetIOBase` before the first save.

### RIVA 128 PGRAPH DEBUG_0 written as one fixed value

- **Linux:** each state load writes `1230001Fh` to PGRAPH DEBUG_0 (`400080h`): bits 4:0 set together, from the
  fixed NV3 PGRAPH table. It never pulses bits 3 and 2 on their own and never reads the register back.
- **Windows:** NVIDIA's RM pulses bits 3 and 2 at each channel context load (`12300018h`, `12300014h`, then
  `12300010h`; NT4 `nv3_mini` `grLoadChannelContext`), and reads the register back.
- **Hardware (inferred):** runs; bits 3:0 do not read back (envytools `hwtest/pgraph_state.cc`, mask `13311110h`).
- **Evidence:** 2.1.17 `src/riva_tbl.h:80-82` (`nv3TablePGRAPH`, entry `20h` = `1230001Fh`), loaded by
  `src/riva_hw.c:725` (`LOAD_FIXED_STATE(nv3,PGRAPH)`). Debian 5's 2.1.10 on `nv3_pci`: 11 writes, all
  `W 400080 1230001F`, no read; case `drv-pgraph-nv3-debug0` covers NVIDIA's drivers only.
- **Emulator:** bit 0 resets the drawing state; the write takes either sequence.
- **Report:** none needed.

### RIVA 128 gamma: no palette outside 8 bpp

- **Linux:** the RIVA path's `RivaDACLoadPalette` returns at every depth but 8, and its NV3 state writes
  `GENERAL_CONTROL` = `00100100h` (bits 5:4 clear). At depth 24 `xgamma -gamma 0.5` succeeds and changes nothing.
- **Windows:** XP's in-box driver sets bits 5:4 and loads each ramp; 3.37 loads the ramp but leaves them clear
  ([display chapter](nvidia-nv15-display.md#dac-ports-and-palette)).
- **Hardware (inferred):** no gamma above 8 bpp.
- **Evidence:** 2.1.10 `src/riva_dac.c:203`, `src/riva_hw.c:672`; the NV4 path sets them (`src/nv_hw.c:921-922`).
  `gsys-lx-nv.sh` on `nv3_pci`: no DAC write between the gamma shots, the grey root 128 before and under the ramp.
- **Emulator:** nothing to model.
- **Report:** `nv`: load the palette at every depth on NV3 and set bits 5:4, as the NV4 path does.

### RIVA 128 left lit through ACPI standby

- **Linux:** no kernel driver takes the RIVA 128 under `nv`, and X gives the console its text mode back before the
  suspend. Nothing turns a sync, the screen or the DAC off, so the monitor shows the console through
  `echo standby > /sys/power/state`.
- **Windows:** before standby XP's in-box driver writes `CR1A` = `7Ch` (vertical sync off) and `SR01` bit 5; 3.37
  (98) writes `CR1A` = `FDh`. Both go black.
- **Hardware (inferred):** the board stays in D0 and keeps scanning out in S1.
- **Evidence:** `gsys-lx-nv.sh` on `nv3_pci`: from `SLEEP standby` to the sleep, the last `CR1A` is `06h`, `SR01`
  `01h` and `CR17` `C3h`. The only configuration-space writes there come before X's text-mode restore: the
  command register, the BARs and the ROM base, rewritten with the values they hold, none above `3Ch`. The asleep
  shot shows the kernel's "Suspending console(s)". `gsys-pwr` under 3.43 and 3.37 on the same board.
- **Emulator:** nothing to model.
- **Report:** none needed.

## nouveau (DRM; DDX on top)

### Linear DMA objects without the PTE present bit

- **Linux:** the same as `nv`, for pushbuffers and for the notifier (PTE `00040002h`).
- **Windows:** sets the present bit.
- **Hardware (inferred):** runs.
- **Evidence:** 2.6.32 `nouveau_object.c:702-716` (`pte_flags` is bit 1 only). 3.2 `nouveau_object.c:519-535`
  (`flags2 |= 2`).
- **Emulator:** the pusher since 0a7ed783a5 (before it: `PFIFO_INTR 00010000h`, then "GPU lockup"). Notifiers and other
  DMA users since f49709641c (before it: a NOTIFY wrote no record and PGRAPH held the next method).
- **Report:** none needed.

### NV04 detection needs the foundry bits

- **Linux:** takes a chip as NV04/NV05 only if `(PMC_BOOT_0 & FF00FFF0h) == 20004000h`, which needs foundry 2
  (TSMC) in bits 31:28.
- **Windows:** XP's in-box driver and Detonator 3.68 run with or without those bits.
- **Hardware (inferred):** TSMC TNTs read `2004xxxxh` and are detected. A TNT from another foundry would be
  "Unsupported chipset".
- **Evidence:** 2.6.32 `nouveau_state.c:661`; 3.2 `nouveau_state.c:1164`.
- **Emulator:** `PMC_BOOT_0` reads `20044000h` since d90af399ee.
- **Report:** upstream nouveau if a non-TSMC NV04 exists; otherwise none.

### PGRAPH method access left at its reset value

- **Linux:** `nv04_graph_init` never writes `PGRAPH_FIFO` (`400720h`). Only `nv04_graph_fifo_access` toggles bit 0
  later, read-modify-write.
- **Windows:** NVIDIA's drivers write the register themselves.
- **Hardware (inferred):** runs: `nv4ref.h` resets access to ENABLED.
- **Evidence:** 2.6.32 `nv04_graph.c:467` (init) and `:514-523`. Before the fix, NV4_TRACE showed the kernel channel's
  methods enqueue up to the 71st data dword of a 1024×16 type-E blit (`6BE8h = 00100400h`, data from `C00h`), 126
  methods in all. Nothing followed while DMA PUT kept rising, and fbcon logged "GPU lockup".
- **Emulator:** reset value ENABLED since e8e8ebe85f. On the GeForce 256 too (Linux 3.2's NV10 init writes no
  `400720h` either; the same stop at the 127th method, a type-E glyph `4Ah:0D04h`), since 65ad08696c. On the GeForce2
  GTS (the same stop at the 127th method, "GPU lockup" at load) since 08949eae4e.
- **Report:** none needed.

### No software methods for class 4Ah context binds (2.6.32)

- **Linux 2.6.32:** handles only the fence (`150h`) and operation (`2FCh`) software methods. The TNT raises the
  context binds `188h`, `18Ch` and `198h` of class 4Ah as software methods, and 2.6.32 leaves them unhandled.
- **Linux 3.2:** handles them.
- **Windows:** NVIDIA's resource manager handles them; not traced under Windows. 71.86's RM on Linux traces
  them as `NV4 PGRAPH SOFTWARE addr=00006188 data=00002077`.
- **Hardware (inferred):** fbcon acceleration stops and falls back to software; X then waits on a fence.
- **Evidence:** 2.6.32 `nv04_graph.c:554-569`; 3.2 `nv04_graph.c:1122-1128` (`nv04_graph_mthd_bind_*`).
- **Emulator:** the TNT takes them as software methods, as the hardware does. Debian 6's nouveau stops there on
  e8e8ebe85f and later: its fbcon logs `PGRAPH_NOTIFY - Ch 0/3 Class 0x004a Mthd 0x0198`, `0x0188` and `0x018c`
  (`ILLEGAL_MTHD`, `PROTECTION_FAULT`), then "GPU lockup - switching to software fbcon". A real TNT is inferred to do
  the same, so Debian 6's nouveau is N/A on the TNT; Debian 7's is the nouveau test. nouveau sets `DEBUG_3` bits 29
  and 30 on the TNT too, but NVIDIA's 71.86 does so on the TNT2 only. The TNT2 runs the binds itself, and Debian 6's
  nouveau works there.
- **Report:** historical: fixed upstream by 3.2.

### Context methods of the NV4-style classes run by the GeForce 256 (3.2)

- **Linux 3.2:** binds class 4Ah's pattern and ROP (`188h`, `18Ch`) and sets 4Ah's and 5Fh's operation (`2FCh`) on the
  GeForce 256, and has no software methods for them on NV10 (it sets `DEBUG_3` bits 29 and 30).
- **Windows:** NVIDIA's drivers send the same methods and complete them as software methods when they trap (45.23's
  handler), and set the same `DEBUG_3` bits.
- **Hardware (inferred):** runs; PGRAPH handles them.
- **Evidence:** dmesg before the fix: `PGRAPH - ch 0/3 class 0x004a mthd 0x0188 data 0x00001208`, `NOTIFY nsource:
  ILLEGAL_MTHD nstatus: 0x00004000`, then "Failed to idle channel 1".
- **Emulator:** NV10 runs them since 2f8bfb135d; since its method tables come from envytools, only with `DEBUG_3`
  bits 29 and 30 set, as 3.2 sets them.
- **Report:** none needed.

### NV15's blit class (9Fh) on the GeForce 256 (2.6.32)

- **Linux 2.6.32:** fbcon creates its image blit as class 9Fh on every NV10-family card (`card_type >= NV_10`), the
  GeForce 256 too, which has no 9Fh; its own NV10 class list marks 9Fh "nv12". Linux 3.2 creates 9Fh only from chipset
  11h on.
- **Windows:** NVIDIA's NV10 drivers use 5Fh.
- **Hardware (inferred from envytools' invalid-class test):** each 9Fh method raises PGRAPH's ERROR interrupt with
  ILLEGAL_MTHD; nouveau logs it, turns FIFO access back on and goes on, so the blits do nothing.
- **Evidence:** `nv04_fbcon.c:239-240` (2.6.32) and `:201-203` (3.2), `nv10_graph.c:992` (2.6.32); NV4_TRACE=errors before
  the model raised the error: `PGRAPH BLOCKED class=9f channel=0 subchannel=4 method=019c`, X black.
- **Emulator:** raises the error since ac142b8d1d.
- **Report:** historical: fixed upstream by 3.2.

### NV1's beta class (12h) in the DDX (Debian 7)

- **Linux:** xf86-video-nouveau's NV04 EXA creates class 12h, NV1's beta, and sets `BETA_1D31` (`300h`) to
  `7F800000h`.
- **Windows:** not seen in the traced Windows drivers (XP 5.6.7.3 and 72.14, Detonator 3.68 and 71.84).
- **Hardware (inferred):** runs; the TNT takes NV1's beta class.
- **Evidence:** NV4_TRACE=errors before the fix: `PGRAPH BLOCKED class=12 channel=1 subchannel=6 method=0300
  data=7f800000`; the method stayed in CACHE1 and X stopped.
- **Emulator:** class 12h since 8c080634b1; on the GeForce 256 (`PGRAPH BLOCKED class=12 channel=1 subchannel=6
  method=0300 data=7f800000` there too) since eeb7ba968f; on the GeForce2 GTS (Debian 6's DDX too) since 4a51588444.
- **Report:** none needed.

### Notifier bound to the pattern object (Debian 7)

- **Linux:** the DDX binds a notifier (`180h`) to its class 44h pattern object, as nouveau's class headers give
  43h, 44h and 18h.
- **Windows:** not seen in the traced Windows drivers.
- **Hardware (inferred):** runs.
- **Evidence:** NV4_TRACE=errors before the fix: `PGRAPH BLOCKED class=44 channel=1 subchannel=6 method=0180
  data=00001404`; the bind stayed in CACHE1 and X hung.
- **Emulator:** 43h, 44h and 18h bind notifiers since 7d3037c9b0. Debian 7's X then runs with the hardware renderer
  (glxinfo "Mesa DRI nv04 x86/MMX", xvinfo "NV Video Blitter").
- **Report:** none needed.

### NV15's COLOR_LOGIC_OP on the GeForce 256 (Debian 7, Mesa 8.0.5)

- **Linux:** `nouveau_vieux` sends COLOR_LOGIC_OP_ENABLE (`0D40h`, data 0) to the GeForce 256's Celsius class 56h,
  which has no such method (NV15's 96h and later do).
- **Windows:** not seen in NVIDIA's NV10 drivers.
- **Hardware (inferred from envytools' invalid-method tests):** PGRAPH raises ILLEGAL_MTHD; the kernel logs it, turns
  FIFO access back on, and rendering goes on.
- **Evidence:** NV4_TRACE=errors: `PGRAPH BLOCKED class=56 channel=2 subchannel=6 method=0d40 data=00000000`;
  glxgears "1 frames in 6.0 seconds".
- **Emulator:** raises the error since 33d1e8787c.
- **Report:** Mesa (`nouveau_vieux`): emit COLOR_LOGIC_OP from chipset 11h on only.

### 32-bit depth clear on a 16-bit zeta (Debian 7, Mesa 8.0.5)

- **Linux:** at X depth 16 the visual says Z24S8, but the zeta is 16-bit (SF3D pitch `05000500h`). `nouveau_vieux`
  clears a depth rectangle as Y32: SF2D format `0Bh`, pitch `05000500h`, GDI colour format 3, `FFFFFF00h`, from byte x
  × 4. Quake III's HUD models (face, ammo, armor) each clear a 60×60 view at (285, 420); the clear lands beside it,
  and the models fail the depth test against the world. In Enemy Territory one Y32 clear of `FFFFFF00h` at zeta
  `26C000h`, a HUD-sized rectangle, is traced; that a clear covers the whole view is inferred from the depth, where
  every even column holds `FF00h` and every odd one `FFFFh`. Under the LESS_EQUAL test, the sky (z = 1) and terrain
  past z ≈ 0.996 fail in the even columns, which keep ET's clear colour, its fog colour (197, 161, 115). The result is
  a striped fog-coloured haze. ET's fog pass itself is right: MODULATEALPHA of its 16×16 A8R8G8B8 fog table.
- **Windows:** not traced; NVIDIA's Linux 71.86 clears the same view as Y16 (SF2D format 5, GDI colour `0000FFFFh`,
  clipped rectangle `01A4011Dh`/`01E00159h`).
- **Hardware (inferred):** the same: the methods say 4-byte pixels. A whole-screen clear also writes 1280 bytes past
  each row, twice the zeta's size.
- **Evidence:** NV4_TRACE methods of both drivers at the same demo frame; frame-exact screenshots. For ET, a per-draw
  log of one demo frame (state, texels, and the colour and depth of chosen pixels before and after each draw): columns
  90 and 91 start the frame at `FF00h` and `FFFFh`, and only column 91 takes the sky and terrain. The fog-pass state
  and texels, replayed alone in the test rig, draw light fog (the backend of each run was not confirmed).
- **Emulator:** draws what the methods say.
- **Report:** Mesa's `nouveau_vieux` (its NV04 depth fill takes the renderbuffer's format, not the zeta's).

### 24-bit depth scale on the GeForce 256's 16-bit zeta (Debian 7, Mesa 8.0.5)

- **Linux:** at X depth 16 the visual says Z24S8 and `nouveau_vieux` scales depth by 2^24 - 1 (Celsius
  VIEWPORT_TRANSLATE z `4B100000h` to `4B700000h`, 9.4M to 15.7M), but the GeForce 256's zeta follows the 16-bit colour
  (RT_FORMAT `103h`, zeta pitch `500h`). Every fragment's depth is past `FFFFh`. With the Y32 clear of the entry above,
  even columns hold `FF00h` and fail the depth test for all geometry, odd ones `FFFFh`: Quake III's world is striped and
  earlier frames' HUD stays; Enemy Territory shows its fog colour and HUD only. At X depth 24 the zeta is Z24S8 as the
  visual says, and Quake III's demo draws right.
- **Windows:** not applicable.
- **Hardware (inferred):** the same: the methods give depths past the zeta's range.
- **Evidence:** NV4_TRACE methods in Quake III's demo; a zeta dump of a held demo frame: even columns all `FF00h`, odd
  columns all `FFFFh` but the HUD-clear regions (`3FFFh`).
- **Emulator:** draws what the methods say (depths clamp at `FFFFh`).
- **Report:** Mesa's `nouveau_vieux` (NV10 path): take the depth scale from the zeta's format.

### Enemy Territory's sky one depth unit past the cleared depth (Debian 7, Mesa 8.0.5, X depth 24)

- **Linux:** on chips before NV17 `nouveau_vieux` clears a Z24 depth buffer by moving the depth range
  (`nv10_zclear`, "viewport zclear"): depth units are 2^21 a band, DEPTH_RANGE `[2^21 * n, 2^21 * (n + 1)]`, and a
  clear the band trick cannot do is a Y32 fill of `((1 + n) / 8)` packed, which truncates. In Enemy Territory every
  clear is such a fill (DEPTH_RANGE is set once, 0 and `4A000000h` = 2^21; each frame fills the zeta with
  `1FFFFF00h`, depth 2^21 - 1), and the sky is drawn with depth range (1, 1): VIEWPORT_TRANSLATE z `4A000000h` with
  no depth scale, so every sky fragment is at 2^21, one unit past the cleared depth, and fails LESS_EQUAL. The
  frames show the fog colour where the sky should be; terrain, models and HUD are right. Quake III's demo, with
  clears the band trick does (DEPTH_RANGE moves) and no sky in view, draws right.
- **Windows:** not applicable; NVIDIA's Linux 71.86 draws the sky on the same chip.
- **Hardware (inferred):** the same: the methods put the sky one unit past the depth the fill wrote. Mesa's comment
  says the hardware clamps depth-buffer values read to the depth range, which does not change this case.
- **Evidence:** NV4_TRACE methods of the demo (no refused method: blend equation FUNC_ADD only, polygon mode FILL, no
  texture generation); frames at X depth 24.
- **Emulator:** draws what the methods say; DEPTH_RANGE is stored, not applied (the read-side clamp is a gfx3d
  question, not needed by any traced case).
- **Report:** Mesa's `nouveau_vieux` (NV10 zclear): round the band fill up, or keep the far plane inside it.

## nvidiafb

### Shares `nv`'s setup

- **Linux:** the same linear PTEs without the present bit and the same unbound surfaces as `nv`.
- **Windows:** see `nv`.
- **Hardware (inferred):** runs.
- **Evidence:** Linux 2.6.32 `drivers/video/nvidia/nv_hw.c:1094-1096`, `:1136-1140` and `:1179`.
- **Emulator:** fixed by 707ac0a4d2 or cff2170e5c (not split; likely the surface limits). Before, accelerated text
  garbled on d37613dce4, then "nvidiafb: DMA Wait Lockup". On cff2170e5c, 715 type-E blits draw correct text at
  800×600 and 1024×768.
- **Report:** none needed.

### Type-E mono expand with 32-bit row padding

- **Linux:** glyph rows are padded to 32 bits (`pixmap.scan_align = 4`). Each blit sends size-in = ALIGN(w, 32) and
  clips to w; the bits are reversed per byte (`reverse_order`).
- **Windows:** XP's GDI text uses class 4Ah too.
- **Hardware (inferred):** runs.
- **Evidence:** `nv_accel.c:355-399`, `nvidia.c:1170-1172`.
- **Emulator:** correct since the fix above.
- **Report:** none.

## rivafb

### 16 bpp asks for RGB565 but programs 555 on the RIVA 128

- **Linux:** `rivafb_set_var` offers 565 at depth 16 on every chip. Its NV3 state writes
  `PRAMDAC_GENERAL_CONTROL` = `00100100h`, without the 565 bit; the NV4 branch sets it.
- **Windows:** not checked.
- **Hardware (inferred):** XFree86 and the model read the RIVA 128's 16 bpp scanout as 555 (not measured on a board);
  565 pixels then show wrong colours (grey shows lavender).
- **Evidence:** Linux 2.4.18 `drivers/video/riva/fbdev.c:1429-1450`; `riva_hw.c:1205` (NV3) against `:1219` (NV4).
- **Emulator:** draws what the chip would.
- **Report:** historical (2.4); check current rivafb before reporting upstream.

### 32 bpp bottom margin filled dark red

- **Linux:** fills the 8-line margin below the console with `00150000h`.
- **Windows:** not applicable.
- **Hardware (inferred):** the same.
- **Evidence:** woody rivafb at 32 bpp on both NV3 boards.
- **Emulator:** draws it as written.
- **Report:** cosmetic, historical.

### NV1 and NV3 classes on the TNT

- **Linux:** its NV4 object table chooses NV1's pattern class 18h and NV3's GDI class 4Bh (`#if 1`) over the TNT's
  44h and 4Ah. It also uses 21h and 48h. Its linear DMA object has PTE `00000002h`, present bit clear.
- **Windows:** XP and Detonator 3.68 use 43h/44h and 4Ah on the TNT.
- **Hardware (inferred):** runs; the TNT still takes the older classes.
- **Evidence:** Linux 2.4.18 `drivers/video/riva/riva_tbl.h:387-421`.
- **Emulator:** class 18h since be70de759a (before it: `PGRAPH BLOCKED class=18`, rivafb spun on the FIFO free
  count). Classes 4Bh and 58h to 5Bh are in since 58c61e3e3c; rivafb's console is right at 8, 15, 16 and
  32 bpp on the TNT2 and the TNT. On the GeForce2 GTS since 8b15460030 (rivafb and XF86_SVGA stopped at `18h:0308h`).
- **Report:** historical.

## XFree86 3.3.6 SVGA, `riva`

- **NV3:** no gap found. 16 bpp runs as weight 555 and 32 bpp as depth 24; x11perf passes. `SetStartAddress` of rivafb
  (2.4.18) and xf86-video-nv 2.1.17 puts the start's low two bits in AR13 (`(start & 3) << 1`); the emulator started
  extended scanout there only from the byte pan on (one pixel right at 16 bpp before).
- **NV4, NV5:** the same classes as rivafb. Without class 4Bh the server started and its windows never drew.

## Utah-GLX (Mesa 3.2 core)

### No hardware context for the GeForce2 GTS

- **Linux:** Utah-GLX (Debian 3.0, `glx.so` for XFree86 3.3.6) knows the RIVA chips by name up to "GeForce 256" and
  "GeForce DDR" (the strings in `glx.so`); XF86_SVGA 3.3.6 logs the GeForce2 GTS as "NVidia Unknown chipset
  (0x0150)", and Utah opens "### Creating new xsmesa context for sw...": Mesa in software (glxgears 60 fps with and
  without `nohw`; Quake III gets "GL_RENDERER: Mesa X11" and refuses to start).
- **Windows:** not applicable.
- **Hardware (inferred):** the same; the decision is the driver's chip table.
- **Evidence:** the X log and qconsole of the woody L6 run; NV4_TRACE: class 94h bound once, no 3D method.
- **Emulator:** nothing to change; 2D (`riva`, rivafb) runs.
- **Report:** historical.

### Default texture kept after glPopAttrib

- **Linux:** when texturing is off, `RivaUpdateState03` loads Utah's 4×4 default texture (`texOffset` default,
  format `22300000h`) and drops `texObj`. Once texturing returns inside a glPushAttrib/glPopAttrib pair (xscreensaver's
  `-fps` overlay), the bound texture is not reloaded. Stairs then draws untextured after frame 1, and Lament draws some
  faces with the default texture.
- **Windows:** NVIDIA's 3.37 ICD; not compared.
- **Hardware (inferred):** the same.
- **Evidence:** `servGL/hwglx/nv/riva_ctx.c:815-862`, `riva_tex.c:1199-1214`. Without `-fps`, Stairs binds the wood
  texture throughout: 26,076 draws with `304h = 1D8C00h`, `308h = 88300000h`.
- **Emulator:** draws what the driver sends; the same on every CPU path.
- **Report:** historical, unmaintained.

### Clip vertices lose texture coordinates

- **Linux:** after the same glPopAttrib, Mesa 3.2's clipper leaves texture coordinates out of new clip vertices.
  Faces cut by the window's top or bottom edge get leftover memory as u/v (e.g. `FF10C6D8h`).
- **Windows:** not applicable.
- **Hardware (inferred):** the same.
- **Evidence:** every Lament frame captured with `-fps`: 5,946 bad u/v of 88,833 textured vertices, most on the y clip
  planes. The count is non-zero on the interpreter, with `MESA_NO_ASM`, `MESA_NO_MMX` and on a Klamath. Without
  `-fps`: 0 of 228,933.
- **Emulator:** not involved.
- **Report:** historical, unmaintained.

### Pixel clip test is a no-op

- **Linux:** the software span functions test `(x >= x1 || x < x2) || (y >= y1 || y < y2)`, `||` where `&&` belongs,
  so every pixel passes.
- **Windows:** not applicable.
- **Hardware (inferred):** fallback spans write outside the window's extents into the back buffer.
- **Evidence:** `servGL/hwglx/nv/riva_glx.c:364-365`, `:396-397`, `:438-439`, `:470-471`, `:570-571` and
  `:604-605`.
- **Emulator:** not involved (VRAM writes only).
- **Report:** historical, unmaintained.

### glxinfo strings unreadable

- **Linux:** through Utah's `libGL`, the server refuses direct rendering. glxinfo then prints a garbage
  `OpenGL vendor string` and empty renderer and version strings, while the X log names the riva back end.
- **Windows:** the ICD reports "RIVA 128/RIVA 128 ZX".
- **Hardware (inferred):** the same.
- **Evidence:** glxinfo under Utah: `OpenGL vendor string: M-0^F*@M-0^F*@^P`, `OpenGL renderer string:` (empty).
- **Emulator:** not involved.
- **Report:** historical, unmaintained.

### (DST_COLOR, ONE) drawn as a screen blend

- **Linux:** the RIVA 128's D3D0 has no (DST_COLOR, ONE) blend. Utah draws it in two passes
  (`rivaBlendXlate[DST_COLOR][ONE]`): DST_COLOR/ZERO with the source colour inverted (CONTROL0 `630315F2h`, Z
  equal, no Z write), then ONE/ONE with saturation (`130310F2h`), with the same texture. That gives
  dst + src − dst·src, not GL's dst + dst·src: Quake III's dynamic lights (a separate pass without multitexture)
  come out saturated yellow; a dark wall (0.1) under a bright light (0.9) gives 0.91 against 0.19.
- **Windows:** NVIDIA's 3.37 ICD draws the same demo frames without the saturation.
- **Hardware (inferred):** the same: the methods ask for these two passes.
- **Evidence:** `servGL/hwglx/nv/riva_ctx.c:109`; the alternating `630315F2h`/`130310F2h` pairs in the trace of
  Quake III `demo four`; frames 550, 1150 and 1250 against Mesa 3.4.2 in software and NVIDIA 71.86 on the TNT.
- **Emulator:** draws what the methods say (D3D0 CONTROL0 bits 11:10 colour inversion, bit 28 ONE/ONE, bits 31:29
  DST_COLOR/ZERO).
- **Report:** historical, unmaintained.

### 3D clip left open on the TNT

- **Linux:** Utah-GLX sets no 3D clip on the TNT and the TNT2: the one the server's `riva` driver leaves,
  16384×16384, stays, far past the colour and depth surfaces.
- **Windows:** NVIDIA's drivers set it with each 3D surface (class `53h`, `304h`).
- **Hardware (inferred):** the pixels past the surfaces' limits are not drawn.
- **Evidence:** the state at glxgears' first triangle (class `54h`, `600h`): clip 0, 0 to 16384, 16384, colour at
  `103600h`, depth at `1EF5A00h`.
- **Emulator:** since ab085b35e7; before, the draw was refused and X hung.
- **Report:** historical, unmaintained.

### glplanet draws fewer stars

- **Linux:** Utah sends fewer points than woody's software Mesa 3.4 draws for the same client.
- **Windows:** not applicable.
- **Hardware (inferred):** expected the same.
- **Evidence:** glplanet frames, chip against the software reference. Cause not traced.
- **Emulator:** draws what it receives.
- **Report:** historical, unmaintained.

## NVIDIA 71.86 (Linux)

### AR13 left at 8 in the 32 bpp mode

- **Linux:** the X driver leaves the text mode's pel panning (AR13 = 8) set in its 32 bpp desktop.
- **Windows:** not documented. The TNT BIOS's own VBE modes write whole-byte pans in 8 and 16 bpp and none in 32 bpp.
- **Hardware (inferred):** extended scanout (CR28 bits 1:0 set) takes only AR13 bits 2:1, as a byte offset; 8 gives
  none.
- **Evidence:** AddressSanitizer at X start: a heap-buffer-overflow in `svga_render_32bpp_highres`, 12 bytes before
  the monitor bitmap (x_add = 0 − 3). Every run aborted at exit with "free(): invalid pointer".
- **Emulator:** extended scanout ignores AR13 since f33633e921; since the byte pan it starts (AR13 >> 1) & 3
  bytes on, still without pixel panning.
- **Report:** none needed.

### Interlaced modes

- **Linux:** the X driver offers interlaced modes; its 1200×900i on the TNT writes `CR39` = `3Ah` (half the
  horizontal total), VT `3FFh` (1025 lines) and VDE `383h`: frame values, each field scanning half.
- **Windows:** no interlaced mode offered (25 to 391 modes per driver, none interlaced; XP refuses `DM_INTERLACED`
  with `CDS_TEST`); `CR39` stays `FFh`.
- **Hardware (inferred):** runs; nouveau and rivafb program the same way.
- **Evidence:** NV4_TRACE of nvdisp's gsys-lx job; gsys-dpm's mode lists under 3.68, 6.50, 29.57, 71.84 and 71.89.
- **Emulator:** interlaces on `CR39` since `fix(nvidia): interlace on CR39`; before, every field scanned the frame.
- **Report:** none needed.

### Standby: D3 through configuration space, D0 through BAR0

- **Linux:** on the TNT and TNT2, `echo standby > /sys/power/state` writes D3 to `PMCSR` through configuration
  space (`64h`); on resume the resource manager reads `1864h` (3) and writes 0 there through BAR0. Nothing writes D0
  through configuration space.
- **Windows:** XP 29.57 on the TNT writes both D3 and D0 at `1864h` through BAR0 (`mcPowerEnterL1/L2/L3`,
  `mcPowerResume`). On the GeForce boards XP's PCI driver writes D3 and D0 through `64h`, and 71.89 adds `1864h` = 0.
- **Hardware (inferred):** BAR0 keeps decoding in D3; both drivers depend on it to wake the chip.
- **Evidence:** nvdisp's gsys-lx and gsys-pwr recordings (`NV_TRACE_RECORD`). With BAR0 off in D3, 71.86 spun in
  the kernel for 300 s with no access reaching the card, and XP 29.57 never returned from `SetSuspendState`.
- **Emulator:** BAR0 decodes in D3 since `fix(nvidia): keep BAR0 decoding in PCI power state D3`.
- **Report:** none needed.

### Software-interrupt test at start-up

- **Linux:** the RM sets `PMC_INTR_EN_0` = 2 and writes `80000000h` to `PMC_INTR_0`, then expects INTA. Without it:
  `rm_init_adapter failed`, "does not appear to be receiving interrupts" (TNT, and the GeForce 256 until 6a7d804af8).
- **Windows:** no such test documented; XP's in-box RM starts PTIMER and arms its alarm interrupt.
- **Hardware (inferred):** runs.
- **Evidence:** NV4_TRACE: `NV IRQ INTA level=1 pending=80000000`.
- **Emulator:** since d37613dce4; on the GeForce2 GTS since 5985cadbf4.
- **Report:** none needed.

### NV5's scaled image (class 63h) on the GeForce 256

- **Linux:** the X driver draws through class 63h, NV5's scaled image from memory, on the GeForce 256, and sets its
  colour conversion (`2FCh` = 0) first.
- **Windows:** XP 71.89 on the GeForce 256 scales images through NV10's class 89h ([NV10](nvidia-nv10.md)); 63h was not seen.
- **Hardware (inferred):** runs; NV10 keeps NV5's classes.
- **Evidence:** NV4_TRACE=errors before the fix: `PGRAPH BLOCKED class=63 channel=0 subchannel=7 method=02fc
  data=00000000`; X stopped answering and the module logged `NVRM: Xid: 6` for each retry.
- **Emulator:** NV10 takes class 63h since f01c084032; NV15 since fd60703f03 (the same refusal on the GeForce2 GTS).
- **Report:** none needed.

### No GLX with Composite

- **Linux:** logs "(EE) GLX is not supported with the Composite extension" and loads no GLX unless Composite is off.
- **Windows:** not applicable.
- **Hardware (inferred):** the same.
- **Evidence:** X.Org 1.4.2 log with 71.86.15.
- **Emulator:** not involved; the test config turns Composite off.
- **Report:** historical (legacy driver, unsupported).

### OpenGL through class 54h only

- **Linux:** glxgears draws through D3D5 textured triangles (54h). On the software backend over the gears phase, 54h
  carries 76.4M methods, 3.06M of them draws at `600h`; 55h gets 10, setup only.
- **Windows:** not compared.
- **Hardware (inferred):** runs.
- **Evidence:** NV4_TRACE with classes rebuilt from the binds and RAMHT.
- **Emulator:** draws correctly (290 fps by the guest clock). On a host GPU it ran 49 times slower than software until
  the 54h/55h `gpu_safe` ranges came in (34fb186ab2).
- **Report:** none.

### Renderer string "RIVA TNT/PCI" on the AGP board

- **Linux:** glxinfo named `RIVA TNT/PCI` on cff2170e5c; `/proc/driver/nvidia` said "Card Type: AGP", AGP status
  Disabled.
- **Windows:** the same test decides there: Detonator 3.68's resource manager takes the bus as AGP only when PBUS
  `1860h` bits 15:8 read `44h`, the next pointer of the power management capability at `60h`; XP's in-box 5.6.7.3
  and Detonator 71.84 also ran the board as PCI without it.
- **Hardware (inferred):** a real TNT has that capability, so the drivers run it as AGP.
- **Evidence:** glxinfo under 71.86.15 on 8c080634b1: `OpenGL renderer string: RIVA TNT/AGP`.
- **Emulator:** the power management capability since b9e0f8255b (the PBUS mirror alone, 19589ae61c, was not
  enough).
- **Report:** none: not a Linux gap; the model lacked the capability.

### Class 67h's pan offset before a mode set panics the kernel

- **Linux:** on a console without X, a client's `67h` SET_PAN_OFFSET (`0220h`) sent before any SET_DAC reaches the
  RM's handler in the interrupt bottom half, which divides the offset by the head's pitch through a mode record no
  mode set has filled: "Fatal exception in interrupt", kernel panic (GeForce 256). After a SET_DAC the RM took, the
  same method completes.
- **Windows:** 3.68, 5.32 and 6.50 have no `0220h` on `67h` (6.50 answers `0114h`); 29.57 takes it
  (`class046SetPanOffset`).
- **Hardware (inferred):** the same panic; the fault is in the RM's own state, not the chip's.
- **Evidence:** 2D matrix runs under 71.86.15: three boots each ended about 4,700 trace lines after the only `0220h`
  software trap, the stack `rm_isr_bh` → `_nv007843rm+0x6d`; nv-kernel's `_nv007843rm` reads the pitch through the
  head's record. With the case sent after `67-dac`, every `67h` case passed.
- **Emulator:** nothing to model.
- **Report:** NVIDIA; the 71.x legacy branch is retired.

### Context DMA over a client pointer: only the module's own pages

- **Linux:** `NV_ESC_RM_ALLOC_CONTEXT_DMA` (`24h`, NVOS03 with a pointer) looks each page of the range up in the
  calling process's page tables and then in the module's own allocations (`nv_find_nv_mapping`,
  `nv_find_dma_mapping` in `nv.c`); memory the process allocated itself, or a page not present, fails the call with
  status FFFFFFFFh, the RM's internal -1 passed through. Over mapped class `3Eh` memory it works and, as 71.x on
  Windows, adds 100h bytes to the limit (an 8-byte notifier gets 107h).
- **Windows:** 3.68 to 72.14 take NVOS03 over the process's own memory (`VirtualAlloc`) and refuse a range with a
  page reserved only with 1 or 01020106h.
- **Hardware (inferred):** the same; the check is in the RM.
- **Evidence:** nv-kernel's escape `24h` handler and its system-memory lookup; nvclass `notify-small` (DMA object
  word 1 = 107h in the trace) and `pg-dma-hole` (status FFFFFFFFh, no RAMHT entry) on the five 71.86 cells.
- **Emulator:** nothing to model.
- **Report:** none: a client buffer must come from the module.

## Test notes (not driver gaps)

- Debian 5's coreutils 6.10 has no `timeout` or `stdbuf`. A missing `timeout` made a working 71.86 X server look
  wedged, and glxgears printed nothing into a file. The job library falls back to its own timeout and to a pty
  (`script -f`).
- `gsys-lx-ctl.sh`, the standby control without a display driver, leaves the TNT's console lit while asleep: only
  vgacon's cursor writes reach the chip after `SLEEP standby`, so its asleep shot shows the console by design.
- nvidiafb's `noaccel=1` sets only the first mode: `nvidiafb_set_par` follows `var.accel_flags`, which `fbset` turns
  back on (`nvidia.c:671-687`, `:1179`).
- xscreensaver's `-fps` overlay triggers the Utah-GLX state gaps above, so GL hack verdicts on Utah use runs without
  it.
- A shot straight after a VT switch or a root fill can show an old frame. 71.86's LeaveVT on the GeForce writes the
  text mode's vertical total (449 lines) at line 786 of the 1024x768 frame, so the line counter runs on to 2048 before
  the first text frame: about 50 ms with no new frame (PCRTC vblank in the trace). X's drawing also lands mid-frame
  (xsetroot's grey over the old blue: the top of the gamma shot on NV10, a band on NV15). The X client's shots wait
  for `gsys-xv settle`: a one-pixel GetImage, then three vertical retraces on port `3DAh`.
