# ATI Radeon R100 hardware reference

Overview · [Bus and memory](ati-radeon-bus.md) · [Display](ati-radeon-display.md) · [CP](ati-radeon-cp.md) ·
[2D](ati-radeon-2d.md) · [3D](ati-radeon-3d.md) · [TCL](ati-radeon-tcl.md) · [Drivers](ati-radeon-drivers.md) ·
[Validation](ati-radeon-validation.md) · [Glossary](ati-radeon-glossary.md)

These pages document the ATI Radeon R100 family: the R100 (Radeon DDR, later Radeon 7200, PCI `1002:5144`) and the
RV100 (Radeon VE, later Radeon 7000, `1002:5159`). A reader who knows PCI, MMIO, DMA, interrupts and VGA, but has
never programmed ATI hardware, should be able to write a complete emulator or driver from these pages alone. Sources
are cited for checking. Where sources disagree, the pages follow what ATI's own drivers write and rely on, as traced
on the emulator under 2D and 3D workloads: the video BIOSes, Catalyst 6.2 and ATI 4.13.7189 on Windows 98, XP's in-box
driver, Catalyst 6.11 and ATI 6.13.3276 on Windows XP. After them come ATI's register guide, then the open-source
drivers.

The scope is the chip and its primary display. CRTC2, the flat-panel, TMDS and TV-out blocks, video capture and the
Rage Theater on VIVO boards are named but not specified. Behaviour that no source or measurement establishes is
listed in each chapter's *Open hardware checks*; choices the 86Box model makes without a measurement are in each
chapter's *Model choices*. The [Drivers](ati-radeon-drivers.md) chapter records how each driver programs the chip,
including its bugs.

## Devices

| Device | Configuration name | Bus | Chip | Video memory |
| --- | --- | --- | --- | --- |
| ATI Radeon 7000 PCI | `ati_radeon7000_pci` | PCI | RV100, PCI id 1002:5159 | 32 MB or 64 MB |
| ATI Radeon 7200 AGP | `ati_radeon7200_agp` | AGP | R100, PCI id 1002:5144 | 32 MB or 64 MB |

The 7200 is the board as R100 AGP boards show it in lspci: STATUS 02B0h, the AGP block (x1, x2, x4) first in the
capability list at 58h, and a 512 KB register aperture through which the register file repeats. No R100 register
dump is public; its CONFIG_CNTL revision is 3, the one ATI's 7189 drivers name as the retail Radeon
([Drivers](ati-radeon-drivers.md#identification-2)). The R100's TCL transforms, lights and clips vertices
([TCL](ati-radeon-tcl.md)); the RV100 has none.

| | R100 (7200) | RV100 (7000) | Chapter |
| --- | --- | --- | --- |
| Pixel pipelines; texture units and blend stages | 2; 3 and 3 | 1; 3 and 3 | [3D](ati-radeon-3d.md#chips) |
| TCL | Yes | No: drivers transform on the CPU | [TCL](ati-radeon-tcl.md#which-chips-have-it) |
| Hierarchical Z; Z-mask entry | Yes; two 8x8 tiles a dword | No; one 16x16 tile | [3D](ati-radeon-3d.md#hyperz) |
| Memory channels | Two 64-bit (A and B) | One 64-bit | [Bus](ati-radeon-bus.md#channels-and-address-mapping) |
| CRTCs; TV encoder | 1; none | 2; yes (neither modelled) | [Display](ati-radeon-display.md#chip-differences) |
| OV0 colour coefficients | S3.11 | S3.8 | [Display](ati-radeon-display.md#colour-transform) |
| CONFIG_CNTL revision | 3 | 1 | [Bus](ati-radeon-bus.md#config-registers) |

## Supplied ROMs

Place the file under `video/ati_radeon/` in an 86Box ROM directory:

| Card | Filename | Dump size | SHA-256 | Subsystem id |
| --- | --- | --- | --- | --- |
| ATI Radeon 7000 PCI | `radeon7000_pci.bin` | 131072 bytes | `074c7a46a9954651feba5a7b9724f25d876cc1cc320ab6bea75d62b7414e8b28` | 1002:013B |
| ATI Radeon 7200 AGP | `radeon7200_agp.bin` | 65536 bytes | `16d72ef62942b1555fb9cbda0c2639c2be4176440abf658131901c99248495dd` | 1002:001A |

The 7000 dump is the board's whole 1 Mbit flash ([archive.org, "ATI Radeon 7000 PCI PC/SUN
BIOS"](https://archive.org/details/ati-7000-pci-w-25-p-10-soic-8)). Its one image is 45056 bytes, part
113-85534-101, built 2006-06-09. The subsystem id is the ROM strap at 74h-77h. The 7200's is the retail Radeon 64MB
DDR VIVO's BIOS, 113-70702-100 (The Retro Web), the first row below; Catalyst 6.2 lists its subsystem as "RADEON
7200 SERIES". The [bus chapter](ati-radeon-bus.md#firmware) decodes both images.

Other R100-family images, for the boards still to add and for comparing POST paths. The PLL column is the BIOS's PLL
table (MCLK/SCLK in MHz); every image gives a 27.00 MHz reference.

| Board | Chip, id | Bus, memory | Part or version | 74h strap | PLL | Size | SHA-256 | Source |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| ATI Radeon 64MB DDR VIVO (7200), retail | R100, 5144 | AGP, DDR with DLL | 113-70702-100 | 1002:001A | 183/183 | 65536 | `16d72ef62942b1555fb9cbda0c2639c2be4176440abf658131901c99248495dd` | TRW |
| Same board, Dell OEM | R100, 5144 | AGP, DDR with DLL | 113-70703-100 | 1002:001A | 166/166 | 131072 | `4fdc49deed2a28440fed8de52f2f145e0e1de0fe7820f6087f6bf02416d2c135` | TRW |
| ATI Radeon 7200 32MB SDR | R100, 5144 | AGP, SDR | 113-76808-101 | 1002:0038 | 160/160 | 65535 | `3c50cdde1750b6c1a59553e9eec75767f93d0d453ca290053ce9c6e482bb6a2d` | TRW |
| ATI All-in-Wonder Radeon 32MB | R100, 5144 | AGP, DDR without DLL | 113-73701-101 | 1002:02AA | 166/166 | 49152 | `90cd6282af1f24cd0c5d7f478734592eaa154a400db8a874863968d30ecf0fad` | TRW |
| ATI Radeon 7000 PCI, Sun firmware | RV100, 5159 | PCI | 113-8550A-100 | 1002:0908 | none | 131072 | `72c15ba3253165d1b87fd269c54736ad01c0af83eb022a43b39a92f2476d0a2f` | archive.org |
| CM3 Radeon 7000 64MB PCI | M6, 4C59 | PCI, SDR | VR000.000.006 | 1002:4C59 | 110/120 | 49152 | `f1f8e2d1d3ca9c85975827ca287588bbebf06baf774e9dad0ff6e37a9419b7a4` | TRW |
| HIS Radeon 7000 DVI 64MB | RV100, 5159 | AGP, DDR with DLL | VR000.000.007.008 | 17AF:2001 | 143/143 | 65536 | `ea70f6342afb7224439e8f1d74f217c9e060842bc5781c38a20797a048eb676d` | TRW |
| Xpertvision Radeon 7000 64MB | RV100, 5159 | AGP, DDR with DLL | VR000.000.007.008 | 1569:5159 | 143/143 | 45056 | `df95eec606011efb03c4a284d2b0740bfde8ebb05fa9d541371d72225b58e111` | TRW |
| PowerColor Radeon 7000 (RV6D) | RV100, 5159 | AGP, DDR | B1.002 | 148C:2023 | 143/143 | 49152 | `7e60131abca2cc0641ea6b3b7d61120fa6b6143b9a5b3eb0f177d1fff097389d` | TRW |
| PowerColor Radeon 7000 Elixir 64MB | RV100, 5159 | AGP, DDR | B8480.11130e | 148C:2072 | 155/155 | 65536 | `6ae6729d63c0df9bead2d610fc84ebc9051a27581c1c3afa17e6734465c5b61c` | TRW |
| GeCube R7000L-B3 64MB | RV100, 5159 | AGP, DDR | 008.004.020 | 18BC:0010 | 143/150 | 53248 | `630d12a3b599a9e5adf6768f1796188eaf87007fb6e99d4a86048015231938ba` | TRW |
| Joytech Devil Monster Radeon 7000 | RV100, 5159 | AGP, SDR | VR000.000.006 | 1496:0034 | 155/155 | 65535 | `4f9ecb3fc928a14912772fff52e3e4463c29e72e37230fe07406223ee99e40dc` | TRW |
| Radeon VE SDR 64MB (unbranded) | RV100, 5159 | AGP, SDR | V1.03 | 1787:0F02 | 130/130 | 53248 | `559b63a966ef274cd148655622774744d3fc892bdc682aa14549af2dad195bf6` | TRW |

TRW is [The Retro Web](https://theretroweb.com/). Notes:

- The two 65535-byte files are one byte short of 64 KB, but each image ends inside the file (45056 and 49152 bytes)
  and its checksum is right.
- The Sun image holds Open Firmware FCode only, no x86 code.
- The CM3 board is sold as a Radeon 7000 but carries a Mobility M6.
- The RV100 images say "R100PCI" (the ATI PCI board) or "R100AGP" in their ID string.

## Chapters

| Chapter | Contents |
| --- | --- |
| This page | Devices and ROMs, programming model, notation, packet catalogue, structure index, walkthroughs, switches |
| [Bus and memory](ati-radeon-bus.md) | PCI and AGP, register aperture map, CONFIG, clocks and PLLs, memory controller, PCI GART, surfaces, DMA, interrupts, RBBM, firmware and POST |
| [Display](ati-radeon-display.md) | VGA and CRTC1, scanout and tiling, DAC and palette, cursor, pixel PLL, DDC and I2C, the OV0 overlay |
| [CP](ati-radeon-cp.md) | Ring and indirect buffers, micro engine, PM4 packets, scratch write-back, synchronisation, engine timing |
| [2D](ati-radeon-2d.md) | The 2D engine: surfaces, GMC, ROP3, brushes, host data, scissors, every 2D packet |
| [3D](ati-radeon-3d.md) | Vertex input, draw packets, setup and rasterizer, pixel pipe and textures, render backend, HyperZ |
| [TCL](ati-radeon-tcl.md) | The R100's transform, lighting and clipping engine: ports, vector and scalar memory, arithmetic |
| [Drivers](ati-radeon-drivers.md) | Per OS and driver: identification, init, submission, 2D and 3D use, synchronisation, bugs, speed |
| [Validation](ati-radeon-validation.md) | Unit tests, traced drivers and workloads, the driver and workload matrix with scores |
| [Glossary](ati-radeon-glossary.md) | Every term and abbreviation, A to Z, with the chapter that explains it |

The Rage 128 shares the 2D engine, the OV0 scaler and the PM4 packet format; [its page](ati-rage128.md) lists what
differs, and each R100 chapter notes the differences in a line.

To write an **emulator**, read this page, then bus, CP, display, 2D, 3D and TCL in that order: the firmware and
drivers exercise them in that order. To write a **driver**, read this page and the walkthrough below, then bus
(bring-up), display (mode set), CP (ring start), 2D, and 3D and TCL for acceleration; the Drivers chapter shows how
ATI did each step.

## The programming model

### The chip

```text
 +------------- host bridge (440BX) -------------+       +-------------------+
 | PCI config 0CF8h/0CFCh  AGP aperture -> GART  |------>| system RAM        |
 +----------------------+------------------------+       | ring, IBs, write- |
                        | PCI or AGP                     | back, AGP and GART|
 +----------------------+------------ R100 ------+       | textures, vertices|
 | config: IDs, BAR0 VRAM, BAR1 I/O, BAR2 regs,  |       +---------+---------+
 |         ROM, PM and AGP capabilities          |                 ^
 |                                               |                 | bus master:
 | register file (BAR2, I/O, MM_INDEX)           |                 | CP fetch, DMA,
 | +------+ +------+ +-----+ +----+ +----+ +---+ |                 | textures,
 | | RBBM | | CP   | | 2D  | | SE | | RE | |PP | |                 | vertices
 | | FIFO,| | ring,| | GMC | |TCL | |    | |RB | |-----------------+
 | | sync | | ME   | |     | |    | |    | |   | |
 | +--+---+ +--+---+ +--+--+ +-+--+ +-+--+ +-+-+ |
 |    +--------+--------+------+------+------+   |
 |         memory controller (MC address space)  |
 |  VRAM: framebuffer, Z, textures, cursor, OV0  |
 |  CRTC1 scanout -> palette -> DAC; cursor, OV0 |
 |  PLL file (CLOCK_CNTL_INDEX/DATA): PPLL, SPLL,|
 |  MPLL, clock gating                           |
 +-----------------------------------------------+
```

The host programs the chip through one register file, reached by memory BAR2, by the I/O BAR (offsets below 100h)
and by MM_INDEX/MM_DATA. It writes pixels through BAR0, a window onto video memory with byte-swapping and tiled
surfaces. The PLLs sit in a second file of 64 dwords, behind CLOCK_CNTL_INDEX and CLOCK_CNTL_DATA. The engines do not
see host addresses: they address a 32-bit memory-controller space in which MC_FB_LOCATION places video memory,
MC_AGP_LOCATION the AGP aperture, and everything else goes through the chip's own PCI GART to the bus.

| MMIO | Block | Chapter |
| --- | --- | --- |
| `0000h`-`01FFh` | Index windows, BIOS scratch, interrupts, bus control, CONFIG, memory controller, AGP, PCI GART (AIC) | [Bus](ati-radeon-bus.md#map) |
| `0200h`-`05FFh`, `0D00h` | CRTC, cursor, DAC, palette; OV0 and its colour unit | [Display](ati-radeon-display.md) |
| `0700h`-`07FFh`, `0E00h` | CP ring and queue control, GUI and video DMA, RBBM status | [CP](ati-radeon-cp.md) |
| `0B00h`-`0BFFh` | Surfaces: byte swap and tiling for host access | [Bus](ati-radeon-bus.md#host-data-path-and-surfaces) |
| `1000h`-`13FFh` | CP queue windows | [CP](ati-radeon-cp.md) |
| `1400h`-`17FFh` | 2D engine; WAIT_UNTIL, ISYNC_CNTL, scratch registers | [2D](ati-radeon-2d.md), [CP](ati-radeon-cp.md) |
| `1800h`-`1FFFh`, `3000h`-`34FFh` | 3D: render backend, rasterizer, pixel pipe, texture units; the MPEG-2 engine | [3D](ati-radeon-3d.md) |
| `2000h`-`2FFFh` | Setup engine and TCL | [TCL](ati-radeon-tcl.md) |
| `0F00h`-`0FFFh` | PCI configuration mirror | [Bus](ati-radeon-bus.md#configuration-mirror-mmio-f00h-fffh) |

The [bus chapter](ati-radeon-bus.md#register-aperture) gives the full map and the I/O and index paths.

### Commands: registers, the ring and PM4 packets

Every engine register can be written directly (PIO), but drivers feed the engines through the command processor
(CP). The CP fetches 32-bit PM4 packets from a ring buffer in video or system memory, whose write pointer the driver
moves in CP_RB_WPTR and whose read pointer the CP copies back to memory. A ring packet can start an indirect buffer
(IB), a second packet stream elsewhere, which returns to the ring at its end. The micro engine that decodes the
packets runs microcode the driver loads at start, and builds lay some packets out differently: an emulator has to know
which build is loaded ([CP: microcode builds](ati-radeon-cp.md#microcode-builds)).

| Packet type | What it does |
| --- | --- |
| 0 | Writes its values to one register or a run of registers |
| 1 | Writes two registers |
| 2 | Filler |
| 3 | An operation: a 2D draw with its GMC settings, a 3D draw with its vertices, a palette load, a Z-mask clear |

The [CP chapter](ati-radeon-cp.md#pm4-packets) gives the header layouts and every opcode.

### Completion and synchronisation

| Mechanism | How it works |
| --- | --- |
| RBBM_STATUS | Busy bits per engine and the command FIFO's free entries; GUI_ACTIVE until all are idle |
| WAIT_UNTIL (1720h) | A register write, from the CPU or a packet, that holds further writes until its conditions hold: 2D or 3D idle and clean, a flip, a vertical line |
| ISYNC_CNTL (1724h) | Implicit waits the CP inserts before scratch writes and WAIT_UNTIL |
| Scratch registers | SCRATCH_REG0-5, written from the stream; SCRATCH_UMSK makes the CP copy them to memory at SCRATCH_ADDR, the drivers' fences |
| Read pointer write-back | The CP copies CP_RB_RPTR to memory, so the driver sees ring progress without reading the chip |
| Interrupts | GEN_INT_CNTL enables, GEN_INT_STATUS records and acknowledges: vblank, vline, CP and DMA completion, software interrupts from the stream |
| Cache flushes | RB2D_DSTCACHE_CTLSTAT and RB3D_DSTCACHE_CTLSTAT flush the engines' destination caches before the CPU reads |

The [CP chapter](ati-radeon-cp.md#synchronisation) gives the bits and the idle and flush protocol each driver uses.

## Notation

| Space | Written | Meaning |
| --- | --- | --- |
| PCI config | `PCI 44h` | Byte offset in the chip's PCI configuration space |
| MMIO | `MMIO 1C38h` | Byte offset in the register aperture |
| PLL | `PLL 0Ah` | Index in the PLL file (CLOCK_CNTL_INDEX) |
| Video memory | `VRAM 70000h` | Byte offset in video memory |
| Memory controller | `MC E0000000h` | Address in the engines' 32-bit space |
| VGA registers | `CR11`, `SR01`, `GR05`, `AR10`, port `3D4h` | CRTC, sequencer, graphics and attribute index; I/O port |
| Packet | `PACKET3 29h` | Type-3 opcode 29h (3D_DRAW_IMMD) |
| Bits | `[31:24]`, bit 5 | Inclusive ranges |

Numbers with an `h` suffix are hexadecimal. Registers, packets and memory are little-endian. Access is R, W, RW, or
W1C (write 1 to clear). The register guide is ATI's Mobility M6 Register Reference Guide, cited as "M6 RRG p. 2-NNN"
by its printed page; the M6 is the RV100's mobile part and shares its register map.

## Packet catalogue

| Opcode | Name | Use | Chapter |
| --- | --- | --- | --- |
| `10h` | NOP | Padding, relocation markers | [CP](ati-radeon-cp.md#type-3-opcodes) |
| `19h` | NEXT_CHAR | Glyphs after a HOSTDATA_BLT | [2D](ati-radeon-2d.md#next_char-19h-and-99h) |
| `1Dh`, `1Eh` | PLY_NEXTSCAN, SET_SCISSORS | Span lists, the scissor | [2D](ati-radeon-2d.md#packets) |
| `23h` | 3D_RNDR_GEN_INDX_PRIM | Indexed draw from an array (Mesa) | [3D](ati-radeon-3d.md#draw-packets) |
| `25h` | (unnamed) | Laid out as 29h; ATI's drivers | [3D](ati-radeon-3d.md#draw-packets) |
| `28h` | 3D_DRAW_VBUF | Draw from the arrays 2Fh loaded | [3D](ati-radeon-3d.md#indices-and-arrays) |
| `29h` | 3D_DRAW_IMMD | Draw vertices carried in the packet | [3D](ati-radeon-3d.md#draw-packets) |
| `2Ah` | 3D_DRAW_INDX | Indexed draw from the arrays | [3D](ati-radeon-3d.md#indices-and-arrays) |
| `2Ch` | LOAD_PALETTE | The 2D source CLUT | [2D](ati-radeon-2d.md#load_palette-2ch) |
| `2Fh` | 3D_LOAD_VBPNTR | Vertex array addresses, sizes, strides | [3D](ati-radeon-3d.md#indices-and-arrays) |
| `31h` | MPEG_IDCT_MACROBLOCK_REV | One MPEG-2 macroblock: IDCT and motion compensation (DirectX VA) | [3D](ati-radeon-3d.md#mpeg-2-motion-compensation) |
| `32h` | 3D_CLEAR_ZMASK | Fast Z clear | [3D](ati-radeon-3d.md#z-clear-with-3d_clear_zmask) |
| `91h`, `9Ah` | CNTL_PAINT, PAINT_MULTI | Solid and pattern fills | [2D](ati-radeon-2d.md#paint-91h) |
| `92h`, `9Bh` | CNTL_BITBLT, BITBLT_MULTI | Copies | [2D](ati-radeon-2d.md#bitblt-92h-and-bitblt_multi-9bh) |
| `93h` | CNTL_SMALLTEXT | Glyph strings | [2D](ati-radeon-2d.md#smalltext-93h) |
| `94h` | CNTL_HOSTDATA_BLT | Images and glyphs from the stream | [2D](ati-radeon-2d.md#hostdata_blt-94h) |
| `95h`, `98h` | CNTL_POLYLINE, POLYSCANLINES | Lines, span lists | [2D](ati-radeon-2d.md#polyline-95h) |
| `9Ch` | CNTL_TRANS_BITBLT | Colour-keyed copy | [2D](ati-radeon-2d.md#trans_bitblt-9ch) |

The CP chapter's [opcode table](ati-radeon-cp.md#type-3-opcodes) also lists the opcodes no traced driver sends.

## Structures

| Structure | Where it lives | Layout |
| --- | --- | --- |
| Ring, read pointer and scratch write-back | Video or system memory | [CP: ring buffer](ati-radeon-cp.md#ring-buffer), [scratch registers](ati-radeon-cp.md#scratch-registers) |
| Indirect buffer | Video or system memory | [CP: indirect buffers](ati-radeon-cp.md#indirect-buffers) |
| PM4 packet headers | Ring and IBs | [CP: headers](ati-radeon-cp.md#headers) |
| GUI DMA descriptor table | System or video memory | [CP: GUI and video DMA](ati-radeon-cp.md#gui-and-video-dma) |
| PCI GART table | System memory | [Bus: PCI GART](ati-radeon-bus.md#pci-gart) |
| Surfaces (host byte swap, tiling) | Registers over video memory | [Bus: host data path and surfaces](ati-radeon-bus.md#host-data-path-and-surfaces) |
| 2D pitch-offset dword and datatypes | Registers and packets | [2D: surfaces](ati-radeon-2d.md#surfaces), [datatypes](ati-radeon-2d.md#datatypes) |
| Vertex formats | Packets and arrays | [3D: vertex format](ati-radeon-3d.md#vertex-format), [TCL: input vertex](ati-radeon-tcl.md#input-vertex) |
| Texture formats, mip levels, tiling | Video, AGP or GART memory | [3D: texel formats](ati-radeon-3d.md#texel-formats), [textures](ati-radeon-3d.md#textures) |
| Colour and depth buffer tiling | Video memory | [3D: memory layouts](ati-radeon-3d.md#memory-layouts) |
| TCL vector and scalar memory | Chip state behind ports | [TCL: vector and scalar memory](ati-radeon-tcl.md#vector-and-scalar-memory) |
| Scanout tiling | Video memory | [Display: macro tiling](ati-radeon-display.md#macro-tiling) |
| Cursor image | Video memory | [Display: hardware cursor](ati-radeon-display.md#hardware-cursor) |
| Overlay buffers | Video, AGP or GART memory | [Display: buffers and formats](ati-radeon-display.md#buffers-and-formats) |
| ROM image, COMBIOS tables, init scripts | Option ROM | [Bus: firmware](ati-radeon-bus.md#firmware) |

## Programming sequences

### From power-on to a filled rectangle

```text
 driver                    bus, clocks, MC        CP                 2D, 3D            VRAM, CRTC
 ------                    ---------------        --                 ------            ----------
 VBIOS POST -------------> PLLs, memory sizing, VGA -------------------------------> text mode
 PCI decode, bus master -> BAR0, BAR2 on
 MC_FB_LOCATION, AGP ----> engine address space
 mode set ---------------------------------------------------------------------------> scanout
 microcode, ring, RPTR --------------------------> CP running
 2D engine set-up ----------------------------------------------------> defaults
 PAINT_MULTI on the ring ------------------------> fetch, decode ----> fill ---------> pixels
 WAIT_UNTIL, scratch ----------------------------> fence in memory
 CRTC_OFFSET ------------------------------------------------------------------------> visible
```

| Step | What to do | Details |
| --- | --- | --- |
| 1 | Let the video BIOS POST the card, or run its init tables on a secondary card | [Bus: what POST does](ati-radeon-bus.md#what-post-does), [primary and secondary cards](ati-radeon-bus.md#primary-and-secondary-cards) |
| 2 | Enable memory decode and bus mastering; place video memory and the AGP aperture in the MC space | [Bus: driver bring-up](ati-radeon-bus.md#driver-bring-up-linux-kms-r100), [moving the map](ati-radeon-bus.md#moving-the-map) |
| 3 | Set a display mode, or keep the firmware's | [Display: mode set](ati-radeon-display.md#mode-set) |
| 4 | Load the microcode, place the ring and its read-pointer copy, start the CP | [CP: programming sequences](ati-radeon-cp.md#programming-sequences) |
| 5 | Set the 2D engine's defaults | [2D: engine set-up](ati-radeon-2d.md#engine-set-up) |
| 6 | Fill the rectangle | [2D: desktop fill by packet](ati-radeon-2d.md#desktop-fill-by-packet), [solid fill](ati-radeon-2d.md#solid-fill) |
| 7 | Wait for completion | [CP: wait for idle and fence from the stream](ati-radeon-cp.md#wait-for-idle-and-fence-from-the-stream) |
| 8 | Point scanout at the framebuffer | [Display: flip](ati-radeon-display.md#flip) |

Each linked section has exact register values and checkable results. The 3D path continues from step 5 with the
[first triangle from reset](ati-radeon-3d.md#first-triangle-from-reset); on the R100 the TCL takes untransformed
vertices instead ([TCL: programming sequences](ati-radeon-tcl.md#programming-sequences)).

## Verify

`ctest -R '^ATI\.Radeon$'` runs `tests/video/ati/vid_ati_radeon_test.c`, both boards through their bus hooks without a
guest; each chapter's *Verify* lists its test functions, and the [validation page](ati-radeon-validation.md) lists the
guest runs. The model's switches:

| Switch | Effect |
| --- | --- |
| `BOX_VIDEO_TRACE=1` | Logs every register, PLL, I/O, VGA and CP access with the guest's code address; `fb` in the value adds video memory. Repeated loops fold into one line with a count. |
| `RADEON_GFX3D` | The gfx3d backend the board draws with; auto, a host GPU (Metal, Vulkan, OpenGL) else `software` when unset. |
| `RADEON_JIT` | gfx3d's span compiler: `0` off; `verify` draws through the compiler and the interpreter on one thread, compares the bytes and keeps the interpreter's. |
| Device option `memory` | 32 or 64 MB of video memory. |
| Device option `render_threads` | Software renderer threads; more than one batches draws, which land at guarded accesses and at frame start. A read (the aperture, scan-out, the CP's ring, vertices and indices) waits only for held draws writing its bytes; a store also for held draws sampling them. |

## Sources

The chapters cite their sources section by section. The main ones are:

- ATI's drivers listed above and the two video BIOSes, traced on the emulator under 2D and 3D workloads, and
  disassembled where a trace leaves a question. These settle disagreements between the other sources.
- ATI Technologies, *Mobility M6 Register Reference Guide*, RRG-216M6-00-01OEM Rev 0.01, August 2000, and the M6
  design guide.
- ATI Technologies, *RADEON* whitepaper (2000), the *ATI Radeon SDK*, and Steve Morein, *ATI Radeon HyperZ
  Technology*, Graphics Hardware 2000.
- Linux `drivers/gpu/drm/radeon` (GPL-2.0): `r100.c`, `r100d.h`, `radeon_legacy_*.c`, `radeon_combios.c`,
  `radeon_clocks.c`, and the UMS `radeon_cp.c` and `radeon_state.c`.
- [xf86-video-ati](https://gitlab.freedesktop.org/xorg/driver/xf86-video-ati) 6.13.1 (MIT): `radeon_reg.h`,
  `radeon_accel.c`, `radeon_exa_render.c`, `radeon_video.c`, `radeon_textured_videofuncs.c`, `legacy_crtc.c`.
- Mesa 7.7.1 r100 classic driver (MIT): `radeon_state.c`, `radeon_tcl.c`, `radeon_tex.c`, `radeon_reg.h`.
- NetBSD `radeonfb.c`, Haiku's Radeon driver, X.org kdrive, QEMU `ati-vga`: untraced cross-checks.
