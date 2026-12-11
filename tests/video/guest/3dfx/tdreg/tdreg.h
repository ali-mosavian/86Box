/* tdreg.h: tdreg, register-level DOS guest cases for 3dfx's Voodoo Graphics, Voodoo2, Banshee and Voodoo3. It
   drives each chip command and register the specifications define, and 3dfx's drivers and Glide send, without
   any driver: through PCI configuration space, the memory BARs and the I/O BAR. Each suite (tdreg_*.c) checks what
   the chip does against the specification, or against the driver where the two differ, and says which. */
#ifndef TDREG_H
#define TDREG_H

#include "dos.h"

/* The chips, as a mask a case names the ones it runs on by. */
#define CHIP_V1      1u /* Voodoo Graphics (SST-1) */
#define CHIP_V2      2u /* Voodoo2 */
#define CHIP_BANSHEE 4u
#define CHIP_V3      8u
#define CHIPS_SST    (CHIP_V1 | CHIP_V2)
#define CHIPS_H3     (CHIP_BANSHEE | CHIP_V3) /* the Banshee core: 2D, video, one memory */
#define CHIPS_ALL    (CHIPS_SST | CHIPS_H3)

typedef struct board_t {
    unsigned int       chip; /* one CHIP_ */
    const char        *name;
    unsigned int       fn;     /* PCI function: (bus << 8) | (device << 3) | function */
    uint16_t           device; /* PCI device ID */
    uint32_t           bar[3]; /* as PCI configuration space holds them */
    volatile uint32_t *regs;   /* SST: BAR0 (registers, then LFB at 4 MiB, texture at 8 MiB); H3: BAR0 */
    volatile uint8_t  *lfb;    /* SST: BAR0 + 4 MiB; H3: BAR1 */
    uint16_t           io;     /* H3: BAR2's I/O base */
} board_t;

/* A suite: its name on the command line, the chips it runs on, and its cases. */
typedef struct suite_t {
    const char  *name;
    unsigned int chips;
    void (*run)(board_t *b);
} suite_t;

/* Case reporting: CASE id and its source, then a RESULT line for each check, PASS, FAIL, INFO or SKIP. */
void tdr_case(const char *id, const char *source);
void tdr_check(const char *what, uint32_t expected, uint32_t got);
void tdr_info(const char *what, uint32_t got);
void tdr_skip(const char *why);
void tdr_note(const char *f, ...) __attribute__((format(printf, 1, 2)));

/* Register access by byte offset into BAR0. */
static inline uint32_t
reg_read(const board_t *b, uint32_t offset)
{
    return b->regs[offset >> 2];
}

static inline void
reg_write(const board_t *b, uint32_t offset, uint32_t v)
{
    b->regs[offset >> 2] = v;
}

/* CMDFIFO 0 of the Banshee core (tdreg_cmdfifo.c): open it at a frame buffer base of a whole number of 4 KiB pages,
   make room for a packet of so many words (jumping back to the base when it would not fit, and counting the
   wraps), put its words, and wait for the chip to read them all. */
void     cf_open(const board_t *b, uint32_t base, uint32_t bytes);
void     cf_room(const board_t *b, unsigned words);
void     cf_put(const board_t *b, uint32_t v);
unsigned cf_wraps(void);
int      cf_drained(const board_t *b);
void     cf_close(const board_t *b);

extern const suite_t suite_pci;
extern const suite_t suite_init;
extern const suite_t suite_2d;
extern const suite_t suite_2dfifo;
extern const suite_t suite_timing;

#endif
