# NVIDIA Linux drivers: gaps against the Windows drivers

What the Linux drivers do on the RIVA 128 (NV3) and RIVA TNT (NV4) that NVIDIA's Windows drivers do not, one entry
per gap, for later bug reports and driver fixes. The Windows side comes from the Driver behaviour sections of
[nvidia-nv3.md](nvidia-nv3.md) and [nvidia-nv4.md](nvidia-nv4.md). Each entry gives:

- **Linux**: what the Linux driver does.
- **Windows**: what NVIDIA's Windows drivers do on the same chip.
- **Hardware**: the effect on a real board.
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
- **Hardware:** runs; the chip ignores bit 0 for a linear object.
- **Evidence:** `src/nv_hw.c:1083-1085` (`PRAMIN[0x0800..0x0802]` = `00003000h`, limit, `00000002h`) and
  `:1124-1127` (pushbuffer object `00003002h`, PTE `FbUsableSize | 2`).
- **Emulator:** the pusher accepts it since 0a7ed783a5 (it used to stop with DMA GET at 0, X hung in `NVSync`). Other
  DMA users accept it since f49709641c.
- **Report:** none needed: the hardware takes it.

### NV4 pushbuffer reached through the card's own BAR1

- **Linux:** on the TNT, the pushbuffer object targets PCI (`|= 00020000h`) at `FbAddress + FbUsableSize`. The
  pusher reads video memory through the board's own PCI aperture.
- **Windows:** not documented for NV4. NV3's 3.37 ICD puts its pushbuffers in system or AGP memory (DMA targets 2
  and 3).
- **Hardware:** runs.
- **Evidence:** `src/nv_hw.c:1143-1146`.
- **Emulator:** works since 0a7ed783a5.
- **Report:** none needed.

### Drawing on unbound surfaces

- **Linux:** binds no DMA object to its class 42h surface object (`PRAMIN[0x0804]` = `01008042h`). It marks the
  context valid in PGRAPH and draws on the surfaces' reset state.
- **Windows:** not documented whether NVIDIA's drivers bind them; XP draws through class 42h surface pairs (formats 6,
  10 and 11).
- **Hardware:** runs: `nv4ref.h` resets `BLIMIT` with `TYPE_NULL` (no limit).
- **Evidence:** `src/nv_hw.c:1087-1090` and `:1166-1175`. Before the fix, NV4_TRACE=errors showed
  `PGRAPH BLOCKED class=4a sub=6 method=0404 data=04000300`: its 1024×768 clear, surface format 6, pitch 4096.
- **Emulator:** surface limits reset to `80FFFFFFh` since cff2170e5c.
- **Report:** none needed.

### Locks the chip on exit, so the next VBE user relies on the BIOS's unlock

- **Linux:** `RivaLeaveVT` and `RivaCloseScreen` restore the text mode and lock the extended CRTC (SR06 = `99h`).
- **Windows:** XP's `nv3` unlocks SR06 before its accesses, over a million times in a session, and never relies on
  the lock state another user left.
- **Hardware:** runs. The ELSA BIOS reads `3D0h` as `FFFFh` while the chip is locked and unlocks through SR06.
- **Evidence:** `src/riva_driver.c:233`, `:254`; `src/riva_hw.c:59-67`. Seen as `vesa` hanging in VBE `4F15h`
  (DDC) when it started after `nv` on the ELSA RIVA 128, with VBE memory reading 2048 kB.
- **Emulator:** the RMA ports read `FFh` while the chip is locked since 75c145fb28.
- **Report:** none needed.

## nouveau (DRM; DDX on top)

### Linear DMA objects without the PTE present bit

- **Linux:** the same as `nv`, for pushbuffers and for the notifier (PTE `00040002h`).
- **Windows:** sets the present bit.
- **Hardware:** runs.
- **Evidence:** 2.6.32 `nouveau_object.c:702-716` (`pte_flags` is bit 1 only). 3.2 `nouveau_object.c:519-535`
  (`flags2 |= 2`).
- **Emulator:** the pusher since 0a7ed783a5 (before it: `PFIFO_INTR 00010000h`, then "GPU lockup"). Notifiers and other
  DMA users since f49709641c (before it: a NOTIFY wrote no record and PGRAPH held the next method).
- **Report:** none needed.

### NV04 detection needs the foundry bits

- **Linux:** takes a chip as NV04/NV05 only if `(PMC_BOOT_0 & FF00FFF0h) == 20004000h`, which needs foundry 2
  (TSMC) in bits 31:28.
- **Windows:** XP's in-box driver and Detonator 3.68 run with or without those bits.
- **Hardware:** TSMC TNTs read `2004xxxxh` and are detected. A TNT from another foundry would be "Unsupported
  chipset".
- **Evidence:** 2.6.32 `nouveau_state.c:661`; 3.2 `nouveau_state.c:1164`.
- **Emulator:** `PMC_BOOT_0` reads `20044000h` since d90af399ee.
- **Report:** upstream nouveau if a non-TSMC NV04 exists; otherwise none.

### PGRAPH method access left at its reset value

- **Linux:** `nv04_graph_init` never writes `PGRAPH_FIFO` (`400720h`). Only `nv04_graph_fifo_access` toggles bit 0
  later, read-modify-write.
- **Windows:** NVIDIA's drivers write the register themselves.
- **Hardware:** runs: `nv4ref.h` resets access to ENABLED.
- **Evidence:** 2.6.32 `nv04_graph.c:467` (init) and `:514-523`. Before the fix, NV4_TRACE showed the kernel channel's
  methods enqueue up to the 71st data dword of a 1024×16 type-E blit (`6BE8h = 00100400h`, data from `C00h`), 126
  methods in all. Nothing followed while DMA PUT kept rising, and fbcon logged "GPU lockup".
- **Emulator:** reset value ENABLED since e8e8ebe85f.
- **Report:** none needed.

### No software methods for class 4Ah context binds (2.6.32)

- **Linux 2.6.32:** handles only the fence (`150h`) and operation (`2FCh`) software methods. The TNT raises the
  context binds `188h`, `18Ch` and `198h` of class 4Ah as software methods, and 2.6.32 leaves them unhandled.
- **Linux 3.2:** handles them.
- **Windows:** NVIDIA's resource manager handles them; not traced under Windows. 71.86's RM, which shares the RM
  design, traces them as `NV4 PGRAPH SOFTWARE addr=00006188 data=00002077`.
- **Hardware:** fbcon acceleration stops and falls back to software; X then waits on a fence.
- **Evidence:** 2.6.32 `nv04_graph.c:554-569`; 3.2 `nv04_graph.c:1122-1128` (`nv04_graph_mthd_bind_*`).
- **Emulator:** the TNT takes them as software methods, as the hardware does. Debian 6's nouveau stops there on
  e8e8ebe85f and later: its fbcon logs `PGRAPH_NOTIFY - Ch 0/3 Class 0x004a Mthd 0x0198`, `0x0188` and `0x018c`
  (`ILLEGAL_MTHD`, `PROTECTION_FAULT`), then "GPU lockup - switching to software fbcon". A real TNT does the same,
  so Debian 6's nouveau is N/A on the TNT; Debian 7's is the nouveau test.
- **Report:** historical: fixed upstream by 3.2.

### NV1's beta class (12h) in the DDX (Debian 7)

- **Linux:** xf86-video-nouveau's NV04 EXA creates class 12h, NV1's beta, and sets `BETA_1D31` (`300h`) to
  `7F800000h`.
- **Windows:** not seen in the traced Windows drivers (XP 5.6.7.3 and 72.14, Detonator 3.68 and 71.84).
- **Hardware:** runs; the TNT takes NV1's beta class.
- **Evidence:** NV4_TRACE=errors before the fix: `PGRAPH BLOCKED class=12 channel=1 subchannel=6 method=0300
  data=7f800000`; the method stayed in CACHE1 and X stopped.
- **Emulator:** class 12h since 8c080634b1.
- **Report:** none needed.

### Notifier bound to the pattern object (Debian 7)

- **Linux:** the DDX binds a notifier (`180h`) to its class 44h pattern object, as nouveau's class headers give
  43h, 44h and 18h.
- **Windows:** not seen in the traced Windows drivers.
- **Hardware:** runs.
- **Evidence:** NV4_TRACE=errors before the fix: `PGRAPH BLOCKED class=44 channel=1 subchannel=6 method=0180
  data=00001404`; the bind stayed in CACHE1 and X hung.
- **Emulator:** 43h, 44h and 18h bind notifiers since 7d3037c9b0. Debian 7's X then runs with the hardware renderer
  (glxinfo "Mesa DRI nv04 x86/MMX", xvinfo "NV Video Blitter").
- **Report:** none needed.

### 32-bit depth clear on a 16-bit zeta (Debian 7, Mesa 8.0.5)

- **Linux:** at X depth 16 the visual says Z24S8, but the zeta is 16-bit (SF3D pitch `05000500h`). `nouveau_vieux`
  clears a depth rectangle as Y32: SF2D format `0Bh`, pitch `05000500h`, GDI colour format 3, `FFFFFF00h`, from
  byte x × 4. Quake III's HUD models (face, ammo, armor) each clear a 60×60 view at (285, 420); the clear lands
  beside it, and the models fail the depth test against the world.
- **Windows:** not traced; NVIDIA's Linux 71.86 clears the same view as Y16 (SF2D format 5, GDI colour `0000FFFFh`,
  clipped rectangle `01A4011Dh`/`01E00159h`).
- **Hardware:** the same: the methods say 4-byte pixels. A whole-screen clear also writes 1280 bytes past each
  row, twice the zeta's size.
- **Evidence:** NV4_TRACE methods of both drivers at the same demo frame; frame-exact screenshots.
- **Emulator:** draws what the methods say.
- **Report:** Mesa's `nouveau_vieux` (its NV04 depth fill takes the renderbuffer's format, not the zeta's).

## nvidiafb

### Shares `nv`'s setup

- **Linux:** the same linear PTEs without the present bit and the same unbound surfaces as `nv`.
- **Windows:** see `nv`.
- **Hardware:** runs.
- **Evidence:** Linux 2.6.32 `drivers/video/nvidia/nv_hw.c:1094-1096`, `:1136-1140` and `:1179-1195`.
- **Emulator:** fixed by 707ac0a4d2 or cff2170e5c (not split; likely the surface limits). Before, accelerated text
  garbled on d37613dce4, then "nvidiafb: DMA Wait Lockup". On cff2170e5c, 715 type-E blits draw correct text at
  800×600 and 1024×768.
- **Report:** none needed.

### Type-E mono expand with 32-bit row padding

- **Linux:** glyph rows are padded to 32 bits (`pixmap.scan_align = 4`). Each blit sends size-in = ALIGN(w, 32) and
  clips to w; the bits are reversed per byte (`reverse_order`).
- **Windows:** XP's GDI text uses class 4Ah too.
- **Hardware:** runs.
- **Evidence:** `nv_accel.c:355-399`, `nvidia.c:1170-1172`.
- **Emulator:** correct since the fix above.
- **Report:** none.

## rivafb

### 16 bpp asks for RGB565 but programs 555 on the RIVA 128

- **Linux:** `rivafb_set_var` offers 565 at depth 16 on every chip. Its NV3 state writes
  `PRAMDAC_GENERAL_CONTROL` = `00100100h`, without the 565 bit; the NV4 branch sets it.
- **Windows:** not checked.
- **Hardware:** the RIVA 128 scans 16 bpp as 555, so 565 pixels show wrong colours (grey shows lavender).
- **Evidence:** Linux 2.4.18 `drivers/video/riva/fbdev.c:1429-1450`; `riva_hw.c:1205` (NV3) against `:1219` (NV4).
- **Emulator:** draws what the chip would.
- **Report:** historical (2.4); check current rivafb before reporting upstream.

### 32 bpp bottom margin filled dark red

- **Linux:** fills the 8-line margin below the console with `00150000h`.
- **Windows:** not applicable.
- **Hardware:** the same.
- **Evidence:** woody rivafb at 32 bpp on both NV3 boards.
- **Emulator:** draws it as written.
- **Report:** cosmetic, historical.

### NV1 and NV3 classes on the TNT

- **Linux:** its NV4 object table chooses NV1's pattern class 18h and NV3's GDI class 4Bh (`#if 1`) over the TNT's
  44h and 4Ah. It also uses 21h and 48h. Its linear DMA object has PTE `00000002h`, present bit clear.
- **Windows:** XP and Detonator 3.68 use 43h/44h and 4Ah on the TNT.
- **Hardware:** runs; the TNT still takes the older classes.
- **Evidence:** Linux 2.4.18 `drivers/video/riva/riva_tbl.h:387-421`.
- **Emulator:** class 18h since be70de759a (before it: `PGRAPH BLOCKED class=18`, rivafb spun on the FIFO free
  count). Class 4Bh is not taken yet, so rivafb stops there on NV4.
- **Report:** historical.

## XFree86 3.3.6 SVGA, `riva`

- **NV3:** no gap found. 16 bpp runs as weight 555 and 32 bpp as depth 24; x11perf passes.
- **NV4:** the server starts, but its windows never draw. Not traced yet.

## Utah-GLX (Mesa 3.2 core)

### Default texture kept after glPopAttrib

- **Linux:** when texturing is off, `RivaUpdateState03` loads Utah's 4×4 default texture (`texOffset` default,
  format `22300000h`) and drops `texObj`. Once texturing returns inside a glPushAttrib/glPopAttrib pair (xscreensaver's
  `-fps` overlay), the bound texture is not reloaded. Stairs then draws untextured after frame 1, and Lament draws some
  faces with the default texture.
- **Windows:** NVIDIA's 3.37 ICD; not compared.
- **Hardware:** the same.
- **Evidence:** `servGL/hwglx/nv/riva_ctx.c:815-862`, `riva_tex.c:1199-1214`. Without `-fps`, Stairs binds the wood
  texture throughout: 26,076 draws with `304h = 1D8C00h`, `308h = 88300000h`.
- **Emulator:** draws what the driver sends; the same on every CPU path.
- **Report:** historical, unmaintained.

### Clip vertices lose texture coordinates

- **Linux:** after the same glPopAttrib, Mesa 3.2's clipper leaves texture coordinates out of new clip vertices.
  Faces cut by the window's top or bottom edge get leftover memory as u/v (e.g. `FF10C6D8h`).
- **Windows:** not applicable.
- **Hardware:** the same.
- **Evidence:** every Lament frame captured with `-fps`: 5,946 bad u/v of 88,833 textured vertices, most on the y clip
  planes. The count is non-zero on the interpreter, with `MESA_NO_ASM`, `MESA_NO_MMX` and on a Klamath. Without
  `-fps`: 0 of 228,933.
- **Emulator:** not involved.
- **Report:** historical, unmaintained.

### Pixel clip test is a no-op

- **Linux:** the software span functions test `(x >= x1 || x < x2) || (y >= y1 || y < y2)`, `||` where `&&` belongs,
  so every pixel passes.
- **Windows:** not applicable.
- **Hardware:** fallback spans write outside the window's extents into the back buffer.
- **Evidence:** `servGL/hwglx/nv/riva_glx.c:364-365`, `:396-397`, `:438-439`, `:470-471`, `:570-571` and
  `:604-605`.
- **Emulator:** not involved (VRAM writes only).
- **Report:** historical, unmaintained.

### glxinfo strings unreadable

- **Linux:** through Utah's `libGL`, the server refuses direct rendering. glxinfo then prints a garbage
  `OpenGL vendor string` and empty renderer and version strings, while the X log names the riva back end.
- **Windows:** the ICD reports "RIVA 128/RIVA 128 ZX".
- **Hardware:** the same.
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
- **Hardware:** the same: the methods ask for these two passes.
- **Evidence:** `servGL/hwglx/nv/riva_ctx.c:109`; the alternating `630315F2h`/`130310F2h` pairs in the trace of
  Quake III `demo four`; frames 550, 1150 and 1250 against Mesa 3.4.2 in software and NVIDIA 71.86 on the TNT.
- **Emulator:** draws what the methods say (D3D0 CONTROL0 bits 11:10 colour inversion, bit 28 ONE/ONE, bits 31:29
  DST_COLOR/ZERO).
- **Report:** historical, unmaintained.

### glplanet draws fewer stars

- **Linux:** Utah sends fewer points than woody's software Mesa 3.4 draws for the same client.
- **Windows:** not applicable.
- **Hardware:** expected the same.
- **Evidence:** glplanet frames, chip against the software reference. Cause not traced.
- **Emulator:** draws what it receives.
- **Report:** historical, unmaintained.

## NVIDIA 71.86 (Linux)

### AR13 left at 8 in the 32 bpp mode

- **Linux:** the X driver leaves the text mode's pel panning (AR13 = 8) set in its 32 bpp desktop.
- **Windows:** not documented. The TNT BIOS's own VBE modes write whole-byte pans in 8 and 16 bpp and none in 32 bpp.
- **Hardware:** extended scanout (CR28 bits 1:0 set) does not pan by AR13.
- **Evidence:** AddressSanitizer at X start: a heap-buffer-overflow in `svga_render_32bpp_highres`, 12 bytes before
  the monitor bitmap (x_add = 0 − 3). Every run aborted at exit with "free(): invalid pointer".
- **Emulator:** extended scanout ignores AR13 since f33633e921.
- **Report:** none needed.

### Software-interrupt test at start-up

- **Linux:** the RM sets `PMC_INTR_EN_0` = 2 and writes `80000000h` to `PMC_INTR_0`, then expects INTA. Without it:
  `rm_init_adapter failed`, "does not appear to be receiving interrupts".
- **Windows:** no such test documented; XP's in-box RM starts PTIMER and arms its alarm interrupt.
- **Hardware:** runs.
- **Evidence:** NV4_TRACE: `NV IRQ INTA level=1 pending=80000000`.
- **Emulator:** since d37613dce4.
- **Report:** none needed.

### No GLX with Composite

- **Linux:** logs "(EE) GLX is not supported with the Composite extension" and loads no GLX unless Composite is off.
- **Windows:** not applicable.
- **Hardware:** the same.
- **Evidence:** X.Org 1.4.2 log with 71.86.15.
- **Emulator:** not involved; the test config turns Composite off.
- **Report:** historical (legacy driver, unsupported).

### OpenGL through class 54h only

- **Linux:** glxgears draws through D3D5 textured triangles (54h). On the software backend over the gears phase, 54h
  carries 76.4M methods, 3.06M of them draws at `600h`; 55h gets 10, setup only.
- **Windows:** not compared.
- **Hardware:** runs, at 290 fps by the guest clock.
- **Evidence:** NV4_TRACE with classes rebuilt from the binds and RAMHT.
- **Emulator:** draws correctly. On a host GPU it ran 49 times slower than software until the 54h/55h `gpu_safe`
  ranges came in (34fb186ab2).
- **Report:** none.

### Renderer string "RIVA TNT/PCI" on the AGP board

- **Linux:** glxinfo named `RIVA TNT/PCI` on cff2170e5c; `/proc/driver/nvidia` said "Card Type: AGP", AGP status
  Disabled.
- **Windows:** the same test decides there: Detonator 3.68's resource manager takes the bus as AGP only when PBUS
  `1860h` bits 15:8 read `44h`, the next pointer of the power management capability at `60h`; XP's in-box 5.6.7.3
  and Detonator 71.84 also ran the board as PCI without it.
- **Hardware:** a real TNT has that capability, so the drivers run it as AGP.
- **Evidence:** glxinfo under 71.86.15 on 8c080634b1: `OpenGL renderer string: RIVA TNT/AGP`.
- **Emulator:** the power management capability since b9e0f8255b (the PBUS mirror alone, 19589ae61c, was not
  enough).
- **Report:** none: not a Linux gap; the model lacked the capability.

## Test notes (not driver gaps)

- Debian 5's coreutils 6.10 has no `timeout` or `stdbuf`. A missing `timeout` made a working 71.86 X server look
  wedged, and glxgears printed nothing into a file. The job library falls back to its own timeout and to a pty
  (`script -f`).
- nvidiafb's `noaccel=1` sets only the first mode: `nvidiafb_set_par` follows `var.accel_flags`, which `fbset` turns
  back on (`nvidia.c:671-687`, `:1179`).
- xscreensaver's `-fps` overlay triggers the Utah-GLX state gaps above, so GL hack verdicts on Utah use runs without
  it.
