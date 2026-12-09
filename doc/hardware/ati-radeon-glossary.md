# ATI Radeon R100 glossary

[Overview](ati-radeon.md) · [Bus and memory](ati-radeon-bus.md) · [Display](ati-radeon-display.md) ·
[CP](ati-radeon-cp.md) · [2D](ati-radeon-2d.md) · [3D](ati-radeon-3d.md) · [TCL](ati-radeon-tcl.md) ·
[Drivers](ati-radeon-drivers.md) · [Validation](ati-radeon-validation.md) · Glossary

The terms and abbreviations these pages use, A to Z, each with the place that explains it. Register, field and
packet names are not repeated here: the [packet catalogue](ati-radeon.md#packet-catalogue) and each chapter's register
tables list them. Notation (`MMIO 1C38h`, `[31:24]`, W1C) is on the [overview](ati-radeon.md#notation).

| Term | Meaning | See |
| --- | --- | --- |
| 10-bit space | The overlay colour path's units, 0 to 3FFh | [Display](ati-radeon-display.md#terms) |
| Age | A fence value a driver stamps on a buffer; the buffer is free again once the fence reaches memory | [CP](ati-radeon-cp.md#fences-and-ages) |
| AGP | Accelerated Graphics Port: a PCI-derived slot with faster transfers and sideband addressing. The 7200 runs AGP 1x to 4x | [Bus](ati-radeon-bus.md#agp) |
| AGP aperture | Physical addresses the chipset's GART maps onto scattered system pages; the chip sees them in its MC space at AGP_BASE | [Bus](ati-radeon-bus.md#agp) |
| AIC | The chip's own PCI GART, for boards without AGP | [Bus](ati-radeon-bus.md#pci-gart) |
| AOS, MAOS | Arrays of structures: vertex arrays loaded by 3D_LOAD_VBPNTR; MAOS is VF_CNTL's multiple-arrays bit | [3D](ati-radeon-3d.md#terms) |
| BAR | Base address register: a PCI header field that places a window. BAR0 video memory, BAR1 I/O ports, BAR2 registers | [Bus](ati-radeon-bus.md#pci-configuration-space) |
| BIOS scratch | BIOS_0_SCRATCH to BIOS_7_SCRATCH: registers the video BIOS and drivers use to pass state | [Bus](ati-radeon-bus.md#bios-scratch-registers) |
| BM | Bus master: the chip reads or writes memory itself | [CP](ati-radeon-cp.md#terms) |
| bpp | Bits per pixel | |
| Bump map, EMBM | Environment bump mapping: a map of du/dv offsets, turned by a 2×2 matrix, moves another texture's coordinates per pixel (Direct3D's BUMPENVMAP) | [3D](ati-radeon-3d.md#bump-mapping-registers) |
| Brush | The pattern operand of a 2D operation: a mono or colour pattern, or a solid colour | [2D](ati-radeon-2d.md#brushes) |
| CCE | Concurrent command engine: ATI's and Linux's older name for the CP | [CP](ati-radeon-cp.md#terms) |
| Character | 8 pixels, the unit of the horizontal CRTC fields | [Display](ati-radeon-display.md#terms) |
| CLUT | Colour lookup table: the display palette, or the 2D engine's source palette for 8 bpp sources | [Display](ati-radeon-display.md#palette), [2D](ati-radeon-2d.md#source-clut) |
| Colour compare | The 2D test that skips pixels by a colour key; functions 4 and 5 swap sense between Rage 128 and R100 | [2D](ati-radeon-2d.md#colour-compare) |
| COMBIOS | ATI's pre-ATOM video BIOS tables (connectors, PLLs, memory), found from a pointer in the ROM header | [Bus](ati-radeon-bus.md#combios-tables) |
| Command FIFO | The RBBM's 64-dword queue for the host's register writes | [CP](ati-radeon-cp.md#terms) |
| Composite | The X extension that draws windows off screen and composites them; the DDX accelerates it with the 3D engine | [Drivers](ati-radeon-drivers.md#xf86-video-ati-6131) |
| Context block | The run of 3D state registers a driver writes ahead of draws | [3D](ati-radeon-3d.md#terms) |
| Coordinate set | One of a vertex's texture coordinate groups (S, T, Q); TXFORMAT's ST_ROUTE names the one a texture unit reads | [3D](ati-radeon-3d.md#pp_txformat) |
| CP | Command processor: fetches PM4 packets from the ring and indirect buffers and runs them | [CP](ati-radeon-cp.md#terms) |
| CRTC, CRTC1, CRTC2 | Timing generator and scanout fetch; CRTC2 exists on the RV100 only | [Display](ati-radeon-display.md#terms) |
| CSQ | Command stream queue: the CP's internal queue | [CP](ati-radeon-cp.md#terms) |
| Cube map | A texture of six square faces (+X, −X, +Y, −Y, +Z, −Z) sampled along a direction: the face of its largest component, then a 2D sample of that face. CUBIC_MAP_ENABLE on the R100 | [3D](ati-radeon-3d.md#cube-maps-and-border-colour) |
| Current | A blend stage's argument: the unit before's output, the diffuse colour in the first unit | [3D](ati-radeon-3d.md#blend-stages) |
| DAC | Digital-to-analogue converter: the primary DAC drives the VGA connector | [Display](ati-radeon-display.md#dac-and-palette) |
| DDC | Display data channel: the I2C bus in the monitor cable that carries EDID | [Display](ati-radeon-display.md#ddc-and-i2c) |
| DDX | The X server's device driver, here xf86-video-ati (`radeon_drv.so`) | [Drivers](ati-radeon-drivers.md#xf86-video-ati-6131) |
| Defaults | DEFAULT_PITCH_OFFSET and DEFAULT_SC_BOTTOM_RIGHT, which a 2D operation uses unless the GMC names others | [2D](ati-radeon-2d.md#programming-model) |
| Direct3D, DirectDraw | Microsoft's 3D API and its 2D and overlay API; a display driver's HAL implements them | [Drivers](ati-radeon-drivers.md) |
| DLL | A Windows library (`ati2dvag.dll`), or a delay-locked loop, the memory clock's alignment circuit (MDLL, DLL_READY) | [Bus](ati-radeon-bus.md#clocks) |
| DMA | Transfers the chip makes as bus master; the GUI and video DMA channels copy by descriptor table | [Bus](ati-radeon-bus.md#bus-master-dma-channels) |
| DPMS | Display power management: standby, suspend and off, by stopping the syncs | [Display](ati-radeon-display.md) |
| DRI, DRI1, DRI2 | Direct rendering infrastructure: how a Linux OpenGL client draws through the DRM without the X server. DRI1 shares a hardware lock with X (UMS); DRI2 has the kernel manage buffers (KMS) | [Drivers](ati-radeon-drivers.md#linux-debian-60) |
| DXVA | DirectX Video Acceleration: Microsoft's interface for MPEG-2 decoding on the chip, through DirectDraw's motion-compensation callbacks | [Drivers](ati-radeon-drivers.md#directx-va-decompiled-traced) |
| DRM | Direct rendering manager: the Linux kernel's graphics driver. It owns the ring, DMA buffers, the GART and interrupts, and under KMS the modes | [Drivers](ati-radeon-drivers.md#linux-debian-60) |
| DxDiag | Microsoft's DirectX diagnostic tool; its DirectDraw and Direct3D 7, 8 and 9 tests are a workload here | [Validation](ati-radeon-validation.md) |
| DXT | S3 texture compression, DXT1, DXT3 and DXT5 | [3D](ati-radeon-3d.md#texel-formats) |
| du/dv | A bump map texel's two signed offsets, along s and t | [3D](ati-radeon-3d.md#bump-mapping-registers) |
| E2 | The 2D engine, as clock, reset and status registers name it | [Bus](ati-radeon-bus.md#rbbm) |
| ECP | The overlay's clock, the pixel clock divided down | [Display](ati-radeon-display.md#terms) |
| EDID | The monitor's identification block, read over DDC | [Display](ati-radeon-display.md#ddc-and-i2c) |
| EXA, XAA | The X server's 2D acceleration architectures: XAA (older, the UMS default here), EXA (newer, used under KMS) | [Drivers](ati-radeon-drivers.md#xf86-video-ati-6131) |
| Extended display | CRTC_EXT_DISP_EN set: the CRTC registers time the display, not the VGA core | [Display](ati-radeon-display.md#terms) |
| Fallback | A state the chip path cannot draw (Mesa: a stencil with no stencil buffer), drawn by the CPU's software rasterizer instead | [Drivers](ati-radeon-drivers.md#mesa-771-under-ums-dri1) |
| Fence | A value the stream writes to a scratch register, copied to memory, where the host reads how far the chip got | [CP](ati-radeon-cp.md#terms) |
| Fold | A driver putting two or three Direct3D texture stages on one blend unit, colour and alpha apart | [Drivers](ati-radeon-drivers.md#3d-use-2) |
| GART, GTT | Graphics address remapping table: a page table that makes scattered system pages one range for the chip. Linux calls that memory GTT | [Bus](ati-radeon-bus.md#pci-gart) |
| GDI | Windows' 2D graphics interface; a display driver accelerates its calls | [Drivers](ati-radeon-drivers.md) |
| gfx3d | This emulator's shared rasterizer; the model draws everything through it | [Overview](ati-radeon.md) |
| GMC | DP_GUI_MASTER_CNTL: describes a 2D operation (datatypes, brush, ROP3, source, surfaces, scissor) | [2D](ati-radeon-2d.md#programming-model) |
| GPIO | General-purpose I/O pads: the DDC lines and board-ID pins | [Display](ati-radeon-display.md#gpio-pads) |
| Guard band | A band around the viewport where primitives are drawn uncut and left to the scissor | [TCL](ati-radeon-tcl.md#terms) |
| HAL | Hardware abstraction layer: the DirectDraw and Direct3D part of a Windows display driver | [Drivers](ati-radeon-drivers.md) |
| Hardware lock | DRI1's lock in the DRM's shared area: X and each GL client hold it while they drive the chip | [Drivers](ati-radeon-drivers.md#mesa-771-under-ums-dri1) |
| Hardware T&L | Transform and lighting on the chip (the R100's TCL), not on the CPU (software T&L) | [TCL](ati-radeon-tcl.md) |
| HDP | Host data path: how CPU accesses reach video memory through the apertures, with the surfaces' byte swap and tiling | [Bus](ati-radeon-bus.md#host-data-path-and-surfaces) |
| HiZ | Hierarchical Z: a reduced-resolution depth kept per tile (R100 only) | [3D](ati-radeon-3d.md#terms) |
| Host data | Source pixels the CPU or the CP supplies to the 2D engine | [2D](ati-radeon-2d.md#programming-model) |
| HyperZ | ATI's depth-bandwidth features: Z compression (Z-mask), fast Z clear, hierarchical Z | [3D](ati-radeon-3d.md#hyperz) |
| I2C | A two-wire serial bus; DDC runs on it, and the chip has a hardware I2C master | [Display](ati-radeon-display.md#ddc-and-i2c) |
| IB | Indirect buffer: a block of packets a ring packet starts | [CP](ati-radeon-cp.md#terms) |
| ICD | Installable client driver: a vendor's OpenGL implementation, which Windows' `opengl32.dll` loads | [Drivers](ati-radeon-drivers.md) |
| IDCT | Inverse discrete cosine transform: the MPEG-2 step from coefficients back to pixels, which the chip runs for packet 31h | [3D](ati-radeon-3d.md#mpeg-2-motion-compensation) |
| In-box driver | The display driver that ships with Windows XP | [Drivers](ati-radeon-drivers.md) |
| INT 10h, VBE | The video BIOS's software interrupt and its VESA BIOS Extensions (modes, linear frame buffer) | [Bus](ati-radeon-bus.md#int-10h-and-vbe) |
| KMS, UMS | Kernel and user modesetting: whether the Linux kernel's DRM or the X server's DDX sets modes and owns the hardware | [Drivers](ati-radeon-drivers.md#linux-debian-60) |
| LOD | Level of detail: which mip level a texel comes from | [3D](ati-radeon-3d.md#pixel-pipe) |
| Macroblock | MPEG-2's 16x16 unit: four 8x8 luma blocks and one each of U and V; one 31h packet each | [3D](ati-radeon-3d.md#mpeg-2-motion-compensation) |
| M6 RRG | ATI's Mobility M6 Register Reference Guide, the register document these pages cite by page | [Overview](ati-radeon.md#notation) |
| Macro tile, micro tile | 2 KB tiles of 256 bytes by 8 lines; 32-byte tiles of 16 bytes by 2 lines | [3D](ati-radeon-3d.md#memory-layouts) |
| MC, MC address | Memory controller; an address in its 32-bit space, where video memory, AGP and the PCI GART sit | [Bus](ati-radeon-bus.md#memory-controller) |
| MCLK, SCLK | The memory clock and the engine clock | [Bus](ati-radeon-bus.md#engine-and-memory-clocks) |
| Motion compensation | Building a picture from blocks of earlier ones at a motion vector's offset, plus a residual | [3D](ati-radeon-3d.md#mpeg-2-motion-compensation) |
| ME | Micro engine: the CP's programmable core, running microcode | [CP](ati-radeon-cp.md#terms) |
| Mesa | The open-source OpenGL library; its classic R100 driver is `radeon_dri.so` | [Drivers](ati-radeon-drivers.md#mesa-771-r100-classic-dri) |
| Microcode | The ME's program, loaded by the driver; ATI's builds differ in detail (SMALLTEXT headers) | [CP](ati-radeon-cp.md#microcode-builds) |
| MM_INDEX | MM_INDEX and MM_DATA: an index-and-data window onto the whole register file | [Bus](ati-radeon-bus.md#mm_index-and-mm_data) |
| MMIO | Memory-mapped I/O: the registers, in BAR2 | [Bus](ati-radeon-bus.md#register-aperture) |
| MPLL, SPLL, PPLL | The memory, engine and pixel clock PLLs | [Bus](ati-radeon-bus.md#clocks) |
| NPOT | Non-power-of-two texture sizes | [3D](ati-radeon-3d.md#pixel-pipe) |
| Outcode | The set of clip planes a vertex lies outside | [TCL](ati-radeon-tcl.md#terms) |
| OV0 | The overlay: a back-end scaler that shows a YUV or RGB video over the graphics, keyed | [Display](ati-radeon-display.md#ov0-video-overlay) |
| Packet, register operation | A 2D operation sent as one type-3 packet, or set up in registers and started by a trigger write | [2D](ati-radeon-2d.md#programming-model) |
| Page flip | Swapping front and back buffers by moving the scanout address, not by copying | [Display](ati-radeon-display.md#flip) |
| PIO | Programmed I/O: the host writes packets into a CSQ aperture | [CP](ati-radeon-cp.md#terms) |
| PLL | Phase-locked loop: a clock synthesizer, reference times feedback divider over reference and post dividers | [Bus](ati-radeon-bus.md#clocks) |
| PM4 | The packet format of the ring and indirect buffers: types 0 (registers), 1 (two registers), 2 (filler) and 3 (commands) | [CP](ati-radeon-cp.md#headers) |
| Port | An index register plus a data register that stream words into a memory | [TCL](ati-radeon-tcl.md#terms) |
| POST | Power-on self test: the video BIOS's initialisation at boot | [Bus](ati-radeon-bus.md#what-post-does) |
| PP | Pixel pipe: texture units, blend stages, fog, alpha test | [3D](ati-radeon-3d.md#terms) |
| Primary, indirect stream | The ring (or the PIO aperture), and an IB that a ring packet starts | [CP](ati-radeon-cp.md#terms) |
| Programmed, active set | The overlay's two register copies: the one the CPU writes and the one in force | [Display](ati-radeon-display.md#terms) |
| R100, RV100 | The Radeon (7200) chip with TCL, and the Radeon VE (7000) without TCL but with a second CRTC | [Overview](ati-radeon.md#devices) |
| RB2D, RB3D | The 2D and 3D render backends, which write pixels through destination caches | [3D](ati-radeon-3d.md#render-backend) |
| RBBM | Register backbone manager: the command FIFO, block status, soft reset, synchronisation | [CP](ati-radeon-cp.md#terms) |
| RE, SE, VF | Raster engine, setup engine and vertex fetch, stages of the 3D pipe | [3D](ati-radeon-3d.md#terms) |
| Ring | The circular command buffer the CP reads: the driver advances the write pointer (WPTR), the CP the read pointer (RPTR) | [CP](ati-radeon-cp.md#ring-buffer) |
| ROP3 | Ternary raster operation: a byte that combines brush, source and destination | [2D](ati-radeon-2d.md#rop3) |
| RRG, PRG | ATI's register and programmer's reference guides | [Overview](ati-radeon.md#sources) |
| Scissor | A rectangle outside which nothing is written | [2D](ati-radeon-2d.md#scissors) |
| Scratch registers | SCRATCH_REG0 to 5: fences the CP copies to memory when SCRATCH_UMSK asks (write-back) | [CP](ati-radeon-cp.md#scratch-registers) |
| SMALLTEXT | Packet 93h: mono glyphs drawn in a colour | [2D](ati-radeon-2d.md#smalltext-93h) |
| STATE_PREMULT | A light-model colour source: the driver has already multiplied material into the light colours | [TCL](ati-radeon-tcl.md#terms) |
| Straps | Values the board's ROM or resistors set at reset: aperture size, IDs | [Bus](ati-radeon-bus.md#straps) |
| Surface | In 2D, an MC address with a pitch and tiling; in the HDP, one of SURFACE0 to 7, a CPU window with its own byte swap and tiling | [2D](ati-radeon-2d.md#surfaces), [Bus](ati-radeon-bus.md#host-data-path-and-surfaces) |
| SW_INT | The interrupt the stream raises by writing GEN_INT_STATUS | [CP](ati-radeon-cp.md#interrupts) |
| TAM, TDM | The texture address and texture data blocks, as clock and status registers name them | [Bus](ati-radeon-bus.md#clocks) |
| TCL | Transform, clip and lighting: the R100's vertex engine between VF and SE | [TCL](ati-radeon-tcl.md) |
| Texgen, computed set | Texture coordinate generation: the TCL computes a set from the vertex's position, normal or reflection, times a texture matrix (TEXMAT), in place of a set the vertex carries | [TCL](ati-radeon-tcl.md#texture-coordinates) |
| Timedemo | A game demo replayed as fast as the machine draws, reporting frames and frames per second | [Validation](ati-radeon-validation.md) |
| TMDS, DVI | The digital display link and its connector; the RV100's transmitter is not modelled | [Display](ati-radeon-display.md#crtc2-flat-panel-tv-out-and-routing-not-modelled) |
| Trace | A `BOX_VIDEO_TRACE` log: every register, PLL, I/O, VGA and CP access with the guest's code address | [Validation](ati-radeon-validation.md#driver-traces) |
| Trigger | The register write that starts a 2D operation set up in registers | [2D](ati-radeon-2d.md#programming-model) |
| Tweening | The TCL blends the two positions and normals a vertex carries by a factor, a morph between two key frames; ATI's Direct3D drivers send the factor as a weight the chip keeps | [TCL](ati-radeon-tcl.md#vertex-blending) |
| Unit, stage | Texture unit *n* fetches and filters texels; blend stage *n* combines arguments | [3D](ati-radeon-3d.md#terms) |
| Vblank, vline | The vertical blanking interval, and the raster line that raises the vline interrupt | [Display](ati-radeon-display.md#status-vblank-and-interrupts) |
| Vector, scalar memory | The TCL's RAMs of four-float octwords and of single floats | [TCL](ati-radeon-tcl.md#terms) |
| Vertex blending, skinning | The TCL takes a vertex through up to four matrices and sums the results by the vertex's weights, so a mesh bends at its joints; tweening blends two positions instead | [TCL](ati-radeon-tcl.md#vertex-blending) |
| VF_CNTL, VTX_FMT | A draw's control dword (primitive, walk, count) and its vertex format dword | [3D](ati-radeon-3d.md#terms) |
| VIP, Rage Theater | Video interface port: the bus to a companion chip; the Rage Theater is the VIVO boards' video decoder on it | [Bus](ati-radeon-bus.md) |
| Virtual screen | The X screen's size in memory, which can exceed the mode shown; the DDX sizes the DRI1 buffers for it | [Drivers](ati-radeon-drivers.md#mesa-771-under-ums-dri1) |
| VIVO | Video in, video out: a board with a video decoder and TV out | [Overview](ati-radeon.md#devices) |
| VRAM | Video memory on the board | [Bus](ati-radeon-bus.md#memory-controller) |
| VXD | A Windows 9x virtual device driver: the kernel half of the Windows 98 display drivers | [Drivers](ati-radeon-drivers.md) |
| W1C | Write 1 to clear: a status bit cleared by writing 1 to it | [Overview](ati-radeon.md#notation) |
| WAIT_UNTIL | The register that holds the CP until named engines are idle or an event (vertical sync) passes | [CP](ati-radeon-cp.md#explicit-wait_until) |
| Walk | How VF gets a draw's vertices: indices, vertex arrays, or data in the packet | [3D](ati-radeon-3d.md#vf_cntl) |
| Write-back | The CP's copies of its read pointer and the scratch registers into memory | [CP](ati-radeon-cp.md#scratch-registers) |
| Xv | The X video extension; the overlay adaptor uses OV0, the textured adaptor draws with the 3D engine | [Drivers](ati-radeon-drivers.md#xf86-video-ati-6131) |
| YUV: YUY2, UYVY, YV12, I420 | Video pixel formats: luma with chroma at half rate, packed (YUY2, UYVY) or in planes (YV12, I420) | [Display](ati-radeon-display.md#buffers-and-formats) |
| Z-mask | Per-tile HyperZ state for the depth buffer; 3D_CLEAR_ZMASK marks tiles cleared | [3D](ati-radeon-3d.md#terms) |
