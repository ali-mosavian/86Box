# ATI Radeon R100 family graphics cards

Two devices are listed in the Display settings. Each is a bring-up device: it
shows the board's PCI configuration, maps its apertures and video BIOS,
and keeps the register file, PLL file and video memory. Of the chip's
blocks it models only what the sections below list. With
`BOX_VIDEO_TRACE` set it logs every register, PLL, I/O and VGA access,
and video memory accesses as well when the value contains `fb`.

| Device | Configuration name | Bus | Chip | Video memory |
| --- | --- | --- | --- | --- |
| ATI Radeon 7000 PCI | `ati_radeon7000_pci` | PCI | RV100, PCI id 1002:5159 | 32 MB or 64 MB |
| ATI Radeon 7200 AGP | `ati_radeon7200_agp` | AGP | R100, PCI id 1002:5144 | 32 MB or 64 MB |

The 7200 is the board as R100 AGP boards show it in lspci: STATUS 02B0h,
the AGP block (x1, x2, x4) first in the capability list at 58h, and a
512 KB register aperture through which the register file repeats. No
R100 register dump is public; its CONFIG_CNTL revision is 3, the one
ATI's 7189 drivers name as the retail Radeon (A13, 2, they call the
LE; see the 7189 driver). The R100's TCL transforms and clips (see the
3D engine); the RV100 has none.

## Supplied ROMs

Place the file under `video/ati_radeon/` in an 86Box ROM directory:

| Card | Filename | Dump size | SHA-256 | Subsystem id |
| --- | --- | --- | --- | --- |
| ATI Radeon 7000 PCI | `radeon7000_pci.bin` | 131072 bytes | `074c7a46a9954651feba5a7b9724f25d876cc1cc320ab6bea75d62b7414e8b28` | 1002:013B |
| ATI Radeon 7200 AGP | `radeon7200_agp.bin` | 65536 bytes | `16d72ef62942b1555fb9cbda0c2639c2be4176440abf658131901c99248495dd` | 1002:001A |

The dump is the board's whole 1 Mbit flash ([archive.org, "ATI Radeon
7000 PCI PC/SUN BIOS"](https://archive.org/details/ati-7000-pci-w-25-p-10-soic-8)).
Its one image is 45056 bytes, part 113-85534-101, built 2006-06-09. The
subsystem id is the ROM strap at 74h-77h. The 7200's is the retail Radeon
64MB DDR VIVO's BIOS, 113-70702-100 (The Retro Web), the first row below;
Catalyst 6.2 lists its subsystem as "RADEON 7200 SERIES".

Other R100-family images, for the boards still to add and for comparing
POST paths. The PLL column is the BIOS's PLL table (MCLK/SCLK in MHz); every image
gives a 27.00 MHz reference.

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

- The two 65535-byte files are one byte short of 64 KB, but each image
  ends inside the file (45056 and 49152 bytes) and its checksum is right.
- The Sun image holds Open Firmware FCode only, no x86 code.
- The CM3 board is sold as a Radeon 7000 but carries a Mobility M6.
- The RV100 images say "R100PCI" (the ATI PCI board) or "R100AGP" in
  their ID string.

## Implementation

Each block of the chip brings its own table of registers to the register
file and the PLL file; a register no table names keeps what is written.

- **Clock generator.** The PLL test counter, PLL_TEST_CNTL TEST_COUNT
  [31:24], counts the clock that TEST_DEBUG_MUX TEST_CLK0 [12:8] selects.
  It reads back while PLL_MASK_READ_B [9] is clear, and a write to its
  byte restarts it. The count follows emulated time at that clock's rate,
  plus a credit for each read, so a poll inside one block of recompiled
  code still sees it move. The counter is the Rage 128's. The guides do
  not list the TEST_CLK0 codes. Code 1 counts the board's reference
  clock (27.00 MHz on the 7000, from its BIOS's PLL table); every other
  code counts nothing. The BIOS's delay routine selects code 1 and waits
  for 1 and 5 µs counts. On the Rage 128, code 1 is Xtalin, and its BIOS
  uses the same routine. CLK_PWRMGT_CNTL reads MC_BUSY 0 and DLL_READY 1:
  emulated memory is never busy and has no DLL to lock.

- **Pixel clock.** VCLK_ECP_CNTL VCLK_SRC_SEL picks the bus clock or the
  pixel clock PLL; the selected set's post divider divides it (codes 0 to
  7: 1, 2, 4, 8, 3, 16, 6, 12, as Linux's table). The set is
  CLOCK_CNTL_INDEX PPLL_DIV_SEL in extended modes and MISC's clock select
  in VGA modes. The PLL runs from a working copy of PPLL_REF_DIV and
  PPLL_DIV_0 to 3. With PPLL_CNTL's atomic update enabled, a divider
  write reaches only the registers until bit 15 of PPLL_REF_DIV or a
  PPLL_DIV_n, ATOMIC_UPDATE_W, asks for the copy: at once, or at the
  CRTC's next vertical sync with ATOMIC_UPDATE_SYNC. Bit 15 reads 1 while
  an update waits. The model is the Rage 128's. PSCANCLK, BYTE_CLK and
  the reference sources other than XTALIN have no rate in the guides and
  give none.

- **Engine and memory clocks.** SCLK and MCLK come from the system and
  memory PLLs: twice the reference times SPLL_FB_DIV or MPLL_FB_DIV over
  M_SPLL_REF_DIV (M_SPLL_REF_FB_DIV, PLL 0Ah), divided by 1, 2, 4 or 8
  by SCLK_CNTL's or MCLK_CNTL's source select (codes 1 to 4), as Linux
  reads them. Both are 0 until the BIOS sets the PLLs up. The 7000's BIOS
  writes 0142420Ch and code 2: 148.5 MHz each.

- **Memory controller.** MC_STATUS reads 7 (MEM_PWRUP_COMPL_A and _B,
  MC_IDLE): emulated memory needs no power-up time and nothing queues
  frame buffer requests yet. Boards read 7 when idle; the BIOS's memory
  init waits for bits 0 and 1 after each SDRAM reset. Memory sits on
  64-bit channels, each with an equal share: the R100 has two (A and B),
  the RV100 one, whose bus MEM_CNTL bit 3 halves. MEM_CNTL bit 0 reaches
  both of the R100's, else bit 1 picks B alone or A alone; every client
  (the apertures, VGA, the engines, the display) sees what the reached
  channels hold, repeated. MEM_CNTL is 0 at reset (M6 RRG p. 2-66), so
  an R100 reaches channel A alone until the BIOS sets bit 0. The bus
  moves two words a clock when MEM_SDRAM_MODE_REG bit 30 says DDR
  (Linux's r100_vram_get_type). The 7000's BIOS sets a 64-bit DDR bus,
  16 bytes a clock. Not modelled: a MEM_ADDR_MAPPING smaller than the
  memory, and which bytes one channel alone holds.
- **Engine time.** An engine draws an op when it gets it, and a time line
  says when the chip would have finished: the longer of its fragments
  over the pixel pipelines (one on the RV100, two on the R100, a fragment
  a clock each) and its memory bytes at the bus's rate, at SCLK. gfx3d
  counts a 3D draw's fragments and bytes; a 2D op counts the bytes it
  writes and reads. RBBM_STATUS reads E2 and RB2D busy for a 2D op, SE,
  RE, TAM, TDM, PB and RB3D for a 3D one, with GUI_ACTIVE, until it is
  done. Not modelled: setup time per triangle, the texture cache, HyperZ,
  the command FIFO's fill from CPU writes.
- **Configuration registers.** CONFIG_MEMSIZE keeps bits 28:24 and reads 0
  until the BIOS writes the size it found; Linux and X take 0 to mean the
  BIOS has not run. BIOS_0_SCRATCH to BIOS_7_SCRATCH keep what is
  written.
- **Interrupts.** GEN_INT_STATUS latches each block's event and a write
  of 1 acknowledges it; GEN_INT_CNTL enables events onto INTA bit for
  bit. GUI_IDLE reads 1 from reset.
- **Multimedia I2C master.** I2C_CNTL_0, I2C_CNTL_1 and I2C_DATA at
  90h to 98h are the Rage 128's master, shared code
  (`vid_ati_i2c_master.c`). The M6 guide's DVI copy of the block has the
  same fields, I2C_ADDR_COUNT in [10:8], and XFree86 programs it there on
  the R100 and RV100 (0x010, bits 7:4, from the RV200 on). A transfer
  runs whole at the I2C_GO write, so I2C_GO reads 0; ABORT stops the bus.
  The master has a bus of its own with nothing on it: every address byte
  gets I2C_NACK. GEN_INT_STATUS has no bit for it. The DVI copy at 2E0h
  is not modelled; no trace touches it.
- **Engine address space.** The DMA channels and the command processor
  reach video memory through MC_FB_LOCATION's window, which repeats past
  the memory fitted. Every other address goes to the bus through the PCI
  GART (AIC_*): a page table in system memory maps AIC_LO_ADDR to
  AIC_HI_ADDR, and AIC_CNTL bit 1 discards addresses outside it.
  MC_AGP_LOCATION's window reaches the bus at AGP_BASE plus the offset
  into it on the AGP board, an address the chipset's GART maps, and
  nothing on the PCI board.
- **DMA channels.** The GUI channel (780h) and the video channel (7A0h)
  run a table of four-dword descriptors (source, destination, command,
  reserved) as soon as its address is written. Then they raise GUIDMA or
  VIDDMA, unless the last descriptor sets INTDIS. Idle, DTAQ_AVAIL reads 2 on
  the GUI channel and 8 on the video channel, the values ATI's driver
  waits for. The descriptor layout follows the channel's registers and
  the Rage 128's bus master; no trace has shown a table yet.
- **Command processor.** The ring (CP_RB_BASE, 2^(RB_BUFSZ+1) dwords)
  runs at each CP_RB_WPTR write, whole packets only: a packet whose last
  dword is not yet written waits. CP_RB_RPTR is then copied to
  CP_RB_RPTR_ADDR unless RB_NO_UPDATE is set, and RB_RPTR_WR_ENA moves
  the read pointer to CP_RB_RPTR_WR at a WPTR write. A write of
  CP_IB_BUFSZ runs an indirect buffer. CSQ_MODE must enable the stream as
  a bus master and ME_MODE must be 1; the CSQ apertures (PIO) are not
  modeled. Type-0 and type-1 packets write registers through the
  register file (BASE_INDEX 12:0). Type-3 packets run on the 3D or the
  2D engine; any other shows only in the trace (`CP` lines, every dword fetched).
  The micro
  engine's RAM keeps what is loaded; packets run as C code. The CP waits
  before each packet until the engines are done with the last, so the
  read pointer, its copy and the scratch fences move at the engines'
  pace; a timer at the end lets it go on. RBBM_STATUS reads 140h when
  idle (64 FIFO entries free and HIRQ_ON_RBB, as real boards read), and
  CP_STAT 0; with packets left, 80010140h and C0000000h. A SCRATCH_REGn
  write is copied to SCRATCH_ADDR + 4n when SCRATCH_UMSK bit n is set.
  A WAIT_UNTIL that the stream writes holds the ring, and the indirect
  buffer it is in, until its conditions hold. WAIT_CRTC_PFLIP holds
  while a written CRTC_OFFSET is not yet taken, and vertical sync
  releases it. The engine-idle conditions are met by then. The raster-line, DMA,
  overlay and second-CRTC conditions are not modeled and hold too, as
  does a WAIT_UNTIL that the CPU writes.

- **2D engine.** The Rage 128's datapath (rops, brushes, colour
  compare, host data, lines and the CP's 2D packets), drawn through
  gfx3d. Where the R100 differs (M6 RRG pp. 2-87 to 2-119):
  - A surface is an engine address, a pitch and a tiling. DST_OFFSET
    keeps bits 31:4, DST_PITCH bits 13:4, DST_TILE the tiling (1 macro,
    2 micro, 3 both). DST_PITCH_OFFSET packs them: offset >> 10 in
    [21:0], pitch / 64 in [29:22], the tiling in [31:30]. The source has
    the macro bit only (SRC_TILE, bit 30). The RRG gives the separate
    offsets in 1 KB units and the pitches in 64-byte ones, but notes
    that only bits 3:0 of each are hardwired to zero; ATI's drivers go
    by the note (7189 driver, below).
  - DP_GUI_MASTER_CNTL bits 0 to 3 clear select DEFAULT_PITCH_OFFSET and
    the default scissor (0,0 to DEFAULT_SC_BOTTOM_RIGHT) when the
    operation runs, not when the GMC is written. This holds for every
    packet, HOSTDATA_BLT's colour upload too: the XP driver's 32 bpp
    taskbar (below) comes right after a SET_SCISSORS round an icon.
  - A scissor's bottom-right corner is outside it: Catalyst writes
    DEFAULT_SC_BOTTOM_RIGHT 01E00280h for 640x480, and xf86-video-ati's
    RADEONSetClippingRectangle adds 1 to both.
  - A surface inside MC_FB_LOCATION's window is drawn in video memory,
    tiled or in rows. One elsewhere (the GART window, the bus) is copied
    in through the memory controller and written back; a tiled one there
    is not drawn.
  - Packets run as the CP fetches them, so the engine is idle after each
    and takes no time.
  - The source datatype has a third bit, GMC bit 27 (GMC_SRC_DATATYPE2,
    DP_DATATYPE bit 18; the Rage 128's GMC_3D_FCN_EN). Datatype 5 is an
    8 bpp source translated through the source CLUT, 256 entries in the
    destination format, from host data or memory. The CLUT loads through
    SRC_CLUT_ADDRESS and SRC_CLUT_DATA (each write steps the address, as
    does a SRC_CLUT_DATA_RD read; the RRG does not say) or with
    LOAD_PALETTE (2Ch): SCALE_DATATYPE 1 or 2 for 16 or 256 entries, then
    the entries from the first (AMD R5xx Acceleration guide, 6.2.2.12).
    Datatypes 4, 6 (32 bpp through the CLUT as a gamma ramp) and 7 (the
    64-bit Obuffer) are not drawn, nor is a CLUT source on an 8 bpp
    destination.
  - Not modelled: DST_LINE_START and _END lines, DST_HEIGHT_WIDTH_8,
    DP_XOP, the endian swaps (DP_DST_ENDIAN, DP_SRC_ENDIAN),
    DEFAULT2_PITCH_OFFSET and DEFAULT2_SC_BOTTOM_RIGHT, the destination
    caches' busy bits and the scissor's sign-magnitude form. These keep
    what is written.
- **3D engine.** The setup engine, pixel pipe and render backend, drawn
  through gfx3d on the 2D engine's lane. No public ATI document covers
  them; registers and fields follow Mesa's radeon_reg.h and the Linux
  DRM's radeon_drv.h, checked against Catalyst's traces.
  - Packets: 3D_DRAW_IMMD (29h) and Catalyst's 25h, of the same layout
    (VTX_FMT, VF_CNTL, the vertices), draw point, line and triangle
    lists, strips, fans and rectangle lists. A rectangle's three
    corners come in any order: the fourth mirrors the right angle (the
    corner opposite the longest edge) across that edge, attributes
    alike; the DRM, the XP in-box driver and the 7189 GL driver each
    list them differently. 3D_CLEAR_ZMASK (32h) fills
    the depth of the tiles it clears with RB3D_DEPTHCLEARVALUE: [0] the
    first Z-mask entry, [1] the entries, row by row across the depth
    pitch, [2] the mask. On the RV100 an entry is a 16×16 tile, [0]
    counts 32 a tile, and any mask bit keeps it. On the R100 an entry is
    a dword of two 8×8 tiles side by side, [0] counts tiles, and a tile
    is cleared while its state bits ([15:14], [31:30]) are 00; the other
    bits are its HiZ data (the DRM's radeon_cp_dispatch_clear).
    RB3D_DEPTHCLEARVALUE and RB3D_ZMASKOFFSET (3230h, 3234h) are also
    at 1C30h and 1C34h, after RB3D_ZSTENCILCNTL in the context block:
    the 7189 GL driver writes its clear value only at 1C30h (FFFFh with
    every state block) and never 3230h, Catalyst 6.2 writes both alike,
    and the DRM had ZMASKOFFSET at 1C34h before its HyperZ support moved
    it to 3234h (inferred: one register, two addresses).
    WAIT_FOR_IDLE (26h) is taken. Vertex buffers, after Mesa and the
    Linux DRM: LOAD_VBPNTR (2Fh) loads up to 12 arrays (a vertex's
    dwords, the stride, the address); DRAW_VBUF (28h) draws their
    vertices in order and DRAW_INDX (2Ah) by its 16-bit indices, the
    first in a dword's low half, a vertex each array's part one after
    the other; RNDR_GEN_INDX_PRIM (23h) gives its own address of whole
    vertices, their count, then VTX_FMT, VF_CNTL and any indices.
  - Setup: X, Y and Z are divided by W unless SE_COORD_FMT says they come
    divided; W0 is 1/W unless W0_IS_NOT_1_OVER_W0. SE_CNTL applies the
    viewport, snaps X and Y (ROUND_MODE, ROUND_PREC), picks the pixel
    centre (OpenGL's half pixel or Direct3D's), the front's winding
    (CCW fronts have a negative area on the y-down screen), each face's
    mode (cull, points, lines, solid), each colour group's shading
    (RE_SOLID_COLOR, flat from FLAT_SHADE_VTX, Gouraud) and the Z bias
    (constant plus factor times the larger depth slope, on triangles).
    S, T and Q are multiplied by 1/W unless SE_COORD_FMT says they come
    so (set 1 takes Q1 only under TEX1_W_ROUTING); a unit whose TXFORMAT
    has PERSPECTIVE_ENABLE divides them per pixel by its Q/W, one without
    reads them as they are (modelled).
  - TCL (R100): a draw with VF_CNTL's TCL_ENABLE takes its vertices
    through it. Its vector and scalar memories (512 entries each) fill
    through their index and data ports, a vector port moving on by the
    stride each four dwords, a scalar port each dword. A vertex's
    position is MATRIX_SELECT_1's MODELPROJECT_0 slot (four rows from
    octword 4n) times (x, y, z, w); OUTPUT_VTX_SEL routes each texture
    set. In clip space a primitive wholly outside one plane is dropped
    and one across a plane that cuts is cut (gfx3d's clipper): x and y
    discard past HORZ/VERT_GUARD_DISCARD_ADJ × w and cut past
    HORZ/VERT_GUARD_CLIP_ADJ × w (scalars 48 to 51, 1.0 no guard band,
    after the R5xx's VAP_GB_*), z cuts at ±w, and each enabled user
    plane at octword 116 + n cuts. The setup engine then divides by W.
    OUTPUT_VTX_SEL's COMPUTE_DIFFUSE and COMPUTE_SPECULAR give the
    TCL's own colours. Lighting is GL's equation on Mesa's layout: in
    eye space (MODELVIEW_0, IT_MODELVIEW_0 for the normal), each
    enabled light's ambient, diffuse by N.L and, with SPECULAR_LIGHTS,
    specular by (N.H)^SS_SHININESS (scalar 60; SHININESS, 2250h, is a
    port to it), each term times its LIGHT_MODEL_CTL source
    (STATE_PREMULT 1, STATE_MULT the material at 2210h, or the vertex
    colours), from VS_GLOBAL_AMBIENT. TCL_FOG puts the fog factor in
    the computed specular alpha: f = C + D d (LINEAR), e^(D d),
    e^(D d²), d the eye-space depth along VS_EYE_VECTOR. Not modelled:
    texture generation and the texture matrices, the TCL's culling,
    two-sided lighting, vertex blending, OUTPUT_VTX_FMT's leaving
    fields out, TCL_BYPASS, and cutting a TCL draw's rectangles.
    No traced driver uses those (Catalyst 4.13.7189's Direct3D on
    3DMark2000 and its OpenGL on Quake III, XP's in-box DxDiag, Mesa's
    r100 on Quake III): TEXTURE_PROC_CTL's texgen and texture matrix
    enables [7:0], LIGHT_TWOSIDE [11] and the blend count [14:12] stay
    0, and every texture set is routed from its input. Mesa culls in the
    TCL (CULL_FRONT [29], CULL_BACK [30], CCW front [28]) as it does in
    SE_CNTL, which draws the same. Direct3D sets FORCE_W_TO_ONE [31] on
    every TCL draw, of vertices without a W (not modelled).
  - Pixel pipe: the enabled blend stages (A×B+C, A×B−C, A×B+C−½,
    A×(1−C)+B×C, DOT3; COMP_ARG, SCALE), TFACTOR each stage's constant,
    run on gfx3d's combine units, which the span compiler draws, where
    they fit: a unit a stage, each reading its texture stage's texel and
    the unit before's output, a stage adding two textures (3DMark 2000,
    13% of its draws) after a unit passing the second on. Every traced
    Catalyst setup in 3DMark 2000 and Quake III fits; SUBTRACT, DOT3 and
    a specular argument fall back to the register combiners, about 7×
    slower in the interpreter. Then specular, fog towards
    PP_FOG_COLOR by the diffuse or specular alpha, the alpha test
    (PP_MISC), RB3D_BLENDCNTL in GL's factor encoding (32 to 42) or
    D3DBLEND's (1 to 13), RB3D_PLANEMASK, dither. It draws inside
    RE_WIDTH_HEIGHT and inside, or outside, each enabled auxiliary
    scissor, their corners inclusive, and from RE_TOP_LEFT only while
    PP_CNTL's SCISSOR_ENABLE is set. Catalyst clears the bit with a
    small draw's corner left in RE_TOP_LEFT and draws 3DMark 2000's
    Game 2 scene after it: read always, the scene was drawn only below
    and right of that corner. The DDX's r200 code clears the bit so as
    not to write RE_TOP_LEFT; Mesa sets it in every PP_CNTL. Colour: ARGB1555,
    RGB565, ARGB8888, RGB332, Y8, ARGB4444, in rows or tiled. Depth: 16,
    24 with 8 of stencil, or 32 bits, in rows.
  - Textures: units 0 and 1, every TXFORMAT format but RGBA8888.
    VYUY422 is bytes Y0 U Y1 V and YVYU422 U Y0 V Y1 (the dword's bytes
    named from the top), each texel its own pair's chroma as on the Rage
    128, converted by BT.601.
    The levels follow each other from TXOFFSET; a level is macro tiled
    where TXOFFSET bit 2 is set and a row fills 256 bytes, else micro
    tiled (16-byte rows at least, an even row count) where bits 4:3 are
    set, else in rows of 32 bytes. DXT levels count rows of 4×4 blocks.
    A texture with a tiled level is read through gfx3d texel orders, a
    texel's or a DXT block's place a column's part XOR a row's, built
    once a shape; a level's order spans its tiles' padding up to the next
    level.
    A NON_POWER2 texture is one level of PP_TEX_SIZE's texels (each
    less one) in rows PP_TEX_PITCH + 32 bytes apart, coordinates 0 to 1
    spanning it: gfx3d's map of the next powers of two clamped to it,
    the coordinates scaled.
    MIN_FILTER 3 is a linear texel from the nearest level and 6 a nearest
    texel from two: Mesa's names for them are swapped, but radeon_tex.c
    gives 3 for GL_LINEAR_MIPMAP_NEAREST and 6 for GL_NEAREST_MIPMAP_LINEAR.
    The anisotropic filters filter as their plain kin; the mirror-once
    clamps and GL's clamp as the nearest gfx3d wrap.
    A TXOFFSET outside MC_FB_LOCATION's window, in the AGP aperture or
    behind the PCI GART, is copied in through the memory controller at
    each draw packet that samples it, the whole chain; a copy stays while
    a held draw may sample it.
    Under PP_CNTL's PLANAR_YUV [20], with units 0 to 2 enabled, units 1
    and 2 give unit 0's Y8 texels their U and V, each a Y8 unit of its
    own size: one gfx3d planar texture, 4:2:0 when U and V are half
    unit 0's size (rounded up), 4:1:0 at a quarter; other sizes draw
    nothing.
  - Not modelled: texture unit 2 and blend stage 2 (gfx3d has two of
    each) but under PLANAR_YUV, which no traced 3D workload enables
    (PP_CNTL at most 3032h in 3DMark2000, Quake III and DxDiag, under
    Catalyst, XP's in-box driver and Mesa); under PLANAR_YUV U and V
    are filtered at Y's texels, not at their own; a YUV texture
    without TXFILTER's YUV_TO_RGB [20], and YUV_TEMPERATURE [21] (always
    BT.601; every driver traced sets YUV_TO_RGB with them); a
    NON_POWER2 texture's wraps but the clamps, its tiling, and a DXT one;
    the bus time of textures outside video memory; HyperZ (the
    depth stays in rows); depth fog; stipple, RB3D_ROPCNTL, colour keys;
    DOT3 into alpha; occlusion counts (ZPASS); the TCL's parts listed
    above.
- **Primary display.** With CRTC_EXT_DISP_EN clear the VGA core drives
  the display, clocked by the PPLL once VCLK_ECP_CNTL selects it. Set, the
  CRTC scans CRTC_PITCH × 8 pixels a line of CRTC_PIX_WIDTH's format (4,
  8, 15, 16, 24 or 32 bpp) from DISPLAY_BASE_ADDR + CRTC_OFFSET, in rows
  or macro tiled (CRTC_TILE_EN), through the palette (PALETTE_DATA or
  PALETTE_30_DATA, 6- or 8-bit DAC, DAC_EXPAND_MODE). A tiled start is
  decoded as xf86-video-ati computes it: the tile, the row in it, the
  byte. CRTC_OFFSET is taken at vertical sync, or at once with
  CRTC_OFFSET_FLIP_CNTL, while CRTC_OFFSET_LOCK is clear; the lock is one
  bit in CRTC_OFFSET, CRTC_OFFSET_RIGHT and CRTC_OFFSET_CNTL, and
  CRTC_GUI_TRIG_OFFSET reads 1 until the offset is taken. CRTC_EN,
  CRTC_DISP_REQ_EN_B, CRTC_DISPLAY_DIS and DAC_PDWN blank the display;
  HSYNC_DIS and VSYNC_DIS put the monitor to sleep. OVR_WID_* set the
  border in OVR_CLR. CRTC_STATUS reads the vertical blank, VBLANK_SAVE
  (write 1 to clear) and the line's and frame's parity; vertical blank,
  vertical sync and the CRTC_VLINE line latch GEN_INT_STATUS's events.
  DAC_MASK is the VGA pixel mask. While DAC_EXT_CNTL forces data with
  DAC_CMP_EN set, the comparators of the forced channels read 1: the
  monitor is on the primary DAC.
- **Hardware cursor.** 64×64, CUR_MODE 0 (AND and XOR bits) or 2
  (premultiplied ARGB) from DISPLAY_BASE_ADDR + CUR_OFFSET. CUR_LOCK
  holds CUR_OFFSET, CUR_HORZ_VERT_POSN, CUR_HORZ_VERT_OFF and CRTC_CUR_EN
  until a write clears it. Modes 1 (colour with an AND bit) and 3
  (unmultiplied ARGB) show nothing yet: gfx3d has no such cursor. A line
  under the cursor is drawn again every frame and once after the cursor
  leaves it, so a translucent pixel blends over the frame once.
- **Overlay (OV0).** The Rage 128 Pro's scaler, shared with it
  (lock, double-buffered fields, flips, four-tap filters), with the
  R100's fields (M6 RRG pp. 2-227 to 2-251): 13-bit window, buffer
  addresses to bit 26 from OV0_BASE_ADDR in the memory controller's
  space, pitch to bit 19, OV0_FLIP_READBACK, and the guide's
  double-buffered list, which leaves out the window. The window starts
  OV0_DISP_PIPE_DELAY - 8 pixels right of OV0_X_START. OV0_LIN_TRANS_A
  to _F convert YCbCr: coefficients S3.11 at [31:17] and [15:1], of
  which the RV100 keeps S3.8, offsets S11.1 in 10-bit space. The
  graphics key is a range on the pixel after the DAC widens it
  (DAC_EXPAND_MODE), each ARGB channel in range; at 8 bpp the index
  stands in every channel, as the DDX keys it. OV0_KEY_CNTL's functions
  (false, true, in range, not in range) mix by OR or AND, and the
  overlay shows where the mix is true. DISP_MERGE_CNTL's key mode is a
  plain key mix: Catalyst writes a graphics alpha of 0 there (below),
  which by the guide would blank graphics round its video. The gamma
  unit follows the transform, on its 10-bit output: inputs 80h to 37Fh
  on OV0_GAMMA_SEL's hard-coded curve, the rest on six programmable
  segments OV0_GAMMA_0_F to _3C0_3FF, each an offset at its first input
  and a slope. OV0_GAMMA_3C0_3FF's offset is at 380h, as _380_3BF's is.
  The guide does not say so, but its reset values are linear only that
  way, and the DDX's segments (gamma_curve_r100) continue the curve
  through it. The curves are modelled as 1023 (x / 1023) ^ (1 / gamma),
  which the DDX's segments fit for each gamma; the chip's own table is
  not documented. It reaches gfx3d as the overlay palette's gamma ramp.
  Not modelled: the video key
  (it compares YCbCr before the transform), the alpha merge modes,
  OV0_SIGNED_UV, OV0_SWAP_UV of an RGB source, OV0_CRTC_SEL 1 and OV1;
  with BOX_VIDEO_TRACE set the first use of each is logged.
- **Not modelled in the display:** the hardware icon, stereo, CRTC2 and
  the secondary palette, the aRGB 4444 and aIndex 88 depths, a display
  outside video memory, forced DAC data on screen, and the DAC CRC.
- **Render threads.** The board's "Render threads" option (1, 2 or 4,
  as on the Mach64 and Rage 128 boards) sets the threads the lane's
  software renderer draws on. With more than one, draws are batched
  (gfx3d's batch) and land in video memory when the CPU reads or writes
  their bytes, or a texture they sample, through an aperture or the
  memory controller, and at each
  frame's start, or a CRTC_OFFSET taken within one, over the bytes the
  display and its cursor scan; all of them while the overlay shows, as
  NVIDIA's frame start does. The engine's busy time is charged from
  each draw's coverage as it is queued, so a guest reads the same
  status with any thread count.
- **Tiling and surfaces.** A colour surface lies in rows, in 2 KB macro
  tiles (256 bytes by 8 lines) or in 32-byte micro tiles (16 bytes by 2
  lines), the tiles side by side along bands of their height. A macro
  tile is modelled as eight rows of 256 bytes, the order xf86-video-ati
  computes a tiled display start in. The 16-line "checkerboarding" the
  guide names is not modelled, and a macro and micro tiled surface is
  taken as macro tiled. The host apertures and the CRTC use the same
  layout. An aperture access inside a SURFACEn range sees the surface as
  rows of PITCHSEL octwords; the surface translates it to the tiled byte
  unless SURF_TRANSLATION_DIS is set. The first surface whose bounds hold
  the access takes it. The depth tilings and the endian swaps pass
  accesses through untranslated.

## Driver behaviour

What guest software does with the card, by OS and program. Entries come
from bus traces of the guest on the device above (`BOX_VIDEO_TRACE`) and
disassembly ("RE" and an address).

### Video BIOS (Radeon 7000 PCI, 113-85534-101)

Traced from power-on to the system BIOS's "DISK BOOT FAILURE" on an
i440BX board.

- It uses the I/O BAR only, never the register BAR. Registers below 100h
  are reached directly, the rest through MM_INDEX and MM_DATA.
- Each register access finds the I/O base again (RE c000:5687): it reads
  the vendor and device id and BAR1 through PCI configuration mechanism
  1, at the bus and device it stores at 11Eh in its shadow image. If the
  id does not match it scans the bus. A POST makes about 4,600 such
  lookups, one for each register poll as well.
- On entry it writes its ROM segment and 0048h to BIOS_1_SCRATCH
  (c000:0470).
- Its delay routine (RE c000:6ef9) counts the reference clock on the PLL
  test counter. It sets TEST_DEBUG_MUX TEST_CLK0 to 1, clears
  PLL_TEST_CNTL PLL_MASK_READ_B, writes 0 to TEST_COUNT, and polls
  TEST_COUNT until it reaches 27 (up to 160 reads) or 135 (up to 800
  reads). It does this BX times. The thresholds are 1 µs and 5 µs at
  27 MHz. Linux's `radeon_wait_pll_lock` is the same routine. If the
  count never moves, each poll times out; POST still completes, after
  about 117,000 timeouts.
- It programs the clocks in this order: SCLK_CNTL, MCLK_CNTL,
  VCLK_ECP_CNTL, PIXCLKS_CNTL, PPLL_REF_DIV (60), X_MPLL_REF_FB_DIV,
  MPLL_CNTL, XDLL_CNTL, PPLL_CNTL, the MDLL registers, PLL_PWRMGT_CNTL,
  PPLL_DIV_0 to _3, and CLK_PIN_CNTL.
- Memory init runs a byte script from ROM offset 3D5h (RE c000:6a10).
  Opcode 0Fh waits up to 8000h reads for MC_STATUS bits 0 and 1
  (MEM_PWRUP_COMPL). The other opcodes write SDRAM_MODE_REG. MEM_CNTL,
  MEM_TIMING_CNTL, MEM_INTF_CNTL, MC_FB_LOCATION (FFFF0000h) and
  MEM_INIT_LAT_TIMER follow.
- After sizing video memory it writes CONFIG_MEMSIZE's high word (0200h
  with 32 MB).
- It reads the monitor's EDID by bit-banging GPIO_DVI_DDC, not
  GPIO_VGA_DDC.
- The system BIOS sets modes 3 and 12h only; POST makes no VBE call.

### Video BIOS (Radeon 7200 AGP, 113-70702-100)

Traced from power-on to "DISK BOOT FAILURE" on an i440BX board, the card
in the AGP slot.

- The delay routine is the 7000's (c000:62b7): about 235 ms of 1 µs
  waits on the PLL test counter.
- Its memory init script (interpreter at c000:5e59) has two wait
  opcodes on PLL CLK_PWRMGT_CNTL, each up to CX reads: 3 waits while
  MC_BUSY [16] is set, 4 until DLL_READY [19] is set. With the bit
  reading 0, opcode 4 ran out after 999 reads.
- It sizes each memory channel alone (c000:a216): MEM_CNTL ORed with
  20002000h, then for channel A (byte 141h) and, with MEM_USE_B_CH_ONLY,
  channel B (byte 143h) it walks a table of (2 MB count, mapping) pairs
  at c000:0349: 64 MB as 2Eh and ADh, 32 MB as 2Dh, A9h and 8Dh, 16 MB
  as 29h, A5h, 25h, 0Dh and 89h, 8 MB as 09h. For each it writes
  AAAAAAAAh + n·11111111h every 2 MB through MM_INDEX and takes the first
  whose patterns all read back. CONFIG_MEMSIZE's high word gets the sum
  of both channels' counts times 20h, and MEM_CNTL bit 0 is set when both
  have memory. With each channel reaching the whole 64 MB it wrote 0800h
  (128 MB), and the 7189 driver placed textures past the memory
  (E6xxxxxxh); with half the memory a channel it writes 0400h.

### Windows 98, Catalyst 6.2 (C5_30314.INF)

Traced from boot to the desktop on the Radeon 7000 PCI, with RE of
ATI2VXAG.VXD (the mini-VDD) and ATI2I9AG.DLL (the display driver).

- The driver refuses 16 colours. ENABLE asks VDD for the display
  configuration (VDD PM API function 85h, a DISPLAYINFO). It fails when
  diBpp is below 8 (RE: ATI2I9AG seg 2 02F6h) or when the mini-VDD did not
  load. Windows then reports "There is a problem with your display
  settings". After installation Windows is still at the VGA driver's 16
  colours, so the first boot shows this error until Colors is set to 256
  and the machine restarts. Real boards behave the same.
- The VXD checks a board id on AMCGPIO: it writes 0 to AMCGPIO_A_MIR and
  FFFFFFFFh to AMCGPIO_Y_MIR, then compares Y's low byte with 5Ah.
- The VXD maps video memory at E0000000h (MC_FB_LOCATION E3FFE000h,
  DISPLAY_BASE_ADDR and DISPLAY2_BASE_ADDR E0000000h). It maps a PCI GART
  window at E4000000h to E7FFFFFFh, with its page table in system memory
  and AIC_CNTL set to 2 and then 3.
- It puts the command processor's ring at E4100000h, the read pointer's
  copy at E4000020h and the scratch registers' copy at E4000000h, all in
  the GART window. It programs the eight SURFACE ranges.
- The desktop is macro tiled. At 640x480 and 8 bpp it lies at 118000h
  with a 768-byte pitch (CRTC_PITCH 60h, CRTC_OFFSET_CNTL CRTC_TILE_EN).
  SURFACE0 maps 118000h to 171FFFh with PITCHSEL 30h and translation on
  (SURFACE_CNTL 0), so the CPU draws into it as rows.
- Its CRTC setup: DISPLAY_BASE_ADDR E0000000h, CRTC_OFFSET_CNTL written
  80008000h (CRTC_OFFSET_LOCK and CRTC_TILE_EN) and then CRTC_OFFSET
  118000h, which clears the lock. The border is a character wide and 8
  lines high (OVR_WID_LEFT_RIGHT 10001h, OVR_WID_TOP_BOTTOM 80008h),
  black. The palette goes through PALETTE_30_DATA, each entry written
  and read back.
- Its cursors are 64×64 colour cursors with an AND bit (CUR_MODE 1) at
  14000h, 18000h and 1C000h, with CUR_HORZ_VERT_OFF 200020h. Each change
  clears CRTC_CUR_EN, writes CUR_HORZ_VERT_POSN, CUR_HORZ_VERT_OFF and
  CUR_OFFSET, and sets CRTC_CUR_EN again; the boot's busy cursor cycles
  through the three images.
- CP start: RBBM_SOFT_RESET 25h then 0, CP_RB_CNTL 80F11h (1 MB ring,
  read pointer copy on), SCRATCH_UMSK FFh, CSQ_MODE 8 (ring and indirect
  buffers bus master), CP_ME_CNTL 401F0000h, the micro engine's RAM
  loaded from address 0, SCRATCH_REG3, 2, 1 and 0 written 0, 1, 0, 1, ISYNC_CNTL
  3. Then it writes 1Ch to CP_RB_WPTR and polls the copies in memory,
  with no register reads. With no command processor it hangs there,
  on the boot logo.
- It draws the desktop with CP packets only, never the engine's
  registers. Type-0 packets set DEFAULT_PITCH_OFFSET 43380460h (macro
  tiled, 768 bytes a line, E0118000h) and DEFAULT_SC_BOTTOM_RIGHT
  01E00280h. PAINT_MULTI (9Ah) and BITBLT_MULTI (9Bh) follow with GMC
  bits 0 to 3 mostly clear, so they use those defaults. The first fill is
  GMC 72F032D0h, colour 06060606h.
- Under a 2D workload (menus, Notepad, Explorer, a window moved from the
  keyboard) its packets are PAINT_MULTI (9Ah), PAINT (91h), BITBLT (92h),
  SMALLTEXT (93h) for glyphs, HOSTDATA_BLT (94h), POLYSCANLINES (98h) and
  POLYLINE (95h). A window's drag outline is PAINT_MULTI with ROP 5Ah and
  a halftone brush. Type-0 packets write only SCRATCH_REG5, WAIT_UNTIL and
  RB3D_DSTCACHE_CTLSTAT; outside the ring it writes only CP_RB_WPTR, the
  palette, the cursor and CRTC registers.
- Its OpenGL driver (Quake III demo four) draws with packet 25h alone:
  VTX_FMT 80004087h (X, Y, Z, W, RGBA floats, S, T, Q), or 80000001h for
  Z-only quads, VF_CNTL xxxx0174h, vertices in clip space (SE_COORD_FMT
  04010000h) through the viewport (Z scale and offset 0.5). SE_CNTL is
  1B00AAC7h or 1B00AADFh: OpenGL centres, round mode 1, CCW fronts,
  fronts culled for its mirrored view. Two textures add S1, T1, Q1
  (VTX_FMT 80004387h), lightmaps on unit 1 from set 1. Every unit's
  TXFORMAT has PERSPECTIVE_ENABLE, as in the Direct3D driver; Q is 1.
  Blend factors come in GL's
  encoding (27260000h, 21240000h). Textures are DXT1, RGB565 and
  ARGB4444, micro or macro and micro tiled, uploaded by 2D blits
  (DST_TILE 2 or 3, DXT as 32 bpp). Each frame clears the depth with
  CLEAR_ZMASK (0, 300h, 0): 32×24 tiles for 512x384, the size its
  SCISSOR_BR_0 017F01FFh gives under AUX_SCISSOR_CNTL 10000000h.
- Its Direct3D driver (3DMark99) draws with packet 29h: VTX_FMT 800005C9h
  (X, Y, Z, RHW, packed diffuse and specular, three S and T), VF_CNTL
  xxxx01B4h (packed B, G, R, A), screen coordinates (SE_COORD_FMT 3),
  SE_CNTL 2000AA3Eh (Direct3D centres, round to even, both faces drawn).
  Blend factors come in D3DBLEND's encoding (01020000h, 06050000h), fog
  in the specular alpha (PP_FOG_COLOR 06808080h). Its three colour
  buffers are macro tiled (COLORPITCH 10380h, 896 pixels); CLEAR_ZMASK
  (0, 7B8h, 0) clears 52×38 tiles for an 832-pixel depth pitch. It loads
  LOAD_VBPNTR (2Fh) but draws no vertex buffer, and writes 1C30h, 1C34h,
  1D38h, 1D3Ch, 1D60h, 1DBCh, 2D64h and 3260h, whose meaning is unknown.
- Before starting the engines it waits for both DMA channels to be idle:
  DTAQ_AVAIL 2 on DMA_GUI_STATUS and 8 on DMA_VID_STATUS. The registry
  value EnableUseGUIForVIDDMA (key MMLIB) moves video DMA to the GUI
  channel. On an R100 (5144h), but not an RV100 or M6, it then also
  waits for A10h bits 15:0 to read 3333h.
- Its mode set runs through the video BIOS. For 640x480 it moves the
  pixel clock to the bus clock (VCLK_ECP_CNTL 80h), enables the PPLL's
  atomic update (PPLL_CNTL 1A701h), writes PPLL_REF_DIV 5 and PPLL_DIV_3
  38038h then 78038h, asks for the update with PPLL_REF_DIV 8005h, and
  polls PPLL_REF_DIV until bit 15 reads 0. Bit 15 of its PPLL_DIV_3
  writes asks too. 27 MHz × 38h / 5 / 12 is 25.2 MHz.

### Windows 98, ATI 4.13.7189 (Radeon 7200 AGP)

Traced from boot on the Radeon 7200 AGP.

- At start-up the miniVDD stops the multimedia I2C bus: byte writes of
  I2C_CNTL_1+2 03h then 02h (I2C_SEL and I2C_EN, then I2C_EN alone),
  I2C_CNTL_0 A7h (status cleared, soft reset), A0h, then I2C_CNTL_0+1
  18h (I2C_ABORT and I2C_GO). It then polls I2C_CNTL_0+1 until I2C_GO
  reads 0, with no time-out: without the master the boot hangs there.
- It draws GDI text with SMALLTEXT (93h) into an 8 bpp offscreen
  surface (DST_PITCH_OFFSET 013804D4h, 256 bytes wide at 135000h), GMC
  73CC12F8h or 73CC12FAh, one packet per string with the scissor round
  it. Each glyph has two header dwords before its rows, where the Rage
  128 has one: the geometry (dX [7:0], ascent [15:8], width, height),
  then the same with dX and the ascent swapped. A leading space has dX
  -1 in the first and +1 in the second; the first's -1 is the one that
  keeps the string inside its scissor, so the first is read.
- Its OpenGL driver draws everything through the TCL. Quake III's demo
  four: 157010 TCL draws, all 3D_DRAW_VBUF (28h) by 16-bit indices
  (VF_CNTL 3D4h: a list, RGBA colours, TCL_ENABLE) of LOAD_VBPNTR
  arrays split as position (3 dwords), PKCOLOR (1) and ST0 (2), with ST1
  for a second texture (input formats 80000088h, 80000188h); 4584
  draws of 25h without it. Each state block sets SE_COORD_FMT 04010000h,
  OUTPUT_VTX_SEL 32100001h, MATRIX_SELECT_0 EB85FC96h, MATRIX_SELECT_1
  3210DA74h (MODELPROJECT_0 slot 4), UCP_VERT_BLEND_CTL 10000000h,
  LIGHT_MODEL_CTL 140h (lighting off), PER_LIGHT_CTL 0; scalars 48 to
  51 to 1.0 (SCALAR_INDX 00010030h); the projection to octword 16 and
  texture matrices 0 and 1 to octwords 0 and 4 (VECTOR_INDX
  00010010h, 00010000h, 00010004h), each 16 dwords through a
  one-register PACKET0. Its 2D projection maps pixels to z = -w, on the
  near plane. OUTPUT_VTX_FMT is 80000089h (80000189h with ST1), and
  00000089h, without Z, only with RB3D_CNTL's Z_ENABLE clear. Its
  viewport takes z -1 to 1 to depth 0 to 1 (ZSCALE and ZOFFSET 0.5).
- It clears a whole depth buffer with 3D_CLEAR_ZMASK: [0] 0, [1] 600h
  (1536 entries of 16×8 for 512×384), [2] 3FC03FC0h, the HiZ data at its
  top and the state bits 00. With the RV100's rule (any bit keeps) the
  clear did nothing and the demo's world failed the Z test.
- Its Direct3D driver uses the TCL for hardware T&L (3DMark2000 Game 1,
  trace): DRAW_INDX (2Ah) of formats 80040088h (position, normal,
  colour, ST0), 80040080h and 80040180h; MATRIX_SELECT_0 76543210h and
  _1 FEDCBA98h (MODELVIEW_0, IT_MODELVIEW_0, MODELPROJECT_0 in slots 0,
  4 and 8), the projection also at octword 112; VS_EYE_VECTOR (0, 0, 1);
  LIGHT_MODEL_CTL 20Dh (lighting, local viewer, normalised normals,
  every source STATE_PREMULT) or 20Ch (off), 225h with Direct3D's
  specular; two directional lights, PER_LIGHT_CTL 27h (26h off), their
  colours premultiplied (diffuse up to 3.5); the specular exponent in
  scalar 60, never SHININESS (2250h), which Mesa writes instead. Its fog
  is the TCL's: UCP_VERT_BLEND_CTL 80408301h (LINEAR), VS_FOG_PARAM
  (0, 3, -1/150) for fog from 300 to 450, PP_FOG_COLOR 06B0B0B0h (grey,
  by the specular alpha), with COMPUTE_SPECULAR and lighting off on its
  commonest draws. Without the TCL's fog every such vertex read as
  fully fogged and the scene drew grey.
- Its Direct3D driver uploads each mip level of a texture with host
  data through registers, at the level's own DST_OFFSET and DST_PITCH:
  3DMark2000's shadow, RGB565 and micro tiled (DST_TILE 2), at
  E309F000h 32 bytes a line, then E309F200h, F280h, F2C0h and F2E0h at
  16. Of its DST_OFFSET writes 351 are 1 KB aligned and 87 only 32-byte
  aligned; 364 DST_PITCH writes are 10h. Read as 1 KB and 64-byte units
  the levels drew nowhere and the shadow, blended DESTCOLOR by ZERO,
  drew black. Catalyst 6.2 writes DST_OFFSET at 32-byte steps on the
  RV100 too.
- Its clear value goes with every state block to 1C30h (FFFFh), and 0
  to 1C34h, after ZSTENCILCNTL; it never writes 3230h. Read from 3230h
  the cleared depth was 0 and every LEQUAL draw failed. With it, demo
  four draws its world: 1260 frames at 40.8 fps.
- It clears a box's depth, as for the status bar's heads, with a draw:
  ZSTENCILCNTL C0000070h (ALWAYS, Z written), RB3D_PLANEMASK 0, and a
  25h rectangle list (format 80000006h, VF_CNTL 30138h) at z 1.0 with
  corners (0, 0), (0, h), (w, 0), the right angle first, inside the
  box's RE_WIDTH_HEIGHT. The world then draws with LEQUAL (C0000020h),
  EQUAL for later passes (80000030h), each with Z_DECOMPRESSION_ENABLE.
- Its OpenGL driver (ATIO9XXX.DLL) names a 5144h to 5147h board
  "Radeon" plus a suffix chosen by a revision the display driver
  passes it (escape 7): below 3 " Prototype", 3 " LE", 4 none, above 4
  " SE"; then " DDR" or " SDR". From 3 up it also takes a different
  packet path (a type-3 NOP, C00A1000h, ahead of the state). The VXD
  (ATI2VXAG.VXD, table at 7F60h) makes that revision from PCI revision
  << 8 | CFG_ATI_REV_ID, the nearest entry at or below: 0 to 3 give 1
  to 4, 100h gives 5. With PCI revision 0, A13 (2) reads "Radeon LE
  DDR" and 3 "Radeon DDR" (disassembly of the 7189 VXD and ICD).

- Its DirectDraw overlay (traced with a probe showing a 320x240 YUY2
  surface): OV0_BASE_ADDR E0000000h, the frame buffer's start, with
  buffers at offsets from it; OV0_LIN_TRANS 12700000h, 1946191Ah,
  1270F9CAh, F31E0431h, 12701FF2h, 176Fh (BT.601 at a contrast of 0.99);
  gamma 1.1 (OV0_GAMMA_SEL 2 with the DDX's end segments for it);
  DISP_MERGE_CNTL FF000000h. Each update locks OV0_REG_LOAD_CNTL, writes
  the scaler's registers and OV0_SOFT_EOF_TOGGLE, and unlocks; the
  window is the destination rectangle less one at its right and bottom,
  with OV0_PIPELINE_CNTL left at 8. OV0_SCALE_CNTL is 41000B40h (YUY2,
  double buffered, enabled, gamma 1.1), OV0_DEINTERLACE_PATTERN
  000AAAAAh. OV0_KEY_CNTL is 10h (no key: graphics true) or, with a
  destination colour key, 20h (graphics in range) with
  OV0_GRPH_KEY_CLR_LOW 0 and _HIGH FF000000h for key 0 at 8 bpp. Hiding
  writes OV0_SCALE_CNTL 01000B40h and a window of 0.

### Windows XP SP3, in-box driver

Traced on the Radeon 7000 PCI from the second boot (after Plug and Play
installed the driver) to shutdown.

- The desktop comes up at 640x480 in 32 bpp, macro tiled at 34000h with
  a 2560-byte pitch (DST_PITCH_OFFSET 4A3800D0h).
- Its cursor is the hardware cursor in premultiplied ARGB (CRTC_GEN_CNTL
  03210600h, CUR_MODE 2). The animated busy arrow cycles its frames 16 KB
  apart from 4000h. Each step writes CUR_OFFSET and CUR_HORZ_VERT_POSN
  with CUR_LOCK set, then CRTC_GEN_CNTL, then CUR_HORZ_VERT_OFF unlocked.
  The arrow's shadow is translucent: if a line under it is not redrawn
  each frame, the shadow darkens frame by frame.
- It reads the monitor's EDID by bit-banging GPIO_VGA_DDC (60h).
- It draws with CP packets: PAINT_MULTI (9Ah), BITBLT_MULTI (9Bh),
  HOSTDATA_BLT (94h), SET_SCISSORS (1Eh) and NEXT_CHAR (19h). Glyphs are
  NEXT_CHAR packets after a HOSTDATA_BLT with no data, which sets up the
  run; before each run it writes HOST_PATH_CNTL 0 outside the ring.
- At 32 bpp GDI renders the taskbar band and sends it as colour
  HOSTDATA_BLT uploads (GMC 54CC36F2h, byte-aligned host data, no
  scissor) to the tiled desktop, 256 by 15 pixels at most. At 16 bpp
  GDI writes the band straight into the frame buffer.
- After each batch it flushes RB2D_DSTCACHE_CTLSTAT (Fh), waits with
  WAIT_UNTIL 2D idle and writes a counter to SCRATCH_REG4 as its fence.
- The shutdown dialog greys the desktop in 16 steps, each a re-upload
  of the desktop around the dialog in HOSTDATA_BLT strips.
- DxDiag names it "Radeon 7000 / Radeon VE (Microsoft Corporation)",
  chip type RADEON 7000 (0x5159), Internal DAC (350 MHz), 32 MB. The
  display driver is ati2dvag.dll 6.14.10.6462 with the ati2mtag.sys
  miniport, DDI version 9. AGP texture acceleration is Not Available on
  the PCI board. Its DirectDraw tests pass.
- Its Direct3D runs full screen at 16 bpp: 640x480 for the DxDiag 7
  and 8 cubes, 800x600 for the 9 cube. It uses two macro-tiled colour
  buffers that it flips between, at 34000h and right behind the first.
  An 800x600 buffer has an 896-pixel pitch (CRTC_PITCH 70h, COLORPITCH
  10380h). No depth buffer is used (RB3D_CNTL 9016h). It draws with
  3D_DRAW_IMMD (29h): seven dwords per vertex (X, Y, Z, RHW, colour,
  S, T; VTX_FMT 80000089h). It clears with the 2D PAINT (91h).
- It flips from the ring: CRTC_OFFSET_CNTL, a WAIT_UNTIL for 2D and 3D
  idle, then CRTC_OFFSET. Each frame's indirect buffer starts with
  WAIT_UNTIL WAIT_CRTC_PFLIP. It reads no register while it draws; its
  fences are the scratch copies, and it starts a GUI DMA table after
  each one.
- Textures are macro and micro tiled (TXOFFSET bits 2 and 3). It
  uploads a palettized 256x256 ARGB1555 texture with the 2D engine:
  one LOAD_PALETTE (2Ch) of 256 entries, then five HOSTDATA_BLT (94h)
  packets of 8 bpp indices, 63 rows each and 4 in the last, GMC
  5CCC14F2h (source datatype 5, byte-aligned host data), into the
  texture as a macro- and micro-tiled 512-byte pitch (DST_PITCH_OFFSET
  C2387B8Ch). Before it, SURFACE1 is set over the texture (TILE_MODE 1)
  and cleared again with no CPU write in between. The cube's 256x256 RGB565 texture shows no
  surface write and no blit.
- On the Radeon 7200 AGP, Plug and Play installs the same driver during
  the first boot (services.exe), but that boot stays on VGA at the
  welcome screen. The second boot comes up on it: "Default Monitor on
  RADEON 7200 (Microsoft Corporation)", 640x480 in 32 bpp. The 7000
  switches in its first boot. Before the switch, the 7200's miniport
  enumerates the BIOS multimedia table's Rage Theater children, and
  their start fails.
- On the 7200 DxDiag reports AGP texture acceleration enabled. The
  driver opens the AGP window at E8000000h (MC_AGP_LOCATION EBFFE800h,
  AGP_BASE E8000000h), runs its indirect buffers from it, and puts the
  Direct3D 7 cube's 256x256 ARGB1555 texture there, in rows (TXOFFSET
  E884D000h, TXFORMAT 80008803h).

### Windows XP SP3, Catalyst 6.11 and 6.13.3276

Catalyst 6.11 (8.252, ati2mtag 6.14.10.6614) traced on both boards from
the install to the desktop; 6.13.3276 on the 7200.

- 6.11 installs from its own INF on the 7000 and the 7200, and on the
  7200 also the WDM MVD codec and Rage Theater video devices. Both
  boards come up at 800x600. 6.13.3276 matches the 7200 only by its
  subsystem ID (SUBSYS_001A1002) and comes up at 640x480.
- Its 2D packets are the in-box driver's plus TRANS_BITBLT (9Ch, a
  colour-keyed blit, GMC 02CC36FBh); it pads indirect buffers with
  NOP (10h) packets of up to 1567 dwords.
- The menu fade (GDI AlphaBlend) goes through the 3D engine: one
  textured quad per step (25h, 14 dwords), from an ARGB8888 texture
  with NON_POWER2 (TXFORMAT 86h, TEX_SIZE 017Fh x 006Fh) onto the
  desktop with blending on (RB3D_CNTL 1801h, PP_CNTL 1012h). The
  constant alpha is PP_TFACTOR_0 [31:24], one step per frame from 01h
  up.
- At start the miniport reads the panel (FP, LVDS, TMDS), CRTC2 and
  TV-out registers that the CRT-only boards lack; they read 0, as off.
- DxDiag's DirectDraw and Direct3D 7, 8 and 9 tests pass on both
  boards under 6.11 and on the 7200 under 6.13.3276.

### Linux, Debian 6.0 (KMS, Mesa 7.7.1 R100 DRI)

Traced on the Radeon 7200 AGP through Quake III's demo four at
640x480x16 (GL_RENDERER "Mesa DRI R100 (R100 5144) 20090101 x86/MMX TCL
DRI2", GL 1.3).

- Every draw goes through the TCL: 194204 3D_RNDR_GEN_INDX_PRIM (23h),
  none of 28h, 2Ah or 2Fh. [0] is the vertex buffer's GART address,
  [1] 0, [2] VTX_FMT, [3] VF_CNTL 354h (a triangle list, indexed, RGBA,
  Radeon mode, TCL_ENABLE) with the index count in [31:16]; 16-bit
  indices follow, two a dword. Unlike ATI's 7189 driver, one
  interleaved buffer a draw, not LOAD_VBPNTR arrays.
- Formats 80000088h (145139 draws), 80000188h with ST1 (43221) and
  80000008h (5844); OUTPUT_VTX_SEL 02100001h, OUTPUT_VTX_FMT 80000089h,
  80000189h or 80000009h.
- Each state block: MATRIX_SELECT_0 00020001h, MATRIX_SELECT_1
  05430000h, UCP_VERT_BLEND_CTL 30000001h or 10000001h, LIGHT_MODEL_CTL
  00550162h (lighting off), PER_LIGHT_CTL 0; scalars 48 to 51 1.0.
- Each packet is followed by a one-dword NOP (10h) holding its
  relocation index, which the kernel leaves in the stream (780386).
- The demo ends at 1260 frames, 38.0 fps, traced or not.
- On the Radeon 7000 PCI (RV100, "... (RV100 5159) ... NO-TCL DRI2") Mesa
  transforms the vertices itself: every draw is 23h with VF_CNTL 164h
  (a triangle list walked as a vertex list, Radeon mode, no
  TCL_ENABLE), formats 80000089h, 80000189h with ST1 and 80000008h. It
  writes the TCL state anyway (4.1 M dwords at 2000h-2FFFh).
- Timedemos at 640x480x16 (job `g-radeon-qe`): Quake III 31.5 fps on
  the 7000, 38.0 on the 7200; Enemy Territory 17.3 and 23.3.
- Mesa leaves GL_DITHER on: RB3D_CNTL 9107h (blend, plane mask,
  DITHER_ENABLE, Z, RGB565). A blended pixel is dithered again, so
  Enemy Territory's crosshair, whose texels outside its lines have
  alpha 0, lifts the light sky behind it a step in the dither's
  pattern, as ATI's Radeon SDK note on dithering describes for blended
  pixels.
- Composite at 16 bpp on the Radeon 7000 PCI, no window manager: the
  server redirects glxgears' depth-32 window itself. Each update is a 2D
  copy (GMC 12CC36F3h) of the GL buffer into the window's pixmap, then
  EXA's Composite: one 3D_DRAW_IMMD (29h) rectangle, VF_CNTL 000301B8h,
  sampling the 300x300 ARGB8888 pixmap in video memory (TXFORMAT C6h)
  onto the 16 bpp front buffer.
- Xv on the Radeon 7000 PCI (xf86-video-ati 6.13.1): under KMS the X
  server sets up only "Radeon Textured Video", no overlay adaptor. YUY2
  and UYVY draw through unit 0 alone, TXFORMAT 8Ah (VYUY422) and 8Bh
  (YVYU422) with NON_POWER2, TXFILTER 11100003h (linear, clamp to the
  last texel, YUV_TO_RGB), PP_CNTL 1010h. YV12 and I420 draw through
  three Y8 units, Y full size from coordinate set 0 and U and V half
  size from set 1, PP_CNTL 00107070h (units and stages 0 to 2,
  PLANAR_YUV), each stage passing T0's colour; the U plane follows Y,
  then V. 320x240 frames shown at 640x480 run at 46 to 55 fps at 16 and
  24 bits.
