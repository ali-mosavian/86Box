# ATI Radeon R100 validation and trace evidence

[Overview](ati-radeon.md) · [Bus and memory](ati-radeon-bus.md) · [Display](ati-radeon-display.md) ·
[CP](ati-radeon-cp.md) · [2D](ati-radeon-2d.md) · [3D](ati-radeon-3d.md) · [TCL](ati-radeon-tcl.md) ·
[Drivers](ati-radeon-drivers.md) · Validation · [Glossary](ati-radeon-glossary.md)

This page lists how the model is checked: the unit tests, the driver traces the chapters are built on, and every
guest, driver and workload run with its result. The boards are the Radeon 7000 PCI (RV100, `ati_radeon7000_pci`)
and the Radeon 7200 AGP (R100, `ati_radeon7200_agp`), on the AOpen AX6BC (440BX) with a Pentium II 300 or 450.
Their ROMs are listed on the [overview](ati-radeon.md#supplied-roms).

## Unit tests

`ctest -R '^ATI\.Radeon$'` runs `tests/video/ati/vid_ati_radeon_test.c` (target `ati_radeon_tests`): both boards
through their bus hooks, without a guest. Each function checks one block against values from the traces and the
documents; each fixed gap added a check that failed before its fix.

| Function | Checks |
| --- | --- |
| `config_tests`, `r100_agp_tests`, `config_block_tests`, `strap_tests` | PCI header, BARs, ROM, AGP capability and status, CONFIG_*, the straps |
| `secondary_card_tests` | A second board as the secondary card: VGA_DISABLE, SUB_CLASS 80h, no VGA decode, its ROM at its BAR |
| `agp_regs_tests` | AGP_COMMAND's mask, SBA_EN and read-only MMIO mirror; AGP_CNTL reset and storage, Linux's 000E0000h |
| `mc_storage_tests` | The memory timing, pad and debug registers: RRG resets, the BIOSes' table values kept |
| `ap_size_tests` | ROM strap AP_SIZE sizing BAR0 (128, 256, 64 MB) and CONFIG_APER_SIZE; aperture 1 reaching aperture 0's memory |
| `hdp_aper_tests` | HOST_PATH_CNTL HDP_APER_CNTL: aperture 1 above aperture 0 in memory and in the surfaces' bounds |
| `hdp_tests` | HOST_PATH_CNTL reset and mask; BAR0 reads after an engine write with no flush and after the DDX's HDP reset; Linux's ring flush |
| `bus_cntl1_tests`, `bus_cntl_tests`, `bios_dis_rom_tests`, `pad_tests`, `power_state_tests`, `pmcsr_tests` | BUS_CNTL, BUS_CNTL1, HI_STAT, BM_STATUS, SEPROM_CNTL1, pad resets and masks; BIOS_DIS_ROM; the PCI power state's DAC and decodes; PMCSR's states, its fields and PMI_DATA reading 0, its mirror |
| `register_tests`, `address_space_tests`, `master_abort_tests` | Register file, MM_INDEX, the aperture's repeats, the MC address space, master aborts |
| `bus_master_gate_tests` | Bus mastering gated by COMMAND BUS_MASTER_EN and BUS_CNTL BUS_MASTER_DIS: no bus access, GART table reads included; the CP held and resumed |
| `mc_channel_tests`, `memory_tests`, `mc_idle_tests` | MEM_CNTL channels, MC_STATUS and MC_IDLE, CONFIG_MEMSIZE as POST leaves it |
| `clock_tests`, `ppll_tests`, `vclk_ecp_tests`, `ppll_select_tests`, `htotal_slip_tests`, `cutoff_tests`, `clk_pwrmgt_tests`, `pll_reset_tests`, `pll_storage_tests`, `pll_declared_tests`, `pll_pwrmgt_tests`, `bus_clock_tests`, `pll_power_tests`, `dynclk_tests` | PLL window, test counter, pixel PLL and its set, VCLK_ECP_CNTL, line slip, the panel cut-off, clock power management and its reset, PLL resets and masks, the kept PLL registers declared, PLL sleep and reset, the TCL clock readback, dynamic clock gating's fields |
| `ddc_tests`, `i2c_tests` | Open-drain DDC pads and EDID, the hardware I2C master |
| `surface_tests` | SURFACE_CNTL and SURFACE0-7: tiled CPU access |
| `surface_depth_tests` | SURFn_INFO TILE_MODE 2 and 3: the CPU sees the depth tiles as rows at Mesa radeon_fbo.c's addresses, the DDX's R100 DRI depth surface |
| `surface_swap_tests` | The surface and NONSURF byte swaps of both apertures |
| `surface_flags_tests` | SURFACE_ACCESS_FLAGS, its SURFn_INFO mirrors and SURFACE_ACCESS_CLR |
| `hdp_scratch_tests` | SW_SEMAPHORE and HDP_DEBUG |
| `media_scratch_tests` | MEDIA_0/1_SCRATCH reset and storage, declared in the trace |
| `display_tests`, `crtc_reset_tests`, `crtc_gen_cntl_tests`, `offset_lock_tests`, `vline_tests` | Extended CRTC, pitch, offset, palette, cursor, scanout; CRTC1 with its timing at reset, held at CRTC_V_DISP; double scan, interlace, DISP_REQ_EN_B; the shared offset lock; the CRTC_VLINE event |
| `load_detect_tests`, `dpms_wake_tests`, `dpms_modes_tests`, `redraw_tests`, `disp_pwr_man_tests`, `vstat_mode_tests`, `stereo_tests`, `dac_pdwn_vga_tests` | The DAC's comparators under forced data, by channel; CRT_SENSE; the DPMS wake; the drivers' DPMS states; DISP_PWR_MAN; a redraw at an offset taken and a display register written; the offset's retrace point; stereo; DAC_PDWN in VGA modes |
| `vga_port_tests`, `vga_crtc_tests`, `vga_start_tests`, `vga_depth_tests`, `vga_crtc_mirror_tests`, `vga_page_tests`, `vga_dac_tests`, `vga_dac_gate_tests`, `palette_index_tests`, `palette_6bit_tests`, `dac_output_tests`, `dac_cntl_tests`, `direct_palette_tests`, `dac_crc_tests`, `blank_screen_tests`, `display_fifo_tests` | The VGA ports against the extended registers; the CRTC ports, index and protection; the VGA start address; the VGA depth after an extended mode; CR00-CR12 mirroring the extended timing both ways, the BIOSes' CR12 probe; the VGA window's pages; the VGA DAC's width and DAC_VGA_ADR_EN; the palette's one index; PALETTE_DATA's 6-bit width per board and mode; forced DAC data and gun power-downs on screen; DAC_CNTL's fields; direct depths through the palette; the DAC CRC; BLANK_SCREEN1; GRPH_BUFFER_CNTL |
| `overlay_tests`, `overlay_gamma_tests`, `overlay_flip_readback_tests`, `overlay_submit_history_tests`, `overlay_window_fields_tests`, `ov1_tests`, `overlay_base_addr_tests`, `overlay_coef_fields_tests`, `overlay_bandwidth_tests`, `overlay_packed_chroma_tests`, `overlay_predownscale_tests`, `overlay_pick_nearest_tests`, `overlay_blank_lines_tests`, `overlay_swap_uv_tests`, `overlay_signed_uv_tests`, `overlay_subpic_regs_tests`, `overlay_subpic_tests`, `overlay_untiled_tests`, `overlay_rgb_format_tests`, `overlay_bypass_tests`, `overlay_deinterlace_tests`, `overlay_ecp_div_tests`, `overlay_vscan_tests`, `overlay_index_key_tests`, `overlay_key_mix_tests`, `overlay_video_key_tests`, `alpha_depth_tests`, `merge_alpha_tests` | OV0 lock, flip, window, transform (S3.11 and S3.8), keys, gamma unit; FLIP_READBACK at reset, SUBMIT_HISTORY; register fields; OV1's registers; packed chroma on P23, PREDWNSC, PICK_NEAREST, blank lines, SWAP_UV, SIGNED_UV; the DVD subpicture's registers and blend, SUBPIC_ONLY; no tiling, RGB formats, LIN_TRANS_BYPASS and SWAP_UV on YUV and RGB sources, fields and deinterlace, ECP_DIV, interlace and double scan, the 8 bpp key, CMP_MIX, the video key; CRTC_PIX_WIDTH 7 and 8 under both DAC_EXPAND_MODEs, keyed with their alpha; DISP_MERGE_CNTL's global and per-pixel alpha |
| `irq_tests`, `dma_tests` | GEN_INT_CNTL/STATUS, vblank and vline, bus-master DMA |
| `dma_regs_tests` | DMA_*_STATUS mask and depths, TABLE_ADDR reading 0, ACT_DSCRPTR and COMMAND after a table |
| `dma_cp_sync_tests` | DMA_GUI_TABLE_ADDR with CP_SYNC: the table runs whole in the write, a CP write held behind engine time still waiting |
| `cp_tests`, `cp_wait_tests`, `ov0_flip_wait_tests` | Ring, indirect buffers, microcode RAM, PM4 types, WAIT_UNTIL (the overlay flip too), scratch writeback |
| `max_fetch_tests` | CP_RB_CNTL MAX_FETCH kept; a ring runs alike under each fetch size |
| `wait_for_idle_packet_tests` | PACKET3 26h and a ring NQWAIT_UNTIL WAIT_GUI_IDLE met as they run: the packet behind lands with the engine time before it |
| `type0_index_tests` | Type-0 BASE_INDEX [12:0]: index 1578h does not reach SCRATCH_REG0 |
| `threed_cache_ctlstat_tests` | RB3D_DSTCACHE_CTLSTAT and RB3D_ZCACHE_CTLSTAT: Linux's ring flush and the UMS DRM's read-modify-write flush, busy bits reading 0 on both boards |
| `rptr_copy_tests` | The RPTR copy per RB_BLKSZ block and as the ring empties |
| `buf_swap_vram_tests` | BUF_SWAP on system memory only: a ring in video memory unswapped, its IB in the GART swapped |
| `wptr_delay_tests` | CP_RB_WPTR_DELAY's timer and limit on WPTR writes |
| `rbbm_cntl_tests` | RBBM_CNTL at both offsets, its reset value and fields |
| `cp_debug_tests` | CP_DEBUG reset and storage, declared in the trace |
| `csq_count_tests` | CP_CSQ_CNTL's free dwords of each queue |
| `cp_stat_tests` | CP_STAT's queue busy bits |
| `csq_stat_tests` | CP_CSQ_STAT's queue pointers |
| `me_busy_tests` | CP_ME_CNTL's ME_BUSY |
| `me_step_tests` | ME_STEP in single-step mode |
| `pio_tests` | The primary and indirect PIO streams through the CSQ apertures |
| `pio_after_bus_master_tests` | The PIO streams after the bus master used the queues |
| `eng_ev_busy_tests` | RBBM_STATUS's ENG_EV_BUSY |
| `wait_readback_tests` | WAIT_UNTIL's read value |
| `wait_vline_tests` | WAIT_UNTIL's VLINE level and edges |
| `cpu_wait_tests`, `cmdfifo_avail_tests` | The command FIFO: the host's writes held behind its WAIT_UNTIL; CMDFIFO_AVAIL |
| `isync_engine_tests`, `isync_idlegui_tests` | ISYNC_CNTL's waits on the host's writes: 2D and 3D, WAIT_UNTIL and scratch |
| `soft_reset_tests` | SOFT_RESET_CP and the CP reset sequence |
| `twod_tests`, `clut_tests`, `hostdata32_tests`, `smalltext_tests` | 2D engine, LOAD_PALETTE and the CLUT onto 16 and 8 bpp, 32 bpp host data scissor, SMALLTEXT headers by microcode build |
| `gart_tiled_tests` | Tiled surfaces outside video memory, through the GART |
| `overlay_gart_tests`, `overlay_gart_subpic_tests` | Overlay and subpicture buffers outside video memory, through the GART |
| `hostdata_ring_tests` | Host data through the ring of eight dwords, completed from it at HOST_DATA_LAST |
| `hostdata_btt_tests` | Mono host data under DST_Y_DIR 0: rows up from DST_Y, scissored, against ati-tests' fixtures |
| `hostdata_swap_tests` | RBBM_GUICNTL HOST_DATA_SWAP on host-data writes |
| `host_big_endian_tests` | DP_DATATYPE HOST_BIG_ENDIAN_EN on colour host data |
| `endian_tests` | DP_SRC_ENDIAN and DP_DST_ENDIAN dword swaps |
| `height_width_8_tests` | DST_HEIGHT_WIDTH_8 as an op trigger |
| `dstcache_mode_tests` | RB2D_DSTCACHE_MODE's reset |
| `dstcache_ctlstat_tests` | DSTCACHE_CTLSTAT and its 342Ch twin: DC_BUSY reads 0 |
| `brush_14_tests` | Brush 14 by packet: one foreground dword |
| `brush_8x8_order_tests` | The 8x8 mono brush's bit order: bit 0 leftmost under GMC [14] clear |
| `dp_cntl_tile_tests` | DP_CNTL [4:3] as DST_TILE |
| `dst_line_tests` | DST_LINE_START, DST_LINE_END and DST_LINE_PATCOUNT: polylines and a dashed line |
| `overlap_blit_tests` | Overlapping register copies walk in DP_CNTL's directions with no buffer |
| `packet_overlap_blit_tests` | An overlapping 9Bh copy reads its source as it was before the rect |
| `gmc_dp_cntl_tests` | A GMC write sets DP_CNTL X_DIR, Y_DIR and POLY_LINE |
| `brush_origin_tests` | The 9Ah brush origin from GMC [31]'s BRUSH_Y_X, XP's 8 − (origin & 7) |
| `polyline_tests` | 95h: joints once, no closing segment, LAST_PEL, the 32x1 phase carried |
| `trans_blit_tests` | The colour compare's sense: function 4 skips the key |
| `twod_no_gmc_tests` | 11h-15h, 18h and 1Ah-1Ch: each draws with the latched GMC and brush as its CNTL form does |
| `mpeg_tests` | Packet 31h as ATI's DXVA driver sends it: intra and inter macroblocks from 19E4h's base, the pitch from RB3D_COLORPITCH, the authentication port's handshake, scrambled blocks and the key's steps |
| `mpeg_row_order_tests` | The mode word's luma orders 0-2 and chroma order 1 on intra macroblocks |
| `mpeg_source_pitch_tests` | Inter macroblocks with the scaler pitches unwritten (XP's in-box driver): sources at PP_TEX_PITCH + 32 |
| `threed_reset_tests` | RE_WIDTH_HEIGHT's reset, the RV100's after POST |
| `threed_dstcache_mode_tests` | RB3D_DSTCACHE_MODE's reset, the RV100's after POST |
| `threed_stipple_tests` | The polygon stipple: rows loaded as ATI's Direct3D driver loads them in little bit order, RE_MISC's offsets and big order, and a glBitmap as ATI's OpenGL driver draws it through RE_MISC at 1CC4h and a burst |
| `threed_line_pattern_tests` | The line pattern: auto reset from the start pointer, big order from RE_LINE_STATE's pointer carried to the next line, a count part-way through a repeat, RE_LINE_STATE after each line, and off |
| `threed_anti_alias_tests` | PP_CNTL's ANTI_ALIAS as Mesa's radeonEnable sets it for GL_POLYGON_SMOOTH (2) and GL_LINE_SMOOTH (1), under GL's SRC_ALPHA blend: half-covered edge pixels of a triangle and of a line between two rows draw grey where the hard edge draws whole or nothing; each code leaves the other's primitives hard; a point stays whole |
| `threed_rop_tests` | RB3D_ROPCNTL under ROP_ENABLE as ATI's OpenGL driver writes glLogicOp: XOR, COPY_INVERTED, COPY, and off |
| `threed_color_key_tests` | Texture colour keys as ATI's Direct3D driver sets them: CHROMA_FUNC equal and not equal, the nearest texel's test and the zero rule under a linear filter, the unit's enable |
| `threed_border_mode_tests` | GL_CLAMP_TO_BORDER and GL_MIRROR_CLAMP_TO_BORDER as Mesa writes them (CLAMP 6 or 7 with BORDER_MODE) read the border colour; GL_CLAMP (6 alone) the last texel under nearest |
| `threed_wrap_once_tests` | CLAMP_S and CLAMP_T 3, 5, 6 and 7, with and without BORDER_MODE, bilinear a map before and past the texture: mirror once to the last texel or the border, GL_CLAMP's half border at the edge, Mesa's GL modes and Direct3D's MIRRORONCE as ATI's XP driver writes them |
| `threed_wrapen_tests` | TXFILTER's WRAPEN_S and WRAPEN_T as ATI's Direct3D driver sets them for D3DRS_WRAPn: S and T take the shorter way round the map, on a quad and a line |
| `threed_anisotropy_tests` | MIN_FILTER 9-11 under MAX_ANISO as Mesa writes them for EXT_texture_filter_anisotropic, a map minified 4:1: 1:1 reads level 2, 2:1 level 1, 4:1 and 16:1 level 0 and the mean of the texels a pixel spans; a plain filter ignores MAX_ANISO |
| `threed_planar_chroma_tests` | The X server's YV12 setup (radeon_textured_videofuncs.c): a U edge bilinear in its own plane with units 1 and 2 linear, each Y texel's U with them nearest |
| `threed_planar_subsampling_tests` | Planar U and V of 4x8 and 2x4 under an 8x8 Y: the subsampling per axis from the units' sizes |
| `threed_fog_source_tests` | Mesa's vertex fog, PP_FOG_COLOR source 0, fogs by the specular alpha, where Mesa puts the factor |
| `threed_fog_table_tests` | Table fog as ATI's XP Direct3D driver loads it through 1D50h/1D54h, by depth under a Z buffer; under a W buffer by W over SE_W0_RANGE (W0_NORMALIZE), perspective-correct |
| `threed_temp_tests` | TXCBLEND and TXABLEND's T0-T2_EQ_TCUR as ATI's XP Direct3D driver sets them for D3DTA_TEMP: the output read as Tn after, CURRENT too, colour and alpha apart |
| `threed_stencil_tests` | Stencil ops on both chips: the RV100's as Mesa's radeon_reg.h names them, the R100's as Mesa's radeonStencilOpSeparate says its bug runs them (DEC and INC_WRAP wrap down, DEC_WRAP inverts) |
| `threed_depth_tiling_tests` | The R100's depth where Mesa's radeon_fbo.c reads it (get_depth_z16, get_depth_z32) in 16-, 24- and 32-bit formats and after a Z-mask clear; the RV100's in rows, as Mesa's radeon_screen.c and the DDX's surfaces have it |
| `threed_zbias_tests` | SE_ZBIAS_FACTOR times the triangle's steeper depth slope, as Mesa's radeonPolygonOffset writes glPolygonOffset's factor, only under ZBIAS_ENABLE_TRI; SE_ZBIAS_CONSTANT added on top |
| `threed_i8_alpha_tests` | I8 reads (I, I, I, I) without ALPHA_IN_MAP too, as Mesa's radeon_texstate.c says the R100 does not force its alpha |
| `threed_vc_swap_tests` | SE_CNTL_STATUS VC_SWAP's three swaps on vertex arrays a big-endian host would write (Mesa sets VC_32BIT_SWAP there); a 29h packet's vertices are not swapped |
| `threed_mmio_draw_tests` | MMIO draws as the X server's EXA composite draws without the CP: SE_VTX_FMT, SE_VF_CNTL with WALK 3, then each vertex dword to SE_PORT_DATA0; a new SE_VF_CNTL restarts the draw |
| `threed_r200_packets_tests` | 33h-37h, the R200 microcode's packets, in their R200 forms: nothing drawn, the depth kept, the stream going on |
| `threed_hiz_tests` | Z_HIERARCHY_ENABLE: colour and depth as without it |
| `threed_walk0_tests` | PRIM_WALK 0, which the Linux command checker refuses, draws nothing from arrays or the packet; WALK 3 draws |
| `threed_w_buffer_tests` | The W buffer as ATI's drivers set it: DEPTH_FORMAT 7, 9 and 11, W far in SE_W0_RANGE under W0_NORMALIZE, the 16-bit Z-mask clear in 16-bit words; W picks the nearer W where a Z buffer picks the nearer z |
| `threed_vertex_order_tests` | FPSPEC and FPFOG between the diffuse colour and ST0 |
| `threed_strip_winding_tests` | A culled strip draws all its triangles or none |
| `threed_snap_tests` | ROUND_MODE and ROUND_PREC snapping |
| `threed_fill_rule_tests` | The top-left fill rule |
| `threed_dxt35_tests` | DXT23 and DXT45 colours and alpha |
| `threed_color_format_tests` | Colour formats 3, 7, 8, 9 and 15 |
| `threed_color_endian_tests` | COLORPITCH's COLOR_ENDIAN 1 and 2 on ARGB8888 (Mesa radeon_reg.h, the M6 RRG's endian converters), a ONE, ONE blend reading the destination back through the swap; an RGB565 pixel under the 32-bit swap in the other half of its dword |
| `threed_float_z_tests` | DEPTH_FORMAT 5 and 3, Z as the IEEE single and its top 24 bits under the stencil byte (inferred: Mesa names them only): Z 0.5 stored as 3F000000h and 3F0000h, LESS keeping the nearer |
| `threed_depth_endian_tests` | DEPTHPITCH's DEPTH_ENDIAN 1 on 16-bit and 2 on 32-bit depth: stored swapped, tested through the swap, the Z-mask clear value too |
| `threed_zpass_tests` | RB3D_ZPASS_DATA and ZPASS_ADDR as Mesa's occlusion query drives them (radeon_queryobj.c, r100_emit_query_finish): 0 written, 64 of 128 pixels passing read and stored; 5 written, then 16 passing, stored as 21 (the R3xx's rule, inferred); a draw failing the depth test stores 0 |
| `threed_rgba8888_tests` | TXFORMAT 7, RGBA8888: red in [31:24], alpha in [7:0] |
| `threed_texture_endian_tests` | TXFORMAT ENDIAN 1 on RGB565 texels of turned bytes; 2, 3, TXOFFSET ENDIAN 2, and TXFORMAT 1 with TXOFFSET 3 (one swap after the other, inferred) on ARGB8888 |
| `threed_signed_texel_tests` | PP_TEX_SIZE's SIGNED_RGB and SIGNED_ALPHA (Mesa radeon_reg.h), alone and together, with and without NON_POWER2: each signed byte read biased by half; a DOT3 of a signed texel taking it back to −1..1 (the reading inferred: no driver sets the bits) |
| `threed_cube_face_size_tests` | Faces of six sizes as Mesa's radeon_reg.h places them (TXFORMAT, PP_CUBIC_FACES, F5): each face sampled at its own size, laid out as a texture of that size: RGB565 rows of 32 and 64 bytes, micro tiled in TXOFFSET's tiles, an 8x8 face's rows padded to 32 bytes (gfx3d's face_order) |
| `threed_bump_luminance_tests` | TXFORMAT 21, L6V5U5 in ATI's drivers' surface tables, under the stage 0 their state emit writes for it (TXCBLEND_0 018001EAh): PP_LUM_MATRIX scale 1, 0.5 and −1, offset 0.25 and −0.25 (two's complement, inferred); a V8U8 map with the register at 8h unchanged, as every traced draw |
| `threed_a8_mask_tests` | EXA's Xft glyph: an A8 mask drawn in colour format 9, then read on unit 1 by the composite |
| `threed_setup_tests` … `threed_vertex_buffer_tests` (23 functions) | Setup, threads, depth and Z-mask, rectangles, pixel pipe, textures, routes, combine units, AGP textures, bump maps, three units and three blend stages, cube maps, mip levels, DXT and tiling, YUV and NPOT textures, planar YUV, perspective, vertex buffers; STn_PRE_MULT_1_OVER_W0 under the divide |
| `tcl_port_tests`, `tcl_vector_restart_tests`, `tcl_state_flush_tests`, `tcl_draw_tests`, `tcl_clip_tests`, `tcl_ucp_model_tests`, `tcl_guard_tests`, `tcl_cull_tests`, `tcl_fog_tests`, `tcl_blend_tests`, `tcl_tween_tests`, `tcl_texgen_tests`, `tcl_texgen_obj_eye_tests`, `tcl_light_tests`, `tcl_twoside_tests`, `tcl_light_space_tests`, `tcl_rescale_tests`, `tcl_attenuation_tests`, `tcl_dual_cone_tests`, `tcl_range_tests` | TCL memories, port restarts, STATE_FLUSH, transform, clipping, model-space user planes, guard band, culling, fog, vertex blending, tweening, texture coordinate generation, lighting, two-sided lighting, model-space lighting, normal rescale, attenuation, Direct3D's spot cones, the range cutoff |
| `engine_time_tests` | The time the 2D and 3D engines take, the CP hold |
| `wait_for_idle_tests` | 26h as XP's fence: the scratch writes behind it land when the engines are done |
| `isync_trig3d_tests` | ISYNC TRIG3D_IDLE2D on every 3D trigger; a 3D trigger in the ring after a 2D fill |
| `trace_tests` | `BOX_VIDEO_TRACE` output and loop folding |

`RADEON_JIT=verify` draws through both gfx3d's span compiler and its interpreter, on one thread, compares the bytes
and keeps the interpreter's; `RADEON_JIT=0` turns the compiler off. `RADEON_GFX3D` picks the gfx3d backend; both
ctests pin `software`, and `ATI.Radeon.Gpu` runs the suite on auto, a host GPU where there is one. The ctest `ATI.Radeon.JitVerify` runs the suite under `verify`; there the lane draws at once, so the checks that a draw
waits in the lane (`threed_threads_tests`, `threed_reads_tests`) check it only when the lane batches.

## Driver traces

`BOX_VIDEO_TRACE=1` logs every register, PLL, I/O, VGA and command-processor access with the guest's code address;
`fb` in the value adds video memory. Repeated access loops are folded into one line with a count. The chapters'
driver facts come from these traces, read by packet and register tallies and by following one frame's packets.

| OS and driver | Board | Workload traced |
| --- | --- | --- |
| Video BIOS 113-85534-101 | 7000 | POST |
| Video BIOSes 113-85534-101, 113-70702-100, VBE 2.0 | 7000, 7200 | DOS: X-VESA 1.0.3 over all 53 graphics modes, Quake 1.06 VESA 640x480x8, PC Player 100h and 101h |
| Windows 98 SE, Catalyst 6.2 | 7000 | Install boots, desktop at 8 bpp, Quake III demo four (OpenGL), 3DMark99 (Direct3D) |
| Windows 98 SE, ATI 4.13.7189 | 7200 | Boot and the monitor wizard, Quake III demo four (OpenGL through the TCL), 3DMark 2000 Game 1 (Direct3D hardware T&L), a DirectDraw YUY2 overlay probe, the Direct3D 7 bump probe (pixel-pipe and palette writes), the Direct3D 7 cube map probe, the Direct3D 7 vertex blend probe, the Direct3D 8 tweening probe, the Direct3D 7 three-stage probe, the Direct3D 6 render state probe, the Direct3D 6 W buffer probe, the Direct3D 7 light probe |
| Windows XP SP3, in-box 6.14.10.6462 | 7000, 7200 | First and second boot, desktop, DxDiag's DirectDraw and Direct3D 7, 8 and 9 tests |
| Windows XP SP3, Catalyst 6.11 and 6.13.3276 | 7000, 7200 | Installs and first boots: every undeclared register touched |
| Windows XP SP3, ATI 6.13.3276 | 7200 | 3DMark 2000 (its environment bump test), a Direct3D 7 bump mapping probe that sets known matrices and luminance values one per draw, with a dump of video memory while it draws, a Direct3D 7 cube map probe (pre-transformed directions, the TCL's normal and reflection vector, point and linear filtering), a Direct3D 7 vertex blend probe (one to three weights, moves, a scale and a turn, lit normals, blending off with weights in the vertices), a Direct3D 8 tweening probe (tween factors 0 to 1.5, a world and a view, lit normals), a Direct3D 7 three-stage probe (34 cases: each Direct3D op on stage 2, stages without textures, alpha ops, four stages; ValidateDevice and the registers per case), a Direct3D 6 render state probe (polygon stipple, line patterns in lists and strips, ROP2, the plane mask, texture colour keys), a Direct3D 6 W buffer probe (each depth format, W against Z, W far 100 and 1000), a Direct3D 7 light probe (42 cells: directional, point and spot lights, attenuation, range, cones, ambient, emissive, specular with and without a local viewer, a moved view, up to eight lights) |
| Debian 6.0, radeon KMS, xf86-video-ati 6.13.1, Mesa 7.7.1 | 7000, 7200 | X at 16 and 24 bpp, Composite, Xv textured video, Quake III and Enemy Territory timedemos |
| Debian 6.0, radeon UMS (`radeon.modeset=0`), xf86-video-ati 6.13.1 with XAA, Mesa 7.7.1 DRI1 | 7000, 7200 | X at 16 and 24 bpp, overlay and textured Xv, glxgears (7000); Enemy Territory timedemo (7200) |

## Driver and workload matrix

Results on the current model unless a build is named; the Windows cells were last run on ec81a1a878, and the tiling
fixes after it on Quake III (Catalyst 6.2), DxDiag and GLSTATE (6.13.3276). Scores are the guest's own, at the
emulated CPU's speed.

| OS and driver | Board | Workload | Result |
| --- | --- | --- | --- |
| Video BIOS | 7000, 7200 | POST | Passes; on the 7000 it takes 1.4 s of host time |
| DOS, video BIOS VBE 2.0 | 7000, 7200 | X-VESA 1.0.3, every graphics mode; Quake 1.06 timedemo demo1 at 640x480x8 VESA; PC Player 100h and 101h | Every mode set right and drawn; 38 of 53 frames at the mode's size, the 15 double-scan modes at their raster (320x400, 320x480, 400x600); text modes back after each. Quake 24.8 fps (7000), 24.7 fps (7200), colours right on both, its mode 13h start frame whole; PC Player 44.0 and 38.2 fps. After X-VESA and Quake, PC Player's status line on the 7000 shows leftovers on its third page (6 of 23 frames at 100h, 9 of 23 at 101h): the 7000 BIOS clears 640 KB at 4F02h, the 7200 BIOS 8 MB ([Bus](ati-radeon-bus.md#vga-window-pages)); run alone on the 7000, 0 of 23. Before 3bbd461776 a text mode kept the last VBE mode and the banked window stayed on its first 64 KB; before bcf6cfd4f2 the 7000's VBE palettes came out wrong; before b67d5438c0 Quake's mode 13h start after X-VESA's 32 bpp modes was drawn at 32 bpp (`vga_depth_tests`) |
| Win98 SE, Catalyst 6.2 | 7000 | Desktop at 8 bpp; Start menu, Notepad, Explorer drag and maximise | Right: fills, blits, SMALLTEXT, host data, halftone XOR outline; the arrow cursor from e3562b68f5; labels and taskbar text again from 127eebf9c2 (stray marks since a550e0d178) |
| Win98 SE, Catalyst 6.2 | 7000 | 3DMark99 Max, 800x600 | Runs to its score: 2040 3DMarks, 2595 CPU 3DMarks, span compiler on |
| Win98 SE, Catalyst 6.2 | 7000 | 3DMark 2000, 1024x768x16 | 964 3DMarks; Adventure High Detail whole from 40621c0a11 |
| Win98 SE, Catalyst 6.2 | 7000 | Quake III demo four | Textured, lightmapped, sky and effects right |
| Win98 SE, Catalyst 6.2 | 7000 | Need for Speed III (Direct3D through DirectX 5) | Intro, menus and race right |
| Win98 SE, Catalyst 6.2 | 7000 | OpenGL state probe (GLSTATE), 6 cases at 32 bpp | Each passes; ChoosePixelFormat gives no format, as Windows 98's opengl32 keeps the screen format it loaded with ([Drivers](ati-radeon-drivers.md#3d-use-opengl-quake-iii-demo-four)), so the probe chooses as Quake III does |
| Win98 SE, ATI 4.13.7189 | 7200 | Boot, monitor wizard, desktop | Right; text with two SMALLTEXT headers a glyph under its microcode build (127eebf9c2) |
| Win98 SE, ATI 4.13.7189 | 7200 | Quake III demo four through the TCL | Right: 1260 frames, 40.7 fps with its sound started, 67.5 without; GL_RENDERER "Radeon DDR x86" |
| Win98 SE, ATI 4.13.7189 | 7200 | 3DMark 2000, 1024x768x16, hardware T&L | 3295 3DMarks; Game 1 lit, fogged, shadows; Game 2 corner clipping fixed in 5e35710198 |
| Win98 SE, ATI 4.13.7189 | 7200 | 3DMark99 Max | 2237 3DMarks, span compiler on |
| Win98 SE, ATI 4.13.7189 | 7200 | DirectDraw overlay, 320x240 YUY2 | Bars at the destination, keyed |
| Win98 SE, ATI 4.13.7189 | 7200 | Need for Speed III | Intro, menus and race right |
| WinXP SP3, in-box | 7000 | Desktop at 640x480 to 1024x768, 16 and 32 bpp; DxDiag | Right; DirectDraw and Direct3D 7, 8, 9 pass |
| WinXP SP3, in-box | 7000 | 3DMark 2000 (software T&L), Need for Speed III, Quake III | 3DMark 2000: 1056 3DMarks in 520 emulated s; Need for Speed III right; Quake III stops at "could not load OpenGL subsystem", as the in-box driver has no OpenGL ICD |
| WinXP SP3, in-box | 7200 | First boot | Desktop in about 115 emulated s from 44acba3a7e; before, VGA at the welcome logo for 900 s ([Drivers](ati-radeon-drivers.md)) |
| WinXP SP3, in-box | 7200 | Modes, DxDiag | Pass, Direct3D 7 with its texture in the AGP aperture |
| WinXP SP3, in-box | 7200 | 3DMark 2000 (hardware T&L), Need for Speed III, Quake III | 3DMark 2000: 2663 3DMarks in 462 emulated s; Need for Speed III right; Quake III as on the 7000 |
| WinXP SP3, Catalyst 6.11 | 7000 | Modes, DxDiag, 3DMark 2000 (software T&L), Need for Speed III, Quake III | Pass; 3DMark 2000: 929 3DMarks in 538 emulated s, Adventure whole from 40621c0a11; Quake III 37.5 fps |
| WinXP SP3, Catalyst 6.11 and 6.13.3276, in-box | 7200 | Modes, DxDiag | Pass |
| WinXP SP3, Catalyst 6.11 | 7200 | 3DMark 2000, 1024x768x16, hardware T&L | Runs to its score: 2650 3DMarks in 462 emulated s; Game 2 drawn right after 5e35710198 |
| WinXP SP3, Catalyst 6.11 | 7200 | Boot, Need for Speed III, Quake III demo four | Right; the start-up screen's logo, a keyed TRANS_BITBLT, from b316885e8e |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | 3DMark 2000 (hardware T&L), Need for Speed III, Quake III demo four | 3DMark 2000: 2530 3DMarks in 466 emulated s; Quake III 62.4 fps; the games right |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | ATI DVD player (MMC 7), a 20 s 720x480 MPEG-2 test DVD | Every macroblock on the MPEG engine (815,038 31h packets), scrambled; the 168 captures with video match ffmpeg's frames 10 to 596 in order, 28-31 dB against at most 21 dB for any other frame |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | ATI DVD player (MMC 7), 30 s of the Big Buck Bunny DVD's main title (Blender Foundation, CC-BY 3.0), its MPEG-2 stream copied: 24p with 3:2 pulldown flags, 16:9 | About one 31h packet per macroblock (968,061 for 715 frames of 1350); the 214 captures with video match ffmpeg's frames 6 to 710 in order, 29.7-33.1 dB |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | Windows Media Player 9, the same Big Buck Bunny disc | The same DXVA path: 972,147 31h packets; the 224 captures match ffmpeg's frames 25 to 703 in order, 30.0-36.1 dB |
| WinXP SP3, in-box 6.14.10.6462 | 7000 | ATI DVD player, the same disc | 967,272 31h packets; the 217 captures with video match ffmpeg's frames 7 to 710 in order, 30.8-35.8 dB. The driver writes no scaler pitch: before the sources took PP_TEX_PITCH, every prediction streaked (`mpeg_source_pitch_tests`) |
| WinXP SP3, in-box 6.14.10.6462 | 7000 | Windows Media Player 9, the same disc | 965,910 31h packets; the 233 captures match ffmpeg's frames 1 to 704 in order, 36.4-46.4 dB in WMP's small window |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | Direct3D 7 cube map probe, 82 draws | Each frame as a reference renders it apart from the emulator, but for samples exactly on a texel or face boundary; ValidateDevice passes each. Before fd332456e5 every draw showed face 5 as a flat texture |
| Win98 SE, ATI 4.13.7189 | 7200 | Direct3D 7 cube map probe, 82 draws | As on XP once the driver's 16 bpp gamma ramp is taken out: every frame one rising function per channel of the reference's |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | Direct3D 7 vertex blend probe, 11 draws | Each frame as a reference renders it from Direct3D's rules, no pixel apart outside the quads' edges; ValidateDevice passes each. Before 4b912cab9b the quads stayed unblended and read their weight as their colour |
| Win98 SE, ATI 4.13.7189 | 7200 | Direct3D 7 vertex blend probe, 11 draws | The same registers and matrices as XP for every draw; each frame the reference's through one rising ramp a channel |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | Direct3D 8 tweening probe, 9 draws | Each frame as the reference renders it from Direct3D's tween rule; ValidateDevice passes each. Before 509152bbd2 the quads stayed at their first positions |
| Win98 SE, ATI 4.13.7189 | 7200 | Direct3D 8 tweening probe, 9 draws | The same registers as XP, the factor's draw included; each frame the reference's through one rising ramp a channel |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | Direct3D 6 render state probe, 13 cases | Every captured frame as the rules draw it, no pixel apart: the stipple rows in little bit order, each line starting the pattern again under the driver's auto reset, ROP2 on the 565 values, the plane mask by channel, keyed texels left out |
| Win98 SE, ATI 4.13.7189 | 7200 | Direct3D 6 render state probe, 13 cases | XP's registers in every case; each frame the rules' through one rising ramp a channel |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | Direct3D 6 W buffer probe, 9 cases | Each captured frame as Direct3D's W and Z rules draw it, the nearer W winning under D3DZB_USEW; the driver's registers as Windows 98's. Before 7489e19ace every W case drew as Z, the 16-bit clear in every other column |
| Win98 SE, ATI 4.13.7189 | 7200 | Direct3D 6 W buffer probe, 9 cases | XP's registers in every case; each captured frame the rules' through one rising ramp a channel |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | Direct3D 7 three-stage probe, 34 cases | Each frame as a reference renders it from Direct3D's stage rules, but case 1.10, which matches the units as the driver programs them (stage 2 BLENDCURRENTALPHA blends by stage 0's alpha, [Drivers](ati-radeon-drivers.md#3d-use-2)). Before 96659d0e67 the third stage was not drawn and T2 read zero, 6 cases right; before cd7582f818 DOT3 was 4 times too large |
| Win98 SE, ATI 4.13.7189 | 7200 | Direct3D 7 three-stage probe, 34 cases | The same registers as XP for every case; each frame the reference's through one rising ramp a channel, case 1.10 as on XP |
| WinXP SP3, Catalyst 6.13.3276 | 7200 | Direct3D 7 light probe, 42 cells | Each cell's 81 inner vertices as Direct3D 7's lighting equations light them, within 1.5 565 levels, but 3 on a range edge left undecided; ValidateDevice passes each. Before 6eb192c48e 25 cells right: every spot black, the range cells lit past their range |
| Win98 SE, ATI 4.13.7189 | 7200 | OpenGL state probe (GLSTATE), 6 cases at 32 bpp | Each passes, the format chosen as under Catalyst 6.2 |
| Win98 SE, ATI 4.13.7189 | 7200 | Direct3D 7 light probe, 42 cells | XP's light registers for every draw; every cell right through one rising ramp a channel, read from the frame's bars; 25 before 6eb192c48e, as on XP |
| Debian 6.0, KMS, EXA | 7000 | x11perf 500x500 copy and fill | 2370 and 4730/s at 16 bpp, 1180 and 2360/s at 24 bpp |
| Debian 6.0, KMS, Mesa r100 | 7000 | glxgears | 397 fps at 16 bpp, 393 at 24; with Composite at 16 bpp the depth-32 window composites right, 378 fps |
| Debian 6.0, KMS, textured video | 7000 | Xv YUY2, UYVY, YV12, I420 at 16 and 24 bpp | Right; 320x240 frames at 640x480, 46 to 55 fps |
| Debian 6.0, KMS, Mesa r100 (no TCL) | 7000 | Quake III demo four, Enemy Territory demo, 640x480x16 | 31.5 fps; 17.3 fps |
| Debian 6.0, KMS, Mesa r100 (TCL) | 7200 | The same | 38.0 fps; 23.3 fps |
| Debian 6.0, UMS (`radeon.modeset=0`), XAA, DRI1 | 7000 | X at 16 and 24 bpp; overlay Xv YUY2, UYVY, YV12, I420; textured Xv YUY2, YV12; glxgears | Right from 91fc320807 (before it X hung in the interrupt handler); 320x240 frames at 1024x768, overlay 46 to 55 fps, textured 46 and 55; glxgears 457 fps, Mesa R100 without TCL |
| Debian 6.0, UMS, Mesa r100 DRI1 (no TCL) | 7000 | Quake III demo four, 640x480 | 37.1 fps at 16 bpp with r_stencilbits 0; 36.5 fps at 24 bpp with Virtual 640 480, its frames equal to KMS's frame for frame. With the stencil at 16 bpp, and with the DDX's default virtual screen at 24 bpp, Mesa's own bugs stop it or swap its textures ([Drivers](ati-radeon-drivers.md#driver-bugs-and-quirks-1)) |
| Debian 6.0, UMS, Mesa r100 DRI1 (no TCL) | 7000 | Enemy Territory demo, 640x480 | With Option "GARTSize" "32": 18.8 fps at 16 bpp, 18.7 at 24; at the DDX's default 8 MB Mesa dies at the demo's start (Drivers) |
| Debian 6.0, UMS, Mesa r100 DRI1 (TCL) | 7200 | Quake III demo four, Enemy Territory demo, 640x480 | Quake III 46.7 fps at 16 bpp (r_stencilbits 0) and at 24; Enemy Territory 26.3 fps at 16 bpp, 23.2 at 24 |

### Open compatibility checks

- The Composite black screen at 16 bpp seen on early builds is gone; which change fixed it is not bisected.
- Xft text on 64 MB boards (KMS and UMS EXA): blank while colour format 9 was not drawn, as the glyph masks are A8
  pictures in it ([3D](ati-radeon-3d.md#colour-buffer)); not rerun in a guest since the fix.

## Reproducing a run

Install the board's ROM ([overview](ati-radeon.md#supplied-roms)), pick the board in the machine's Display
settings, and install the driver from its own package: Catalyst 6.2 and 4.13.7189 from their Windows 98 installers,
Catalyst 6.11 and 6.13.3276 from theirs on XP SP3, or let XP's Plug and Play pick the in-box driver. For a trace,
start the emulator with `BOX_VIDEO_TRACE=1` and expect several GB a minute under 3D.
