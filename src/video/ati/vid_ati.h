/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The blocks the ATI Mach64 and Rage 128 share, grouped by the
 *          file each is in.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_ATI_H
#define VIDEO_ATI_H

#include <stdint.h>

/* vid_ati_idct.c: the MPEG-2 IDCT and the DVD decoder's authentication
   port, the Rage XL's and the Rage 128's. */

/* The port's states. STATUS reads 8 in the first two, then 1, 9 and 1Ah,
   and 0 after a wrong answer. */
typedef enum ati_mia_state_t {
    ATI_MIA_RESET,     /* the challenge not yet read */
    ATI_MIA_CHALLENGE, /* the challenge read, its response awaited */
    ATI_MIA_ACK,       /* the response taken, the host's key awaited */
    ATI_MIA_RESPONSE,  /* the key's response ready on DATA */
    ATI_MIA_ARMED,     /* that read back: the session is live */
    ATI_MIA_FAILED
} ati_mia_state_t;

typedef struct ati_mia_t {
    ati_mia_state_t state;
    int             reset_armed;   /* 4 written to STATUS: a 0 next resets the port */
    uint32_t        seq;           /* the challenges' counter, 0 at power-on */
    uint32_t        challenge;
    uint32_t        response;      /* the host's response to the challenge */
    uint32_t        host_response; /* H of the host's key */
    uint32_t        key;           /* the running scramble key, 0 until armed */
} ati_mia_t;

extern const uint8_t ati_idct_scan[2][64]; /* zigzag, alternate: raster index of scan position n */

void     ati_idct_init(void);
void     ati_idct(int16_t *block);
uint32_t ati_mia_hash(uint32_t v);
uint32_t ati_mia_step(uint32_t key);
uint32_t ati_mia_status(const ati_mia_t *mia);
void     ati_mia_write_status(ati_mia_t *mia, uint32_t val);
uint32_t ati_mia_read(ati_mia_t *mia);
void     ati_mia_write(ati_mia_t *mia, uint32_t val);
uint32_t ati_mia_descramble(ati_mia_t *mia, uint32_t runs);

static inline int
ati_mia_armed(const ati_mia_t *mia)
{
    return mia->state == ATI_MIA_ARMED;
}

#endif /*VIDEO_ATI_H*/
