/*Registers :

  alphaMode
  fbzMode & 0x1f3fff
  fbzColorPath
*/

#ifndef VIDEO_VOODOO_CODEGEN_X86_64_H
#define VIDEO_VOODOO_CODEGEN_X86_64_H

#include <xmmintrin.h>

#define BLOCK_NUM  8
#define BLOCK_MASK (BLOCK_NUM - 1)
#define BLOCK_SIZE 8192

#define LOD_MASK   (LOD_TMIRROR_S | LOD_TMIRROR_T)

/* Suppress a false positive warning on gcc that causes excessive build log spam */
#if __GNUC__ >= 10
#    pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif

typedef struct voodoo_x86_data_t {
    uint8_t  code_block[BLOCK_SIZE];
    int      xdir;
    uint32_t alphaMode;
    uint32_t fbzMode;
    uint32_t fogMode;
    uint32_t fbzColorPath;
    uint32_t textureMode[2];
    uint32_t tLOD[2];
    uint32_t trexInit1;
    int      is_tiled;
    uint32_t tDetail[2];
} voodoo_x86_data_t;

#if 0
static voodoo_x86_data_t voodoo_x86_data[2][BLOCK_NUM];
#endif

static int last_block[4]          = { 0, 0 };
static int next_block_to_write[4] = { 0, 0 };

#define addbyte(val)                   \
    do {                               \
        code_block[block_pos++] = val; \
    } while (0)

#define addword(val)                                \
    do {                                            \
        *(uint16_t *) &code_block[block_pos] = val; \
        block_pos += 2;                             \
    } while (0)

#define addlong(val)                                \
    do {                                            \
        *(uint32_t *) &code_block[block_pos] = val; \
        block_pos += 4;                             \
    } while (0)

#define addquad(val)                                \
    do {                                            \
        *(uint64_t *) &code_block[block_pos] = val; \
        block_pos += 8;                             \
    } while (0)

#define VOODOO_OFFSETOF_ARRAY(type, field, index) \
    (offsetof(type, field[0]) + ((index) * sizeof(((type *) 0)->field[0])))

#define VOODOO_OFFSETOF_ARRAY_MEMBER(type, field, index, member) \
    (offsetof(type, field[0].member) + ((index) * sizeof(((type *) 0)->field[0])))

#if _WIN64
/* The callee-saved XMM registers the generated code uses. */
static const int voodoo_win64_xmm_saved[] = { 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
/*The save area: one slot per register, and 8 bytes that keep RSP 16-byte aligned after the eight pushes*/
#    define VOODOO_WIN64_XMM_FRAME ((int) (sizeof(voodoo_win64_xmm_saved) / sizeof(voodoo_win64_xmm_saved[0])) * 16 + 8)
#endif
static __m128i xmm_01_w; // = 0x0001000100010001ull;
static __m128i xmm_ff_w; // = 0x00ff00ff00ff00ffull;
static __m128i xmm_ff_b; // = 0x00000000ffffffffull;

static __m128i  alookup[257];
static __m128i  aminuslookup[256];
static __m128i  minus_254; // = 0xff02ff02ff02ff02ull;
static __m128i  bilinear_lookup[256 * 2];
static __m128i  xmm_00_ff_w[2];
static uint32_t i_00_ff_w[2] = { 0, 0xff };

/*Registers kept for the whole block: R9 = state->aux_mem, R11 = state->fb_mem, R12D = x, R13D = x_tiled*/
#define X86_REX(w, r, x, b) (0x40 | ((w) << 3) | (((r) >> 3) << 2) | (((x) >> 3) << 1) | ((b) >> 3))
#define REG_AUX_MEM         9
#define REG_FB_MEM          11
#define REG_X               12
#define REG_X_TILED         13

/*The tables and constants are addressed from R10, which holds alookup: they are in this translation unit, within a 32-bit displacement*/
static inline int32_t
codegen_table_disp(const void *table)
{
    intptr_t disp = (intptr_t) table - (intptr_t) alookup;

    if (disp != (int32_t) disp)
        fatal("Voodoo recompiler: table out of reach of R10\n");
    return (int32_t) disp;
}

/*reg (EAX or EBX) = the TMU's detail factor, as voodoo_detail_factor() forms it; EDX is clobbered*/
static inline int
codegen_detail_factor(uint8_t *code_block, int block_pos, voodoo_params_t *params, int tmu, int reg)
{
    addbyte(0x8b); /*MOV EDX, state->calculated_lod[tmu]*/
    addbyte(0x97);
    addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, calculated_lod, tmu));
    addbyte(0xb8 | reg); /*MOV reg, the detail bias*/
    addlong(voodoo_detail_bias(params, tmu));
    addbyte(0x29); /*SUB reg, EDX*/
    addbyte(0xd0 | reg);
    addbyte(0xba); /*MOV EDX, 0*/
    addlong(0);
    addbyte(0x0f); /*CMOVLE reg, EDX*/
    addbyte(0x4e);
    addbyte(0xc2 | (reg << 3));
    addbyte(0xc1); /*SHL reg, params->detail_scale[tmu]*/
    addbyte(0xe0 | reg);
    addbyte(params->detail_scale[tmu]);
    addbyte(0xc1); /*SHR reg, 8*/
    addbyte(0xe8 | reg);
    addbyte(8);
    addbyte(0xba); /*MOV EDX, params->detail_max[tmu]*/
    addlong(params->detail_max[tmu]);
    addbyte(0x39); /*CMP reg, EDX*/
    addbyte(0xd0 | reg);
    addbyte(0x0f); /*CMOVNL reg, EDX*/
    addbyte(0x4d);
    addbyte(0xc2 | (reg << 3));
    return block_pos;
}

/*The calculated LOD of a W <= 0, past every detail bias as the interpreter's is: its detail factor is 0.*/
#define VOODOO_LOD_PAST_DETAIL (1 << 30)

/*Stores the LOD in EAX or R8D (r8), with its bias and before its clamp, as the TMU's calculated LOD: less the bias.*/
static inline int
codegen_calculated_lod(uint8_t *code_block, int block_pos, voodoo_params_t *params, int tmu, int r8)
{
    if (r8)
        addbyte(0x44);
    addbyte(0x89); /*MOV state->calculated_lod[tmu], EAX or R8D*/
    addbyte(0x87);
    addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, calculated_lod, tmu));
    addbyte(0x81); /*SUB state->calculated_lod[tmu], the LOD bias*/
    addbyte(0xaf);
    addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, calculated_lod, tmu));
    addlong(voodoo_lod_bias(params, tmu));
    return block_pos;
}

static inline int
codegen_texture_fetch(uint8_t *code_block, voodoo_t *voodoo, voodoo_params_t *params, voodoo_state_t *state, int block_pos, int tmu)
{
    /*The TMU's combine reads the LOD for trilinear filtering, the LOD fraction for its factor and the calculated LOD
      for the detail factor*/
    int tc_mselect_tmu  = (params->textureMode[tmu] >> 14) & 7;
    int tca_mselect_tmu = (params->textureMode[tmu] >> 23) & 7;
    int lod_read        = params->textureMode[tmu] & TEXTUREMODE_TRILINEAR;
    int lod_frac_read   = tc_mselect_tmu == TC_MSELECT_LOD_FRAC || tca_mselect_tmu == TCA_MSELECT_LOD_FRAC;
    int detail_read     = tc_mselect_tmu == TC_MSELECT_DETAIL || tca_mselect_tmu == TCA_MSELECT_DETAIL;

    if (params->textureMode[tmu] & 1) {
        int w_not_positive_jump_pos;
        int w_done_jump_pos;

        addbyte(0x48); /*MOV RBX, state->tmu0_s*/
        addbyte(0x8b);
        addbyte(0x9f);
        addlong(tmu ? offsetof(voodoo_state_t, tmu1_s) : offsetof(voodoo_state_t, tmu0_s));
        addbyte(0x48); /*MOV RAX, (1 << 48)*/
        addbyte(0xb8);
        addquad(1ULL << 48);
        addbyte(0x48); /*XOR RDX, RDX*/
        addbyte(0x31);
        addbyte(0xd2);
        addbyte(0x48); /*MOV RCX, state->tmu0_t*/
        addbyte(0x8b);
        addbyte(0x8f);
        addlong(tmu ? offsetof(voodoo_state_t, tmu1_t) : offsetof(voodoo_state_t, tmu0_t));
        addbyte(0x48); /*CMP state->tmu_w, 0*/
        addbyte(0x83);
        addbyte(0xbf);
        addlong(tmu ? offsetof(voodoo_state_t, tmu1_w) : offsetof(voodoo_state_t, tmu0_w));
        addbyte(0);
        /*The interpreter divides unsigned, so W <= 0 gives a zero reciprocal: S = T = 0 and the largest LOD*/
        addbyte(0x0f); /*JLE w_not_positive*/
        addbyte(0x8e);
        w_not_positive_jump_pos = block_pos;
        addlong(0);
        addbyte(0x48); /*IDIV state->tmu_w*/
        addbyte(0xf7);
        addbyte(0xbf);
        addlong(tmu ? offsetof(voodoo_state_t, tmu1_w) : offsetof(voodoo_state_t, tmu0_w));
        /*As voodoo_perspective_coord(): the iterators rounded to 14.18, the product truncated, one more of the
          reciprocal for a positive coordinate when it is inexact*/
        addbyte(0x48); /*ADD RBX, 1 << 13*/
        addbyte(0x81);
        addbyte(0xc3);
        addlong(1 << 13);
        addbyte(0x48); /*ADD RCX, 1 << 13*/
        addbyte(0x81);
        addbyte(0xc1);
        addlong(1 << 13);
        addbyte(0x48); /*SAR RBX, 14*/
        addbyte(0xc1);
        addbyte(0xfb);
        addbyte(14);
        addbyte(0x48); /*SAR RCX, 14*/
        addbyte(0xc1);
        addbyte(0xf9);
        addbyte(14);
        addbyte(0x48); /*NEG RDX (the remainder: CF when the reciprocal is inexact)*/
        addbyte(0xf7);
        addbyte(0xda);
        addbyte(0x48); /*SBB RDX, RDX*/
        addbyte(0x19);
        addbyte(0xd2);
        addbyte(0x49); /*MOV R8, RBX*/
        addbyte(0x89);
        addbyte(0xd8);
        addbyte(0x49); /*SAR R8, 63*/
        addbyte(0xc1);
        addbyte(0xf8);
        addbyte(63);
        addbyte(0x49); /*NOT R8*/
        addbyte(0xf7);
        addbyte(0xd0);
        addbyte(0x49); /*AND R8, RBX (S, or 0 when negative)*/
        addbyte(0x21);
        addbyte(0xd8);
        addbyte(0x49); /*AND R8, RDX*/
        addbyte(0x21);
        addbyte(0xd0);
        addbyte(0x48); /*IMUL RBX, RAX*/
        addbyte(0x0f);
        addbyte(0xaf);
        addbyte(0xd8);
        addbyte(0x4c); /*ADD RBX, R8*/
        addbyte(0x01);
        addbyte(0xc3);
        addbyte(0x49); /*MOV R8, RCX*/
        addbyte(0x89);
        addbyte(0xc8);
        addbyte(0x49); /*SAR R8, 63*/
        addbyte(0xc1);
        addbyte(0xf8);
        addbyte(63);
        addbyte(0x49); /*NOT R8*/
        addbyte(0xf7);
        addbyte(0xd0);
        addbyte(0x49); /*AND R8, RCX (T, or 0 when negative)*/
        addbyte(0x21);
        addbyte(0xc8);
        addbyte(0x49); /*AND R8, RDX*/
        addbyte(0x21);
        addbyte(0xd0);
        addbyte(0x48); /*IMUL RCX, RAX*/
        addbyte(0x0f);
        addbyte(0xaf);
        addbyte(0xc8);
        addbyte(0x4c); /*ADD RCX, R8*/
        addbyte(0x01);
        addbyte(0xc1);
        addbyte(0x48); /*SAR RBX, 30*/
        addbyte(0xc1);
        addbyte(0xfb);
        addbyte(30);
        addbyte(0x48); /*SAR RCX, 30*/
        addbyte(0xc1);
        addbyte(0xf9);
        addbyte(30);
        addbyte(0x48); /*BSR EDX, RAX*/
        addbyte(0x0f);
        addbyte(0xbd);
        addbyte(0xd0);
        addbyte(0x48); /*SHL RAX, 8*/
        addbyte(0xc1);
        addbyte(0xe0);
        addbyte(8);
        addbyte(0x89); /*MOV EBP, ECX*/
        addbyte(0xcd);
        addbyte(0x89); /*MOV ECX, EDX*/
        addbyte(0xd1);
        addbyte(0x83); /*SUB EDX, W_RECIPROCAL_LOG2_OFFSET*/
        addbyte(0xea);
        addbyte(W_RECIPROCAL_LOG2_OFFSET);
        addbyte(0x48); /*SHR RAX, CL*/
        addbyte(0xd3);
        addbyte(0xe8);
        addbyte(0xc1); /*SHL EDX, 8*/
        addbyte(0xe2);
        addbyte(8);
        addbyte(0x25); /*AND EAX, 0xff*/
        addlong(0xff);
        addbyte(0x41); /*MOVZX EAX, logtable[R10+RAX]*/
        addbyte(0x0f);
        addbyte(0xb6);
        addbyte(0x84);
        addbyte(0x02);
        addlong(codegen_table_disp(logtable));
        addbyte(0x09); /*OR EAX, EDX*/
        addbyte(0xd0);
        addbyte(0x03); /*ADD EAX, state->lod*/
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY_MEMBER(voodoo_state_t, tmu, tmu, lod));
        if (detail_read)
            block_pos = codegen_calculated_lod(code_block, block_pos, params, tmu, 0);
        addbyte(0x3b); /*CMP EAX, state->lod_min*/
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_min, tmu));
        addbyte(0x0f); /*CMOVL EAX, state->lod_min*/
        addbyte(0x4c);
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_min, tmu));
        addbyte(0x3b); /*CMP EAX, state->lod_max*/
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_max, tmu));
        addbyte(0x0f); /*CMOVNL EAX, state->lod_max*/
        addbyte(0x4d);
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_max, tmu));
        if (lod_frac_read) {
            addbyte(0x89); /*MOV state->lod_frac[tmu], EAX*/
            addbyte(0x87);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_frac, tmu));
            addbyte(0x81); /*AND state->lod_frac[tmu], 0xff (LOD fraction for trilinear LOD_FRAC blending)*/
            addbyte(0xa7);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_frac, tmu));
            addlong(0xff);
        }
        addbyte(0xc1); /*SHR EAX, 8*/
        addbyte(0xe8);
        addbyte(8);
        if (lod_read) {
            addbyte(0x89); /*MOV state->lod, EAX*/
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, lod));
        }
        addbyte(0x41); /*MOV R8D, EAX*/
        addbyte(0x89);
        addbyte(0xc0);
        addbyte(0x89); /*MOV EAX, EBX*/
        addbyte(0xd8);
        addbyte(0x89); /*MOV EBX, EBP*/
        addbyte(0xeb);
        addbyte(0xe9); /*JMP w_done*/
        w_done_jump_pos = block_pos;
        addlong(0);

        /*w_not_positive:*/
        *(uint32_t *) &code_block[w_not_positive_jump_pos] = (block_pos - w_not_positive_jump_pos) - 4;
        if (detail_read) {
            addbyte(0xc7); /*MOV state->calculated_lod[tmu], an LOD past every detail bias*/
            addbyte(0x87);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, calculated_lod, tmu));
            addlong(VOODOO_LOD_PAST_DETAIL);
        }
        addbyte(0x44); /*MOV R8D, state->lod_max*/
        addbyte(0x8b);
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_max, tmu));
        if (lod_frac_read) {
            addbyte(0x44); /*MOV state->lod_frac[tmu], R8D*/
            addbyte(0x89);
            addbyte(0x87);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_frac, tmu));
            addbyte(0x81); /*AND state->lod_frac[tmu], 0xff*/
            addbyte(0xa7);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_frac, tmu));
            addlong(0xff);
        }
        addbyte(0x41); /*SHR R8D, 8*/
        addbyte(0xc1);
        addbyte(0xe8);
        addbyte(8);
        if (lod_read) {
            addbyte(0x44); /*MOV state->lod, R8D*/
            addbyte(0x89);
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, lod));
        }
        addbyte(0x31); /*XOR EAX, EAX*/
        addbyte(0xc0);
        addbyte(0x31); /*XOR EBX, EBX*/
        addbyte(0xdb);

        /*w_done:*/
        *(uint32_t *) &code_block[w_done_jump_pos] = (block_pos - w_done_jump_pos) - 4;
    } else {
        addbyte(0x48); /*MOV RAX, state->tmu0_s*/
        addbyte(0x8b);
        addbyte(0x87);
        addlong(tmu ? offsetof(voodoo_state_t, tmu1_s) : offsetof(voodoo_state_t, tmu0_s));
        addbyte(0x48); /*MOV RBX, state->tmu0_t*/
        addbyte(0x8b);
        addbyte(0x9f);
        addlong(tmu ? offsetof(voodoo_state_t, tmu1_t) : offsetof(voodoo_state_t, tmu0_t));
        addbyte(0x48); /*SHR RAX, 28*/
        addbyte(0xc1);
        addbyte(0xe8);
        addbyte(28);
        /*Without perspective correction the LOD is the per-triangle one, clamped like the perspective-corrected LOD above*/
        addbyte(0x44); /*MOV R8D, state->tmu[tmu].lod*/
        addbyte(0x8b);
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY_MEMBER(voodoo_state_t, tmu, tmu, lod));
        if (detail_read)
            block_pos = codegen_calculated_lod(code_block, block_pos, params, tmu, 1);
        addbyte(0x44); /*CMP R8D, state->lod_min*/
        addbyte(0x3b);
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_min, tmu));
        addbyte(0x44); /*CMOVL R8D, state->lod_min*/
        addbyte(0x0f);
        addbyte(0x4c);
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_min, tmu));
        addbyte(0x44); /*CMP R8D, state->lod_max*/
        addbyte(0x3b);
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_max, tmu));
        addbyte(0x44); /*CMOVNL R8D, state->lod_max*/
        addbyte(0x0f);
        addbyte(0x4d);
        addbyte(0x87);
        addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_max, tmu));
        if (lod_frac_read) {
            addbyte(0x44); /*MOV state->lod_frac[tmu], R8D*/
            addbyte(0x89);
            addbyte(0x87);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_frac, tmu));
            addbyte(0x81); /*AND state->lod_frac[tmu], 0xff*/
            addbyte(0xa7);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, lod_frac, tmu));
            addlong(0xff);
        }
        addbyte(0x48); /*SHR RBX, 28*/
        addbyte(0xc1);
        addbyte(0xeb);
        addbyte(28);
        addbyte(0x41); /*SHR R8D, 8*/
        addbyte(0xc1);
        addbyte(0xe8);
        addbyte(8);
        if (lod_read) {
            addbyte(0x44); /*MOV state->lod, R8D*/
            addbyte(0x89);
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, lod));
        }
    }
    /*EAX = S, EBX = T, R8D = LOD index*/

    if (params->fbzColorPath & FBZCP_TEXTURE_ENABLED) {
        if (voodoo->bilinear_enabled && (params->textureMode[tmu] & 6)) {
            /*The shifts need the stored mip level, which differs from the LOD index for split (trilinear) textures*/
            addbyte(0x48); /*MOV RCX, state->tex_lod[tmu]*/
            addbyte(0x8b);
            addbyte(0x8f);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, tex_lod, tmu));
            addbyte(0x42); /*MOV ECX, [RCX+R8*4]*/
            addbyte(0x8b);
            addbyte(0x0c);
            addbyte(0x81);
            addbyte(0xb2); /*MOV DL, 8*/
            addbyte(8);
            addbyte(0xbd); /*MOV EBP, 8*/
            addlong(8);
            addbyte(0x28); /*SUB DL, CL*/
            addbyte(0xca);
            addbyte(0xd3); /*SHL EBP, CL*/
            addbyte(0xe5);
            if (params->tLOD[tmu] & LOD_TMIRROR_S) {
                addbyte(0xa9); /*TEST EAX, 0x1000*/
                addlong(0x1000);
                addbyte(0x74); /*JZ +*/
                addbyte(2);
                addbyte(0xf7); /*NOT EAX*/
                addbyte(0xd0);
            }
            if (params->tLOD[tmu] & LOD_TMIRROR_T) {
                addbyte(0xf7); /*TEST EBX, 0x1000*/
                addbyte(0xc3);
                addlong(0x1000);
                addbyte(0x74); /*JZ +*/
                addbyte(2);
                addbyte(0xf7); /*NOT EBX*/
                addbyte(0xd3);
            }
            addbyte(0x29); /*SUB EAX, EBP*/
            addbyte(0xe8);
            addbyte(0x29); /*SUB EBX, EBP*/
            addbyte(0xeb);
            addbyte(0xd3); /*SAR EAX, CL*/
            addbyte(0xf8);
            addbyte(0xd3); /*SAR EBX, CL*/
            addbyte(0xfb);
            addbyte(0x89); /*MOV EBP, EAX*/
            addbyte(0xc5);
            addbyte(0x89); /*MOV ECX, EBX*/
            addbyte(0xd9);
            addbyte(0x83); /*AND EBP, 0xf*/
            addbyte(0xe5);
            addbyte(0xf);
            addbyte(0xc1); /*SHL ECX, 4*/
            addbyte(0xe1);
            addbyte(4);
            addbyte(0xc1); /*SAR EAX, 4*/
            addbyte(0xf8);
            addbyte(4);
            addbyte(0x81); /*AND ECX, 0xf0*/
            addbyte(0xe1);
            addlong(0xf0);
            addbyte(0xc1); /*SAR EBX, 4*/
            addbyte(0xfb);
            addbyte(4);
            addbyte(0x09); /*OR EBP, ECX*/
            addbyte(0xcd);
            addbyte(0xc1); /*SHL EBP, 5*/
            addbyte(0xe5);
            addbyte(5);
            /*EAX = S, EBX = T, R8D = LOD, EDX = tex_shift, ESI=params, EDI=state, EBP = bilinear shift*/
            addbyte(0x4a); /*LEA RSI, [RSI+R8*4]*/
            addbyte(0x8d);
            addbyte(0x34);
            addbyte(0x86);
            addbyte(0x4a); /*MOV RCX, state->tex[RDI+R8*8]*/
            addbyte(0x8b);
            addbyte(0x8c);
            addbyte(0xc7);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, tex, tmu));
            addbyte(0x41); /*MOV R8D, EBP (bilinear shift)*/
            addbyte(0x89);
            addbyte(0xe8);
            addbyte(0x48); /*MOV RBP, RCX*/
            addbyte(0x89);
            addbyte(0xcd);
            addbyte(0x88); /*MOV CL, DL*/
            addbyte(0xd1);
            addbyte(0x89); /*MOV EDX, EBX*/
            addbyte(0xda);
            if (!state->clamp_s[tmu]) {
                addbyte(0x23); /*AND EAX, params->tex_w_mask[ESI]*/
                addbyte(0x86);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_w_mask, tmu));
            }
            addbyte(0x83); /*ADD EDX, 1*/
            addbyte(0xc2);
            addbyte(1);
            if (state->clamp_t[tmu]) {
                addbyte(0x41); /*CMOVS EDX, R10(alookup[0](zero))*/
                addbyte(0x0f);
                addbyte(0x48);
                addbyte(0x12);
                addbyte(0x3b); /*CMP EDX, params->tex_h_mask[ESI]*/
                addbyte(0x96);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_h_mask, tmu));
                addbyte(0x0f); /*CMOVA EDX, params->tex_h_mask[ESI]*/
                addbyte(0x47);
                addbyte(0x96);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_h_mask, tmu));
                addbyte(0x85); /*TEST EBX,EBX*/
                addbyte(0xdb);
                addbyte(0x41); /*CMOVS EBX, R10(alookup[0](zero))*/
                addbyte(0x0f);
                addbyte(0x48);
                addbyte(0x1a);
                addbyte(0x3b); /*CMP EBX, params->tex_h_mask[ESI]*/
                addbyte(0x9e);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_h_mask, tmu));
                addbyte(0x0f); /*CMOVA EBX, params->tex_h_mask[ESI]*/
                addbyte(0x47);
                addbyte(0x9e);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_h_mask, tmu));
            } else {
                addbyte(0x23); /*AND EDX, params->tex_h_mask[ESI]*/
                addbyte(0x96);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_h_mask, tmu));
                addbyte(0x23); /*AND EBX, params->tex_h_mask[ESI]*/
                addbyte(0x9e);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_h_mask, tmu));
            }
            /*EAX = S, EBX = T0, EDX = T1*/
            addbyte(0xd3); /*SHL EBX, CL*/
            addbyte(0xe3);
            addbyte(0xd3); /*SHL EDX, CL*/
            addbyte(0xe2);
            addbyte(0x48); /*LEA RBX,[RBP+RBX*4]*/
            addbyte(0x8d);
            addbyte(0x5c);
            addbyte(0x9d);
            addbyte(0);
            addbyte(0x48); /*LEA RDX,[RBP+RDX*4]*/
            addbyte(0x8d);
            addbyte(0x54);
            addbyte(0x95);
            addbyte(0);
            if (state->clamp_s[tmu]) {
                addbyte(0x8b); /*MOV EBP, params->tex_w_mask[ESI]*/
                addbyte(0xae);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_w_mask, tmu));
                addbyte(0x85); /*TEST EAX, EAX*/
                addbyte(0xc0);
                addbyte(0x44); /*MOV ESI, R8D (bilinear shift)*/
                addbyte(0x89);
                addbyte(0xc6);
                addbyte(0x41); /*CMOVS EAX, R10(alookup[0](zero))*/
                addbyte(0x0f);
                addbyte(0x48);
                addbyte(0x02);
                addbyte(0x78); /*JS + - clamp on 0*/
                addbyte(2 + 3 + 2 + 5 + 5 + 2);
                addbyte(0x3b); /*CMP EAX, EBP*/
                addbyte(0xc5);
                addbyte(0x0f); /*CMOVAE EAX, EBP*/
                addbyte(0x43);
                addbyte(0xc5);
                addbyte(0x73); /*JAE + - clamp on +*/
                addbyte(5 + 5 + 2);
            } else {
                addbyte(0x3b); /*CMP EAX, params->tex_w_mask[ESI] - is S at texture edge (ie will wrap/clamp)?*/
                addbyte(0x86);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_w_mask, tmu));
                addbyte(0x44); /*MOV ESI, R8D (bilinear shift)*/
                addbyte(0x89);
                addbyte(0xc6);
                addbyte(0x74); /*JE +*/
                addbyte(5 + 5 + 2);
            }

            addbyte(0xf3); /*MOVQ XMM0, [RBX+RAX*4]*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0x04);
            addbyte(0x83);
            addbyte(0xf3); /*MOVQ XMM1, [RDX+RAX*4]*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0x0c);
            addbyte(0x82);

            if (state->clamp_s[tmu]) {
                addbyte(0xeb); /*JMP +*/
                addbyte(5 + 5 + 4 + 4);

                /*S clamped - the two S coordinates are the same*/
                addbyte(0x66); /*MOVD XMM0, [RBX+RAX*4]*/
                addbyte(0x0f);
                addbyte(0x6e);
                addbyte(0x04);
                addbyte(0x83);
                addbyte(0x66); /*MOVD XMM1, [RDX+RAX*4]*/
                addbyte(0x0f);
                addbyte(0x6e);
                addbyte(0x0c);
                addbyte(0x82);
                addbyte(0x66); /*PUNPCKLDQ XMM0, XMM0*/
                addbyte(0x0f);
                addbyte(0x62);
                addbyte(0xc0);
                addbyte(0x66); /*PUNPCKLDQ XMM1, XMM1*/
                addbyte(0x0f);
                addbyte(0x62);
                addbyte(0xc9);
            } else {
                addbyte(0xeb); /*JMP +*/
                addbyte(5 + 5 + 5 + 5 + 6 + 6);

                /*S wrapped - the two S coordinates are not contiguous*/
                addbyte(0x66); /*MOVD XMM0, [RBX+EAX*4]*/
                addbyte(0x0f);
                addbyte(0x6e);
                addbyte(0x04);
                addbyte(0x83);
                addbyte(0x66); /*MOVD XMM1, [RDX+EAX*4]*/
                addbyte(0x0f);
                addbyte(0x6e);
                addbyte(0x0c);
                addbyte(0x82);
                addbyte(0x66); /*PINSRW XMM0, [RBX], 2*/
                addbyte(0x0f);
                addbyte(0xc4);
                addbyte(0x03);
                addbyte(0x02);
                addbyte(0x66); /*PINSRW XMM1, [RDX], 2*/
                addbyte(0x0f);
                addbyte(0xc4);
                addbyte(0x0a);
                addbyte(0x02);
                addbyte(0x66); /*PINSRW XMM0, 2[RBX], 3*/
                addbyte(0x0f);
                addbyte(0xc4);
                addbyte(0x43);
                addbyte(0x02);
                addbyte(0x03);
                addbyte(0x66); /*PINSRW XMM1, 2[RDX], 3*/
                addbyte(0x0f);
                addbyte(0xc4);
                addbyte(0x4a);
                addbyte(0x02);
                addbyte(0x03);
            }

            addbyte(0x66); /*PUNPCKLBW XMM0, XMM2*/
            addbyte(0x0f);
            addbyte(0x60);
            addbyte(0xc2);
            addbyte(0x66); /*PUNPCKLBW XMM1, XMM2*/
            addbyte(0x0f);
            addbyte(0x60);
            addbyte(0xca);

            addbyte(0x66); /*PMULLW XMM0, bilinear_lookup[R10+RSI]*/
            addbyte(0x41);
            addbyte(0x0f);
            addbyte(0xd5);
            addbyte(0x84);
            addbyte(0x32);
            addlong(codegen_table_disp(bilinear_lookup));
            addbyte(0x66); /*PMULLW XMM1, bilinear_lookup[R10+RSI]+0x10*/
            addbyte(0x41);
            addbyte(0x0f);
            addbyte(0xd5);
            addbyte(0x8c);
            addbyte(0x32);
            addlong(codegen_table_disp(bilinear_lookup) + 0x10);
            addbyte(0x66); /*PADDW XMM0, XMM1*/
            addbyte(0x0f);
            addbyte(0xfd);
            addbyte(0xc0 | 1 | (0 << 3));
            addbyte(0x66); /*MOV XMM1, XMM0*/
            addbyte(0x0f);
            addbyte(0x6f);
            addbyte(0xc0 | 0 | (1 << 3));
            addbyte(0x66); /*PSRLDQ XMM0, 64*/
            addbyte(0x0f);
            addbyte(0x73);
            addbyte(0xd8);
            addbyte(8);
            addbyte(0x66); /*PADDW XMM0, XMM1*/
            addbyte(0x0f);
            addbyte(0xfd);
            addbyte(0xc0 | 1 | (0 << 3));
            addbyte(0x66); /*PSRLW XMM0, 8*/
            addbyte(0x0f);
            addbyte(0x71);
            addbyte(0xd0 | 0);
            addbyte(8);
            addbyte(0x66); /*PACKUSWB XMM0, XMM0*/
            addbyte(0x0f);
            addbyte(0x67);
            addbyte(0xc0);

            addbyte(0x4c); /*MOV RSI, R15*/
            addbyte(0x89);
            addbyte(0xfe);

            addbyte(0x66); /*MOV EAX, XMM0*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0xc0);
        } else {
            addbyte(0xb2); /*MOV DL, 8*/
            addbyte(8);
            addbyte(0x4a); /*MOV RBP, state->tex[RDI+R8*8]*/
            addbyte(0x8b);
            addbyte(0xac);
            addbyte(0xc7);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, tex, tmu));
            /*The shifts need the stored mip level, which differs from the LOD index for split (trilinear) textures*/
            addbyte(0x48); /*MOV RCX, state->tex_lod[tmu]*/
            addbyte(0x8b);
            addbyte(0x8f);
            addlong(VOODOO_OFFSETOF_ARRAY(voodoo_state_t, tex_lod, tmu));
            addbyte(0x42); /*MOV ECX, [RCX+R8*4]*/
            addbyte(0x8b);
            addbyte(0x0c);
            addbyte(0x81);
            addbyte(0x28); /*SUB DL, CL*/
            addbyte(0xca);
            addbyte(0x80); /*ADD CL, 4*/
            addbyte(0xc1);
            addbyte(4);
            if (params->tLOD[tmu] & LOD_TMIRROR_S) {
                addbyte(0xa9); /*TEST EAX, 0x1000*/
                addlong(0x1000);
                addbyte(0x74); /*JZ +*/
                addbyte(2);
                addbyte(0xf7); /*NOT EAX*/
                addbyte(0xd0);
            }
            if (params->tLOD[tmu] & LOD_TMIRROR_T) {
                addbyte(0xf7); /*TEST EBX, 0x1000*/
                addbyte(0xc3);
                addlong(0x1000);
                addbyte(0x74); /*JZ +*/
                addbyte(2);
                addbyte(0xf7); /*NOT EBX*/
                addbyte(0xd3);
            }
            /*Arithmetic shifts, so the clamps below see negative coordinates*/
            addbyte(0xd3); /*SAR EAX, CL*/
            addbyte(0xf8);
            addbyte(0xd3); /*SAR EBX, CL*/
            addbyte(0xfb);
            /*The mask arrays below are indexed by LOD index + 4 (hence the -0x10 displacement)*/
            addbyte(0x41); /*LEA ECX, [R8+4]*/
            addbyte(0x8d);
            addbyte(0x48);
            addbyte(4);
            if (state->clamp_s[tmu]) {
                addbyte(0x85); /*TEST EAX, EAX*/
                addbyte(0xc0);
                addbyte(0x41); /*CMOVS EAX, R10(alookup[0](zero))*/
                addbyte(0x0f);
                addbyte(0x48);
                addbyte(0x02);
                addbyte(0x3b); /*CMP EAX, params->tex_w_mask[ESI+ECX*4]*/
                addbyte(0x84);
                addbyte(0x8e);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_w_mask, tmu) - 0x10);
                addbyte(0x0f); /*CMOVAE EAX, params->tex_w_mask[ESI+ECX*4]*/
                addbyte(0x43);
                addbyte(0x84);
                addbyte(0x8e);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_w_mask, tmu) - 0x10);

            } else {
                addbyte(0x23); /*AND EAX, params->tex_w_mask-0x10[ESI+ECX*4]*/
                addbyte(0x84);
                addbyte(0x8e);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_w_mask, tmu) - 0x10);
            }
            if (state->clamp_t[tmu]) {
                addbyte(0x85); /*TEST EBX, EBX*/
                addbyte(0xdb);
                addbyte(0x41); /*CMOVS EBX, R10(alookup[0](zero))*/
                addbyte(0x0f);
                addbyte(0x48);
                addbyte(0x1a);
                addbyte(0x3b); /*CMP EBX, params->tex_h_mask[ESI+ECX*4]*/
                addbyte(0x9c);
                addbyte(0x8e);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_h_mask, tmu) - 0x10);
                addbyte(0x0f); /*CMOVAE EBX, params->tex_h_mask[ESI+ECX*4]*/
                addbyte(0x43);
                addbyte(0x9c);
                addbyte(0x8e);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_h_mask, tmu) - 0x10);
            } else {
                addbyte(0x23); /*AND EBX, params->tex_h_mask-0x10[ESI+ECX*4]*/
                addbyte(0x9c);
                addbyte(0x8e);
                addlong(VOODOO_OFFSETOF_ARRAY(voodoo_params_t, tex_h_mask, tmu) - 0x10);
            }
            addbyte(0x88); /*MOV CL, DL*/
            addbyte(0xd1);
            addbyte(0xd3); /*SHL EBX, CL*/
            addbyte(0xe3);
            addbyte(0x01); /*ADD EBX, EAX*/
            addbyte(0xc3);

            addbyte(0x8b); /*MOV EAX, [RBP+RBX*4]*/
            addbyte(0x44);
            addbyte(0x9d);
            addbyte(0);
        }
    }

    return block_pos;
}

/* Ends a pixel's writes: counts the pixel written, then, for each test that can drop it, takes the test's forward
   jump to an increment of the counter it feeds, on the way to the pixel's end, as the interpreter counts them (SST-1
   spec 5.32 to 5.35; the alpha mask's drops feed the alpha test's). drops[] holds each test's jump, 0 where the test is off, and its counter's offset in the
   state, which EDI points to. Returns where the pixel's end is. */
static inline int
codegen_count_pixel(uint8_t *code_block, int block_pos, const int drops[][2], int n_drops)
{
    int to_end[4];
    int n = 0;

    addbyte(0x83); /*ADD state->pixels_out[EDI], 1*/
    addbyte(0x87);
    addlong(offsetof(voodoo_state_t, pixels_out));
    addbyte(1);
    for (int i = 0; i < n_drops; i++) {
        if (!drops[i][0])
            continue;
        addbyte(0xe9); /*JMP end*/
        to_end[n++] = block_pos;
        addlong(0);
        *(uint32_t *) &code_block[drops[i][0]] = (block_pos - drops[i][0]) - 4;
        addbyte(0x83); /*ADD state->counter[EDI], 1*/
        addbyte(0x87);
        addlong(drops[i][1]);
        addbyte(1);
    }
    for (int i = 0; i < n; i++)
        *(uint32_t *) &code_block[to_end[i]] = (block_pos - to_end[i]) - 4;
    return block_pos;
}

static inline void
voodoo_generate(uint8_t *code_block, voodoo_t *voodoo, voodoo_params_t *params, voodoo_state_t *state, int depthop)
{
    int block_pos        = 0;
    int z_skip_pos       = 0;
    int a_skip_pos       = 0;
    int amask_skip_pos   = 0;
    int stipple_skip_pos = 0;
    int chroma_skip_pos  = 0;
    int depth_jump_pos   = 0;
    int depth_jump_pos2  = 0;
    int loop_jump_pos    = 0;
    int alpha_used       = voodoo_codegen_alpha_used(params);
    /*The texture alpha is read by the colour factor, the local select override, and with the alpha the alpha select and factor*/
    int tex_a_used        = cc_mselect == CC_MSELECT_TEX || cc_localselect_override || (alpha_used && (a_sel == A_SEL_TEX || cca_mselect == CCA_MSELECT_TEX));
    int first_sampled_tmu = voodoo_tmu_sampled(voodoo, params, 0) ? 0 : (voodoo_tmu_sampled(voodoo, params, 1) ? 1 : -1);
    int col_x             = params->col_tiled ? REG_X_TILED : REG_X;
    int aux_x             = params->aux_tiled ? REG_X_TILED : REG_X;
    /*Without the stipple pattern only dithering reads real_y*/
    int dither_row_hoisted = (params->fbzMode & FBZ_RGB_WMASK) && dither && !((params->fbzMode & FBZ_STIPPLE) && (params->fbzMode & FBZ_STIPPLE_PATT));
#if 0
    xmm_01_w = (__m128i)0x0001000100010001ull;
    xmm_ff_w = (__m128i)0x00ff00ff00ff00ffull;
    xmm_ff_b = (__m128i)0x00000000ffffffffull;
#endif
    xmm_01_w  = _mm_set_epi32(0, 0, 0x00010001, 0x00010001);
    xmm_ff_w  = _mm_set_epi32(0, 0, 0x00ff00ff, 0x00ff00ff);
    xmm_ff_b  = _mm_set_epi32(0, 0, 0, 0x00ffffff);
    minus_254 = _mm_set_epi32(0, 0, 0xff02ff02, 0xff02ff02);
#if 0
    *(uint64_t *)&const_1_48 = 0x45b0000000000000ull;
    block_pos = 0;
    voodoo_get_depth = &code_block[block_pos];
#endif
    /*W at (%esp+4)
      Z at (%esp+12)
      new_depth at (%esp+16)*/
#if 0
    if ((params->fbzMode & FBZ_DEPTH_ENABLE) && (depth_op == DEPTHOP_NEVER)) {
            addbyte(0xC3); /*RET*/
            return;
    }
#endif
    addbyte(0x55); /*PUSH RBP*/
#if _WIN64
    /*RDI and RSI are the caller's only on Windows*/
    addbyte(0x57); /*PUSH RDI*/
    addbyte(0x56); /*PUSH RSI*/
#endif
    addbyte(0x53); /*PUSH RBX*/
    addbyte(0x41); /*PUSH R12*/
    addbyte(0x54);
    addbyte(0x41); /*PUSH R13*/
    addbyte(0x55);
    addbyte(0x41); /*PUSH R14*/
    addbyte(0x56);
    addbyte(0x41); /*PUSH R15*/
    addbyte(0x57);
#if _WIN64
    /* This code uses XMM6-XMM15, which the Windows x64 ABI makes the caller's: keep them for it. */
    addbyte(0x48); /*SUB RSP, VOODOO_WIN64_XMM_FRAME*/
    addbyte(0x81);
    addbyte(0xec);
    addlong(VOODOO_WIN64_XMM_FRAME);
    for (int i = 0; i < (int) (sizeof(voodoo_win64_xmm_saved) / sizeof(voodoo_win64_xmm_saved[0])); i++) {
        int xmm = voodoo_win64_xmm_saved[i];

        addbyte(0xf3); /*MOVDQU [RSP+i*16], XMMn*/
        if (xmm >= 8)
            addbyte(0x44);
        addbyte(0x0f);
        addbyte(0x7f);
        addbyte(0x84 | ((xmm & 7) << 3));
        addbyte(0x24);
        addlong(i * 16);
    }
#endif

    addbyte(0x49); /*MOV R10, alookup*/
    addbyte(0xb8 | (10 & 7));
    addquad((uint64_t) (uintptr_t) &alookup);
    addbyte(0x66); /*MOVDQA XMM8, xmm_01_w[R10]*/
    addbyte(0x45);
    addbyte(0x0f);
    addbyte(0x6f);
    addbyte(0x82 | (0 << 3));
    addlong(codegen_table_disp(&xmm_01_w));
    addbyte(0x66); /*MOVDQA XMM9, xmm_ff_w[R10]*/
    addbyte(0x45);
    addbyte(0x0f);
    addbyte(0x6f);
    addbyte(0x82 | (1 << 3));
    addlong(codegen_table_disp(&xmm_ff_w));
    addbyte(0x66); /*MOVDQA XMM10, xmm_ff_b[R10]*/
    addbyte(0x45);
    addbyte(0x0f);
    addbyte(0x6f);
    addbyte(0x82 | (2 << 3));
    addlong(codegen_table_disp(&xmm_ff_b));
    addbyte(0x66); /*MOVDQA XMM11, minus_254[R10]*/
    addbyte(0x45);
    addbyte(0x0f);
    addbyte(0x6f);
    addbyte(0x82 | (3 << 3));
    addlong(codegen_table_disp(&minus_254));

#if _WIN64
    addbyte(0x48); /*MOV RDI, RCX (voodoo_state)*/
    addbyte(0x89);
    addbyte(0xcf);
    addbyte(0x49); /*MOV R15, RDX (voodoo_params)*/
    addbyte(0x89);
    addbyte(0xd7);
    addbyte(0x4d); /*MOV R14, R9 (real_y)*/
    addbyte(0x89);
    addbyte(0xce);
#else
    addbyte(0x49); /*MOV R14, RCX (real_y)*/
    addbyte(0x89);
    addbyte(0xce);
    addbyte(0x49); /*MOV R15, RSI (voodoo_state)*/
    addbyte(0x89);
    addbyte(0xf7);
#endif
    addbyte(0x44); /*MOV R12D, state->x*/
    addbyte(0x8b);
    addbyte(0xa7);
    addlong(offsetof(voodoo_state_t, x));
    addbyte(0x4c); /*MOV R11, state->fb_mem*/
    addbyte(0x8b);
    addbyte(0x9f);
    addlong(offsetof(voodoo_state_t, fb_mem));
    addbyte(0x4c); /*MOV R9, state->aux_mem*/
    addbyte(0x8b);
    addbyte(0x8f);
    addlong(offsetof(voodoo_state_t, aux_mem));
    /*XMM12 = the colour deltas, XMM13 and XMM14 = the S, T and W deltas of the first sampled TMU*/
    addbyte(0xf3); /*MOVDQU XMM12, params->dBdX[R15]*/
    addbyte(0x45);
    addbyte(0x0f);
    addbyte(0x6f);
    addbyte(0xa7);
    addlong(offsetof(voodoo_params_t, dBdX));
    if (first_sampled_tmu >= 0) {
        addbyte(0xf3); /*MOVDQU XMM13, params->tmu[].dSdX[R15]*/
        addbyte(0x45);
        addbyte(0x0f);
        addbyte(0x6f);
        addbyte(0xaf);
        addlong(first_sampled_tmu ? offsetof(voodoo_params_t, tmu[1].dSdX) : offsetof(voodoo_params_t, tmu[0].dSdX));
        addbyte(0xf3); /*MOVQ XMM14, params->tmu[].dWdX[R15]*/
        addbyte(0x45);
        addbyte(0x0f);
        addbyte(0x7e);
        addbyte(0xb7);
        addlong(first_sampled_tmu ? offsetof(voodoo_params_t, tmu[1].dWdX) : offsetof(voodoo_params_t, tmu[0].dWdX));
    }

    if (dither_row_hoisted) {
        /*R14 = the dither table row of real_y*/
        addbyte(0x44); /*MOV EAX, R14D*/
        addbyte(0x89);
        addbyte(0xf0);
        addbyte(0x83); /*AND EAX, 1 or 3*/
        addbyte(0xe0);
        addbyte(dither2x2 ? 1 : 3);
        addbyte(0xc1); /*SHL EAX, 1 or 2*/
        addbyte(0xe0);
        addbyte(dither2x2 ? 1 : 2);
        addbyte(0x49); /*MOV R14, dither_rb*/
        addbyte(0xbe);
        addquad(dither2x2 ? (uintptr_t) dither_rb2x2 : (uintptr_t) dither_rb);
        addbyte(0x49); /*ADD R14, RAX*/
        addbyte(0x01);
        addbyte(0xc6);
    }

    /*XMM2 = 0 for unpacking; nothing in the loop writes it*/
    addbyte(0x66); /*PXOR XMM2, XMM2*/
    addbyte(0x0f);
    addbyte(0xef);
    addbyte(0xd2);

    loop_jump_pos = block_pos;
    if (params->fbzMode & FBZ_STIPPLE) {
        /* Stipple enabled. */
        if (params->fbzMode & FBZ_STIPPLE_PATT) {
            /* x64's BT instruction is too slow. So use TEST instead. */
            addbyte(0x4c); /* MOV RBX, R14(real_y)*/
            addbyte(0x89);
            addbyte(0xf3);

            addbyte(0x83); /* AND EBX, 3 */
            addbyte(0xe3);
            addbyte(0x03);

            addbyte(0xc1); /* SHL EBX, 3 */
            addbyte(0xe3);
            addbyte(0x03);

            addbyte(0x44); /*MOV EAX, R12D (x)*/
            addbyte(0x89);
            addbyte(0xe0);

            addbyte(0xf7); /* NOT EAX */
            addbyte(0xd0);

            addbyte(0x83); /* AND EAX, 7 */
            addbyte(0xe0);
            addbyte(0x07);

            addbyte(0x09); /* OR EAX, EBX */
            addbyte(0xc3);

            addbyte(0x88); /* MOV CL, AL */
            addbyte(0xc1);

            addbyte(0xb8); /* MOV EAX, 1*/
            addlong(1);
            
            addbyte(0xd3); /* SHL EAX, CL */
            addbyte(0xe0);

            addbyte(0x85); /* TEST state->stipple[EDI], EAX */
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, stipple));

            addbyte(0x0f); /* JZ stipple_skip_pos */
            addbyte(0x84);
            stipple_skip_pos = block_pos;
            addlong(0);
        } else {
            addbyte(0xd1); /* ROL state->stipple[EDI], 1*/
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, stipple));

            addbyte(0xf7); /* TEST state->stipple[EDI], 0x80000000 */
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, stipple));
            addlong(0x80000000);

            addbyte(0x0f); /* JZ stipple_skip_pos */
            addbyte(0x84);
            stipple_skip_pos = block_pos;
            addlong(0);
        }
    }
    addbyte(0x4c); /*MOV RSI, R15*/
    addbyte(0x89);
    addbyte(0xfe);
    if (params->col_tiled || params->aux_tiled) {
        addbyte(0x45); /*MOV R13D, R12D*/
        addbyte(0x89);
        addbyte(0xe5);
        addbyte(0x44); /*MOV EBX, R12D*/
        addbyte(0x89);
        addbyte(0xe3);
        addbyte(0x41); /*AND R13D, 63*/
        addbyte(0x83);
        addbyte(0xe5);
        addbyte(63);
        addbyte(0xc1); /*SHR EBX, 6*/
        addbyte(0xeb);
        addbyte(6);
        addbyte(0xc1); /*SHL EBX, 11  - tile is 128*32, << 12, div 2 because word index*/
        addbyte(0xe3);
        addbyte(11);
        addbyte(0x41); /*ADD R13D, EBX*/
        addbyte(0x01);
        addbyte(0xdd);
    }

    if ((params->fbzMode & FBZ_W_BUFFER) || (params->fogMode & (FOG_ENABLE | FOG_CONSTANT | FOG_Z | FOG_ALPHA)) == FOG_ENABLE) {
        addbyte(0xb8); /*MOV new_depth, 0*/
        addlong(0);
        addbyte(0x66); /*TEST w+4, 0xffff*/
        addbyte(0xf7);
        addbyte(0x87);
        addlong(offsetof(voodoo_state_t, w) + 4);
        addword(0xffff);
        addbyte(0x75); /*JNZ got_depth*/
        depth_jump_pos = block_pos;
        addbyte(0);
#if 0
        addbyte(4+5+2+3+2+5+5+3+2+2+2+/*3+*/3+2+6+4+5+2+3);
#endif
        addbyte(0x8b); /*MOV EDX, w*/
        addbyte(0x97);
        addlong(offsetof(voodoo_state_t, w));
        addbyte(0xb8); /*MOV new_depth, 0xf001*/
        addlong(0xf001);
        addbyte(0x89); /*MOV EBX, EDX*/
        addbyte(0xd3);
        addbyte(0xc1); /*SHR EDX, 16*/
        addbyte(0xea);
        addbyte(16);
        addbyte(0x74); /*JZ got_depth*/
        depth_jump_pos2 = block_pos;
        addbyte(0);
#if 0
        addbyte(5+5+3+2+2+2+/*3+*/3+2+6+4+5+2+3);
#endif
        addbyte(0xb9); /*MOV ECX, 19*/
        addlong(19);
        addbyte(0x0f); /*BSR EAX, EDX*/
        addbyte(0xbd);
        addbyte(0xc2);
        addbyte(0xba); /*MOV EDX, 15*/
        addlong(15);
        addbyte(0xf7); /*NOT EBX*/
        addbyte(0xd3);
        addbyte(0x29); /*SUB EDX, EAX - EDX = exp*/
        addbyte(0xc2);
        addbyte(0x29); /*SUB ECX, EDX*/
        addbyte(0xd1);
        addbyte(0xc1); /*SHL EDX, 12*/
        addbyte(0xe2);
        addbyte(12);
        addbyte(0xd3); /*SHR EBX, CL*/
        addbyte(0xeb);
        addbyte(0x81); /*AND EBX, 0xfff - EBX = mant*/
        addbyte(0xe3);
        addlong(0xfff);
        addbyte(0x67); /*LEA EAX, 1[EDX, EBX]*/
        addbyte(0x8d);
        addbyte(0x44);
        addbyte(0x13);
        addbyte(1);
        addbyte(0xbb); /*MOV EBX, 0xffff*/
        addlong(0xffff);
        addbyte(0x39); /*CMP EAX, EBX*/
        addbyte(0xd8);
        addbyte(0x0f); /*CMOVA EAX, EBX*/
        addbyte(0x47);
        addbyte(0xc3);

        if (depth_jump_pos)
            *(uint8_t *) &code_block[depth_jump_pos] = (block_pos - depth_jump_pos) - 1;
        if (depth_jump_pos)
            *(uint8_t *) &code_block[depth_jump_pos2] = (block_pos - depth_jump_pos2) - 1;

        if ((params->fogMode & (FOG_ENABLE | FOG_CONSTANT | FOG_Z | FOG_ALPHA)) == FOG_ENABLE) {
            addbyte(0x89); /*MOV state->w_depth[EDI], EAX*/
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, w_depth));
        }
    }
    if (!(params->fbzMode & FBZ_W_BUFFER)) {
        addbyte(0x8b); /*MOV EAX, z*/
        addbyte(0x87);
        addlong(offsetof(voodoo_state_t, z));
        addbyte(0xbb); /*MOV EBX, 0xffff*/
        addlong(0xffff);
        addbyte(0x31); /*XOR ECX, ECX*/
        addbyte(0xc9);
        addbyte(0xc1); /*SAR EAX, 12*/
        addbyte(0xf8);
        addbyte(12);
        addbyte(0x0f); /*CMOVS EAX, ECX*/
        addbyte(0x48);
        addbyte(0xc1);
        addbyte(0x39); /*CMP EAX, EBX*/
        addbyte(0xd8);
        addbyte(0x0f); /*CMOVA EAX, EBX*/
        addbyte(0x47);
        addbyte(0xc3);
    }

    if (params->fbzMode & FBZ_DEPTH_BIAS) {
        /*The bias is the signed low half of zaColor, the sum clamps to 0-0xffff like the depth itself.
          The Z path above leaves ECX = 0 and EBX = 0xffff.*/
        addbyte(0x0f); /*MOVSX EDX, word params->zaColor[ESI]*/
        addbyte(0xbf);
        addbyte(0x96);
        addlong(offsetof(voodoo_params_t, zaColor));
        if (params->fbzMode & FBZ_W_BUFFER) {
            addbyte(0x31); /*XOR ECX, ECX*/
            addbyte(0xc9);
            addbyte(0xbb); /*MOV EBX, 0xffff*/
            addlong(0xffff);
        }
        addbyte(0x01); /*ADD EAX, EDX*/
        addbyte(0xd0);
        addbyte(0x0f); /*CMOVS EAX, ECX*/
        addbyte(0x48);
        addbyte(0xc1);
        addbyte(0x39); /*CMP EAX, EBX*/
        addbyte(0xd8);
        addbyte(0x0f); /*CMOVA EAX, EBX*/
        addbyte(0x47);
        addbyte(0xc3);
    }

    addbyte(0x89); /*MOV state->new_depth[EDI], EAX*/
    addbyte(0x87);
    addlong(offsetof(voodoo_state_t, new_depth));

    if ((params->fbzMode & FBZ_DEPTH_ENABLE) && (depthop != DEPTHOP_ALWAYS) && (depthop != DEPTHOP_NEVER)) {
        addbyte(X86_REX(0, 3, aux_x, REG_AUX_MEM)); /*MOVZX EBX, [R9(aux_mem)+aux_x*2]*/
        addbyte(0x0f);
        addbyte(0xb7);
        addbyte(0x1c);
        addbyte(0x40 | ((aux_x & 7) << 3) | (REG_AUX_MEM & 7));
        if (params->fbzMode & FBZ_DEPTH_SOURCE) {
            addbyte(0x0f); /*MOVZX EAX, zaColor[RSI]*/
            addbyte(0xb7);
            addbyte(0x86);
            addlong(offsetof(voodoo_params_t, zaColor));
        }
        addbyte(0x39); /*CMP EAX, EBX*/
        addbyte(0xd8);
        if (depthop == DEPTHOP_LESSTHAN) {
            addbyte(0x0f); /*JAE skip*/
            addbyte(0x83);
            z_skip_pos = block_pos;
            addlong(0);
        } else if (depthop == DEPTHOP_EQUAL) {
            addbyte(0x0f); /*JNE skip*/
            addbyte(0x85);
            z_skip_pos = block_pos;
            addlong(0);
        } else if (depthop == DEPTHOP_LESSTHANEQUAL) {
            addbyte(0x0f); /*JA skip*/
            addbyte(0x87);
            z_skip_pos = block_pos;
            addlong(0);
        } else if (depthop == DEPTHOP_GREATERTHAN) {
            addbyte(0x0f); /*JBE skip*/
            addbyte(0x86);
            z_skip_pos = block_pos;
            addlong(0);
        } else if (depthop == DEPTHOP_NOTEQUAL) {
            addbyte(0x0f); /*JE skip*/
            addbyte(0x84);
            z_skip_pos = block_pos;
            addlong(0);
        } else if (depthop == DEPTHOP_GREATERTHANEQUAL) {
            addbyte(0x0f); /*JB skip*/
            addbyte(0x82);
            z_skip_pos = block_pos;
            addlong(0);
        } else
            fatal("Bad depth_op\n");
    } else if ((params->fbzMode & FBZ_DEPTH_ENABLE) && (depthop == DEPTHOP_NEVER)) {
        /*Every pixel fails. A bare RET here would skip the epilogue and
          return with the saved registers still on the stack.*/
        addbyte(0xe9); /*JMP skip*/
        z_skip_pos = block_pos;
        addlong(0);
    }

    /*XMM0 = colour*/
    /*XMM2 = 0 (for unpacking*/

    /*EDI = state, ESI = params*/

    if (!(params->fbzColorPath & FBZCP_TEXTURE_ENABLED)) {
        /*No texture: the colour combine may still read the texture colour and alpha, which the interpreter keeps at 0.
          state->tex_a is 0 from the triangle setup.*/
        addbyte(0x66); /*PXOR XMM0, XMM0*/
        addbyte(0x0f);
        addbyte(0xef);
        addbyte(0xc0);
    } else if ((params->textureMode[0] & TEXTUREMODE_LOCAL_MASK) == TEXTUREMODE_LOCAL || !voodoo->dual_tmus) {
        /*TMU0 only sampling local colour or only one TMU, only sample TMU0*/
        block_pos = codegen_texture_fetch(code_block, voodoo, params, state, block_pos, 0);

        addbyte(0x66); /*MOVD XMM0, EAX*/
        addbyte(0x0f);
        addbyte(0x6e);
        addbyte(0xc0);
        if (tex_a_used) {
            addbyte(0xc1); /*SHR EAX, 24*/
            addbyte(0xe8);
            addbyte(24);
            addbyte(0x89); /*MOV state->tex_a[RDI], EAX*/
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, tex_a));
        }
    } else if ((params->textureMode[0] & TEXTUREMODE_MASK) == TEXTUREMODE_PASSTHROUGH) {
        /*TMU0 in pass-through mode, only sample TMU1*/
        block_pos = codegen_texture_fetch(code_block, voodoo, params, state, block_pos, 1);

        addbyte(0x66); /*MOVD XMM0, EAX*/
        addbyte(0x0f);
        addbyte(0x6e);
        addbyte(0xc0);
        if (tex_a_used) {
            addbyte(0xc1); /*SHR EAX, 24*/
            addbyte(0xe8);
            addbyte(24);
            addbyte(0x89); /*MOV state->tex_a[RDI], EAX*/
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, tex_a));
        }
    } else {
        block_pos = codegen_texture_fetch(code_block, voodoo, params, state, block_pos, 1);

        addbyte(0x66); /*MOVD XMM3, EAX*/
        addbyte(0x0f);
        addbyte(0x6e);
        addbyte(0xd8);
        if (tc_sub_clocal_1 || tca_sub_clocal_1) {
            /*The colour combine also changes the alpha lane of XMM3, keep the texel for the alpha combine or to restore the alpha*/
            addbyte(0x41); /*MOV R8D, EAX*/
            addbyte(0x89);
            addbyte(0xc0);
        }
        if ((params->textureMode[1] & TEXTUREMODE_TRILINEAR) && (tc_sub_clocal_1 || tca_sub_clocal_1)) {
            addbyte(0x8b); /*MOV EAX, state->lod*/
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, lod));
            if (!tc_reverse_blend_1) {
                addbyte(0xbb); /*MOV EBX, 1*/
                addlong(1);
            } else {
                addbyte(0x31); /*XOR EBX, EBX*/
                addbyte(0xdb);
            }
            addbyte(0x83); /*AND EAX, 1*/
            addbyte(0xe0);
            addbyte(1);
            if (!tca_reverse_blend_1) {
                addbyte(0xb9); /*MOV ECX, 1*/
                addlong(1);
            } else {
                addbyte(0x31); /*XOR ECX, ECX*/
                addbyte(0xc9);
            }
            addbyte(0x31); /*XOR EBX, EAX*/
            addbyte(0xc3);
            addbyte(0x31); /*XOR ECX, EAX*/
            addbyte(0xc1);
            addbyte(0xc1); /*SHL EBX, 4*/
            addbyte(0xe3);
            addbyte(4);
            /*EBX = tc_reverse_blend, ECX=tca_reverse_blend*/
        }
        addbyte(0x66); /*PUNPCKLBW XMM3, XMM2*/
        addbyte(0x0f);
        addbyte(0x60);
        addbyte(0xda);
        if (tc_sub_clocal_1) {
            switch (tc_mselect_1) {
                case TC_MSELECT_ZERO:
                default:
                    addbyte(0x66); /*PXOR XMM0, XMM0*/
                    addbyte(0x0f);
                    addbyte(0xef);
                    addbyte(0xc0);
                    break;
                case TC_MSELECT_CLOCAL:
                    addbyte(0xf3); /*MOVQ XMM0, XMM3*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xc3);
                    break;
                case TC_MSELECT_AOTHER:
                    addbyte(0x66); /*PXOR XMM0, XMM0*/
                    addbyte(0x0f);
                    addbyte(0xef);
                    addbyte(0xc0);
                    break;
                case TC_MSELECT_ALOCAL:
                    addbyte(0xf2); /*PSHUFLW XMM0, XMM3, 0xff*/
                    addbyte(0x0f);
                    addbyte(0x70);
                    addbyte(0xc3);
                    addbyte(0xff);
                    break;
                case TC_MSELECT_DETAIL:
                    block_pos = codegen_detail_factor(code_block, block_pos, params, 1, 0);
                    addbyte(0x66); /*MOVD XMM0, EAX*/
                    addbyte(0x0f);
                    addbyte(0x6e);
                    addbyte(0xc0);
                    addbyte(0xf2); /*PSHUFLW XMM0, XMM0, 0*/
                    addbyte(0x0f);
                    addbyte(0x70);
                    addbyte(0xc0);
                    addbyte(0);
                    break;
                case TC_MSELECT_LOD_FRAC:
                    addbyte(0x66); /*MOVD XMM0, state->lod_frac[1]*/
                    addbyte(0x0f);
                    addbyte(0x6e);
                    addbyte(0x87);
                    addlong(offsetof(voodoo_state_t, lod_frac[1]));
                    addbyte(0xf2); /*PSHUFLW XMM0, XMM0, 0*/
                    addbyte(0x0f);
                    addbyte(0x70);
                    addbyte(0xc0);
                    addbyte(0);
                    break;
            }
            if (params->textureMode[1] & TEXTUREMODE_TRILINEAR) {
                addbyte(0x66); /*PXOR XMM0, xmm_00_ff_w[R10+RBX]*/
                addbyte(0x41);
                addbyte(0x0f);
                addbyte(0xef);
                addbyte(0x84);
                addbyte(0x1a);
                addlong(codegen_table_disp(xmm_00_ff_w));
            } else if (!tc_reverse_blend_1) {
                addbyte(0x66); /*PXOR XMM0, XMM9(xmm_ff_w)*/
                addbyte(0x41);
                addbyte(0x0f);
                addbyte(0xef);
                addbyte(0xc1);
            }
            addbyte(0x66); /*PADDW XMM0, XMM8(xmm_01_w)*/
            addbyte(0x41);
            addbyte(0x0f);
            addbyte(0xfd);
            addbyte(0xc0);
            /*Negate before the multiply, so the shift rounds like (-clocal * factor) >> 8*/
            addbyte(0xf3); /*MOVQ XMM1, XMM2*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0xca);
            addbyte(0x66); /*PSUBW XMM1, XMM3*/
            addbyte(0x0f);
            addbyte(0xf9);
            addbyte(0xcb);
            addbyte(0xf3); /*MOVQ XMM5, XMM0*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0xe8);
            addbyte(0x66); /*PMULLW XMM0, XMM1*/
            addbyte(0x0f);
            addbyte(0xd5);
            addbyte(0xc1);
            addbyte(0x66); /*PMULHW XMM5, XMM1*/
            addbyte(0x0f);
            addbyte(0xe5);
            addbyte(0xe9);
            addbyte(0x66); /*PUNPCKLWD XMM0, XMM5*/
            addbyte(0x0f);
            addbyte(0x61);
            addbyte(0xc5);
            addbyte(0x66); /*PSRAD XMM0, 8*/
            addbyte(0x0f);
            addbyte(0x72);
            addbyte(0xe0);
            addbyte(8);
            addbyte(0x66); /*PACKSSDW XMM0, XMM0*/
            addbyte(0x0f);
            addbyte(0x6b);
            addbyte(0xc0);
            addbyte(0xf3); /*MOVQ XMM1, XMM0*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0xc8);
            if (tc_add_clocal_1) {
                addbyte(0x66); /*PADDW XMM1, XMM3*/
                addbyte(0x0f);
                addbyte(0xfd);
                addbyte(0xcb);
            } else if (tc_add_alocal_1) {
                addbyte(0xf2); /*PSHUFLW XMM0, XMM3, 0xff*/
                addbyte(0x0f);
                addbyte(0x70);
                addbyte(0xc3);
                addbyte(0xff);
                addbyte(0x66); /*PADDW XMM1, XMM0*/
                addbyte(0x0f);
                addbyte(0xfd);
                addbyte(0xc8);
            }
            addbyte(0xf3); /*MOVQ XMM3, XMM1*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0xd9);
            addbyte(0x66); /*PACKUSWB XMM3, XMM3*/
            addbyte(0x0f);
            addbyte(0x67);
            addbyte(0xdb);
            addbyte(0x66); /*PUNPCKLBW XMM3, XMM2*/
            addbyte(0x0f);
            addbyte(0x60);
            addbyte(0xda);
            if (!tca_sub_clocal_1) {
                /*Without an alpha combine TMU1 passes its texel alpha on unchanged*/
                addbyte(0x44); /*MOV EBX, R8D*/
                addbyte(0x89);
                addbyte(0xc3);
                addbyte(0xc1); /*SHR EBX, 24*/
                addbyte(0xeb);
                addbyte(24);
                addbyte(0x66); /*PINSRW XMM3, EBX, 3*/
                addbyte(0x0f);
                addbyte(0xc4);
                addbyte(0xdb);
                addbyte(3);
            }
        }

        if (tca_sub_clocal_1) {
            addbyte(0x44); /*MOV EBX, R8D*/
            addbyte(0x89);
            addbyte(0xc3);
            addbyte(0xc1); /*SHR EBX, 24*/
            addbyte(0xeb);
            addbyte(24);
            switch (tca_mselect_1) {
                case TCA_MSELECT_ZERO:
                default:
                    addbyte(0x31); /*XOR EAX, EAX*/
                    addbyte(0xc0);
                    break;
                case TCA_MSELECT_CLOCAL:
                    addbyte(0x89); /*MOV EAX, EBX*/
                    addbyte(0xd8);
                    break;
                case TCA_MSELECT_AOTHER:
                    addbyte(0x31); /*XOR EAX, EAX*/
                    addbyte(0xc0);
                    break;
                case TCA_MSELECT_ALOCAL:
                    addbyte(0x89); /*MOV EAX, EBX*/
                    addbyte(0xd8);
                    break;
                case TCA_MSELECT_DETAIL:
                    block_pos = codegen_detail_factor(code_block, block_pos, params, 1, 0);
                    break;
                case TCA_MSELECT_LOD_FRAC:
                    addbyte(0x8b); /*MOV EAX, state->lod_frac[1]*/
                    addbyte(0x87);
                    addlong(offsetof(voodoo_state_t, lod_frac[1]));
                    break;
            }
            if (params->textureMode[1] & TEXTUREMODE_TRILINEAR) {
                addbyte(0x41); /*XOR EAX, i_00_ff_w[R10+RCX*4]*/
                addbyte(0x33);
                addbyte(0x84);
                addbyte(0x8a);
                addlong(codegen_table_disp(i_00_ff_w));
            } else if (!tca_reverse_blend_1) {
                addbyte(0x35); /*XOR EAX, 0xff*/
                addlong(0xff);
            }
            addbyte(0x83); /*ADD EAX, 1*/
            addbyte(0xc0);
            addbyte(1);
            addbyte(0x0f); /*IMUL EAX, EBX*/
            addbyte(0xaf);
            addbyte(0xc3);
            addbyte(0xb9); /*MOV ECX, 0xff*/
            addlong(0xff);
            addbyte(0xf7); /*NEG EAX*/
            addbyte(0xd8);
            addbyte(0xc1); /*SAR EAX, 8*/
            addbyte(0xf8);
            addbyte(8);
            if (tca_add_clocal_1 || tca_add_alocal_1) {
                addbyte(0x01); /*ADD EAX, EBX*/
                addbyte(0xd8);
            }
            addbyte(0x31); /*XOR EDX, EDX*/
            addbyte(0xd2);
            addbyte(0x85); /*TEST EAX, EAX*/
            addbyte(0xc0);
            addbyte(0x0f); /*CMOVS EAX, EDX*/
            addbyte(0x48);
            addbyte(0xc2);
            addbyte(0x39); /*CMP ECX, EAX*/
            addbyte(0xc1);
            addbyte(0x0f); /*CMOVA ECX, EAX*/
            addbyte(0x47);
            addbyte(0xc8);
            addbyte(0x66); /*PINSRW XMM3, ECX, 3*/
            addbyte(0x0f);
            addbyte(0xc4);
            addbyte(0xd9);
            addbyte(3);
        }

        block_pos = codegen_texture_fetch(code_block, voodoo, params, state, block_pos, 0);

        addbyte(0x66); /*MOVD XMM0, EAX*/
        addbyte(0x0f);
        addbyte(0x6e);
        addbyte(0xc0);
        addbyte(0x66); /*MOVD XMM7, EAX*/
        addbyte(0x0f);
        addbyte(0x6e);
        addbyte(0xf8);

        if (params->textureMode[0] & TEXTUREMODE_TRILINEAR) {
            addbyte(0x8b); /*MOV EAX, state->lod*/
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, lod));
            if (!tc_reverse_blend) {
                addbyte(0xbb); /*MOV EBX, 1*/
                addlong(1);
            } else {
                addbyte(0x31); /*XOR EBX, EBX*/
                addbyte(0xdb);
            }
            addbyte(0x83); /*AND EAX, 1*/
            addbyte(0xe0);
            addbyte(1);
            if (!tca_reverse_blend) {
                addbyte(0xb9); /*MOV ECX, 1*/
                addlong(1);
            } else {
                addbyte(0x31); /*XOR ECX, ECX*/
                addbyte(0xc9);
            }
            addbyte(0x31); /*XOR EBX, EAX*/
            addbyte(0xc3);
            addbyte(0x31); /*XOR ECX, EAX*/
            addbyte(0xc1);
            addbyte(0xc1); /*SHL EBX, 4*/
            addbyte(0xe3);
            addbyte(4);
            /*EBX = tc_reverse_blend, ECX=tca_reverse_blend*/
        }

        /*XMM0 = TMU0 output, XMM3 = TMU1 output*/

        addbyte(0x66); /*PUNPCKLBW XMM0, XMM2*/
        addbyte(0x0f);
        addbyte(0x60);
        addbyte(0xc2);
        if (tc_zero_other) {
            addbyte(0x66); /*PXOR XMM1, XMM1*/
            addbyte(0x0f);
            addbyte(0xef);
            addbyte(0xc9);
        } else {
            addbyte(0xf3); /*MOV XMM1, XMM3*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0xcb);
        }
        if (tc_sub_clocal) {
            addbyte(0x66); /*PSUBW XMM1, XMM0*/
            addbyte(0x0f);
            addbyte(0xf9);
            addbyte(0xc8);
        }

        /*Factor zero, not reversed: (other * 256) >> 8 leaves XMM1 as it is*/
        int tc_factor_one = (tc_mselect == TC_MSELECT_ZERO || tc_mselect > TC_MSELECT_LOD_FRAC) && !tc_reverse_blend && !(params->textureMode[0] & TEXTUREMODE_TRILINEAR);
        if (!tc_factor_one) {
            switch (tc_mselect) {
                case TC_MSELECT_ZERO:
                default:
                    addbyte(0x66); /*PXOR XMM4, XMM4*/
                    addbyte(0x0f);
                    addbyte(0xef);
                    addbyte(0xe4);
                    break;
                case TC_MSELECT_CLOCAL:
                    addbyte(0xf3); /*MOV XMM4, XMM0*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xe0);
                    break;
                case TC_MSELECT_AOTHER:
                    addbyte(0xf2); /*PSHUFLW XMM4, XMM3, 3, 3, 3, 3*/
                    addbyte(0x0f);
                    addbyte(0x70);
                    addbyte(0xe3);
                    addbyte(0xff);
                    break;
                case TC_MSELECT_ALOCAL:
                    addbyte(0xf2); /*PSHUFLW XMM4, XMM0, 3, 3, 3, 3*/
                    addbyte(0x0f);
                    addbyte(0x70);
                    addbyte(0xe0);
                    addbyte(0xff);
                    break;
                case TC_MSELECT_DETAIL:
                    block_pos = codegen_detail_factor(code_block, block_pos, params, 0, 0);
                    addbyte(0x66); /*MOVD XMM4, EAX*/
                    addbyte(0x0f);
                    addbyte(0x6e);
                    addbyte(0xe0);
                    addbyte(0xf2); /*PSHUFLW XMM4, XMM4, 0*/
                    addbyte(0x0f);
                    addbyte(0x70);
                    addbyte(0xe4);
                    addbyte(0);
                    break;
                case TC_MSELECT_LOD_FRAC:
                    addbyte(0x66); /*MOVD XMM0, state->lod_frac[0]*/
                    addbyte(0x0f);
                    addbyte(0x6e);
                    addbyte(0xa7);
                    addlong(offsetof(voodoo_state_t, lod_frac[0]));
                    addbyte(0xf2); /*PSHUFLW XMM0, XMM0, 0*/
                    addbyte(0x0f);
                    addbyte(0x70);
                    addbyte(0xe4);
                    addbyte(0);
                    break;
            }
            if (params->textureMode[0] & TEXTUREMODE_TRILINEAR) {
                addbyte(0x66); /*PXOR XMM4, xmm_00_ff_w[R10+RBX]*/
                addbyte(0x41);
                addbyte(0x0f);
                addbyte(0xef);
                addbyte(0xa4);
                addbyte(0x1a);
                addlong(codegen_table_disp(xmm_00_ff_w));
            } else if (!tc_reverse_blend) {
                addbyte(0x66); /*PXOR XMM4, XMM9(xmm_ff_w)*/
                addbyte(0x41);
                addbyte(0x0f);
                addbyte(0xef);
                addbyte(0xe1);
            }
            addbyte(0x66); /*PADDW XMM4, XMM8(xmm_01_w)*/
            addbyte(0x41);
            addbyte(0x0f);
            addbyte(0xfd);
            addbyte(0xe0);
            addbyte(0xf3); /*MOVQ XMM5, XMM1*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0xe9);
            addbyte(0x66); /*PMULLW XMM1, XMM4*/
            addbyte(0x0f);
            addbyte(0xd5);
            addbyte(0xcc);
        }

        if (tca_sub_clocal) {
            addbyte(0x66); /*MOV EBX, XMM7*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0xfb);
        }

        if (!tc_factor_one) {
            addbyte(0x66); /*PMULHW XMM5, XMM4*/
            addbyte(0x0f);
            addbyte(0xe5);
            addbyte(0xec);
            addbyte(0x66); /*PUNPCKLWD XMM1, XMM5*/
            addbyte(0x0f);
            addbyte(0x61);
            addbyte(0xcd);
            addbyte(0x66); /*PSRAD XMM1, 8*/
            addbyte(0x0f);
            addbyte(0x72);
            addbyte(0xe1);
            addbyte(8);
            addbyte(0x66); /*PACKSSDW XMM1, XMM1*/
            addbyte(0x0f);
            addbyte(0x6b);
            addbyte(0xc9);
        }

        if (tca_sub_clocal) {
            addbyte(0xc1); /*SHR EBX, 24*/
            addbyte(0xeb);
            addbyte(24);
        }

        if (tc_add_clocal) {
            addbyte(0x66); /*PADDW XMM1, XMM0*/
            addbyte(0x0f);
            addbyte(0xfd);
            addbyte(0xc8);
        } else if (tc_add_alocal) {
            addbyte(0xf2); /*PSHUFLW XMM4, XMM0, 3, 3, 3, 3*/
            addbyte(0x0f);
            addbyte(0x70);
            addbyte(0xe0);
            addbyte(0xff);
            addbyte(0x66); /*PADDW XMM1, XMM4*/
            addbyte(0x0f);
            addbyte(0xfd);
            addbyte(0xcc);
        }

        addbyte(0x66); /*PACKUSWB XMM0, XMM0*/
        addbyte(0x0f);
        addbyte(0x67);
        addbyte(0xc0);
        addbyte(0x66); /*PACKUSWB XMM3, XMM3*/
        addbyte(0x0f);
        addbyte(0x67);
        addbyte(0xdb);
        addbyte(0x66); /*PACKUSWB XMM1, XMM1*/
        addbyte(0x0f);
        addbyte(0x67);
        addbyte(0xc9);
        if (tc_invert_output) {
            addbyte(0x66); /*PXOR XMM1, XMM10(xmm_ff_b)*/
            addbyte(0x41);
            addbyte(0x0f);
            addbyte(0xef);
            addbyte(0xca);
        }

        if (tex_a_used) {
            if (tca_zero_other) {
                addbyte(0x31); /*XOR EAX, EAX*/
                addbyte(0xc0);
            } else {
                addbyte(0x66); /*MOV EAX, XMM3*/
                addbyte(0x0f);
                addbyte(0x7e);
                addbyte(0xd8);
                addbyte(0xc1); /*SHR EAX, 24*/
                addbyte(0xe8);
                addbyte(24);
            }
            if (tca_sub_clocal) {
                addbyte(0x29); /*SUB EAX, EBX*/
                addbyte(0xd8);
            }
            switch (tca_mselect) {
                case TCA_MSELECT_ZERO:
                default:
                    addbyte(0x31); /*XOR EBX, EBX*/
                    addbyte(0xdb);
                    break;
                case TCA_MSELECT_CLOCAL:
                    addbyte(0x66); /*MOV EBX, XMM7*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xfb);
                    addbyte(0xc1); /*SHR EBX, 24*/
                    addbyte(0xeb);
                    addbyte(24);
                    break;
                case TCA_MSELECT_AOTHER:
                    addbyte(0x66); /*MOV EBX, XMM3*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xdb);
                    addbyte(0xc1); /*SHR EBX, 24*/
                    addbyte(0xeb);
                    addbyte(24);
                    break;
                case TCA_MSELECT_ALOCAL:
                    addbyte(0x66); /*MOV EBX, XMM7*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xfb);
                    addbyte(0xc1); /*SHR EBX, 24*/
                    addbyte(0xeb);
                    addbyte(24);
                    break;
                case TCA_MSELECT_DETAIL:
                    block_pos = codegen_detail_factor(code_block, block_pos, params, 0, 3);
                    break;
                case TCA_MSELECT_LOD_FRAC:
                    addbyte(0x8b); /*MOV EBX, state->lod_frac[0]*/
                    addbyte(0x9f);
                    addlong(offsetof(voodoo_state_t, lod_frac[0]));
                    break;
            }
            if (params->textureMode[0] & TEXTUREMODE_TRILINEAR) {
                addbyte(0x41); /*XOR EBX, i_00_ff_w[R10+RCX*4]*/
                addbyte(0x33);
                addbyte(0x9c);
                addbyte(0x8a);
                addlong(codegen_table_disp(i_00_ff_w));
            } else if (!tca_reverse_blend) {
                addbyte(0x81); /*XOR EBX, 0xFF*/
                addbyte(0xf3);
                addlong(0xff);
            }

            addbyte(0x83); /*ADD EBX, 1*/
            addbyte(0xc3);
            addbyte(1);
            addbyte(0x0f); /*IMUL EAX, EBX*/
            addbyte(0xaf);
            addbyte(0xc3);
            addbyte(0x31); /*XOR EDX, EDX*/
            addbyte(0xd2);
            addbyte(0xc1); /*SAR EAX, 8*/
            addbyte(0xf8);
            addbyte(8);
            if (tca_add_clocal || tca_add_alocal) {
                addbyte(0x66); /*MOV EBX, XMM7*/
                addbyte(0x0f);
                addbyte(0x7e);
                addbyte(0xfb);
                addbyte(0xc1); /*SHR EBX, 24*/
                addbyte(0xeb);
                addbyte(24);
                addbyte(0x01); /*ADD EAX, EBX*/
                addbyte(0xd8);
            }
            addbyte(0x0f); /*CMOVS EAX, EDX*/
            addbyte(0x48);
            addbyte(0xc2);
            addbyte(0xba); /*MOV EDX, 0xff*/
            addlong(0xff);
            addbyte(0x3d); /*CMP EAX, 0xff*/
            addlong(0xff);
            addbyte(0x0f); /*CMOVA EAX, EDX*/
            addbyte(0x47);
            addbyte(0xc2);
            if (tca_invert_output) {
                addbyte(0x35); /*XOR EAX, 0xff*/
                addlong(0xff);
            }

            addbyte(0x89); /*MOV state->tex_a[EDI], EAX*/
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, tex_a));
        }

        addbyte(0xf3); /*MOVQ XMM0, XMM1*/
        addbyte(0x0f);
        addbyte(0x7e);
        addbyte(0xc1);
    }
    if (cc_mselect == CC_MSELECT_TEXRGB) {
        addbyte(0xf3); /*MOVD XMM4, XMM0*/
        addbyte(0x0f);
        addbyte(0x7e);
        addbyte(0xe0);
    }

    if ((params->fbzMode & FBZ_CHROMAKEY)) {
        switch (_rgb_sel) {
            case CC_LOCALSELECT_ITER_RGB:
                addbyte(0xf3); /*MOVDQU XMM0, ib*/ /* ir, ig and ib must be in same dqword!*/
                addbyte(0x0f);
                addbyte(0x6f);
                addbyte(0x87);
                addlong(offsetof(voodoo_state_t, ib));
                addbyte(0x66); /*PSRAD XMM0, 12*/
                addbyte(0x0f);
                addbyte(0x72);
                addbyte(0xe0);
                addbyte(12);
                addbyte(0x66); /*PACKSSDW XMM0, XMM0*/
                addbyte(0x0f);
                addbyte(0x6b);
                addbyte(0xc0);
                addbyte(0x66); /*PACKUSWB XMM0, XMM0*/
                addbyte(0x0f);
                addbyte(0x67);
                addbyte(0xc0);
                addbyte(0x66); /*MOVD EAX, XMM0*/
                addbyte(0x0f);
                addbyte(0x7e);
                addbyte(0xc0);
                break;
            case CC_LOCALSELECT_COLOR1:
                addbyte(0x8b); /*MOV EAX, params->color1[RSI]*/
                addbyte(0x86);
                addlong(offsetof(voodoo_params_t, color1));
                break;
            case CC_LOCALSELECT_TEX:
                addbyte(0x66); /*MOVD EAX, XMM0*/
                addbyte(0x0f);
                addbyte(0x7e);
                addbyte(0xc0);
                break;
        }
        addbyte(0x8b); /*MOV EBX, params->chromaKey[ESI]*/
        addbyte(0x9e);
        addlong(offsetof(voodoo_params_t, chromaKey));
        addbyte(0x31); /*XOR EBX, EAX*/
        addbyte(0xc3);
        addbyte(0x81); /*AND EBX, 0xffffff*/
        addbyte(0xe3);
        addlong(0xffffff);
        addbyte(0x0f); /*JE skip*/
        addbyte(0x84);
        chroma_skip_pos = block_pos;
        addlong(0);
    }

    if (voodoo->trexInit1[0] & (1 << 18)) {
        addbyte(0xb8); /*MOV EAX, tmuConfig*/
        addlong(voodoo->tmuConfig);
        addbyte(0x66); /*MOVD XMM0, EAX*/
        addbyte(0x0f);
        addbyte(0x6e);
        addbyte(0xc0);
    }

    if (alpha_used) {
        /*EBX = a_other*/
        switch (a_sel) {
            case A_SEL_ITER_A:
                addbyte(0x8b); /*MOV EBX, state->ia*/
                addbyte(0x9f);
                addlong(offsetof(voodoo_state_t, ia));
                addbyte(0x31); /*XOR EAX, EAX*/
                addbyte(0xc0);
                addbyte(0xba); /*MOV EDX, 0xff*/
                addlong(0xff);
                addbyte(0xc1); /*SAR EBX, 12*/
                addbyte(0xfb);
                addbyte(12);
                addbyte(0x0f); /*CMOVS EBX, EAX*/
                addbyte(0x48);
                addbyte(0xd8);
                addbyte(0x39); /*CMP EBX, EDX*/
                addbyte(0xd3);
                addbyte(0x0f); /*CMOVA EBX, EDX*/
                addbyte(0x47);
                addbyte(0xda);
                break;
            case A_SEL_TEX:
                addbyte(0x8b); /*MOV EBX, state->tex_a*/
                addbyte(0x9f);
                addlong(offsetof(voodoo_state_t, tex_a));
                break;
            case A_SEL_COLOR1:
                addbyte(0x0f); /*MOVZX EBX, params->color1+3*/
                addbyte(0xb6);
                addbyte(0x9e);
                addlong(offsetof(voodoo_params_t, color1) + 3);
                break;
            default:
                addbyte(0x31); /*XOR EBX, EBX*/
                addbyte(0xdb);
                break;
        }
        if (params->fbzMode & FBZ_ALPHA_MASK) {
            addbyte(0xf7); /*TEST EBX, 1*/
            addbyte(0xc3);
            addlong(1);
            addbyte(0x0f); /* JZ amask_skip_pos */
            addbyte(0x84);
            amask_skip_pos = block_pos;
            addlong(0);
        }
        /*ECX = a_local*/
        switch (cca_localselect) {
            case CCA_LOCALSELECT_ITER_A:
                if (a_sel == A_SEL_ITER_A) {
                    addbyte(0x89); /*MOV ECX, EBX*/
                    addbyte(0xd9);
                } else {
                    addbyte(0x8b); /*MOV ECX, state->ia*/
                    addbyte(0x8f);
                    addlong(offsetof(voodoo_state_t, ia));
                    addbyte(0x31); /*XOR EAX, EAX*/
                    addbyte(0xc0);
                    addbyte(0xba); /*MOV EDX, 0xff*/
                    addlong(0xff);
                    addbyte(0xc1); /*SAR ECX, 12*/
                    addbyte(0xf9);
                    addbyte(12);
                    addbyte(0x0f); /*CMOVS ECX, EAX*/
                    addbyte(0x48);
                    addbyte(0xc8);
                    addbyte(0x39); /*CMP ECX, EDX*/
                    addbyte(0xd1);
                    addbyte(0x0f); /*CMOVA ECX, EDX*/
                    addbyte(0x47);
                    addbyte(0xca);
                }
                break;
            case CCA_LOCALSELECT_COLOR0:
                addbyte(0x0f); /*MOVZX ECX, params->color0+3*/
                addbyte(0xb6);
                addbyte(0x8e);
                addlong(offsetof(voodoo_params_t, color0) + 3);
                break;
            case CCA_LOCALSELECT_ITER_Z:
                addbyte(0x8b); /*MOV ECX, state->z*/
                addbyte(0x8f);
                addlong(offsetof(voodoo_state_t, z));
                if (a_sel != A_SEL_ITER_A) {
                    addbyte(0x31); /*XOR EAX, EAX*/
                    addbyte(0xc0);
                    addbyte(0xba); /*MOV EDX, 0xff*/
                    addlong(0xff);
                }
                addbyte(0xc1); /*SAR ECX, 20*/
                addbyte(0xf9);
                addbyte(20);
                addbyte(0x0f); /*CMOVS ECX, EAX*/
                addbyte(0x48);
                addbyte(0xc8);
                addbyte(0x39); /*CMP ECX, EDX*/
                addbyte(0xd1);
                addbyte(0x0f); /*CMOVA ECX, EDX*/
                addbyte(0x47);
                addbyte(0xca);
                break;

            default:
                addbyte(0xb9); /*MOV ECX, 0xff*/
                addlong(0xff);
                break;
        }

        if (cca_zero_other) {
            addbyte(0x31); /*XOR EDX, EDX*/
            addbyte(0xd2);
        } else {
            addbyte(0x89); /*MOV EDX, EBX*/
            addbyte(0xda);
        }

        if (cca_sub_clocal) {
            addbyte(0x29); /*SUB EDX, ECX*/
            addbyte(0xca);
        }
    }

    if (cc_sub_clocal || cc_mselect == 1 || cc_add == 1) {
        /*XMM1 = local*/
        if (!cc_localselect_override) {
            if (cc_localselect) {
                addbyte(0x66); /*MOVD XMM1, params->color0*/
                addbyte(0x0f);
                addbyte(0x6e);
                addbyte(0x8e);
                addlong(offsetof(voodoo_params_t, color0));
            } else {
                addbyte(0xf3); /*MOVDQU XMM1, ib*/ /* ir, ig and ib must be in same dqword!*/
                addbyte(0x0f);
                addbyte(0x6f);
                addbyte(0x8f);
                addlong(offsetof(voodoo_state_t, ib));
                addbyte(0x66); /*PSRAD XMM1, 12*/
                addbyte(0x0f);
                addbyte(0x72);
                addbyte(0xe1);
                addbyte(12);
                addbyte(0x66); /*PACKSSDW XMM1, XMM1*/
                addbyte(0x0f);
                addbyte(0x6b);
                addbyte(0xc9);
                addbyte(0x66); /*PACKUSWB XMM1, XMM1*/
                addbyte(0x0f);
                addbyte(0x67);
                addbyte(0xc9);
            }
        } else {
            addbyte(0xf6); /*TEST state->tex_a, 0x80*/
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, tex_a));
            addbyte(0x80);
            addbyte(0x74); /*JZ !cc_localselect*/
            addbyte(8 + 2);
            addbyte(0x66); /*MOVD XMM1, params->color0*/
            addbyte(0x0f);
            addbyte(0x6e);
            addbyte(0x8e);
            addlong(offsetof(voodoo_params_t, color0));
            addbyte(0xeb); /*JMP +*/
            addbyte(8 + 5 + 4 + 4);
            /*!cc_localselect:*/
            addbyte(0xf3); /*MOVDQU XMM1, ib*/ /* ir, ig and ib must be in same dqword!*/
            addbyte(0x0f);
            addbyte(0x6f);
            addbyte(0x8f);
            addlong(offsetof(voodoo_state_t, ib));
            addbyte(0x66); /*PSRAD XMM1, 12*/
            addbyte(0x0f);
            addbyte(0x72);
            addbyte(0xe1);
            addbyte(12);
            addbyte(0x66); /*PACKSSDW XMM1, XMM1*/
            addbyte(0x0f);
            addbyte(0x6b);
            addbyte(0xc9);
            addbyte(0x66); /*PACKUSWB XMM1, XMM1*/
            addbyte(0x0f);
            addbyte(0x67);
            addbyte(0xc9);
        }
        addbyte(0x66); /*PUNPCKLBW XMM1, XMM2*/
        addbyte(0x0f);
        addbyte(0x60);
        addbyte(0xca);
    }
    if (!cc_zero_other) {
        if (_rgb_sel == CC_LOCALSELECT_ITER_RGB) {
            addbyte(0xf3); /*MOVDQU XMM0, ib*/ /* ir, ig and ib must be in same dqword!*/
            addbyte(0x0f);
            addbyte(0x6f);
            addbyte(0x87);
            addlong(offsetof(voodoo_state_t, ib));
            addbyte(0x66); /*PSRAD XMM0, 12*/
            addbyte(0x0f);
            addbyte(0x72);
            addbyte(0xe0);
            addbyte(12);
            addbyte(0x66); /*PACKSSDW XMM0, XMM0*/
            addbyte(0x0f);
            addbyte(0x6b);
            addbyte(0xc0);
            addbyte(0x66); /*PACKUSWB XMM0, XMM0*/
            addbyte(0x0f);
            addbyte(0x67);
            addbyte(0xc0);
        } else if (_rgb_sel == CC_LOCALSELECT_TEX) {
#if 0
                        addbyte(0xf3); /*MOVDQU XMM0, state->tex_b*/
                        addbyte(0x0f);
                        addbyte(0x6f);
                        addbyte(0x87);
                        addlong(offsetof(voodoo_state_t, tex_b));
                        addbyte(0x66); /*PACKSSDW XMM0, XMM0*/
                        addbyte(0x0f);
                        addbyte(0x6b);
                        addbyte(0xc0);
                        addbyte(0x66); /*PACKUSWB XMM0, XMM0*/
                        addbyte(0x0f);
                        addbyte(0x67);
                        addbyte(0xc0);
#endif
        } else if (_rgb_sel == CC_LOCALSELECT_COLOR1) {
            addbyte(0x66); /*MOVD XMM0, params->color1*/
            addbyte(0x0f);
            addbyte(0x6e);
            addbyte(0x86);
            addlong(offsetof(voodoo_params_t, color1));
        } else {
            /*MOVD XMM0, src_r*/
        }
        addbyte(0x66); /*PUNPCKLBW XMM0, XMM2*/
        addbyte(0x0f);
        addbyte(0x60);
        addbyte(0xc2);
        if (cc_sub_clocal) {
            addbyte(0x66); /*PSUBW XMM0, XMM1*/
            addbyte(0x0f);
            addbyte(0xf9);
            addbyte(0xc1);
        }
    } else {
        addbyte(0x66); /*PXOR XMM0, XMM0*/
        addbyte(0x0f);
        addbyte(0xef);
        addbyte(0xc0);
        if (cc_sub_clocal) {
            addbyte(0x66); /*PSUBW XMM0, XMM1*/
            addbyte(0x0f);
            addbyte(0xf9);
            addbyte(0xc1);
        }
    }

    if (alpha_used) {
        if (!(cca_mselect == 0 && cca_reverse_blend == 0)) {
            switch (cca_mselect) {
                case CCA_MSELECT_ALOCAL:
                    addbyte(0x89); /*MOV EAX, ECX*/
                    addbyte(0xc8);
                    break;
                case CCA_MSELECT_AOTHER:
                    addbyte(0x89); /*MOV EAX, EBX*/
                    addbyte(0xd8);
                    break;
                case CCA_MSELECT_ALOCAL2:
                    addbyte(0x89); /*MOV EAX, ECX*/
                    addbyte(0xc8);
                    break;
                case CCA_MSELECT_TEX:
                    addbyte(0x0f); /*MOVZX EAX, state->tex_a*/
                    addbyte(0xb6);
                    addbyte(0x87);
                    addlong(offsetof(voodoo_state_t, tex_a));
                    break;

                case CCA_MSELECT_ZERO:
                default:
                    addbyte(0x31); /*XOR EAX, EAX*/
                    addbyte(0xc0);
                    break;
            }
            if (!cca_reverse_blend) {
                addbyte(0x35); /*XOR EAX, 0xff*/
                addlong(0xff);
            }
            addbyte(0x83); /*ADD EAX, 1*/
            addbyte(0xc0);
            addbyte(1);
            addbyte(0x0f); /*IMUL EDX, EAX*/
            addbyte(0xaf);
            addbyte(0xd0);
            /*Arithmetic shift, a_other - a_local can be negative*/
            addbyte(0xc1); /*SAR EDX, 8*/
            addbyte(0xfa);
            addbyte(8);
        }
    }

    if (alpha_used) {
        addbyte(0x31); /*XOR EAX, EAX*/
        addbyte(0xc0);
    }

    if (!(cc_mselect == 0 && cc_reverse_blend == 0) && cc_mselect == CC_MSELECT_AOTHER) {
        /*XMM3 = a_other*/
        addbyte(0x66); /*MOVD XMM3, EBX*/
        addbyte(0x0f);
        addbyte(0x6e);
        addbyte(0xdb);
        addbyte(0xf2); /*PSHUFLW XMM3, XMM3, 0*/
        addbyte(0x0f);
        addbyte(0x70);
        addbyte(0xdb);
        addbyte(0x00);
    }

    if (cca_add && alpha_used) {
        addbyte(0x01); /*ADD EDX, ECX*/
        addbyte(0xca);
    }

    if (alpha_used) {
        addbyte(0x85); /*TEST EDX, EDX*/
        addbyte(0xd2);
        addbyte(0x0f); /*CMOVS EDX, EAX*/
        addbyte(0x48);
        addbyte(0xd0);
        addbyte(0xb8); /*MOV EAX, 0xff*/
        addlong(0xff);
        addbyte(0x81); /*CMP EDX, 0xff*/
        addbyte(0xfa);
        addlong(0xff);
        addbyte(0x0f); /*CMOVA EDX, EAX*/
        addbyte(0x47);
        addbyte(0xd0);
        if (cca_invert_output) {
            addbyte(0x81); /*XOR EDX, 0xff*/
            addbyte(0xf2);
            addlong(0xff);
        }
    }

    if (!(cc_mselect == 0 && cc_reverse_blend == 0)) {
        switch (cc_mselect) {
            case CC_MSELECT_ZERO:
                addbyte(0x66); /*PXOR XMM3, XMM3*/
                addbyte(0x0f);
                addbyte(0xef);
                addbyte(0xdb);
                break;
            case CC_MSELECT_CLOCAL:
                addbyte(0xf3); /*MOV XMM3, XMM1*/
                addbyte(0x0f);
                addbyte(0x7e);
                addbyte(0xd9);
                break;
            case CC_MSELECT_ALOCAL:
                addbyte(0x66); /*MOVD XMM3, ECX*/
                addbyte(0x0f);
                addbyte(0x6e);
                addbyte(0xd9);
                addbyte(0xf2); /*PSHUFLW XMM3, XMM3, 0*/
                addbyte(0x0f);
                addbyte(0x70);
                addbyte(0xdb);
                addbyte(0x00);
                break;
            case CC_MSELECT_AOTHER:
                /*Handled above*/
                break;
            case CC_MSELECT_TEX:
                addbyte(0x66); /*PINSRW XMM3, state->tex_a, 0*/
                addbyte(0x0f);
                addbyte(0xc4);
                addbyte(0x9f);
                addlong(offsetof(voodoo_state_t, tex_a));
                addbyte(0);
                addbyte(0x66); /*PINSRW XMM3, state->tex_a, 1*/
                addbyte(0x0f);
                addbyte(0xc4);
                addbyte(0x9f);
                addlong(offsetof(voodoo_state_t, tex_a));
                addbyte(1);
                addbyte(0x66); /*PINSRW XMM3, state->tex_a, 2*/
                addbyte(0x0f);
                addbyte(0xc4);
                addbyte(0x9f);
                addlong(offsetof(voodoo_state_t, tex_a));
                addbyte(2);
                break;
            case CC_MSELECT_TEXRGB:
                addbyte(0x66); /*PUNPCKLBW XMM4, XMM2*/
                addbyte(0x0f);
                addbyte(0x60);
                addbyte(0xe2);
                addbyte(0xf3); /*MOVQ XMM3, XMM4*/
                addbyte(0x0f);
                addbyte(0x7e);
                addbyte(0xdc);
                break;
            default:
                addbyte(0x66); /*PXOR XMM3, XMM3*/
                addbyte(0x0f);
                addbyte(0xef);
                addbyte(0xdb);
                break;
        }
        addbyte(0xf3); /*MOV XMM4, XMM0*/
        addbyte(0x0f);
        addbyte(0x7e);
        addbyte(0xe0);
        if (!cc_reverse_blend) {
            addbyte(0x66); /*PXOR XMM3, XMM9(xmm_ff_w)*/
            addbyte(0x41);
            addbyte(0x0f);
            addbyte(0xef);
            addbyte(0xd9);
        }
        addbyte(0x66); /*PADDW XMM3, XMM8(xmm_01_w)*/
        addbyte(0x41);
        addbyte(0x0f);
        addbyte(0xfd);
        addbyte(0xd8);
        addbyte(0x66); /*PMULLW XMM0, XMM3*/
        addbyte(0x0f);
        addbyte(0xd5);
        addbyte(0xc3);
        addbyte(0x66); /*PMULHW XMM4, XMM3*/
        addbyte(0x0f);
        addbyte(0xe5);
        addbyte(0xe3);
        addbyte(0x66); /*PUNPCKLWD XMM0, XMM4*/
        addbyte(0x0f);
        addbyte(0x61);
        addbyte(0xc4);
        addbyte(0x66); /*PSRLD XMM0, 8*/
        addbyte(0x0f);
        addbyte(0x72);
        addbyte(0xe0);
        addbyte(8);
        addbyte(0x66); /*PACKSSDW XMM0, XMM0*/
        addbyte(0x0f);
        addbyte(0x6b);
        addbyte(0xc0);
    }

    if (cc_add == CC_ADD_CLOCAL) {
        addbyte(0x66); /*PADDW XMM0, XMM1*/
        addbyte(0x0f);
        addbyte(0xfd);
        addbyte(0xc1);
    } else if (cc_add == CC_ADD_ALOCAL) {
        addbyte(0x66); /*MOVD XMM3, ECX*/
        addbyte(0x0f);
        addbyte(0x6e);
        addbyte(0xd9);
        addbyte(0xf2); /*PSHUFLW XMM3, XMM3, 0*/
        addbyte(0x0f);
        addbyte(0x70);
        addbyte(0xdb);
        addbyte(0x00);
        addbyte(0x66); /*PADDW XMM0, XMM3*/
        addbyte(0x0f);
        addbyte(0xfd);
        addbyte(0xc3);
    }

    addbyte(0x66); /*PACKUSWB XMM0, XMM0*/
    addbyte(0x0f);
    addbyte(0x67);
    addbyte(0xc0);

    if (cc_invert_output) {
        addbyte(0x66); /*PXOR XMM0, XMM10(xmm_ff_b)*/
        addbyte(0x41);
        addbyte(0x0f);
        addbyte(0xef);
        addbyte(0xc2);
    }

    addbyte(0xf3); /*MOVQ XMM15(colbfog), XMM0 */
    addbyte(0x44);
    addbyte(0x0f);
    addbyte(0x7e);
    addbyte(0xf8);

    if (params->fogMode & FOG_ENABLE) {
        if (params->fogMode & FOG_CONSTANT) {
            addbyte(0x66); /*MOVD XMM3, params->fogColor[ESI]*/
            addbyte(0x0f);
            addbyte(0x6e);
            addbyte(0x9e);
            addlong(offsetof(voodoo_params_t, fogColor));
            addbyte(0x66); /*PADDUSB XMM0, XMM3*/
            addbyte(0x0f);
            addbyte(0xdc);
            addbyte(0xc3);
        } else {
            addbyte(0x66); /*PUNPCKLBW XMM0, XMM2*/
            addbyte(0x0f);
            addbyte(0x60);
            addbyte(0xc2);

            if (!(params->fogMode & FOG_ADD)) {
                addbyte(0x66); /*MOVD XMM3, params->fogColor[ESI]*/
                addbyte(0x0f);
                addbyte(0x6e);
                addbyte(0x9e);
                addlong(offsetof(voodoo_params_t, fogColor));
                addbyte(0x66); /*PUNPCKLBW XMM3, XMM2*/
                addbyte(0x0f);
                addbyte(0x60);
                addbyte(0xda);
            } else {
                addbyte(0x66); /*PXOR XMM3, XMM3*/
                addbyte(0x0f);
                addbyte(0xef);
                addbyte(0xdb);
            }

            if (!(params->fogMode & FOG_MULT)) {
                addbyte(0x66); /*PSUBW XMM3, XMM0*/
                addbyte(0x0f);
                addbyte(0xf9);
                addbyte(0xd8);
            }

            /*Divide by 2 to prevent overflow on multiply*/
            addbyte(0x66); /*PSRAW XMM3, 1*/
            addbyte(0x0f);
            addbyte(0x71);
            addbyte(0xe3);
            addbyte(1);

            switch (params->fogMode & (FOG_Z | FOG_ALPHA)) {
                case 0:
                    addbyte(0x8b); /*MOV EBX, state->w_depth[EDI]*/
                    addbyte(0x9f);
                    addlong(offsetof(voodoo_state_t, w_depth));
                    addbyte(0x89); /*MOV EAX, EBX*/
                    addbyte(0xd8);
                    addbyte(0xc1); /*SHR EBX, 10*/
                    addbyte(0xeb);
                    addbyte(10);
                    addbyte(0xc1); /*SHR EAX, 2*/
                    addbyte(0xe8);
                    addbyte(2);
                    addbyte(0x83); /*AND EBX, 0x3f*/
                    addbyte(0xe3);
                    addbyte(0x3f);
                    addbyte(0x25); /*AND EAX, 0xff*/
                    addlong(0xff);
                    addbyte(0xf6); /*MUL params->fogTable+1[ESI+EBX*2]*/
                    addbyte(0xa4);
                    addbyte(0x5e);
                    addlong(offsetof(voodoo_params_t, fogTable) + 1);
                    addbyte(0x0f); /*MOVZX EBX, params->fogTable[ESI+EBX*2]*/
                    addbyte(0xb6);
                    addbyte(0x9c);
                    addbyte(0x5e);
                    addlong(offsetof(voodoo_params_t, fogTable));
                    addbyte(0xc1); /*SHR EAX, 10*/
                    addbyte(0xe8);
                    addbyte(10);
                    addbyte(0x01); /*ADD EAX, EBX*/
                    addbyte(0xd8);
#if 0
                    int fog_idx = (w_depth >> 10) & 0x3f;

                    fog_a = params->fogTable[fog_idx].fog;
                    fog_a += (params->fogTable[fog_idx].dfog * ((w_depth >> 2) & 0xff)) >> 10;
#endif
                    break;

                case FOG_Z:
                    addbyte(0x8b); /*MOV EAX, state->z[EDI]*/
                    addbyte(0x87);
                    addlong(offsetof(voodoo_state_t, z));
                    addbyte(0xc1); /*SHR EAX, 12*/
                    addbyte(0xe8);
                    addbyte(20);
                    addbyte(0x25); /*AND EAX, 0xff*/
                    addlong(0xff);
#if 0
                    fog_a = (z >> 20) & 0xff;
#endif
                    break;

                case FOG_ALPHA:
                    addbyte(0x8b); /*MOV EAX, state->ia[EDI]*/
                    addbyte(0x87);
                    addlong(offsetof(voodoo_state_t, ia));
                    addbyte(0x31); /*XOR EBX, EBX*/
                    addbyte(0xdb);
                    addbyte(0xc1); /*SAR EAX, 12*/
                    addbyte(0xf8);
                    addbyte(12);
                    addbyte(0x0f); /*CMOVS EAX, EBX*/
                    addbyte(0x48);
                    addbyte(0xc3);
                    addbyte(0xbb); /*MOV EBX, 0xff*/
                    addlong(0xff);
                    addbyte(0x3d); /*CMP EAX, 0xff*/
                    addlong(0xff);
                    addbyte(0x0f); /*CMOVAE EAX, EBX*/
                    addbyte(0x43);
                    addbyte(0xc3);
#if 0
                    fog_a = CLAMP(ia >> 12);
#endif
                    break;

                case FOG_W:
                    addbyte(0x8b); /*MOV EAX, state->w[EDI]+4*/
                    addbyte(0x87);
                    addlong(offsetof(voodoo_state_t, w) + 4);
                    addbyte(0x31); /*XOR EBX, EBX*/
                    addbyte(0xdb);
                    addbyte(0x09); /*OR EAX, EAX*/
                    addbyte(0xc0);
                    addbyte(0x0f); /*CMOVS EAX, EBX*/
                    addbyte(0x48);
                    addbyte(0xc3);
                    addbyte(0xbb); /*MOV EBX, 0xff*/
                    addlong(0xff);
                    addbyte(0x3d); /*CMP EAX, 0xff*/
                    addlong(0xff);
                    addbyte(0x0f); /*CMOVAE EAX, EBX*/
                    addbyte(0x43);
                    addbyte(0xc3);
#if 0
                    fog_a = CLAMP(w >> 32);
#endif
                    break;
            }
            addbyte(0x01); /*ADD EAX, EAX*/
            addbyte(0xc0);

            addbyte(0x66); /*PMULLW XMM3, alookup+4[EAX*8]*/
            addbyte(0x41);
            addbyte(0x0f);
            addbyte(0xd5);
            addbyte(0x5c);
            addbyte(0xc2);
            addbyte(16);
            addbyte(0x66); /*PSRAW XMM3, 7*/
            addbyte(0x0f);
            addbyte(0x71);
            addbyte(0xe3);
            addbyte(7);

            if (params->fogMode & FOG_MULT) {
                addbyte(0xf3); /*MOV XMM0, XMM3*/
                addbyte(0x0f);
                addbyte(0x7e);
                addbyte(0xc3);
            } else {
                addbyte(0x66); /*PADDW XMM0, XMM3*/
                addbyte(0x0f);
                addbyte(0xfd);
                addbyte(0xc3);
            }
            addbyte(0x66); /*PACKUSWB XMM0, XMM0*/
            addbyte(0x0f);
            addbyte(0x67);
            addbyte(0xc0);
        }
    }

    if ((params->alphaMode & 1) && (alpha_func != AFUNC_NEVER) && (alpha_func != AFUNC_ALWAYS)) {
        addbyte(0x0f); /*MOVZX ECX, params->alphaMode+3*/
        addbyte(0xb6);
        addbyte(0x8e);
        addlong(offsetof(voodoo_params_t, alphaMode) + 3);
        addbyte(0x39); /*CMP EDX, ECX*/
        addbyte(0xca);

        switch (alpha_func) {
            case AFUNC_LESSTHAN:
                addbyte(0x0f); /*JAE skip*/
                addbyte(0x83);
                a_skip_pos = block_pos;
                addlong(0);
                break;
            case AFUNC_EQUAL:
                addbyte(0x0f); /*JNE skip*/
                addbyte(0x85);
                a_skip_pos = block_pos;
                addlong(0);
                break;
            case AFUNC_LESSTHANEQUAL:
                addbyte(0x0f); /*JA skip*/
                addbyte(0x87);
                a_skip_pos = block_pos;
                addlong(0);
                break;
            case AFUNC_GREATERTHAN:
                addbyte(0x0f); /*JBE skip*/
                addbyte(0x86);
                a_skip_pos = block_pos;
                addlong(0);
                break;
            case AFUNC_NOTEQUAL:
                addbyte(0x0f); /*JE skip*/
                addbyte(0x84);
                a_skip_pos = block_pos;
                addlong(0);
                break;
            case AFUNC_GREATERTHANEQUAL:
                addbyte(0x0f); /*JB skip*/
                addbyte(0x82);
                a_skip_pos = block_pos;
                addlong(0);
                break;
        }
    } else if ((params->alphaMode & 1) && (alpha_func == AFUNC_NEVER)) {
        /*Every pixel fails; see DEPTHOP_NEVER above.*/
        addbyte(0xe9); /*JMP skip*/
        a_skip_pos = block_pos;
        addlong(0);
    }

    if (params->alphaMode & (1 << 4)) {
        /*Source factor one and destination factor zero leave the colour as it is*/
        int blend_colour = !(src_afunc == AFUNC_AONE && dest_afunc == AFUNC_AZERO);
        /*The blended alpha only goes to the alpha planes*/
        int alpha_planes = (params->fbzMode & (FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE)) == (FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE);
        int dest_alpha   = (blend_colour && (src_afunc == AFUNC_ADST_ALPHA || src_afunc == AFUNC_AOMDST_ALPHA || src_afunc == AFUNC_ASATURATE || dest_afunc == AFUNC_ADST_ALPHA || dest_afunc == AFUNC_AOMDST_ALPHA))
            || (alpha_planes && dest_aafunc == 4);

        if (dest_alpha) {
            if (params->fbzMode & FBZ_ALPHA_ENABLE) {
                addbyte(X86_REX(0, 3, aux_x, REG_AUX_MEM)); /*MOVZX EBX, BYTE PTR [R9(aux_mem)+aux_x*2]: alpha is the low byte; all 16 bits index past the blend tables*/
                addbyte(0x0f);
                addbyte(0xb6);
                addbyte(0x1c);
                addbyte(0x40 | ((aux_x & 7) << 3) | (REG_AUX_MEM & 7));
            } else {
                addbyte(0x48); /*MOV RBX, 0xff*/
                addbyte(0xc7);
                addbyte(0xc3);
                addlong(0xff);
            }
        }
        if (!blend_colour) {
            if (alpha_planes) {
                addbyte(0x01); /*ADD EDX, EDX*/
                addbyte(0xd2);
                addbyte(0x01); /*ADD EBX, EBX*/
                addbyte(0xdb);
            }
        } else {
            addbyte(0x49); /*MOV R8, rgb565*/
            addbyte(0xb8);
            addquad((uintptr_t) rgb565);
            addbyte(0x01); /*ADD EDX, EDX*/
            addbyte(0xd2);
            addbyte(0x01); /*ADD EBX, EBX*/
            addbyte(0xdb);
            addbyte(X86_REX(0, 0, col_x, REG_FB_MEM)); /*MOVZX EAX, [R11(fb_mem)+col_x*2]*/
            addbyte(0x0f);
            addbyte(0xb7);
            addbyte(0x04);
            addbyte(0x40 | ((col_x & 7) << 3) | (REG_FB_MEM & 7));
            addbyte(0x66); /*PUNPCKLBW XMM0, XMM2*/
            addbyte(0x0f);
            addbyte(0x60);
            addbyte(0xc2);
            addbyte(0x66); /*MOVD XMM4, rgb565[EAX*4]*/
            addbyte(0x41);
            addbyte(0x0f);
            addbyte(0x6e);
            addbyte(0x24);
            addbyte(0x80);
            addbyte(0x66); /*PUNPCKLBW XMM4, XMM2*/
            addbyte(0x0f);
            addbyte(0x60);
            addbyte(0xe2);
            addbyte(0xf3); /*MOV XMM6, XMM4*/
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0xf4);

            switch (dest_afunc) {
                case AFUNC_AZERO:
                    addbyte(0x66); /*PXOR XMM4, XMM4*/
                    addbyte(0x0f);
                    addbyte(0xef);
                    addbyte(0xe4);
                    break;
                case AFUNC_ASRC_ALPHA:
                    addbyte(0x66); /*PMULLW XMM4, R10(alookup)[EDX*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0x24);
                    addbyte(0xd2);
                    addbyte(0xf3); /*MOVQ XMM5, XMM4*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xec);
                    addbyte(0x66); /*PADDW XMM4, R10(alookup)[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x62);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM4, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xe5);
                    addbyte(0x66); /*PSRLW XMM4, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd4);
                    addbyte(8);
                    break;
                case AFUNC_A_COLOR:
                    addbyte(0x66); /*PMULLW XMM4, XMM0*/
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0xe0);
                    addbyte(0xf3); /*MOVQ XMM5, XMM4*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xec);
                    addbyte(0x66); /*PADDW XMM4, R10(alookup)[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x62);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM4, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xe5);
                    addbyte(0x66); /*PSRLW XMM4, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd4);
                    addbyte(8);
                    break;
                case AFUNC_ADST_ALPHA:
                    addbyte(0x66); /*PMULLW XMM4, R10(alookup)[EBX*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0x24);
                    addbyte(0xda);
                    addbyte(0xf3); /*MOVQ XMM5, XMM4*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xec);
                    addbyte(0x66); /*PADDW XMM4, R10(alookup)[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x62);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM4, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xe5);
                    addbyte(0x66); /*PSRLW XMM4, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd4);
                    addbyte(8);
                    break;
                case AFUNC_AONE:
                    break;
                case AFUNC_AOMSRC_ALPHA:
                    addbyte(0x66); /*PMULLW XMM4, aminuslookup[R10+RDX*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0xa4);
                    addbyte(0xd2);
                    addlong(codegen_table_disp(aminuslookup));
                    addbyte(0xf3); /*MOVQ XMM5, XMM4*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xec);
                    addbyte(0x66); /*PADDW XMM4, R10(alookup)[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x62);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM4, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xe5);
                    addbyte(0x66); /*PSRLW XMM4, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd4);
                    addbyte(8);
                    break;
                case AFUNC_AOM_COLOR:
                    addbyte(0xf3); /*MOVQ XMM5, XMM9(xmm_ff_w)*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xe9);
                    addbyte(0x66); /*PSUBW XMM5, XMM0*/
                    addbyte(0x0f);
                    addbyte(0xf9);
                    addbyte(0xe8);
                    addbyte(0x66); /*PMULLW XMM4, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0xe5);
                    addbyte(0xf3); /*MOVQ XMM5, XMM4*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xec);
                    addbyte(0x66); /*PADDW XMM4, alookup[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x62);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM4, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xe5);
                    addbyte(0x66); /*PSRLW XMM4, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd4);
                    addbyte(8);
                    break;
                case AFUNC_AOMDST_ALPHA:
                    addbyte(0x66); /*PMULLW XMM4, aminuslookup[R10+RBX*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0xa4);
                    addbyte(0xda);
                    addlong(codegen_table_disp(aminuslookup));
                    addbyte(0xf3); /*MOVQ XMM5, XMM4*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xec);
                    addbyte(0x66); /*PADDW XMM4, R10(alookup)[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x62);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM4, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xe5);
                    addbyte(0x66); /*PSRLW XMM4, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd4);
                    addbyte(8);
                    break;
                case AFUNC_ACOLORBEFOREFOG:
                    addbyte(0x66); /*PUNPCKLBW XMM15, XMM2*/
                    addbyte(0x44);
                    addbyte(0x0f);
                    addbyte(0x60);
                    addbyte(0xfa);
                    addbyte(0x66); /*PMULLW XMM4, XMM15(colbfog)*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0xe7);
                    addbyte(0xf3); /*MOVQ XMM5, XMM4*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xec);
                    addbyte(0x66); /*PADDW XMM4, R10(alookup)[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x62);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM4, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xe5);
                    addbyte(0x66); /*PSRLW XMM4, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd4);
                    addbyte(8);
                    break;
            }

            switch (src_afunc) {
                case AFUNC_AZERO:
                    addbyte(0x66); /*PXOR XMM0, XMM0*/
                    addbyte(0x0f);
                    addbyte(0xef);
                    addbyte(0xc0);
                    break;
                case AFUNC_ASRC_ALPHA:
                    addbyte(0x66); /*PMULLW XMM0, R10(alookup)[EDX*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0x04);
                    addbyte(0xd2);
                    addbyte(0xf3); /*MOVQ XMM5, XMM0*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xe8);
                    addbyte(0x66); /*PADDW XMM0, R10(alookup)[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x42);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM0, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xc5);
                    addbyte(0x66); /*PSRLW XMM0, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd0);
                    addbyte(8);
                    break;
                case AFUNC_A_COLOR:
                    addbyte(0x66); /*PMULLW XMM0, XMM6*/
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0xc6);
                    addbyte(0xf3); /*MOVQ XMM5, XMM0*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xe8);
                    addbyte(0x66); /*PADDW XMM0, R10(alookup)[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x42);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM0, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xc5);
                    addbyte(0x66); /*PSRLW XMM0, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd0);
                    addbyte(8);
                    break;
                case AFUNC_ADST_ALPHA:
                    addbyte(0x66); /*PMULLW XMM0, R10(alookup)[EBX*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0x04);
                    addbyte(0xda);
                    addbyte(0xf3); /*MOVQ XMM5, XMM0*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xe8);
                    addbyte(0x66); /*PADDW XMM0, R10(alookup)[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x42);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM0, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xc5);
                    addbyte(0x66); /*PSRLW XMM0, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd0);
                    addbyte(8);
                    break;
                case AFUNC_AONE:
                    break;
                case AFUNC_AOMSRC_ALPHA:
                    addbyte(0x66); /*PMULLW XMM0, aminuslookup[R10+RDX*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0x84);
                    addbyte(0xd2);
                    addlong(codegen_table_disp(aminuslookup));
                    addbyte(0xf3); /*MOVQ XMM5, XMM0*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xe8);
                    addbyte(0x66); /*PADDW XMM0, alookup[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x42);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM0, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xc5);
                    addbyte(0x66); /*PSRLW XMM0, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd0);
                    addbyte(8);
                    break;
                case AFUNC_AOM_COLOR:
                    addbyte(0xf3); /*MOVQ XMM5, XMM9(xmm_ff_w)*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xe9);
                    addbyte(0x66); /*PSUBW XMM5, XMM6*/
                    addbyte(0x0f);
                    addbyte(0xf9);
                    addbyte(0xee);
                    addbyte(0x66); /*PMULLW XMM0, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0xc5);
                    addbyte(0xf3); /*MOVQ XMM5, XMM0*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xe8);
                    addbyte(0x66); /*PADDW XMM0, alookup[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x42);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM0, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xc5);
                    addbyte(0x66); /*PSRLW XMM0, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd0);
                    addbyte(8);
                    break;
                case AFUNC_AOMDST_ALPHA:
                    addbyte(0x66); /*PMULLW XMM0, aminuslookup[R10+RBX*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0x84);
                    addbyte(0xda);
                    addlong(codegen_table_disp(aminuslookup));
                    addbyte(0xf3); /*MOVQ XMM5, XMM0*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xe8);
                    addbyte(0x66); /*PADDW XMM0, alookup[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x42);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM0, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xc5);
                    addbyte(0x66); /*PSRLW XMM0, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd0);
                    addbyte(8);
                    break;
                case AFUNC_ASATURATE:
                    addbyte(0x89); /* MOV EAX, EBX */
                    addbyte(0xd8);
                    addbyte(0xd1); /* SHR EAX, 1 */
                    addbyte(0xe8);
                    addbyte(0x34); /* XOR AL, 0xFF */
                    addbyte(0xFF);
                    addbyte(0xd1); /* SHL EAX, 1 */
                    addbyte(0xe0);
                    addbyte(0x39); /* CMP EDX, EAX */
                    addbyte(0xc2);
                    addbyte(0x0f); /* CMOVB EAX, EDX */
                    addbyte(0x42);
                    addbyte(0xc2);
                    addbyte(0x66); /*PMULLW XMM0, R10(alookup)[EAX*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xd5);
                    addbyte(0x04);
                    addbyte(0xc2);
                    addbyte(0xf3); /*MOVQ XMM5, XMM0*/
                    addbyte(0x0f);
                    addbyte(0x7e);
                    addbyte(0xe8);
                    addbyte(0x66); /*PADDW XMM0, R10(alookup)[1*8]*/
                    addbyte(0x41);
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0x42);
                    addbyte(8 * 2);
                    addbyte(0x66); /*PSRLW XMM5, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd5);
                    addbyte(8);
                    addbyte(0x66); /*PADDW XMM0, XMM5*/
                    addbyte(0x0f);
                    addbyte(0xfd);
                    addbyte(0xc5);
                    addbyte(0x66); /*PSRLW XMM0, 8*/
                    addbyte(0x0f);
                    addbyte(0x71);
                    addbyte(0xd0);
                    addbyte(8);
                    break;
            }

            addbyte(0x66); /*PADDW XMM0, XMM4*/
            addbyte(0x0f);
            addbyte(0xfd);
            addbyte(0xc4);

            addbyte(0x66); /*PACKUSWB XMM0, XMM0*/
            addbyte(0x0f);
            addbyte(0x67);
            addbyte(0xc0);
        }

        if (alpha_planes) {
            addbyte(0x31); /*XOR EAX, EAX */
            addbyte(0xc0);

            if (dest_aafunc == 4) {
                addbyte(0xc1); /*SHL EBX, 0x7*/
                addbyte(0xe3);
                addbyte(0x07);
                addbyte(0x01); /*ADD EAX, EBX*/
                addbyte(0xd8);
            }

            if (src_aafunc == 4) {
                addbyte(0xc1); /*SHL EDX, 0x7*/
                addbyte(0xe2);
                addbyte(0x07);
                addbyte(0x01); /*ADD EAX, EDX*/
                addbyte(0xd0);
            }

            addbyte(0xc1); /* SHR EAX, 8 */
            addbyte(0xc8);
            addbyte(0x08);
            if (dest_aafunc == 4 && src_aafunc == 4) {
                addbyte(0xba); /* MOV EDX, 0xff: the sum held to 255 */
                addlong(0xff);
                addbyte(0x39); /* CMP EAX, EDX */
                addbyte(0xd0);
                addbyte(0x0f); /* CMOVB EDX, EAX */
                addbyte(0x42);
                addbyte(0xd0);
            } else {
                addbyte(0x89); /* MOV EDX, EAX */
                addbyte(0xC2);
            }
        }
    }

    if ((params->fbzMode & (FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE)) == (FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE)) {
        addbyte(0x66); /*MOV [R9(aux_mem)+aux_x*2], DX*/
        addbyte(X86_REX(0, 2, aux_x, REG_AUX_MEM));
        addbyte(0x89);
        addbyte(0x14);
        addbyte(0x40 | ((aux_x & 7) << 3) | (REG_AUX_MEM & 7));
    }

    addbyte(0x44); /*MOV EDX, R12D (x, for the dither column)*/
    addbyte(0x89);
    addbyte(0xe2);

    addbyte(0x66); /*MOV EAX, XMM0*/
    addbyte(0x0f);
    addbyte(0x7e);
    addbyte(0xc0);

    if (params->fbzMode & FBZ_RGB_WMASK) {
        if (dither_row_hoisted) {
            addbyte(0x89); /*MOV ESI, EDX*/
            addbyte(0xd6);
            addbyte(0x0f); /*MOVZX EBX, AH*/ /*G*/
            addbyte(0xb6);
            addbyte(0xdc);
            addbyte(0x83); /*AND ESI, 1 or 3*/
            addbyte(0xe6);
            addbyte(dither2x2 ? 1 : 3);
            addbyte(0xc1); /*SHL EBX, 2 or 4*/
            addbyte(0xe3);
            addbyte(dither2x2 ? 2 : 4);
            addbyte(0x0f); /*MOVZX ECX, AL*/ /*R*/
            addbyte(0xb6);
            addbyte(0xc8);
            addbyte(0xc1); /*SHR EAX, 14 or 12*/
            addbyte(0xe8);
            addbyte(dither2x2 ? 14 : 12);
            addbyte(0x4c); /*ADD RSI, R14*/
            addbyte(0x01);
            addbyte(0xf6);
            addbyte(0xc1); /*SHL ECX, 2 or 4*/
            addbyte(0xe1);
            addbyte(dither2x2 ? 2 : 4);
            addbyte(0x25); /*AND EAX, 0x3fc or 0xff0*/ /*B*/
            addlong(dither2x2 ? 0x3fc : 0xff0);
        } else if (dither) {
            addbyte(0x49); /*MOV R8, dither_rb*/
            addbyte(0xb8);
            addquad(dither2x2 ? (uintptr_t) dither_rb2x2 : (uintptr_t) dither_rb);
            addbyte(0x4c); /*MOV ESI, real_y (R14)*/
            addbyte(0x89);
            addbyte(0xf6);
            addbyte(0x0f); /*MOVZX EBX, AH*/ /*G*/
            addbyte(0xb6);
            addbyte(0xdc);
            if (dither2x2) {
                addbyte(0x83); /*AND EDX, 1*/
                addbyte(0xe2);
                addbyte(1);
                addbyte(0x83); /*AND ESI, 1*/
                addbyte(0xe6);
                addbyte(1);
                addbyte(0xc1); /*SHL EBX, 2*/
                addbyte(0xe3);
                addbyte(2);
            } else {
                addbyte(0x83); /*AND EDX, 3*/
                addbyte(0xe2);
                addbyte(3);
                addbyte(0x83); /*AND ESI, 3*/
                addbyte(0xe6);
                addbyte(3);
                addbyte(0xc1); /*SHL EBX, 4*/
                addbyte(0xe3);
                addbyte(4);
            }
            addbyte(0x0f); /*MOVZX ECX, AL*/ /*R*/
            addbyte(0xb6);
            addbyte(0xc8);
            if (dither2x2) {
                addbyte(0xc1); /*SHR EAX, 14*/
                addbyte(0xe8);
                addbyte(14);
                addbyte(0x8d); /*LEA ESI, RDX+RSI*2*/
                addbyte(0x34);
                addbyte(0x72);
            } else {
                addbyte(0xc1); /*SHR EAX, 12*/
                addbyte(0xe8);
                addbyte(12);
                addbyte(0x8d); /*LEA ESI, RDX+RSI*4*/
                addbyte(0x34);
                addbyte(0xb2);
            }
            addbyte(0x4c); /*ADD RSI, R8*/
            addbyte(0x01);
            addbyte(0xc6);
            if (dither2x2) {
                addbyte(0xc1); /*SHL ECX, 2*/
                addbyte(0xe1);
                addbyte(2);
                addbyte(0x25); /*AND EAX, 0x3fc*/ /*B*/
                addlong(0x3fc);
            } else {
                addbyte(0xc1); /*SHL ECX, 4*/
                addbyte(0xe1);
                addbyte(4);
                addbyte(0x25); /*AND EAX, 0xff0*/ /*B*/
                addlong(0xff0);
            }
        }
        if (dither) {
            addbyte(0x0f); /*MOVZX EBX, dither_g[EBX+ESI]*/
            addbyte(0xb6);
            addbyte(0x9c);
            addbyte(0x1e);
            addlong(dither2x2 ? ((uintptr_t) dither_g2x2 - (uintptr_t) dither_rb2x2) : ((uintptr_t) dither_g - (uintptr_t) dither_rb));
            addbyte(0x0f); /*MOVZX ECX, dither_rb[RCX+RSI]*/
            addbyte(0xb6);
            addbyte(0x0c);
            addbyte(0x0e);
            addbyte(0x0f); /*MOVZX EAX, dither_rb[RAX+RSI]*/
            addbyte(0xb6);
            addbyte(0x04);
            addbyte(0x06);
            addbyte(0xc1); /*SHL EBX, 5*/
            addbyte(0xe3);
            addbyte(5);
            addbyte(0xc1); /*SHL EAX, 11*/
            addbyte(0xe0);
            addbyte(11);
            addbyte(0x09); /*OR EAX, EBX*/
            addbyte(0xd8);
            addbyte(0x09); /*OR EAX, ECX*/
            addbyte(0xc8);
        } else {
            addbyte(0x89); /*MOV EBX, EAX*/
            addbyte(0xc3);
            addbyte(0x0f); /*MOVZX ECX, AH*/
            addbyte(0xb6);
            addbyte(0xcc);
            addbyte(0xc1); /*SHR EAX, 3*/
            addbyte(0xe8);
            addbyte(3);
            addbyte(0xc1); /*SHR EBX, 8*/
            addbyte(0xeb);
            addbyte(8);
            addbyte(0xc1); /*SHL ECX, 3*/
            addbyte(0xe1);
            addbyte(3);
            addbyte(0x81); /*AND EAX, 0x001f*/
            addbyte(0xe0);
            addlong(0x001f);
            addbyte(0x81); /*AND EBX, 0xf800*/
            addbyte(0xe3);
            addlong(0xf800);
            addbyte(0x81); /*AND ECX, 0x07e0*/
            addbyte(0xe1);
            addlong(0x07e0);
            addbyte(0x09); /*OR EAX, EBX*/
            addbyte(0xd8);
            addbyte(0x09); /*OR EAX, ECX*/
            addbyte(0xc8);
        }
        addbyte(0x66); /*MOV [R11(fb_mem)+col_x*2], AX*/
        addbyte(X86_REX(0, 0, col_x, REG_FB_MEM));
        addbyte(0x89);
        addbyte(0x04);
        addbyte(0x40 | ((col_x & 7) << 3) | (REG_FB_MEM & 7));
    }

    if ((params->fbzMode & (FBZ_DEPTH_WMASK | FBZ_DEPTH_ENABLE)) == (FBZ_DEPTH_WMASK | FBZ_DEPTH_ENABLE) && !(params->fbzMode & FBZ_ALPHA_ENABLE)) {
        addbyte(0x66); /*MOV AX, new_depth*/
        addbyte(0x8b);
        addbyte(0x87);
        addlong(offsetof(voodoo_state_t, new_depth));
        addbyte(0x66); /*MOV [R9(aux_mem)+aux_x*2], AX*/
        addbyte(X86_REX(0, 0, aux_x, REG_AUX_MEM));
        addbyte(0x89);
        addbyte(0x04);
        addbyte(0x40 | ((aux_x & 7) << 3) | (REG_AUX_MEM & 7));
    }

    {
        const int drops[][2] = {
            { chroma_skip_pos, offsetof(voodoo_state_t, chroma_fail) },
            { z_skip_pos,      offsetof(voodoo_state_t, z_fail)      },
            { a_skip_pos,      offsetof(voodoo_state_t, a_fail)      },
            { amask_skip_pos,  offsetof(voodoo_state_t, a_fail)      }
        };

        block_pos = codegen_count_pixel(code_block, block_pos, drops, sizeof(drops) / sizeof(drops[0]));
    }
    if (stipple_skip_pos)
        *(uint32_t *) &code_block[stipple_skip_pos] = (block_pos - stipple_skip_pos) - 4;

    addbyte(0xf3); /*MOVDQU XMM1, state->ib[EDI]*/
    addbyte(0x0f);
    addbyte(0x6f);
    addbyte(0x8f);
    addlong(offsetof(voodoo_state_t, ib));
    addbyte(0x41); /*MOV EAX, params->dZdX[R15]*/
    addbyte(0x8b);
    addbyte(0x87);
    addlong(offsetof(voodoo_params_t, dZdX));
    if (state->xdir > 0) {
        addbyte(0x66); /*PADDD XMM1, XMM12*/
        addbyte(0x41);
        addbyte(0x0f);
        addbyte(0xfe);
        addbyte(0xcc);
        addbyte(0x01); /*ADD state->z[EDI], EAX*/
        addbyte(0x87);
        addlong(offsetof(voodoo_state_t, z));
    } else {
        addbyte(0x66); /*PSUBD XMM1, XMM12*/
        addbyte(0x41);
        addbyte(0x0f);
        addbyte(0xfa);
        addbyte(0xcc);
        addbyte(0x29); /*SUB state->z[EDI], EAX*/
        addbyte(0x87);
        addlong(offsetof(voodoo_state_t, z));
    }
    addbyte(0xf3); /*MOVDQU state->ib, XMM1*/
    addbyte(0x0f);
    addbyte(0x7f);
    addbyte(0x8f);
    addlong(offsetof(voodoo_state_t, ib));

    /*Only a sampled TMU reads its S, T and W, only the W buffer and W fog read W*/
    for (int tmu = 0; tmu < 2; tmu++) {
        if (!voodoo_tmu_sampled(voodoo, params, tmu))
            continue;
        addbyte(0xf3); /*MOVDQU XMM3, state->tmu_s[EDI]*/
        addbyte(0x0f);
        addbyte(0x6f);
        addbyte(0x9f);
        addlong(tmu ? offsetof(voodoo_state_t, tmu1_s) : offsetof(voodoo_state_t, tmu0_s));
        addbyte(0xf3); /*MOVQ XMM4, state->tmu_w[EDI]*/
        addbyte(0x0f);
        addbyte(0x7e);
        addbyte(0xa7);
        addlong(tmu ? offsetof(voodoo_state_t, tmu1_w) : offsetof(voodoo_state_t, tmu0_w));
        /*The first sampled TMU's deltas are in XMM13 and XMM14, the other's in XMM5 and XMM6*/
        int delta_rex = tmu == first_sampled_tmu ? 0x41 : 0;
        if (!delta_rex) {
            addbyte(0xf3); /*MOVDQU XMM5, params->tmu[tmu].dSdX[R15]*/
            addbyte(0x41);
            addbyte(0x0f);
            addbyte(0x6f);
            addbyte(0xaf);
            addlong(tmu ? offsetof(voodoo_params_t, tmu[1].dSdX) : offsetof(voodoo_params_t, tmu[0].dSdX));
            addbyte(0xf3); /*MOVQ XMM6, params->tmu[tmu].dWdX[R15]*/
            addbyte(0x41);
            addbyte(0x0f);
            addbyte(0x7e);
            addbyte(0xb7);
            addlong(tmu ? offsetof(voodoo_params_t, tmu[1].dWdX) : offsetof(voodoo_params_t, tmu[0].dWdX));
        }
        addbyte(0x66); /*PADDQ/PSUBQ XMM3, XMM5 or XMM13*/
        if (delta_rex)
            addbyte(delta_rex);
        addbyte(0x0f);
        addbyte(state->xdir > 0 ? 0xd4 : 0xfb);
        addbyte(0xdd);
        addbyte(0x66); /*PADDQ/PSUBQ XMM4, XMM6 or XMM14*/
        if (delta_rex)
            addbyte(delta_rex);
        addbyte(0x0f);
        addbyte(state->xdir > 0 ? 0xd4 : 0xfb);
        addbyte(0xe6);
        addbyte(0xf3); /*MOVDQU state->tmu_s, XMM3*/
        addbyte(0x0f);
        addbyte(0x7f);
        addbyte(0x9f);
        addlong(tmu ? offsetof(voodoo_state_t, tmu1_s) : offsetof(voodoo_state_t, tmu0_s));
        addbyte(0x66); /*MOVQ state->tmu_w, XMM4*/
        addbyte(0x0f);
        addbyte(0xd6);
        addbyte(0xa7);
        addlong(tmu ? offsetof(voodoo_state_t, tmu1_w) : offsetof(voodoo_state_t, tmu0_w));
    }
    if ((params->fbzMode & FBZ_W_BUFFER) || ((params->fogMode & (FOG_ENABLE | FOG_CONSTANT)) == FOG_ENABLE && (params->fogMode & FOG_W) != FOG_ALPHA && (params->fogMode & FOG_W) != FOG_Z)) {
        addbyte(0xf3); /*MOVQ XMM0, state->w*/
        addbyte(0x0f);
        addbyte(0x7e);
        addbyte(0x87);
        addlong(offsetof(voodoo_state_t, w));
        addbyte(0xf3); /*MOVQ XMM7, params->dWdX[R15]*/
        addbyte(0x41);
        addbyte(0x0f);
        addbyte(0x7e);
        addbyte(0xbf);
        addlong(offsetof(voodoo_params_t, dWdX));
        if (state->xdir > 0) {
            addbyte(0x66); /*PADDQ XMM0, XMM7*/
            addbyte(0x0f);
            addbyte(0xd4);
            addbyte(0xc7);
        } else {
            addbyte(0x66); /*PSUBQ XMM0, XMM7*/
            addbyte(0x0f);
            addbyte(0xfb);
            addbyte(0xc7);
        }
        addbyte(0x66); /*MOVQ state->w, XMM0*/
        addbyte(0x0f);
        addbyte(0xd6);
        addbyte(0x87);
        addlong(offsetof(voodoo_state_t, w));
    }

    addbyte(0x44); /*CMP R12D, state->x2[EDI]*/
    addbyte(0x3b);
    addbyte(0xa7);
    addlong(offsetof(voodoo_state_t, x2));
    addbyte(0x45); /*LEA R12D, [R12 + xdir]*/
    addbyte(0x8d);
    addbyte(0x64);
    addbyte(0x24);
    addbyte(state->xdir > 0 ? 1 : 0xff);
    addbyte(0x0f); /*JNZ loop_jump_pos*/
    addbyte(0x85);
    addlong(loop_jump_pos - (block_pos + 4));

    /*R12D went one past x2; state->x still holds the first x*/
    addbyte(0x44); /*MOV EAX, R12D*/
    addbyte(0x89);
    addbyte(0xe0);
    addbyte(0x2b); /*SUB EAX, state->x[EDI]*/
    addbyte(0x87);
    addlong(offsetof(voodoo_state_t, x));
    if (state->xdir < 0) {
        addbyte(0xf7); /*NEG EAX*/
        addbyte(0xd8);
    }
    addbyte(0x01); /*ADD state->pixel_count[EDI], EAX*/
    addbyte(0x87);
    addlong(offsetof(voodoo_state_t, pixel_count));
    if (params->fbzColorPath & FBZCP_TEXTURE_ENABLED) {
        if (!((params->textureMode[0] & TEXTUREMODE_MASK) == TEXTUREMODE_PASSTHROUGH || (params->textureMode[0] & TEXTUREMODE_LOCAL_MASK) == TEXTUREMODE_LOCAL)) {
            addbyte(0x01); /*ADD EAX, EAX: two texels per pixel*/
            addbyte(0xc0);
        }
        addbyte(0x01); /*ADD state->texel_count[EDI], EAX*/
        addbyte(0x87);
        addlong(offsetof(voodoo_state_t, texel_count));
    }

#if _WIN64
    for (int i = 0; i < (int) (sizeof(voodoo_win64_xmm_saved) / sizeof(voodoo_win64_xmm_saved[0])); i++) {
        int xmm = voodoo_win64_xmm_saved[i];

        addbyte(0xf3); /*MOVDQU XMMn, [RSP+i*16]*/
        if (xmm >= 8)
            addbyte(0x44);
        addbyte(0x0f);
        addbyte(0x6f);
        addbyte(0x84 | ((xmm & 7) << 3));
        addbyte(0x24);
        addlong(i * 16);
    }
    addbyte(0x48); /*ADD RSP, VOODOO_WIN64_XMM_FRAME*/
    addbyte(0x81);
    addbyte(0xc4);
    addlong(VOODOO_WIN64_XMM_FRAME);
#endif

    addbyte(0x41); /*POP R15*/
    addbyte(0x5f);
    addbyte(0x41); /*POP R14*/
    addbyte(0x5e);
    addbyte(0x41); /*POP R13*/
    addbyte(0x5d);
    addbyte(0x41); /*POP R12*/
    addbyte(0x5c);
    addbyte(0x5b); /*POP RBX*/
#if _WIN64
    addbyte(0x5e); /*POP RSI*/
    addbyte(0x5f); /*POP RDI*/
#endif
    addbyte(0x5d); /*POP RBP*/

    addbyte(0xC3); /*RET*/
}
int voodoo_recomp = 0;
static inline void *
voodoo_get_block(voodoo_t *voodoo, voodoo_params_t *params, voodoo_state_t *state, int odd_even)
{
    int                b               = last_block[odd_even];
    voodoo_x86_data_t *voodoo_x86_data = voodoo->codegen_data;
    voodoo_x86_data_t *data;

    for (uint8_t c = 0; c < 8; c++) {
        data = &voodoo_x86_data[odd_even + c * 4]; //&voodoo_x86_data[odd_even][b];

        if (state->xdir == data->xdir && params->alphaMode == data->alphaMode && params->fbzMode == data->fbzMode && params->fogMode == data->fogMode && params->fbzColorPath == data->fbzColorPath && (voodoo->trexInit1[0] & (1 << 18)) == data->trexInit1 && params->textureMode[0] == data->textureMode[0] && params->textureMode[1] == data->textureMode[1] && (params->tLOD[0] & LOD_MASK) == data->tLOD[0] && (params->tLOD[1] & LOD_MASK) == data->tLOD[1] && voodoo_codegen_tiled_key(params) == data->is_tiled && voodoo_codegen_detail_key(params, 0) == data->tDetail[0] && voodoo_codegen_detail_key(params, 1) == data->tDetail[1]) {
            last_block[odd_even] = b;
            return data->code_block;
        }

        b = (b + 1) & 7;
    }
    voodoo_recomp++;
    data = &voodoo_x86_data[odd_even + next_block_to_write[odd_even] * 4];
#if 0
    code_block = data->code_block;
#endif

    voodoo_generate(data->code_block, voodoo, params, state, depth_op);

    data->xdir           = state->xdir;
    data->alphaMode      = params->alphaMode;
    data->fbzMode        = params->fbzMode;
    data->fogMode        = params->fogMode;
    data->fbzColorPath   = params->fbzColorPath;
    data->trexInit1      = voodoo->trexInit1[0] & (1 << 18);
    data->textureMode[0] = params->textureMode[0];
    data->textureMode[1] = params->textureMode[1];
    data->tLOD[0]        = params->tLOD[0] & LOD_MASK;
    data->tLOD[1]        = params->tLOD[1] & LOD_MASK;
    data->is_tiled       = voodoo_codegen_tiled_key(params);
    data->tDetail[0]     = voodoo_codegen_detail_key(params, 0);
    data->tDetail[1]     = voodoo_codegen_detail_key(params, 1);

    next_block_to_write[odd_even] = (next_block_to_write[odd_even] + 1) & 7;

    return data->code_block;
}

void
voodoo_codegen_init(voodoo_t *voodoo)
{
    voodoo->codegen_data = plat_mmap(sizeof(voodoo_x86_data_t) * BLOCK_NUM * 4, 1, NULL);

    for (uint16_t c = 0; c < 256; c++) {
        int d[4];
        int _ds = c & 0xf;
        int dt  = c >> 4;

        alookup[c]      = _mm_set_epi32(0, 0, c | (c << 16), c | (c << 16));
        aminuslookup[c] = _mm_set_epi32(0, 0, (255 - c) | ((255 - c) << 16), (255 - c) | ((255 - c) << 16));

        d[0] = (16 - _ds) * (16 - dt);
        d[1] = _ds * (16 - dt);
        d[2] = (16 - _ds) * dt;
        d[3] = _ds * dt;

        bilinear_lookup[c * 2]     = _mm_set_epi32(d[1] | (d[1] << 16), d[1] | (d[1] << 16), d[0] | (d[0] << 16), d[0] | (d[0] << 16));
        bilinear_lookup[c * 2 + 1] = _mm_set_epi32(d[3] | (d[3] << 16), d[3] | (d[3] << 16), d[2] | (d[2] << 16), d[2] | (d[2] << 16));
    }
    alookup[256]   = _mm_set_epi32(0, 0, 256 | (256 << 16), 256 | (256 << 16));
    xmm_00_ff_w[0] = _mm_set_epi32(0, 0, 0, 0);
    xmm_00_ff_w[1] = _mm_set_epi32(0, 0, 0xff | (0xff << 16), 0xff | (0xff << 16));
}

void
voodoo_codegen_close(voodoo_t *voodoo)
{
    plat_munmap(voodoo->codegen_data, sizeof(voodoo_x86_data_t) * BLOCK_NUM * 4);
}

#endif /*VIDEO_VOODOO_CODEGEN_X86_64_H*/
