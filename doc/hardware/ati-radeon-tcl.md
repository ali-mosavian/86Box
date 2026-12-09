# ATI Radeon R100 transform, clipping and lighting (TCL)

[Overview](ati-radeon.md) · [Bus and memory](ati-radeon-bus.md) · [Display](ati-radeon-display.md) ·
[CP](ati-radeon-cp.md) · [2D](ati-radeon-2d.md) · [3D](ati-radeon-3d.md) · TCL ·
[Drivers](ati-radeon-drivers.md) · [Validation](ati-radeon-validation.md) · [Glossary](ati-radeon-glossary.md)

The TCL (ATI's "Charisma Engine", whitepaper and Hot3D 2000) is the R100's fixed-function vertex processor. It sits
between the vertex fetcher and the setup engine and works only on draws that ask for it. For each vertex it multiplies
the position by a model-projection matrix into clip space. It can also compute lit diffuse and specular colours and a
fog factor, and it routes texture coordinate sets. Each primitive is then dropped or cut against the frustum, a guard
band and up to six user planes. The setup engine receives undivided clip coordinates, divides them by W and applies the
viewport. Software programs the TCL through 34 dword registers at `MMIO 2200h`–`2284h` and two internal memories,
reached through index and data ports:

- the vector memory, octwords of four floats: matrices, light vectors, clip planes, fog and eye constants;
- the scalar memory, single floats: spot and attenuation terms, the guard band, the shininess.

ATI never published this block. This chapter is built from ATI's drivers traced on the emulator, Mesa's r100 driver and
the 86Box model. From other chapters you need:

- the PM4 packets that carry register writes and draws ([CP](ati-radeon-cp.md));
- vertex fetch, the draw packets, VF_CNTL, setup, rasterisation and the pixel pipe ([3D](ati-radeon-3d.md));
- how each driver brings up its 3D stack ([Drivers](ati-radeon-drivers.md)).

## Concepts

### Terms

| Term | Meaning |
| --- | --- |
| Vector memory | TCL RAM of octwords: four IEEE-754 single floats (x, y, z, w), addressed by octword |
| Scalar memory | TCL RAM of single floats, addressed by dword |
| Slot n | Matrix n: the four octwords from vector address 4n, row i at 4n + i (Mesa radeon_reg.h `VS_MATRIX_n`) |
| Object, eye, clip space | Vertex position as fetched; after MODELVIEW; after MODELPROJECT, before the divide |
| Outcode | The set of clip planes a vertex lies outside of (model) |
| Guard band | A band around the viewport where primitives are drawn uncut and left to the scissor |
| STATE_PREMULT | Light-model colour source: the driver has already multiplied material into the light colours |
| Port | An index register plus a data register that streams words into a memory |

Traces cited below:

| Short name | Driver, OS, board, workload |
| --- | --- |
| 7189 D3D trace | ATI 4.13.7189 Direct3D, Windows 98 SE, Radeon 7200 AGP, 3DMark 2000 Game 1 (hardware T&L, 1024x768x16) |
| 7189 GL trace | ATI 4.13.7189 OpenGL, Windows 98 SE, Radeon 7200 AGP, Quake III demo four (512x384) |
| XP in-box trace | ati2mtag 6.14.10.6462, Windows XP SP3, Radeon 7200 AGP, DxDiag Direct3D 7, 8 and 9 tests |
| Mesa 7.7.1 trace | Mesa 7.7.1 r100 DRI, radeon KMS, Debian 6.0, Radeon 7200 AGP and 7000 PCI, Quake III demo four |
| Catalyst 6.2 trace | Catalyst 6.2, Windows 98 SE, Radeon 7000 PCI, Quake III demo four |
| Light probe traces | ATI 4.13.7189 Direct3D (Windows 98 SE) and 6.13.3276 (XP SP3), Radeon 7200 AGP, a Direct3D 7 hardware-T&L probe drawing quads lit by directional, point and spot lights, one to eight at once |

### Which chips have it

| Chip | Board | TCL | Source |
| --- | --- | --- | --- |
| R100 (5144h–5147h) | Radeon DDR, 7200 | yes | Mesa radeon_screen.c (`RADEON_CHIPSET_TCL`); model `.tcl = 1`; all R100 traces |
| RV100 (5159h, 515Ah) | Radeon VE, 7000 | no | Mesa radeon_screen.c (software TCL); Catalyst 6.2 and 6.11 traces write `SE_CNTL_STATUS = 100h` (TCL_BYPASS); Mesa 7.7.1 renderer string "NO-TCL" |
| M6 | Mobility Radeon | no | DRI wiki ("Radeon 7000 / M6 ... no TCL"); the M6 RRG still lists the TCL clock bits of `PLL 15h` |
| RV200 | Radeon 7500 | yes | Mesa radeon_screen.c; Radeon 7500 spec sheet |
| RS100, RS200, RN50 | IGPs, ES1000 | no | Mesa radeon_screen.c |

On the 7000, Catalyst 6.2 sets TCL_BYPASS and sends every draw without TCL_ENABLE (trace). The Catalyst 6.5 XP caps dump
nevertheless reports hardware T&L for the 7000 (vgamuseum radeon7000.txt), so that driver must transform on the CPU
(inferred).

### Pipeline

```
 draw packet, VF_CNTL bit 9 = 1                     (3D chapter: fetch, packets)
        |  x y [z] [w] [normal] [colours] [s t q per set]
        v
 +------------------------------- TCL --------------------------------+
 | position x MODELPROJECT_0 slot           -> clip XYZW               |
 | position x MODELVIEW_0 slot              -> eye position            |
 | normal   x IT_MODELVIEW_0 slot           -> eye normal              |
 | lights, materials (LIGHT_MODEL_CTL)      -> diffuse, specular RGB   |
 | fog (UCP_VERT_BLEND_CTL [9:8])           -> specular alpha          |
 | texture sets routed (OUTPUT_VTX_SEL)     -> s t q per output set    |
 | outcodes: guard band, z, user planes                                |
 +--------------------------------------------------------------------+
        |  OUTPUT_VTX_FMT vertex
        v
 primitive assembly: drop wholly outside one plane, cut across a cut plane
        v
 setup: x, y, z times 1/W (SE_COORD_FMT bit 16), SE_VPORT_*, snap   (3D chapter)
        v
 rasteriser and pixel pipe; fog by PP_FOG_COLOR source 3             (3D chapter)
```

The cut lives in the TCL on hardware, as the unit's name says. The model cuts in clip space between the TCL and setup,
using gfx3d's homogeneous clipper (model).

### Selecting the TCL

| `SE_CNTL_STATUS` bit 8 (TCL_BYPASS) | VF_CNTL bit 9 (TCL_ENABLE) | Result | Source |
| --- | --- | --- | --- |
| 0 | 1 | Vertices go through the TCL | Mesa radeon_tcl.c (bit set on every hardware-TCL primitive); every R100 trace |
| 0 | 0 | Vertices go to setup as given (pre-transformed) | Mesa radeon_swtcl.c and radeon_blit.c, xf86 radeon_commonfuncs.c (inferred from their use) |
| 1 | any | Set by drivers on chips without a TCL; effect unknown | Mesa radeon_state_init.c; Catalyst 6.2 and 6.11 traces |

xf86-video-ati calls bit 9 `VF_TCL_OUTPUT_CTL_ENA`; Mesa calls it `RADEON_CP_VC_CNTL_TCL_ENABLE`. The model ignores
TCL_BYPASS. On a chip without a TCL (the RV100) it draws nothing for a TCL_ENABLE draw (model).

## Registers

### Map

Every register is a dword. No source gives reset values: the model resets each to 0 and stores all 32 bits
(`src/video/ati/vid_ati_regs.c`, no defs for this block). Access is RW in the model. The open drivers never read the
data ports back (Mesa, Linux).

| MMIO | Name | Access | Contents | Source |
| --- | --- | --- | --- | --- |
| `2200h` | SE_TCL_VECTOR_INDX_REG | RW | Vector port start octword and stride | Linux radeon_drv.h |
| `2204h` | SE_TCL_VECTOR_DATA_REG | RW, steps | Vector port data | Linux radeon_drv.h |
| `2208h` | SE_TCL_SCALAR_INDX_REG | RW | Scalar port start dword and stride | Linux radeon_drv.h |
| `220Ch` | SE_TCL_SCALAR_DATA_REG | RW, steps | Scalar port data | Linux radeon_drv.h |
| `2210h`–`221Ch` | SE_TCL_MATERIAL_EMMISSIVE_R/G/B/A | RW | float32 (Mesa's spelling) | Mesa radeon_reg.h |
| `2220h`–`222Ch` | SE_TCL_MATERIAL_AMBIENT_R/G/B/A | RW | float32 | Mesa radeon_reg.h |
| `2230h`–`223Ch` | SE_TCL_MATERIAL_DIFFUSE_R/G/B/A | RW | float32 | Mesa radeon_reg.h |
| `2240h`–`224Ch` | SE_TCL_MATERIAL_SPECULAR_R/G/B/A | RW | float32 | Mesa radeon_reg.h |
| `2250h` | SE_TCL_SHININESS | RW | float32 specular exponent, the same word as scalar 60 | Mesa radeon_reg.h; 7189 D3D trace |
| `2254h` | SE_TCL_OUTPUT_VTX_FMT | RW | Vertex handed to setup | Mesa radeon_reg.h |
| `2258h` | SE_TCL_OUTPUT_VTX_SEL | RW | What the TCL computes; texture-set routing | Mesa radeon_reg.h |
| `225Ch` | SE_TCL_MATRIX_SELECT_0 | RW | MODELVIEW and IT_MODELVIEW slots | Mesa radeon_reg.h |
| `2260h` | SE_TCL_MATRIX_SELECT_1 | RW | MODELPROJECT and TEXMAT slots | Mesa radeon_reg.h |
| `2264h` | SE_TCL_UCP_VERT_BLEND_CTL | RW | User planes, fog, culling, vertex blend | Mesa radeon_reg.h |
| `2268h` | SE_TCL_TEXTURE_PROC_CTL | RW | Texgen and texture matrices | Mesa radeon_reg.h |
| `226Ch` | SE_TCL_LIGHT_MODEL_CTL | RW | Lighting model and colour sources | Mesa radeon_reg.h |
| `2270h`–`227Ch` | SE_TCL_PER_LIGHT_CTL_0–3 | RW | Two lights per register | Mesa radeon_reg.h |
| `2280h` | (none) | RW | No name in any header; the Linux KMS safe list skips it | Linux reg_srcs/r100 |
| `2284h` | SE_TCL_STATE_FLUSH | RW | Written with 0 before vector uploads; drivers only write it | Mesa radeon_reg.h, radeon_state_init.c |

Mesa sends `2254h`–`227Ch` as one PACKET0 of 11 registers and `2210h`–`2250h` as one of 17 (Mesa radeon_state_init.c).
The Linux KMS command checker passes `2200h`–`227Ch` and `2284h` unchecked (Linux reg_srcs/r100).

### Vector and scalar ports (2200h–220Ch)

| Register | Bits | Field | Meaning | Source |
| --- | --- | --- | --- | --- |
| VECTOR_INDX | [15:0] | start | First octword written or read | Mesa radeon_state_init.c; model mask 0000FFFFh |
| | [23:16] | OCTWORD_STRIDE | Octwords added after each 4 dwords | Linux radeon_drv.h (shift 16); 8 bits in the model |
| | [31:28] | DWORD_COUNT | Named only; no driver writes it, the model ignores it | Linux radeon_drv.h |
| VECTOR_DATA | [31:0] | data | float32 to dword k (0–3) of the current octword; after k = 3 the octword moves on by the stride | Mesa radeon_sanity.c; model |
| SCALAR_INDX | [15:0] | start | First scalar dword | Mesa radeon_state_init.c |
| | [23:16] | DWORD_STRIDE | Dwords added after each dword | Linux radeon_drv.h (shift 16) |
| SCALAR_DATA | [31:0] | data | float32 to the current scalar; then the address moves on by the stride | Mesa radeon_sanity.c; model |

- Drivers send the data with a ONE_REG_WR PACKET0 (header bit 15), so every dword hits the same port (Mesa
  radeon_cmdbuf.h, Linux radeon_state.c, every ATI trace). See [CP](ati-radeon-cp.md) for the packet.
- A stride of 8 with one write of 24 dwords fills octword i of six arrays at once. That is how Mesa uploads a light
  (Mesa radeon_state_init.c).
- Writing VECTOR_INDX restarts the dword count at 0. Both ATI Direct3D drivers write 11 dwords at stride 8, two
  octwords and three dwords of a third; the 7189 D3D driver then sends VS_FOG_PARAM and VS_EYE_VECTOR from octword
  123's first dword (7189 D3D and XP in-box traces; tcl_vector_restart_tests).
- Reading a data port returns the addressed word and steps as a write does (model; no driver reads them).

### Materials and shininess (2210h–2250h)

| MMIO | Contents | Used when (model) | Source |
| --- | --- | --- | --- |
| `2210h`–`221Ch` | Emissive R, G, B, A | Emissive source STATE_MULT | Mesa radeon_reg.h, radeon_state.c |
| `2220h`–`222Ch` | Ambient R, G, B, A | Ambient source STATE_MULT | same |
| `2230h`–`223Ch` | Diffuse R, G, B, A | Diffuse source STATE_MULT; its A is the lit alpha | same |
| `2240h`–`224Ch` | Specular R, G, B, A | Specular source STATE_MULT | same |
| `2250h` | Specular exponent | Always; same word as scalar 60, which both drivers' specular needs | Mesa writes `2250h` as the last of its 17-register run (radeon_state_init.c); the 7189 D3D and XP in-box drivers write scalar 60 and never `2250h` (traces) |

### SE_TCL_OUTPUT_VTX_FMT (2254h)

The bits are those of the input vertex format (`SE_VTX_FMT` `MMIO 2080h` and the packet format dword). Mesa uses one set
of macros for both and calls them identical (Mesa radeon_context.h, radeon_reg.h).

| Bits | Field | Bits | Field |
| --- | --- | --- | --- |
| 0 | W0 | 10 | ST2 |
| 1 | FP_DIFFUSE | 11 | Q2 |
| 2 | FP_ALPHA | 12 | ST3 |
| 3 | PK_DIFFUSE | 13 | Q3 |
| 4 | FP_SPEC | 14 | Q0 |
| 5 | FP_FOG | [17:15] | WEIGHT_COUNT |
| 6 | PK_SPEC | 18 | NORM0 |
| 7 | ST0 | 27, 28, 29 | XY1, Z1, W1 |
| 8 | ST1 | 30 | NORM1 |
| 9 | Q1 | 31 | Z0 |

| Driver | Values | Source |
| --- | --- | --- |
| Mesa | Init Z0, W0, PK_DIFFUSE ("Errors if DIFFUSE is missing"); `+PK_SPEC` for separate specular or fog; `+STn`, `+Qn` per unit | Mesa radeon_state_init.c, radeon_state.c, radeon_texstate.c |
| Mesa 7.7.1 | 80000089h, 80000189h, 80000009h | Mesa 7.7.1 trace |
| 7189 GL | 80000089h, 80000189h; 00000089h (no Z0) exactly when RB3D_CNTL Z_ENABLE is clear | 7189 GL trace |
| 7189 D3D | 800000C9h, 800005C9h, 800001C9h, 80000089h, 80000081h, 800000C1h, 80000009h | 7189 D3D trace |
| XP in-box | 00000089h (no Z0, with RB3D_CNTL 9016h: Z off) | XP in-box trace |

The model ignores this register. Setup receives every field the vertex has: computed or passed colours and all
routed texture sets (model).

### SE_TCL_OUTPUT_VTX_SEL (2258h)

| Bits | Field | Meaning | Source |
| --- | --- | --- | --- |
| 0 | COMPUTE_XYZW | Transform the position; set on every traced TCL draw | Mesa radeon_reg.h, radeon_state_init.c; traces |
| 1 | COMPUTE_DIFFUSE | Replace the output diffuse colour with the lit one | Mesa radeon_state.c; model |
| 2 | COMPUTE_SPECULAR | Replace the output specular with the lit one, fog in its alpha | Mesa radeon_state.c; 7189 D3D trace; model |
| 3 | FORCE_NAN_IF_COLOR_NAN | Name only | Mesa radeon_reg.h |
| 4 | FORCE_INORDER_PROC | Name only | Mesa radeon_reg.h |
| [19:16] | TEX_0_OUTPUT | Output set 0 source: 0–3 INPUT_TEX_n, 8–11 COMPUTED_TEX_n | Mesa radeon_reg.h |
| [23:20], [27:24], [31:28] | TEX_1/2/3_OUTPUT | As TEX_0 | Mesa radeon_reg.h |

Mesa selects COMPUTED_TEX_n exactly when TEXGEN_TEXMAT_n_ENABLE is set (Mesa radeon_state.c). Traced values:

- Mesa 7.7.1: `02100001h`.
- 7189 GL: `32100001h`.
- 7189 D3D: `1`, `3`, `5`, `7` and `00100007h`. The last one routes output set 2 from input set 0, with ST2 in
  OUTPUT_VTX_FMT.
- XP in-box: `3`.
- XP 6.13.3276 Direct3D: `00080001h` for a cube map from texture generation (output set 0 from computed set 0).

### SE_TCL_MATRIX_SELECT_0 and _1 (225Ch, 2260h)

Each field is 4 bits and holds a slot number 0–15, slot n at octwords 4n to 4n + 3 (Mesa radeon_reg.h `VS_MATRIX_n`;
every traced driver uploads slot n at octword 4n).

| Register | [3:0] | [7:4] | [11:8] | [15:12] | [19:16] | [23:20] | [27:24] | [31:28] |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| SELECT_0 | MODELVIEW_0 | MODELVIEW_1 | MODELVIEW_2 | MODELVIEW_3 | IT_MODELVIEW_0 | IT_MODELVIEW_1 | IT_MODELVIEW_2 | IT_MODELVIEW_3 |
| SELECT_1 | MODELPROJECT_0 | MODELPROJECT_1 | MODELPROJECT_2 | MODELPROJECT_3 | TEXMAT_0 | TEXMAT_1 | TEXMAT_2 | TEXMAT_3 |

The `_1`–`_3` matrices serve [vertex blending](#vertex-blending). The model reads every field. The slot tables per
driver are under [Vector memory](#vector-memory).

### SE_TCL_UCP_VERT_BLEND_CTL (2264h)

| Bits | Field | Meaning | Source |
| --- | --- | --- | --- |
| 0 | UCP_IN_CLIP_SPACE | User planes are in clip space | Mesa radeon_reg.h, radeon_state_init.c |
| 1 | UCP_IN_MODEL_SPACE | User planes test the position as fetched; no driver uses it | Mesa radeon_reg.h (name); model |
| [7:2] | UCP_ENABLE_0–5 | One bit per user plane, plane p at octword 116 + p | Mesa radeon_state.c; model |
| [9:8] | TCL_FOG | 0 off, 1 EXP, 2 EXP2, 3 LINEAR | Mesa radeon_reg.h, radeon_state.c; 7189 D3D trace |
| 10 | RNG_BASED_FOG | Fog by distance from the eye, not depth | Mesa radeon_reg.h; whitepaper; model |
| 11 | LIGHT_TWOSIDE | Two-sided lighting: a back-facing triangle is lit with −N, the same material | Mesa radeon_state.c; GL 1.2.1 §2.13.1; model |
| [14:12] | BLEND_OP_COUNT | Blend operations: the matrices blended less one | Mesa radeon_reg.h; XP 6.13.3276 D3D trace |
| 15 | (none) | No name; both ATI Direct3D drivers set it on every draw | 7189 D3D and XP in-box traces |
| 16, 17 | POSITION_BLEND_OP_ENABLE, NORMAL_BLEND_OP_ENABLE | Blend positions, normals | Mesa radeon_reg.h |
| [21:18] | VERTEX_BLEND_SRC_0–3 | Bit n: matrix n takes the secondary position and normal (XY1, Z1, W1, NORM1), else the primary | Mesa radeon_reg.h; both ATI Direct3D drivers' tweening traces |
| 22 | VERTEX_BLEND_WGT_MINUS_ONE | The last matrix's share is one less the weights; both ATI Direct3D drivers set it | Mesa radeon_reg.h; traces; Direct3D's blend rule |
| 28 | CULL_FRONT_IS_CCW | 0 clockwise, 1 counter-clockwise front faces | Mesa radeon_reg.h, radeon_state.c |
| 29, 30 | CULL_FRONT, CULL_BACK | Drop front or back triangles, by their winding in clip space (y up) | Mesa radeon_state.c |
| 31 | FORCE_W_TO_ONE | Name only; both ATI Direct3D drivers set it | Mesa radeon_reg.h; traces |

Traced values:

| Driver | Values | Meaning |
| --- | --- | --- |
| Mesa 7.7.1 | 30000001h, 10000001h | Clip-space planes, CCW front, CULL_FRONT on or off |
| 7189 GL | 10000000h | CCW front only: no IN_CLIP_SPACE, no planes, no culling |
| 7189 D3D | 80408301h (fogged), 80408001h, 00408001h | IN_CLIP_SPACE, LINEAR fog or none, bits 15, 22, 31 |
| XP in-box | 80408001h, 00408001h | As 7189 D3D, no fog |
| XP 6.13.3276 D3D | 80439001h, 8043A001h, 8043B001h | 1, 2 and 3 blend operations, positions and normals blended |
| XP 6.13.3276, 7189 D3D | 80479001h | Tweening: 1 blend operation, VERTEX_BLEND_SRC_0 |

The model reads UCP_ENABLE, TCL_FOG, RNG_BASED_FOG, BLEND_OP_COUNT, both BLEND_OP_ENABLEs, VERTEX_BLEND_SRC and
WGT_MINUS_ONE.

### SE_TCL_TEXTURE_PROC_CTL (2268h)

| Bits | Field | Meaning | Source |
| --- | --- | --- | --- |
| [3:0] | TEXGEN_TEXMAT_0–3_ENABLE | Unit n's coordinate is computed by the TCL | Mesa radeon_reg.h |
| [7:4] | TEXMAT_0–3_ENABLE | Unit n's coordinate is multiplied by its TEXMAT slot | Mesa radeon_reg.h |
| [19:16], [23:20], [27:24], [31:28] | TEXGEN_0–3_INPUT | 0–3 TEXCOORD_n, 4 OBJ, 5 EYE, 6 EYE_NORMAL, 7 EYE_REFLECT, 8 EYE_NORMALIZED | Mesa radeon_reg.h |

Traced values:

| Value | Meaning | Driver |
| --- | --- | --- |
| 0, 00100000h | No texgen; the second sets TEXGEN_1_INPUT = TEXCOORD_1 with no enables, which changes nothing | 7189 GL, 7189 D3D, XP in-box |
| 00060011h | Unit 0 from EYE_NORMAL times TEXMAT_0 (identity): Direct3D's camera-space normal | XP 6.13.3276 D3D |
| 00070011h | Unit 0 from EYE_REFLECT times TEXMAT_0 (identity): Direct3D's camera-space reflection vector | XP 6.13.3276 D3D |

The 6.13.3276 values come from a probe that draws a cube map with each Direct3D texgen mode (`TCI_CAMERASPACENORMAL`,
`TCI_CAMERASPACEREFLECTIONVECTOR`, `TTFF_COUNT3`), with LIGHT_MODEL_CTL 0020020Ch (local viewer, normals normalised,
lighting off). The model computes the set as [Texture coordinates](#texture-coordinates) says.

### SE_TCL_LIGHT_MODEL_CTL (226Ch)

| Bits | Field | Meaning | Source |
| --- | --- | --- | --- |
| 0 | LIGHTING_ENABLE | Light the vertex | Mesa radeon_reg.h; model |
| 1 | LIGHT_IN_MODELSPACE | Light in object space: position and normal as fetched | Mesa radeon_state.c update_light: set when GL needs no eye coordinates, the lights then in object space |
| 2 | LOCAL_VIEWER | View vector from the vertex to the eye, not VS_EYE_VECTOR | Mesa radeon_state.c; model |
| 3 | NORMALIZE_NORMALS | Normalise the transformed normal | Mesa radeon_state.c; model |
| 4 | RESCALE_NORMALS | Scale the normal by VS_EYE_VECTOR.w, before NORMALIZE_NORMALS | Mesa radeon_state.c update_light (EYE_RESCALE_FACTOR); GL 1.2.1 §2.10.3 |
| 5 | SPECULAR_LIGHTS | Compute specular terms | Mesa radeon_state_init.c; model |
| 6 | DIFFUSE_SPECULAR_COMBINE | Add specular into diffuse; output specular 0 | Mesa radeon_state.c; model |
| 7 | LIGHT_ALPHA | Name only | Mesa radeon_reg.h |
| 8 | LOCAL_LIGHT_VEC_GL | Name only; Mesa and the 7189 GL driver set it, the Direct3D drivers never do | Mesa radeon_state_init.c; traces |
| 9 | LIGHT_NO_NORMAL_AMBIENT_ONLY | Name only; both ATI Direct3D drivers always set it | Mesa radeon_reg.h; traces |
| [17:16] | EMISSIVE_SOURCE | 0 STATE_PREMULT, 1 STATE_MULT, 2 VERTEX_DIFFUSE, 3 VERTEX_SPECULAR | Mesa radeon_reg.h |
| [19:18], [21:20], [23:22] | AMBIENT, DIFFUSE, SPECULAR_SOURCE | As EMISSIVE_SOURCE | Mesa radeon_reg.h |

Traced values:

| Driver | Values |
| --- | --- |
| Mesa init | 00550160h: SPECULAR_LIGHTS, DIFFUSE_SPECULAR_COMBINE, LOCAL_LIGHT_VEC_GL, all sources MULT (Mesa radeon_state_init.c) |
| Mesa 7.7.1 | 00550162h: lighting off, model space (trace) |
| 7189 GL | 00000140h: lighting off, COMBINE, LOCAL_LIGHT_VEC_GL, sources PREMULT (trace) |
| 7189 D3D | 0000020Dh lit (lighting, local viewer, normalise, bit 9, PREMULT); 0000020Ch unlit; 00000225h lit with specular (trace) |
| XP in-box | 00000205h; 00000225h; 00E90205h (emissive MULT, ambient and diffuse VERTEX_DIFFUSE, specular VERTEX_SPECULAR); 00290205h (trace) |

### SE_TCL_PER_LIGHT_CTL_0–3 (2270h–227Ch)

Register k holds light 2k in [7:0] and light 2k + 1 in [23:16] (Mesa radeon_reg.h).

| Bit (light 2k / 2k+1) | Field | Meaning | Source |
| --- | --- | --- | --- |
| 0 / 16 | ENABLE | Light on | Mesa radeon_state.c; model |
| 1 / 17 | ENABLE_AMBIENT | Add the light's ambient colour | Mesa; model |
| 2 / 18 | ENABLE_SPECULAR | Add the light's specular term | Mesa; model |
| 3 / 19 | IS_LOCAL | Positional light (Mesa: position w ≠ 0) | Mesa radeon_state.c; model |
| 4 / 20 | IS_SPOT | Spot cone (Mesa: cutoff ≠ 180°) | Mesa radeon_state.c; model |
| 5 / 21 | DUAL_CONE | With IS_SPOT, Direct3D's two cones on the cutoff scalar and DCD ([Lighting](#lighting)); ATI's Direct3D drivers set it on every light, and without IS_SPOT it changes nothing | Mesa radeon_reg.h; light probe traces and frames |
| 6 / 22 | ENABLE_RANGE_ATTEN | Attenuate by 1/(c + l·d + q·d²), (q, l, c) at octword 104 + i | Mesa radeon_state.c radeonLightfv, radeon_context.h |
| 7 / 23 | CONSTANT_RANGE_ATTEN | Attenuate by scalar 40 + i, 1/c; Mesa sets it for a constant term alone | Mesa radeon_state.c radeonLightfv, radeon_context.h |

Mesa sets bits 0–2 together on glEnable(GL_LIGHTi). Both ATI Direct3D drivers write 27h for an enabled directional light
and 26h for a disabled one (7189 D3D, XP in-box traces). For a point light they write EFh with a constant attenuation
alone and 6Fh with a linear or quadratic term, for a spot FFh and 7Fh; bit 7 can stay set from a slot's last local
light (A7h on a directional one). They give the enabled lights hardware slots of their own, not Direct3D's indices:
light 3 alone went to slot 0, lights 1 and 2 to slots 2 and 3 (light probe traces). The 7189 GL driver writes 0
(trace).

### 2280h and SE_TCL_STATE_FLUSH (2284h)

`2280h` has no name in Mesa, Linux or xf86, Mesa never writes it, and neither do the 7189 and XP in-box drivers (Linux
reg_srcs/r100; traces).

Mesa and the Linux UMS path write `STATE_FLUSH = 0` before every vector upload and never before scalar uploads (Mesa
radeon_state_init.c, Linux radeon_state.c). The 7189 D3D driver writes it once before each group of matrix uploads,
not before its light, ambient or fog uploads. The 7189 GL and XP in-box drivers never write it (traces) and load
matrices right before their draws, so the model treats it as storage: a draw reads the memories as they stand at its
packet (tcl_state_flush_tests).

### Registers outside the block

| Register | Bits | Role for the TCL | Source |
| --- | --- | --- | --- |
| VF_CNTL (draw packet, `SE_VF_CNTL` `MMIO 2084h`) | 9 | TCL_ENABLE, see [3D](ati-radeon-3d.md) | Mesa radeon_reg.h |
| `SE_CNTL_STATUS` `MMIO 2140h` | [1:0] | VC swap: 0 none, 1 16-bit, 2 32-bit | Mesa radeon_reg.h |
| | 8 | TCL_BYPASS | Mesa radeon_reg.h; Catalyst 6.2 and 6.11 write 100h on the 7000; Mesa and xf86 write 0 on the R100; the 7189 GL and XP in-box drivers only read it (0) |
| `SE_COORD_FMT` `MMIO 1C50h` | 16 | W0_IS_NOT_1_OVER_W0: setup divides by W; every TCL driver sets it | Mesa radeon_tcl.c; traces |
| | 0, 1 | XY/Z_PRE_MULT_1_OVER_W0: clear for TCL draws | Mesa radeon_tcl.c |
| | 26 | TEX1_W_ROUTING_USE_Q1: Mesa and 7189 GL set it; the Direct3D drivers do not | Mesa; traces |
| `SE_CNTL` `MMIO 1C4Ch` | 24, 25 | VPORT_XY_XFORM_ENABLE, VPORT_Z_XFORM_ENABLE: on for TCL draws | Mesa radeon_state_init.c; traces |
| `SE_VPORT_*` `MMIO 1D98h`–`1DACh` | float32 | X, Y, Z scale and offset | [3D](ati-radeon-3d.md) |
| `PP_FOG_COLOR` `MMIO 1C18h` | [26:25] | Fog source; 3 (spec alpha) reads the TCL's fog | Mesa radeon_reg.h; 7189 D3D writes 06B0B0B0h |
| `PLL_PWRMGT_CNTL` `PLL 15h` | 20 | TCL_BYPASS_DISABLE: 0 enables power management of TCL_SCLK, 1 disables it | M6 RRG p. 2-31 to 2-32 |
| | 21 | TCL_CLOCK_ACTIVE_RD (R): 1 while TCL_SCLK runs | M6 RRG p. 2-32 |

The Linux kernel sets `PLL 15h` bit 20 on RV200 and RV250 before revision A13 (Linux radeon_clocks.c). The model
reads bit 21 as 1 while bit 20 is set on the R100, and 0 otherwise and on the RV100, which has no TCL
(`pll_pwrmgt_tests`).

## Vector and scalar memory

### Vector memory

Octword addresses and names come from Mesa radeon_reg.h. Vectors are (x, y, z, w) float32.

| Octword | Name | Contents | Source |
| --- | --- | --- | --- |
| 4n + i (n 0–15, i 0–3) | VS_MATRIX_n | Row i of matrix slot n | Mesa radeon_reg.h, radeon_state.c |
| 64 + i (i 0–7) | VS_LIGHT_AMBIENT | Light i ambient RGBA | Mesa radeon_state.c |
| 72 + i | VS_LIGHT_DIFFUSE | Light i diffuse RGBA | same |
| 80 + i | VS_LIGHT_SPECULAR | Light i specular RGBA | same |
| 88 + i | VS_LIGHT_DIRPOS | Infinite: unit vector towards the light, w 0; local: position (x, y, z, w) | Mesa radeon_state.c; the Direct3D drivers the same: a directional light's direction negated and normalised, a point or spot light's eye-space position with w 1 (light probe traces) |
| 96 + i | VS_LIGHT_HWVSPOT | Infinite: half vector, w 0; local: negated spot direction, w 0 | Mesa radeon_state.c; the Direct3D drivers the same, the half vector normalize(L + (0, 0, −1)) without LOCAL_VIEWER (light probe traces) |
| 104 + i | VS_LIGHT_ATTENUATION | (quadratic, linear, constant, 0) | Mesa radeon_context.h |
| 112–115 | VS_MATRIX_EYE2CLIP | Projection; Mesa never writes it, both ATI Direct3D drivers do | Mesa radeon_reg.h; traces |
| 116 + p (p 0–5) | VS_UCP | User clip plane p | Mesa radeon_state.c |
| 122 | VS_GLOBAL_AMBIENT | Scene ambient RGBA | Mesa radeon_state.c |
| 123 | VS_FOG_PARAM | (R, C, D, pad); only C and D are written | Mesa radeon_state.c |
| 124 | VS_EYE_VECTOR | (viewer direction x, y, z, normal rescale factor) | Mesa radeon_state.c |

Mesa's `_VP_inf_norm` and `_h_inf_norm` (DIRPOS and HWVSPOT of an infinite light) are read as unit vectors from Mesa core
naming; Mesa core is not part of the r100 driver (inferred). Mesa writes VS_EYE_VECTOR as `(EyeZDir.x, EyeZDir.y,
-EyeZDir.z, _ModelViewInvScale)`.

Matrix slots per driver:

| Driver | SELECT_0 | SELECT_1 | MODELVIEW_0 | IT_MODELVIEW_0 | MODELPROJECT_0 | TEXMAT_0–2 | Also writes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Mesa (init) | 00020001h | 05430000h | slot 1 (4) | slot 2 (8) | slot 0 (0) | slots 3–5 | |
| 7189 GL | EB85FC96h | 3210DA74h | slot 6 (24) | slot 5 (20) | slot 4 (16) | slots 0–2 | identity at 0 and 4 |
| 7189 D3D | 76543210h | FEDCBA98h | slot 0 (0) | slot 4 (16) | slot 8 (32) | slots C–E | projection at 112 |
| XP in-box | BA987654h | 3210FEDCh | slot 4 (16) | slot 8 (32) | slot C (48) | slots 0–2 | projection at 112 |

Sources: Mesa radeon_state.h and radeon_state_init.c; the traces. Mesa writes every slot as rows: `upload_matrix`
transposes GL's column-major order and the inverse-transpose goes up as a plain copy of the inverse. The Direct3D
drivers' IT_MODELVIEW is the inverse transpose of the full 4x4 modelview: rows 0–2 are (R, 0) and row 3 is
`(-Rᵀt, 1)` (7189 D3D trace).

### Scalar memory

| Dword | Name | Contents | Source |
| --- | --- | --- | --- |
| 0 + i | SS_LIGHT_DCD | Dual cone offset: a Direct3D spot's −cos(φ/2) / (cos(θ/2) − cos(φ/2)), else 0; Mesa never writes it | Mesa radeon_reg.h; light probe traces |
| 8 + i | SS_LIGHT_SPOT_EXPONENT | Spot exponent; Direct3D's falloff | Mesa radeon_state.c; light probe traces |
| 16 + i | SS_LIGHT_SPOT_CUTOFF | cos(cutoff angle); under DUAL_CONE a Direct3D spot's 1 / (cos(θ/2) − cos(φ/2)) | Mesa radeon_state.c; light probe traces |
| 24 + i | SS_LIGHT_SPECULAR_THRESH | Mesa: never written; Direct3D drivers: 512^(−1/P) for shininess P (0.4585, 3EEAC0C7h, for 8), 0 with specular off | Mesa; traces |
| 32 + i | SS_LIGHT_RANGE_CUTOFF | Squared distance a local light reaches. Mesa: FLT_MAX; Direct3D drivers: the range squared, or the squared distance where the attenuation falls to 1/255 if nearer; 0 for directional lights | Mesa radeon_state_init.c; traces |
| 40 + i | (no name) | 1/constant attenuation, FLT_MAX when the constant is 0 | Mesa radeon_state.c |
| 48 | SS_VERT_GUARD_CLIP_ADJ | Guard band, y, cut | Mesa radeon_reg.h |
| 49 | SS_VERT_GUARD_DISCARD_ADJ | Guard band, y, discard | same |
| 50 | SS_HORZ_GUARD_CLIP_ADJ | Guard band, x, cut | same |
| 51 | SS_HORZ_GUARD_DISCARD_ADJ | Guard band, x, discard | same |
| 60 | SS_SHININESS | Specular exponent; register `2250h` reaches the same word | Mesa radeon_reg.h; 7189 D3D trace |

Mesa writes 1.0 to scalars 48–51 (Mesa radeon_state_init.c), as do the 7189 GL driver and Mesa 7.7.1 (traces). The
Direct3D drivers write the guard band described under [Clipping](#clipping-and-the-guard-band).

0.4585 is 512^(-1/8), the N·H below which (N·H)^8 drops under 1/512; the light probe traces show 512^(−1/P) for P 8, 10
and 12 on both Direct3D drivers. That fits a specular cut-off threshold, but no source says so (inferred). The range
cutoff with attenuation (0.3, 0.4, 0.5) and range 100 is 491.66, where 0.3 + 0.4d + 0.5d² = 255 (traces).

### Size and wrap

The open drivers use vector addresses up to 124 and scalar addresses up to 60 on R100. Only R200 uses scalars from 100h,
through the SCALARS2 command (Linux radeon_state.c). Mesa's command-stream checker sizes both memories at 512 entries
(Mesa radeon_sanity.c). The model holds 512 of each and wraps addresses modulo 512 (model).

### Light block

Per light i, Mesa and the Direct3D drivers write the same layout with stride 8:

| Upload | Vector (start, stride, dwords) | Scalar (start, stride, dwords) | Source |
| --- | --- | --- | --- |
| Mesa | (64 + i, 8, 24): ambient, diffuse, specular, DIRPOS, HWVSPOT, ATTENUATION | (i, 8, 6): DCD, spot exponent, spot cutoff, threshold, range cutoff, 1/c | Mesa radeon_state_init.c |
| 7189 D3D, XP in-box | (64 + i, 8, 12) then (88 + i, 8, 11) | (i, 8, 1), (8 + i, 8, 1), (16 + i, 8, 1), (24 + i, 8, 3) | traces |

## Arithmetic

### Input vertex

The format dword uses the `SE_VTX_FMT` bits of the [OUTPUT_VTX_FMT table](#se_tcl_output_vtx_fmt-2254h). Fetch,
strides and packets are in [3D](ati-radeon-3d.md). The fields the TCL uses:

| Field | Dwords | TCL use | Absent (model) |
| --- | --- | --- | --- |
| X, Y | 2 | Position | always present |
| Z (bit 31) | 1 | Position | 0 |
| W0 (bit 0) | 1 | Position w | 1 (Mesa pads missing w with 1) |
| NORM0 (bit 18) | 3 | Lighting normal | 0 |
| FPCOLOR, FPALPHA (1, 2) | 3, 1 | Vertex diffuse source | opaque white |
| PKCOLOR (3) | 1 | Vertex diffuse source; passed when COMPUTE_DIFFUSE is clear | opaque white |
| FPSPEC, FPFOG, PKSPEC (4, 5, 6) | 3, 1, 1 | Vertex specular source; passed when COMPUTE_SPECULAR is clear | 0 |
| STn, Qn | 2, 1 | Texture set n, routed by OUTPUT_VTX_SEL | Q 1 |
| WEIGHT_COUNT ([17:15]) | 0–7 | Blend weights | the last weights a vertex carried (traces) |
| XY1, Z1, W1, NORM1 | 2, 1, 1, 3 | Secondary position and normal, for VERTEX_BLEND_SRC | 0; W1 1 |

Dword order is X, Y, Z, W0, the weights, NORM0, FPCOLOR, FPALPHA, PKCOLOR, FPSPEC, FPFOG, PKSPEC, then ST0, Q0, ST1,
Q1, ST2, Q2, ST3, Q3, then XY1, Z1, W1, NORM1. This is not bit order: Z (bit 31) comes before W0 (bit 0), and NORM0
before the colours (Mesa radeon_maos_vbtmp.h; model). The weights follow Z (XP 6.13.3276 D3D trace); their place after
W0 is inferred. The secondary inputs follow the colours, and NORM1 is three dwords: both Direct3D drivers' tween draws
load one array of X, Y, Z, NORM0, PKCOLOR (7 dwords) and one of XY1, Z1, NORM1 (6 dwords); their place after the
texture sets is inferred. Traced TCL input formats:

| Format | Fields | Driver |
| --- | --- | --- |
| 80000088h, 80000188h | Z, PKCOLOR, ST0 (+ST1) | 7189 GL, Mesa 7.7.1 |
| 80000008h | Z, PKCOLOR | Mesa 7.7.1 |
| 00000086h, 80000086h | FPCOLOR, FPALPHA, ST0 (± Z) | 7189 GL (394 draws, VF_CNTL 3E6h and 3E4h) |
| 80040088h, 80040080h, 80040180h | Z, NORM0, ST0 (+PKCOLOR or +ST1) | 7189 D3D, XP in-box (80040080h) |
| 80000080h, 80000088h, 80000008h | Z, ST0 and/or PKCOLOR | 7189 D3D |
| 80008008h, 80010008h, 80018008h | Z, 1–3 weights, PKCOLOR | XP 6.13.3276 D3D, vertex blending |
| 80048000h | Z, 1 weight, NORM0 | XP 6.13.3276 D3D, lit vertex blending |
| D8040008h | Z, NORM0, PKCOLOR, XY1, Z1, NORM1 | XP 6.13.3276 and 7189 D3D, tweening |
| 00008000h | 1 weight, no Z | XP 6.13.3276 and 7189 D3D: the tween factor's draw |

### Transform

With p = (x, y, z, w) and slot numbers from MATRIX_SELECT (model, after Mesa's row layout):

```
clip[i] = Σn sn Σj V[4·MODELPROJECT_n + i][j] · pn[j]     i = 0..3
eye[i]  = Σn sn Σj V[4·MODELVIEW_n + i][j]    · pn[j]     i = 0..2
n'[i]   = Σn sn Σj V[4·IT_MODELVIEW_n + i][j] · nn[j]     i, j = 0..2
```

n runs over the matrices blended, sn their shares ([Vertex blending](#vertex-blending)); unblended, n is 0 alone and
s0 is 1. pn and nn are the primary p and n, or the secondary (XY1, Z1, W1) and NORM1 when VERTEX_BLEND_SRC_n is set.

Under LIGHT_IN_MODELSPACE the lighting position and normal are p and n as fetched: Mesa sets it when GL needs no eye
coordinates, and then gives the lights in object space (Mesa radeon_state.c update_light; tcl_light_space_tests).
RESCALE_NORMALS multiplies n' by `V[124].w`, Mesa's EYE_RESCALE_FACTOR, then NORMALIZE_NORMALS scales n' to unit
length, GL's order (Mesa radeon_state.c; GL 1.2.1 §2.10.3; tcl_rescale_tests). Mesa sets RESCALE as GL's
GL_RESCALE_NORMAL when it lights in eye space and inverts it in model space (Mesa radeon_state.c).

### Lighting

GL 1.2.1 §2.13.1 on Mesa's layout (model; Mesa radeon_state.c). With P and N the lighting position and normal, for each
light i whose ENABLE is set:

```
infinite light:  L = DIRPOS.xyz                         w_i = 1
local light:     L = normalize(DIRPOS.xyz - P), d = |DIRPOS.xyz - P|
                 w_i = 0 if d² > scalar[32+i]            (RANGE_CUTOFF)
                 w_i = scalar[40+i]                      with CONSTANT_RANGE_ATTEN
                     = 1 / (c + l·d + q·d²)              with ENABLE_RANGE_ATTEN   (c, l, q from octword 104+i)
                 IS_SPOT, S = HWVSPOT.xyz:  w_i = 0 if L·S < scalar[16+i],
                                            else w_i · max(L·S, 0)^scalar[8+i]
                 IS_SPOT and DUAL_CONE:     t = L·S · scalar[16+i] + scalar[i]
                                            w_i = 0 if t ≤ 0, else w_i · min(t, 1)^scalar[8+i]
V = normalize(-P) with LOCAL_VIEWER, else normalize(-VS_EYE_VECTOR.xyz)
H = HWVSPOT.xyz for an infinite light without LOCAL_VIEWER, else normalize(L + V)

ambient  = VS_GLOBAL_AMBIENT.rgb + Σ w_i · AMBIENT_i                [ENABLE_AMBIENT]
diffuse  = Σ w_i · (N·L) · DIFFUSE_i                                 [N·L > 0]
specular = Σ w_i · (N·H)^s · SPECULAR_i       [N·L > 0, N·H > 0, SPECULAR_LIGHTS, ENABLE_SPECULAR]
s        = scalar 60 (SHININESS)

out.diffuse.rgb  = f_E + ambient · f_A + diffuse · f_D
out.specular.rgb = specular · f_S
DIFFUSE_SPECULAR_COMBINE: out.diffuse.rgb += out.specular.rgb; out.specular.rgb = 0
out.diffuse.a    = VS_GLOBAL_AMBIENT.a if the diffuse source is STATE_PREMULT, else f_D.a
each channel clamped to [0, 1], times 255
```

| Source value | f_E | f_A, f_D, f_S | Source |
| --- | --- | --- | --- |
| 0 STATE_PREMULT | 0 | 1 | Mesa radeon_state.c: under PREMULT for emissive and ambient, global ambient is emission + model ambient × material ambient |
| 1 STATE_MULT | material emissive (`2210h`) | material ambient, diffuse, specular | Mesa radeon_state.c (inferred) |
| 2 VERTEX_DIFFUSE | input diffuse / 255 | input diffuse / 255 | Mesa colour material; model |
| 3 VERTEX_SPECULAR | input specular / 255 | input specular / 255 | name; model |

- Lighting runs only with LIGHTING_ENABLE and COMPUTE_DIFFUSE or COMPUTE_SPECULAR (model).
- DUAL_CONE gives Direct3D 7's spot factor: with the cutoff 1 / (cos(θ/2) − cos(φ/2)) and DCD −cos(φ/2) times that, t
  is (ρ − cos(φ/2)) / (cos(θ/2) − cos(φ/2)), 1 inside the inner cone, 0 outside the outer one, to the falloff between
  (DirectX 7.0 SDK, "Mathematics of Direct3D Lighting"; the meaning read from the light probe traces' values, inferred).
  For θ = φ the drivers write a cutoff near 294077 for a hard edge. RANGE_CUTOFF holds Direct3D's range squared, so a
  local light lights nothing past its range, its ambient too, as Direct3D's attenuation of 0 there.
- The light probe checks the whole equation on 4.13.7189 and 6.13.3276: each cell's inner vertices as Direct3D 7 lights
  them, within 1.5 565 levels, for directional, point and spot lights, ambient, emissive, specular with and without a
  local viewer, a moved view and up to eight lights ([Validation](ati-radeon-validation.md)).
- The output diffuse colour is replaced only under COMPUTE_DIFFUSE (model).
- ATI's Direct3D drivers premultiply. The 7189 D3D trace has light diffuse colours up to 3.5 and all sources PREMULT.
  The model does not clamp light colours before the sum.
- Specular is gated by N·L > 0, as GL 1.2.1 eq. (2.2) gates it: f_i = 1 where n ⊙ VP ≠ 0, with d1 ⊙ d2 = max(d1·d2, 0).
- Under LIGHT_TWOSIDE each vertex is lit twice, with N and with −N (GL 1.2.1 §2.13.1). A triangle facing back takes the
  second colours, before it is cut; points and lines take the first. Its facing is the TCL culling's: the clip-space
  winding against CULL_FRONT_IS_CCW. Mesa keeps the TCL for two-sided lighting only while the front and back materials
  match (radeon_state.c check_twoside_fallback), so there is one material.

### Fog

From TCL_FOG, the eye position P_eye (always through MODELVIEW_0) and `VS_FOG_PARAM` = (R, C, D, pad) (model; Mesa
radeon_state.c):

```
d = |P_eye|                         with RNG_BASED_FOG
  = P_eye · VS_EYE_VECTOR.xyz       otherwise
f = clamp(C + D·d)       LINEAR (3)
  = clamp(exp(D·d))      EXP    (1)
  = clamp(exp(D·d²))     EXP2   (2)
```

| Program | C | D | Source |
| --- | --- | --- | --- |
| GL LINEAR, start s, end e | e / (e − s); 1 if s = e | −1 / (e − s); 1 if s = e | Mesa radeon_state.c |
| GL EXP, density ρ | 0 | −ρ | Mesa radeon_state.c |
| GL EXP2 | 0 | −ρ² | Mesa radeon_state.c |
| 7189 D3D, 3DMark 2000 Game 1 | 3 (40400000h) | −1/150 (BBDA740Eh) | 7189 D3D trace: linear fog from 300 to 450 |

- f goes to the output specular alpha (× 255) when COMPUTE_SPECULAR is set. It is 1 when TCL_FOG is 0 (model).
- `PP_FOG_COLOR` source 3 reads that alpha. The pixel becomes `src·f + fog·(1 − f)` (ATI Radeon SDK, Fog.html).
  Mesa leaves the source at 0 with FOG_VERTEX and calls the select unused for vertex fog (Mesa radeon_state_init.c);
  the pixel side is in [3D](ati-radeon-3d.md).
- Mesa's comment says its signs are "opposite" to ATI's DDK. The 7189 D3D driver uses the same signs as Mesa (trace).
- Mesa keeps LIGHTING_ENABLE on to get fog and calls that "Bizzare" (Mesa radeon_state.c). The 7189 D3D driver fogs with
  lighting off: LIGHT_MODEL_CTL 20Ch, OUTPUT_VTX_SEL 5 (trace). The model follows the trace and computes fog without
  lighting.
- d uses VS_EYE_VECTOR's xyz as given. Mesa's vector is `(0, 0, −1)` in GL eye space (inferred from `EyeZDir`). The
  Direct3D drivers write `(0, 0, 1, 0)` (traces). Either way d is the positive depth in front of the eye.

### Texture coordinates

Output set n takes input set `OUTPUT_VTX_SEL[19+4n:16+4n]`, or with 8–11 computed set k (Mesa radeon_reg.h). Computed
set k, with TEXGEN_TEXMAT_k_ENABLE, is an input vector times the rows of the TEXMAT_k slot under TEXMAT_k_ENABLE; its
first three components are S, T and Q (Mesa). The input vectors, in eye space as lighting takes it:

| TEXGEN_k_INPUT | Vector | Source |
| --- | --- | --- |
| 0–3 TEXCOORD_n | Input set n: (S, T, Q, 1) | Mesa; the 1 inferred |
| 4 OBJ | The position as given, (x, y, z, w) | Mesa radeon_texstate.c radeon_validate_texgen (OBJECT_LINEAR) |
| 5 EYE | MODELVIEW_0 × position | Mesa radeon_texstate.c radeon_validate_texgen (EYE_LINEAR) |
| 6 EYE_NORMAL | The normal, rescaled and normalised as for lighting, and 1 | Mesa; XP 6.13.3276 trace |
| 7 EYE_REFLECT | u − 2 (u·n) n and 1, u the unit vector from the eye to the vertex (LOCAL_VIEWER), else along VS_EYE_VECTOR | XP 6.13.3276 trace (identity TEXMAT for Direct3D's reflection vector) |
| 8 EYE_NORMALIZED | u and 1 | name; inferred |

Without TEXGEN_TEXMAT_k_ENABLE the model passes input set k (Mesa only selects a computed set with it). The XP driver
draws Direct3D's reflection vector with an identity TEXMAT, so EYE_REFLECT is Direct3D's reflection, the same formula
as GL's; Mesa's diag(−1, −1, −1, 1) below is then a sign flip (not checked on hardware). Mesa's use of the TCL's texgen
(Mesa radeon_texstate.c, radeon_state.c):

| GL setup | TEXGEN_n_INPUT | TEXGEN_TEXMAT_n | TEXMAT_n | TEXMAT slot rows |
| --- | --- | --- | --- | --- |
| Identity texture matrix, no texgen | TEXCOORD_n | 0 | 0 | none |
| Texture matrix, no texgen | TEXCOORD_n | 1 | 1 | texture matrix |
| OBJECT_LINEAR | OBJ | 1 | 1 | object planes S, T, R, Q × texture matrix |
| EYE_LINEAR | EYE | 1 | 1 | eye planes × texture matrix |
| REFLECTION_MAP | EYE_REFLECT | 1 | 1 | diag(−1, −1, −1, 1) (Mesa: "unknown if this is needed/correct") |
| NORMAL_MAP | EYE_NORMAL | 1 | if not identity | texture matrix |
| SPHERE_MAP, mixed modes | software fallback | | | |

- Mesa writes a texture matrix in one of three row orders (Mesa radeon_state.c).
  - 3D and cube targets: rows 0, 1, 2, 3.
  - Other targets: rows 0, 1, 3, 2.
  - Four coordinates sent without texgen: columns 2 and 3 swapped as well.
- Mesa's comment says only three coordinates can be submitted, so q moves to the third output.
- The ATI Radeon SDK claims all Direct3D and OpenGL texgen modes (TexGen.html). The Catalyst 6.5 caps dump lists sphere
  mapping as unsupported (vgamuseum radeon7200.txt).

### Clipping and the guard band

The model computes an outcode per vertex against these planes, in this order. A vertex on a plane is inside
(`src/video/ati/vid_ati_radeon_tcl.c`, `src/video/gfx3d/gfx3d_clip.c`):

| Planes | Inside when | Kind | Source |
| --- | --- | --- | --- |
| 0, 1 | −HD·w ≤ x ≤ HD·w, HD = scalar 51 | discard | Mesa radeon_reg.h names; R5xx VAP_GB_HORZ_DISC_ADJ (hint) |
| 2, 3 | −VD·w ≤ y ≤ VD·w, VD = scalar 49 | discard | same, VAP_GB_VERT_DISC_ADJ |
| 4, 5 | −HC·w ≤ x ≤ HC·w, HC = scalar 50 | cut | same, VAP_GB_HORZ_CLIP_ADJ |
| 6, 7 | −VC·w ≤ y ≤ VC·w, VC = scalar 48 | cut | same, VAP_GB_VERT_CLIP_ADJ |
| 8, 9 | −w ≤ z ≤ w | cut | GL 1.2.1 §2.11, which Mesa's hardware-clipped TCL draws need; every traced viewport maps [−1, 1] to depth [0, 1] |
| 10–15 | U_p · (x, y, z, w) ≥ 0, U_p = octword 116 + p, UCP_ENABLE_p; the fetched position under UCP_IN_MODEL_SPACE | cut | Mesa radeon_state.c (clip-space planes); radeon_reg.h (name) |

A primitive (point, line or triangle) is handled in three ways (model):

1. If every vertex lies outside one common plane, it is dropped.
2. Otherwise, if any vertex lies outside a cut plane (4–15), it is cut against the cut planes only. Triangles use
   Sutherland–Hodgman and lines Liang–Barsky. The pieces are shaded by the original provoking vertex.
3. Otherwise it is drawn whole, and the setup engine's scissor trims it.

Under UCP_IN_MODEL_SPACE the user planes test the vertex as fetched (x, y, z and W0 or 1), the primary position when
blending, before any matrix (inferred from the bit's name). A primitive is cut by them first, then by the clip-space
planes.

Rectangle lists (primitive 8) are never cut or dropped. AMD's R5xx guide says its VAP_GB_* registers are 1.0 for no
guard band (AMD R5xx Acceleration 7.4.12–13, a later chip, used as a hint). Mesa writes 1.0. The ATI Direct3D drivers
write a 256-pixel band (traces):

```
CLIP_ADJ    = 1 + 256 / half-viewport (pixels)       DISCARD_ADJ = 1.0
1024x768:   HC = 1 + 256/512 = 1.5,     VC = 1 + 256/384 = 1.66667    (7189 D3D)
800x600:    HC = 1.64,                  VC = 1.85333                   (XP in-box)
640x480:    HC = 1.8,                   VC = 2.06667                   (XP in-box)
```

The Catalyst 6.5 caps report "guard band" as unsupported (vgamuseum radeon7200.txt). That cap concerns Direct3D's
pre-transformed vertices (inferred), not this internal band.

Mesa sets TCL CULL_FRONT and CULL_BACK together with SE_CNTL's face culling. CULL_FRONT_IS_CCW follows glFrontFace, but
unlike SE_CNTL it is not inverted for FBOs (Mesa radeon_state.c). The Direct3D drivers leave the TCL cull bits clear
(traces). The model culls a TCL triangle by the sign of the determinant of its vertices' clip-space (x, y, w), positive
counter-clockwise, before it is cut; setup then culls by SE_CNTL as well. With Mesa's settings the two agree.

### Divide and viewport handoff

The TCL passes clip (x, y, z, w). With `SE_COORD_FMT` bit 16 set and bits 0 and 1 clear, setup computes (3D chapter;
model):

```
rhw = 1 / w
x_win = (x · rhw) · VPORT_XSCALE + VPORT_XOFFSET          SE_CNTL bit 24
y_win = (y · rhw) · VPORT_YSCALE + VPORT_YOFFSET
z_win = (z · rhw) · VPORT_ZSCALE + VPORT_ZOFFSET          SE_CNTL bit 25
```

Texture coordinates are also multiplied by rhw unless their PRE_MULT bits are set (see [3D](ati-radeon-3d.md)).

### W and Z conventions

| | GL (Mesa, 7189 GL) | Direct3D (7189 D3D, XP in-box) |
| --- | --- | --- |
| Eye looks down | −z, w_clip = −z_eye | +z, w_clip = z_eye |
| Projection row 2 | GL: z_clip in [−w, w] | Driver writes 2·row2 − row3 of the D3D matrix, so z_clip in [−w, w] too |
| Example projection rows 2, 3 | (0, 0, −1.00391, −8.01566), (0, 0, −1, 0): near 4, far 2048 (7189 GL) | (0, 0, 1.01207, −6.03622), (0, 0, 1, 0): near 3, far 500 (7189 D3D) |
| VS_EYE_VECTOR | (0, 0, −1, scale) (Mesa, inferred) | (0, 0, 1, 0) |
| ZSCALE, ZOFFSET | 0.5, 0.5 for depth range [0, 1]; 0.15, 0.15 for [0, 0.3]; 0, 1 for [1, 1] (7189 GL) | 0.5, 0.5 |
| Y | YSCALE = −h/2 (Mesa; 7189 GL −192 at 384 lines) | YSCALE = −384, YOFFSET = 384 at 768 lines |

A Direct3D row 2 is (0, 0, Q, −Q·zn) with Q = zf/(zf − zn). The hardware row is then (0, 0, 2Q − 1, −2Q·zn). For
zn = 3 and zf = 500, Q = 1.006036, which gives 1.01207 and −6.03622 as traced.

### Vertex blending

The ATI Radeon SDK gives the hardware blend as `Σn bn · MVn · v{0|1}`. Each of four weighted modelview matrices takes
the primary (v0) or secondary (v1) position, and normals use each MVn's inverse transpose (SkinTween.html).

ATI's XP Direct3D driver (6.13.3276) blends on the chip for D3DVBLEND_1WEIGHT to _3WEIGHTS, and the Windows 98 one
(4.13.7189) writes the same values for every draw (VBLEND probe traces):

- World matrix n goes to MODELPROJECT_n (slot 8 + n) and, when lit, MODELVIEW_n and IT_MODELVIEW_n (slots n, 4 + n):
  MATRIX_SELECT_0 76543210h, _1 FEDCBA98h. Unlit, MODELVIEW_1–3 stay zero.
- The application's vertices go as they are, the weights after Z: VTX_FMT 80008008h to 80018008h, 80048000h lit.
- BLEND_OP_COUNT equals WEIGHT_COUNT, with POSITION and NORMAL_BLEND_OP_ENABLE and WGT_MINUS_ONE: UCP_VERT_BLEND_CTL
  80439001h, 8043A001h, 8043B001h.
- D3DVBLEND_DISABLE with weights in the vertices keeps WEIGHT_COUNT and sets BLEND_OP_COUNT 0 (80408001h).
- VERTEX_BLEND_SRC stays 0 and VS_MATRIX_EYE2CLIP holds the projection.

The model:

- Under POSITION_BLEND_OP_ENABLE a position blends 1 + BLEND_OP_COUNT matrices (at most four), MODELPROJECT_n into
  clip space and MODELVIEW_n into eye space. Under NORMAL_BLEND_OP_ENABLE a normal blends as many IT_MODELVIEW_n.
- Matrix n's share is the vertex's weight n. Under WGT_MINUS_ONE the last matrix's share is one less the others, as
  Direct3D's rule needs; without it, its own weight (inferred).
- Shares that do not sum to one scale w with the rest, so the divide by w cancels them in clip space.

Both drivers tween on the chip too (Direct3D 8 TWEEN probe traces; caps: tweening, four blend matrices, no indexed
blending, eight streams):

- The tween factor t goes first, as the one weight of a TCL draw of six vertices at one point (VTX_FMT 00008000h,
  VF_CNTL 000603B4h, UCP_VERT_BLEND_CTL 80408001h, X and Y 1.0). t is clamped: 1 and 1.5 both go as 0.99999994.
- The tween draw's vertices carry no weight (D8040008h): stream 0 (position, normal, colour) and stream 1 (second
  position and normal) as two arrays. UCP_VERT_BLEND_CTL 80479001h blends two matrices, the first taking the secondary
  input, so the shares are t for POSITION2 and 1 − t for POSITION, Direct3D's rule.
- Both matrices hold the same world-view (MODELVIEW_0/1, IT_MODELVIEW_0/1) and world-view-projection (MODELPROJECT_0/1).

So the chip keeps a vertex's weights for the vertices after it that carry none. The model keeps them per weight from
the last vertex that carried it, across draws, and takes matrix n's input by VERTEX_BLEND_SRC_n.

The Win98 Direct3D driver has registry switches `TclEnableVertexBlend2Optimize` and `TclEnableVertexBlendUseProjMat`
(Rage3D Tweak list).

## Programming sequences

Packets are written as dwords. A PACKET0 header `nnnn0rrrh` writes count n + 1 dwords from register `rrr << 2`.
Header bit 15 (ONE_REG_WR) sends them all to one register. See [CP](ati-radeon-cp.md).

### Port uploads

```
000008A1h 00000000h                 STATE_FLUSH = 0                   (Mesa, 7189 D3D)
00000880h 00SS00AAh                 VECTOR_INDX: start AA, stride SS
00NN8881h d0 ... dNN                VECTOR_DATA, NN+1 dwords, ONE_REG_WR
00000882h 00SS00AAh                 SCALAR_INDX: start AA, stride SS
00NN8883h d0 ... dNN                SCALAR_DATA, NN+1 dwords, ONE_REG_WR
```

### Loading MODELPROJECT

The 7189 GL driver loads Quake III's 2D projection for 512x384 into slot 4 (7189 GL trace):

```
00000880h 00010010h                 VECTOR_INDX: octword 16, stride 1
000F8881h                           16 dwords to VECTOR_DATA
  3B800000h 00000000h 00000000h BF800000h      row 0 ( 1/256,  0,      0, -1)
  00000000h BBAAAAABh 00000000h 3F800000h      row 1 ( 0,     -1/192,  0,  1)
  00000000h 00000000h C0000000h BF800000h      row 2 ( 0,      0,     -2, -1)
  00000000h 00000000h 00000000h 3F800000h      row 3 ( 0,      0,      0,  1)
MATRIX_SELECT_1 = 3210DA74h         MODELPROJECT_0 = slot 4
```

A pixel (x, y, 0) maps to clip (x/256 − 1, 1 − y/192, −1, 1). That lies on the near plane z = −w, which is inside.
Mesa sends the same shape to slot 0 with `VECTOR_INDX = 00010000h`, after `STATE_FLUSH`, and uses `MATRIX_SELECT_1 =
05430000h` (Mesa radeon_state_init.c).

### One directional light

ATI's Direct3D form, light 0, as the 7189 D3D driver sends it before a lit 3DMark 2000 draw (trace):

```
00000882h 0001003Ch   00008883h 41000000h          scalar 60 = 8.0 (shininess)
00000880h 0001007Ah   00038881h 0 0 0 3F800000h    octword 122 global ambient (0, 0, 0, 1)
00000880h 00080040h   000B8881h                    octwords 64, 72, 80, stride 8, 12 dwords
  00000000h 00000000h 00000000h 00000000h          ambient  (0, 0, 0, 0)
  405FF471h 405EE0CEh 402F80C9h 00000000h          diffuse  (3.4993, 3.4825, 2.7422, 0), premultiplied
  3F800000h 3F800000h 3F800000h 00000000h          specular (1, 1, 1, 0)
00000880h 00080058h   000A8881h                    octwords 88, 96, 104, 11 dwords
  3EA122A9h 3F39543Ah 3F1D2865h 00000000h          DIRPOS   (0.3147, 0.7239, 0.6139, 0)
  00000000h 00000000h 00000000h 00000000h          HWVSPOT  0 (LOCAL_VIEWER makes H)
  00000000h 00000000h 00000000h                    ATTENUATION first 3 dwords
00000882h 00080000h   00008883h 00000000h          scalar 0  DCD
00000882h 00080008h   00008883h 00000000h          scalar 8  spot exponent
00000882h 00080010h   00008883h 00000000h          scalar 16 spot cutoff
00000882h 00080018h   00028883h 3EEAC0C7h 0 0      scalars 24, 32, 40: threshold 0.4585, range 0, 1/c 0
0004089Bh 0000020Dh 00270027h 00260026h 00260026h 00260026h
                                                   LIGHT_MODEL_CTL 20Dh; light 0 (and 1) on, 2–7 off
```

Mesa's form is one 24-dword vector write `(64 + i, 8)` and one 6-dword scalar write `(i, 8)` in the
[light block](#light-block) order. It sets PER_LIGHT bits 0–2 (`07h`) for an enabled infinite light and keeps
LIGHT_MODEL_CTL's SPECULAR_LIGHTS, COMBINE and LOCAL_LIGHT_VEC_GL from init (Mesa radeon_state.c,
radeon_state_init.c).

### Point and spot lights

ATI's Direct3D drivers (4.13.7189 and 6.13.3276, light probe traces) write a local light as the directional one above,
in the same order. A spot light, θ 0.4, φ 1.0, falloff 1, range 100, attenuation (1, 0, 0), 1.5 before a quad at eye
z 3, pointing along +z:

```
00000880h 00080058h   000A8881h                    octwords 88, 96, 104, 11 dwords
  C019999Ah 3FD33333h 3FC00000h 3F800000h          DIRPOS   (-2.4, 1.65, 1.5, 1): eye-space position
  80000000h 80000000h BF800000h 00000000h          HWVSPOT  (0, 0, -1, 0): the spot direction negated
  00000000h 00000000h 3F800000h                    ATTENUATION (q 0, l 0, c 1)
00000882h 00080000h   00008883h C1090286h          scalar 0  DCD -8.56312 = -cos(0.5) / (cos(0.2) - cos(0.5))
00000882h 00080008h   00008883h 3F800000h          scalar 8  exponent 1 (the falloff)
00000882h 00080010h   00008883h 411C1F35h          scalar 16 cutoff 9.75762 = 1 / (cos(0.2) - cos(0.5))
00000882h 00080018h   00028883h 0 461C4000h 3F800000h
                                                   scalars 24, 32, 40: threshold 0, range cutoff 10000, 1/c 1
LIGHT_MODEL_CTL 00000205h, PER_LIGHT_CTL_0 002600FFh
```

A point light writes the same block with PER_LIGHT_CTL EFh (6Fh with a linear or quadratic term), DCD, exponent and
cutoff 0, and HWVSPOT left as it was; range 0.9 gives the range cutoff 0.81 (3F4F5C29h). Without a local viewer
(LIGHT_MODEL_CTL 221h) a directional light's HWVSPOT is normalize(L + (0, 0, −1)), and VS_EYE_VECTOR stays (0, 0, 1)
(traces).

### Fogged lit draw (ATI 4.13.7189, 3DMark 2000 Game 1)

After the light block above, a lit and fogged draw of 33 indices (7189 D3D trace; matrix uploads as in the next
example):

```
00000880h 0001007Bh 00078881h                      octwords 123, 124
  00000000h 40400000h BBDA740Eh 00000000h          VS_FOG_PARAM (0, C 3, D -1/150, 0)
  00000000h 00000000h 3F800000h 00000000h          VS_EYE_VECTOR (0, 0, 1, 0)
0004089Bh 0000020Dh 00270027h 00260026h 00260026h 00260026h
00010897h 76543210h FEDCBA98h                      MATRIX_SELECT_0, _1
00000899h 80408301h                                UCP_VERT_BLEND_CTL: clip space, LINEAR fog
00010895h 800000C9h 00000007h                      OUT_FMT Z0 W0 PK_DIFFUSE PK_SPEC ST0; SEL XYZW, DIFFUSE, SPECULAR
0000070Eh 00401010h                                PP_CNTL (fog on, 3D chapter)
00000714h 00010000h                                SE_COORD_FMT: W0_IS_NOT_1_OVER_W0
00090766h 44000000h 44000000h C3C00000h 43C00000h 3F000000h 3F000000h ...
                                                   SE_VPORT: X 512/512, Y -384/384, Z 0.5/0.5
C0022F00h 00000001h 00000808h E053F000h            LOAD_VBPNTR: 1 array, 8 dwords, stride 8 (X Y Z, N, S T)
00000899h 80408301h
C0122A00h 80040080h 00210394h <17 dwords of 16-bit indices>
                                                   DRAW_INDX: Z NORM0 ST0; VF_CNTL tri list, indexed, MAOS,
                                                   Radeon mode, TCL_ENABLE, 33 indices
```

Scalars 48–51 hold 1.66667, 1.0, 1.5, 1.0 at this point. PP_FOG_COLOR is 06B0B0B0h: grey fog, source 3. A vertex at
z_eye = 375 gets f = 3 − 375/150 = 0.5, so its pixel is half its colour and half B0B0B0h. The commonest unlit draw
(59959 of them) is the same with `LIGHT_MODEL_CTL = 20Ch`, `OUTPUT_VTX_SEL = 5` and format 80040088h (PKCOLOR added):
fog without lighting.

The driver reloads every matrix before such a draw (7189 D3D trace):

```
000008A1h 00000000h                                STATE_FLUSH
00000880h 00010070h 000F8881h <16 dwords>          octwords 112–115: projection (1.73205, 2.3094, ...)
00000880h 00010000h 000F8881h <16 dwords>          slot 0: modelview, last row (0, 0, 0, 1)
00000880h 00010010h 000F8881h <16 dwords>          slot 4: inverse transpose of the modelview
00000880h 00010020h 000F8881h <16 dwords>          slot 8: projection x modelview
00030890h 00000000h 00000000h 00000000h 00000000h  material specular 0
```

### Quake III under the ATI 4.13.7189 OpenGL driver

Each state block, then a draw (7189 GL trace):

```
000A0895h 00000009h 32100001h EB85FC96h 3210DA74h 10000000h 00000000h 00000140h 0 0 0 0
                                                   OUT_FMT .. PER_LIGHT_CTL_3 (11 registers)
00000882h 00010030h 00038883h 3F800000h x4         scalars 48–51 = 1.0
00000880h 00010010h 000F8881h <2D projection>      slot 4, as above
00000880h 00010000h 000F8881h <identity>           slot 0 (TEXMAT_0)
0000089Ah 00000000h                                TEXTURE_PROC_CTL
00010895h 80000089h 32100001h                      OUT_FMT Z0 W0 PK_DIFFUSE ST0; SEL XYZW, sets 0..3 from 0..3
C0052F00h 00000003h 01010303h EA25C000h EA25C030h 00000202h EA25C040h
                                                   LOAD_VBPNTR: XYZ (3, stride 3), PKCOLOR (1, 1), ST0 (2, 2)
C0042800h 80000088h 000603D4h 00000003h 00020002h 00010000h
                                                   DRAW_VBUF: Z PKCOLOR ST0; tri list, indexed, RGBA,
                                                   MAOS, Radeon mode, TCL_ENABLE, 6 indices
```

The driver also writes `SE_COORD_FMT = 04010000h` and `SE_CNTL = 1B00AADFh` or `1B00AAC7h`. Its viewport is X 256/256,
Y −192/191.9995 and Z 0.5/0.5. It never writes STATE_FLUSH, SHININESS, the materials or `SE_CNTL_STATUS` (trace).
In its 3D frames slot 4 holds projection times modelview (read from the values), for example rows 2 and 3 =
(0, 0, −1.00391, −8.01566) and (0, 0, −1, 0).

### Worked lighting example

This follows `tcl_light_tests`. With LIGHT_MODEL_CTL 20Dh (lighting, local viewer, normalise, all sources PREMULT) and
PER_LIGHT_CTL_0 = 27h:

- global ambient (0.1, 0, 0, 1), light ambient (0, 0.1, 0), diffuse (0.5, 0.25, 1), L = (0, 0, 1);
- normal (0, 0, 2), normalised to (0, 0, 1), so N·L = 1;
- diffuse = (0.1 + 0, 0 + 0.1, 0) + (0.5, 0.25, 1) = (0.6, 0.35, 1.0), which outputs (153, 89, 255);
- normal (0, 0, −2): ambient only, (0.1, 0.1, 0), which outputs (25, 25, 0);
- with 269h (SPECULAR_LIGHTS, COMBINE, infinite viewer), HWVSPOT (0, 0, 1), specular (0.25, 0.25, 0.25) and
  shininess 4: N·H = 1, so (0.85, 0.6, 1.25) is clamped to (217, 153, 255).

## Driver flows

- **ATI 4.13.7189 Direct3D (7200).**
  - Every 3DMark 2000 Game 1 hardware-T&L draw is DRAW_INDX (2Ah) with VF_CNTL low bits 394h, over one interleaved
    LOAD_VBPNTR array.
  - It rewrites UCP_VERT_BLEND_CTL right before each draw, reloads the matrices before nearly every draw and the
    light blocks per lit object.
  - Lights are premultiplied directional lights with LOCAL_VIEWER, so HWVSPOT stays 0.
  - Fog is the TCL's LINEAR fog into the specular alpha.
  - It uses a 256-pixel guard band.
- **ATI 4.13.7189 OpenGL (7200).** 157010 Quake III draws go through the TCL, all DRAW_VBUF (28h) by 16-bit indices
  over LOAD_VBPNTR arrays; 4584 other draws (25h) do not. There is no lighting, fog or guard band, and the whole
  transform sits in slot 4. 394 draws carry FPCOLOR and FPALPHA instead of PKCOLOR.
- **XP in-box 6.14.10.6462 (7200).**
  - The DxDiag Direct3D tests draw 2Ah 80040080h lit by one directional light along (0, 0, −1).
  - Global ambient is 40h/FFh grey with alpha 0.
  - Colour-material sources appear (00E90205h).
  - The guard band follows the 256-pixel rule.
  - OUT_FMT leaves Z0 out because depth is off.
- **Mesa 7.7.1 (7200).** Every draw is 3D_RNDR_GEN_INDX_PRIM (23h) with TCL_ENABLE and lighting off. Culling is
  programmed in the TCL and in SE_CNTL. Scalars 48–51 are 1.0. See [Drivers](ati-radeon-drivers.md).
- **RV100 drivers (7000).**
  - Catalyst 6.2 (Win98) and 6.11 (XP) write `SE_CNTL_STATUS = 100h` once and never set TCL_ENABLE.
  - Catalyst 6.2 still uploads vector memory and writes `2268h`.
  - Mesa transforms on the CPU and draws without TCL_ENABLE (VF_CNTL 164h), yet still writes the TCL state (Mesa
    7.7.1 trace).

## Verify

`ctest -R '^ATI\.Radeon$'` runs `tests/video/ati/vid_ati_radeon_test.c` (target `ati_radeon_tests`); see
[Validation](ati-radeon-validation.md). The TCL functions:

| Function | Checks |
| --- | --- |
| `threed_vertex_buffer_tests` | A TCL_ENABLE draw on the RV100 draws nothing |
| `pll_pwrmgt_tests` | `PLL 15h` bit 21 reading 1 under bit 20 on the 7200, 0 on the 7000 |
| `tcl_port_tests` | Mesa's 24-dword light upload at stride 8; scalar stride; data-port reads walk; SHININESS and scalar 60 are one word, `2250h` moving neither port |
| `tcl_vector_restart_tests` | The 7189 D3D driver's 11-dword light write, then VS_FOG_PARAM from a new VECTOR_INDX at dword 0 |
| `tcl_state_flush_tests` | A projection loaded without STATE_FLUSH draws; Mesa's flush and light upload leave it |
| `tcl_draw_tests` | Quake III's 2D projection at z = −w draws inside |
| `tcl_clip_tests` | A triangle behind the eye draws nothing; one across the near or the far plane is cut; user plane 0 (−1, 0, 0, 0) with UCP 10000005h |
| `tcl_ucp_model_tests` | UCP_IN_MODEL_SPACE: plane (−1, 0, 0, 0) cuts a quad and a line at object x 0, which clip space puts elsewhere; (1, 0, 0, 0) drops a quad clip space keeps |
| `tcl_guard_tests` | Scalars 48–51 = 1, 1, 2, 1: a triangle past the discard plane is dropped, one across 2w cut there |
| `tcl_cull_tests` | CULL_FRONT and CULL_BACK under each CULL_FRONT_IS_CCW drop the clip-space CCW or CW triangle; Mesa's back-face culling in setup and TCL agree |
| `tcl_fog_tests` | LINEAR fog (0, 1, −0.5) at z 0.5 gives f = 0.75: red under blue fog is (191, 0, 64); without COMPUTE_SPECULAR, blue |
| `tcl_blend_tests` | The XP driver's 1–3 weight blends move a rectangle by the blend of MODELPROJECT_1–3; no blend operations or positions not blended leave it; normals blend through IT_MODELVIEW_n (N.L 0.25), eye positions through MODELVIEW_n (fog 0.375) |
| `tcl_tween_tests` | The drivers' tween: a weight kept from the factor's draw (a 1-weight blend moves 48 pixels); t 0.25 to a second position 1 to the right moves 32; normals tweened give N.L 0.75 |
| `tcl_texgen_tests` | Texture coordinates from the eye normal, through a TEXMAT, the reflection vector, LOCAL_VIEWER, and input set 0 with S and T swapped |
| `tcl_texgen_obj_eye_tests` | OBJ and EYE inputs through Mesa's plane rows; MODELVIEW_0 moves EYE's coordinates only |
| `tcl_light_tests` | The worked lighting example |
| `tcl_twoside_tests` | LIGHT_TWOSIDE: a back face, by CULL_FRONT_IS_CCW, lit with −N, inside the planes, cut, and flat-shaded; a line keeps the front colours |
| `tcl_light_space_tests` | LIGHT_IN_MODELSPACE: the normal and a local light's position as fetched, not through the matrices |
| `tcl_rescale_tests` | RESCALE_NORMALS by VS_EYE_VECTOR.w, then NORMALIZE_NORMALS |
| `tcl_attenuation_tests` | Light 1's (q, l, c) at octword 105 and CONSTANT_RANGE_ATTEN's 1/c at scalar 41 |
| `tcl_dual_cone_tests` | The Direct3D drivers' spot (FFh, θ 0.4, φ 1.0: cutoff 9.75762, DCD −8.56312): falloff 1 and 2 in the penumbra, 0 outside the outer cone, held at 1 inside the inner one; without DUAL_CONE, GL's cosine cutoff |
| `tcl_range_tests` | RANGE_CUTOFF as the range squared: a point light (EFh) 3 away lit under cutoffs 10000 and 9.5, its diffuse and ambient cut under 4; a directional light with cutoff 0 lit |

`BOX_VIDEO_TRACE=1` logs every register and CP access, including each index and data port dword. The driver tables in
this chapter come from such logs, read packet by packet. `RADEON_GFX3D` picks the gfx3d backend that rasterises TCL
output. The TCL arithmetic itself runs in `src/video/ati/vid_ati_radeon_tcl*.c` on every backend.

## Open hardware checks

- What TCL_BYPASS does, and what a TCL_ENABLE draw does on an RV100, and what `PLL 15h` bits 20 and 21 do there.
- COMPUTE_XYZW clear.
- OUTPUT_VTX_FMT fields left out: both ATI drivers drop Z0 with depth off, and the 7189 D3D driver sends 80000081h
  under COMPUTE_DIFFUSE despite Mesa's "Errors if DIFFUSE is missing". What does setup then receive?
- Memory sizes, wrap and index field widths; DWORD_COUNT.
- Reading the data ports.
- A partial octword (the Direct3D drivers' 11-dword writes).
- Whether `2250h` and scalar 60 are one word.
- Where the cut happens and with what precision.
- The guard-band semantics: the R5xx reading is a hint. Why does the band end at 256 pixels?
- Whether rectangle lists are cut.
- What VS_MATRIX_EYE2CLIP is used for, given that both Direct3D drivers write it.
- UCP_VERT_BLEND_CTL bit 15, FORCE_W_TO_ONE, WGT_MINUS_ONE clear, the 7189 GL driver's planes with neither
  IN_CLIP_SPACE nor IN_MODEL_SPACE, and which position IN_MODEL_SPACE tests when blending.
- LIGHT_NO_NORMAL_AMBIENT_ONLY, LOCAL_LIGHT_VEC_GL, LIGHT_ALPHA, and DUAL_CONE without IS_SPOT.
- SPECULAR_THRESH (512^(−1/P) suggests a cut-off); whether RANGE_CUTOFF is gated by a PER_LIGHT bit, and the dual
  cone's precision, hold at 1 and value at t ≤ 0 with exponent 0.
- The lit alpha source.
- STATE_MULT and the vertex sources when the colour is absent.
- Whether fog needs LIGHTING_ENABLE (Mesa's comment against the 7189 D3D trace).
- FOG_PARAM.R, the exact distance and clamping, and RNG_BASED_FOG.
- The fourth input component of a TEXCOORD input, what an unknown TEXGEN input gives, and Mesa's reflection matrix.
- TCL culling: before or after the cut, and the facing of a triangle across w = 0.
- Two-sided lighting: whether the facing is the TCL's clip-space winding, and whether a degenerate triangle is a back face.
- Whether the chip keeps other fields than the weights for vertices that lack them, and whether a draw without TCL
  sets the kept weights.
- MMIO draws (`SE_VF_CNTL`) with TCL_ENABLE.
- Hardware arithmetic precision.

## Model choices

These are choices of the 86Box model, not established hardware behaviour.

- Registers and memories:
  - Every register resets to 0 and stores 32 bits.
  - With `PLL 15h` bit 20 clear the TCL clock reads stopped: the TCL is idle between draws.
  - The vector and scalar memories and the port addresses are zeroed at power-on and kept across reset.
  - Each memory holds 512 entries and addresses wrap.
  - INDX takes the start from [15:0] and the stride from [23:16]; DWORD_COUNT is ignored.
- Ports:
  - Writing VECTOR_INDX restarts the dword count.
  - A partial octword keeps its other dwords.
  - Byte-masked writes merge into the stored word.
  - Data-port reads step like writes.
- `2250h` reads and writes scalar 60 and moves neither port (Mesa writes it as a plain register). STATE_FLUSH and
  `2280h` are storage only.
- Ignored fields:
  - TCL_BYPASS, COMPUTE_XYZW and OUTPUT_VTX_FMT. Setup gets every field; a missing colour is opaque white, a missing
    Z is 0, a missing W or Q is 1.
  - A computed set without TEXGEN_TEXMAT_k_ENABLE, or of an unknown input, is input set k.
  - Bits 15 and 31 of UCP_VERT_BLEND_CTL.
  - LIGHT_ALPHA, LOCAL_LIGHT_VEC_GL, LIGHT_NO_NORMAL_AMBIENT_ONLY, and DUAL_CONE without IS_SPOT.
  - SPECULAR_THRESH.
- On an RV100 a TCL_ENABLE draw draws nothing.
- Vertex inputs: each weight is kept from the last vertex that carried it, any draw; no other field is kept.
- Clipping:
  - The planes, kinds and three-way handling in [Clipping](#clipping-and-the-guard-band), with z clipped at ±w.
  - Rectangle lists are not cut.
  - Under UCP_IN_MODEL_SPACE the user planes test the primary position as fetched and cut first. With both space bits
    set, model space wins.
- Culling: a TCL triangle is culled whole before it is cut, by the sign of the (x, y, w) determinant; zero is a back
  face, as in setup. Points, lines and rectangle lists are not culled.
  - Cut pieces take the original provoking vertex.
- Lighting:
  - The arithmetic is host float32, following GL 1.2.1 on Mesa's layout.
  - The attenuation octword is read as (q, l, c). CONSTANT_RANGE_ATTEN uses scalar 40 + i as the factor.
  - Spot, attenuation and RANGE_CUTOFF apply to local lights only; the cut is d² > RANGE_CUTOFF, in the lighting
    space.
  - The dual cone's t is held to 1, and gives 0 at t ≤ 0 whatever the exponent (Direct3D 7's spot factor).
  - Specular is gated by N·L > 0 and SPECULAR_LIGHTS.
  - The PREMULT emissive factor is 0. The PREMULT alpha is VS_GLOBAL_AMBIENT.w.
  - Light colours are not clamped; the outputs are clamped to [0, 1].
  - Two-sided: the back colours are lit with −N; a triangle's facing is the TCL culling's; points and lines are front.
- Fog:
  - It is computed under COMPUTE_SPECULAR whether or not lighting is on.
  - The eye position always comes through MODELVIEW_0, even under LIGHT_IN_MODELSPACE.
  - d uses VS_EYE_VECTOR.xyz unnormalised.
  - FOG_PARAM.R is unused.
  - The specular alpha is 1 without TCL_FOG, and the specular RGB is 0 with lighting off.

## Sources

- [Mesa 20.3.5, classic r100 driver](https://gitlab.freedesktop.org/mesa/mesa/-/tree/mesa-20.3.5/src/mesa/drivers/dri/radeon):
  `server/radeon_reg.h` (registers, vector and scalar map), `radeon_state.c` (lights, materials, fog, matrices, user
  planes, culling, texture matrices), `radeon_state_init.c` (atoms, uploads, init values), `radeon_tcl.c` (TCL
  primitives, fallbacks), `radeon_sanity.c` (port stepping, memory size), `radeon_maos_vbtmp.h` (vertex dword order),
  `radeon_texstate.c` (texgen), `radeon_screen.c` (chip flags). Copyright ATI Technologies and VA Linux Systems; Keith
  Whitwell, Gareth Hughes and others; MIT licence.
- [Linux 2.6.32 drivers/gpu/drm/radeon](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/radeon?h=v2.6.32):
  `radeon_drv.h` (index fields, STATE_FLUSH), `radeon_state.c` (UMS vector and scalar commands), `r100.c` and
  `reg_srcs/r100` (KMS checker, safe registers), `radeon_clocks.c` (TCL_BYPASS_DISABLE).
- [xf86-video-ati](https://gitlab.freedesktop.org/xorg/driver/xf86-video-ati): `radeon_reg.h`, `radeon_commonfuncs.c`
  (TCL_BYPASS per chip, non-TCL draws).
- [ATI Mobility M6 Register Reference Guide](https://vgamuseum.info/images/doc/ati/mobility_m6/rrg-216m6-00-01oem.pdf),
  RRG-216M6-00-01OEM Rev 0.01, August 2000: PLL_PWRMGT_CNTL, p. 2-31 to 2-32.
- ATI Radeon SDK, Developer Relations, 2000 (Wayback captures of
  `http://www.ati.com/na/pages/resource_centre/dev_rel/sdk/RadeonSDK/Html/Info/`): introduction (T&L feature list),
  SkinTween.html (blend equation), Fog.html (vertex fog, range fog), TexGen.html.
- [ATI Radeon whitepaper](http://www.ati.com/technology/hardware/radeon/whitepaperradeon.pdf) (mirror:
  [cuni.cz](https://cgg.mff.cuni.cz/~semancik/research/resources/papers/ati/whitepaperradeon.pdf)): Charisma Engine,
  4-matrix skinning, keyframe interpolation, range-based fog.
- [S. Morein, "ATI Radeon HyperZ Technology", Hot3D 2000](http://www.vgamuseum.info/images/doc/ati/hot3d_radeon_2000.pdf):
  Charisma Engine TCL in the R100 feature list.
- [ATI Radeon 7500 specification sheet](http://www.vgamuseum.info/images/doc/ati/radeon7500_specs.pdf), 2001.
- [AMD, Radeon R5xx Acceleration, v1.5, June 2010](https://www.x.org/docs/AMD/old/R5xx_Acceleration_v1.5.pdf),
  7.4.12–7.4.13: VAP_GB_* guard-band registers (later chip, hint only).
- M. Segal, K. Akeley, *The OpenGL Graphics System: A Specification*, version 1.2.1, 1999: 2.13.1 (lighting), 3.10
  (fog).
- Microsoft, DirectX 7.0 SDK documentation, "Mathematics of Direct3D Lighting": attenuation and range, the spotlight
  model (θ, φ, falloff), the halfway vector with and without a local viewer.
- [vgamuseum radeon7200.txt](https://vgamuseum.info/images/doc/ati/radeon7200.txt) and
  [radeon7000.txt](https://vgamuseum.info/images/doc/ati/radeon7000.txt): Direct3D and OpenGL caps under Catalyst 6.5 on
  Windows XP (8 lights, 6 clip planes, 4 blend units, no guard band, no sphere mapping).
- [DRI wiki, ATIRadeon](https://dri.freedesktop.org/wiki/ATIRadeon/): the 7000 and M6 have no TCL.
- Rage3D Tweak definitions (`R3DTweak/Tweaks/tweaker.txt`): Win98 `atidxhal` switches `TCL`,
  `TclEnableBackFaceCulling`, `TclEnableVertexBlend2Optimize`, `TclEnableVertexBlendUseProjMat`,
  `RasterGuardbandEnable`, and OpenGL `enableTCL`.
- ATI driver traces on the 86Box model, as listed under [Terms](#terms) and in [Validation](ati-radeon-validation.md).
- The 86Box model: `src/video/ati/vid_ati_radeon_tcl.c`, `vid_ati_radeon_tcl_color.c`, `vid_ati_radeon_3d.c`,
  `vid_ati_radeon_3d.h`; clipper `src/video/gfx3d/gfx3d_clip.c`.
