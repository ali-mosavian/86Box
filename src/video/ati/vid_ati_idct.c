/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage XL and Rage 128: the MPEG-2 IDCT, and the
 *          authentication port that gates the DVD decoder's coefficients.
 *
 *          The two chips' ports are one design: the same registers at the
 *          same offsets in their 1K apertures (the XL's MM 1_E2/1_E3, the
 *          Rage 128's 1F88h/1F8Ch), driven by the same decoder.
 *
 * Authors: Cacodemon345
 *          skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 Cacodemon345.
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <string.h>
#include "vid_ati.h"

/* The coefficient scan orders: 0 is the zigzag scan, 1 the MPEG-2
   alternate scan (ISO/IEC 13818-2, 7.3). Entry [n] is the raster index of
   scan position n. The Rage 128 HAL image holds the same two tables (RE:
   atimcraa.dll @b0120110). */
const uint8_t ati_idct_scan[2][64] = {
    { 0x00, 0x01, 0x08, 0x10, 0x09, 0x02, 0x03, 0x0a,
     0x11, 0x18, 0x20, 0x19, 0x12, 0x0b, 0x04, 0x05,
     0x0c, 0x13, 0x1a, 0x21, 0x28, 0x30, 0x29, 0x22,
     0x1b, 0x14, 0x0d, 0x06, 0x07, 0x0e, 0x15, 0x1c,
     0x23, 0x2a, 0x31, 0x38, 0x39, 0x32, 0x2b, 0x24,
     0x1d, 0x16, 0x0f, 0x17, 0x1e, 0x25, 0x2c, 0x33,
     0x3a, 0x3b, 0x34, 0x2d, 0x26, 0x1f, 0x27, 0x2e,
     0x35, 0x3c, 0x3d, 0x36, 0x2f, 0x37, 0x3e, 0x3f },
    { 0x00, 0x08, 0x10, 0x18, 0x01, 0x09, 0x02, 0x0a,
     0x11, 0x19, 0x20, 0x28, 0x30, 0x38, 0x39, 0x31,
     0x29, 0x21, 0x1a, 0x12, 0x03, 0x0b, 0x04, 0x0c,
     0x13, 0x1b, 0x22, 0x2a, 0x32, 0x3a, 0x23, 0x2b,
     0x33, 0x3b, 0x14, 0x1c, 0x05, 0x0d, 0x06, 0x0e,
     0x15, 0x1d, 0x24, 0x2c, 0x34, 0x3c, 0x25, 0x2d,
     0x35, 0x3d, 0x16, 0x1e, 0x07, 0x0f, 0x17, 0x1f,
     0x26, 0x2e, 0x36, 0x3e, 0x27, 0x2f, 0x37, 0x3f }
};

/* The 8x8 IDCT. The Rage 128's GCS says only that the chip's IDCT is IEEE
   1180 compliant (GCS: IDCT Engine, p. 4-4 / PDF 52); its algorithm is not
   documented. The Rage 128 HAL's software model carries two different
   integer IDCT routines and picks one at run time (RE: atimcraa.dll
   @b01032c0, calling @b0103450 or @b0104040). Two software substitutes
   that differ cannot both describe the chip, so neither is copied here.

   This is the direct separable IDCT in double precision, rounded to the
   nearest integer: the reference form that IEEE 1180 accuracy is measured
   against, and the one MPEG-2 decoders are held to (ISO/IEC 13818-2,
   Annex A). A block whose only nonzero coefficient is DC takes a shortcut:
   every output sample is DC / 8. */
static double idct_c[8][8];
static int    idct_ready;

void
ati_idct_init(void)
{
    const double pi = 4.0 * atan(1.0);

    if (idct_ready)
        return;
    for (int u = 0; u < 8; u++)
        for (int x = 0; x < 8; x++)
            idct_c[u][x] = (u ? 0.5 : 0.5 / sqrt(2.0)) * cos((2.0 * x + 1.0) * u * pi / 16.0);
    idct_ready = 1;
}

/* The block in place, coefficients by raster position. Rows with no
   coefficient are skipped in both passes; in a typical MPEG block most rows
   below the first few are zero. */
void
ati_idct(int16_t *b)
{
    double   tmp[64];
    uint32_t live = 0;
    int      ac   = 0;

    for (int i = 1; i < 64; i++)
        if (b[i]) {
            ac = 1;
            break;
        }
    if (!ac) {
        const int16_t dc = (int16_t) lrint(b[0] * 0.125);

        for (int i = 0; i < 64; i++)
            b[i] = dc;
        return;
    }
    for (int y = 0; y < 8; y++) {
        int nz = 0;

        for (int u = 0; u < 8; u++)
            if (b[y * 8 + u]) {
                nz = 1;
                break;
            }
        if (!nz) {
            memset(&tmp[y * 8], 0, 8 * sizeof(double));
            continue;
        }
        live |= 1u << y;
        for (int x = 0; x < 8; x++) {
            double s = 0.0;

            for (int u = 0; u < 8; u++)
                s += idct_c[u][x] * b[y * 8 + u];
            tmp[y * 8 + x] = s;
        }
    }
    for (int x = 0; x < 8; x++)
        for (int y = 0; y < 8; y++) {
            double s = 0.0;

            for (int v = 0; v < 8; v++)
                if (live & (1u << v))
                    s += idct_c[v][y] * tmp[v * 8 + x];
            b[y * 8 + x] = (int16_t) lrint(s);
        }
}

/* The authentication port: STATUS and DATA, which no guide lists. Without
   a completed session the decoder's coefficient copy (RE: cinmst32.dll
   @4b2466a0, which jumps to @4b246e80) copies nothing, so an
   unauthenticated stream carries register lists and no coefficients.

   The exchange comes from two driver implementations that share no code
   and agree on every value: the exported state machine of atimiaxx.dll
   (RE: atimiaxx.dll @10001a70 starts a session, @10001b40 and @10001c20
   are the two rounds after it, and its exported ATIMIA_EndAuthentication
   closes it), and the M2IA surface handler of the Rage 128's ati3draa.dll,
   one routine per surface Lock (RE: ati3draa.dll @b01183c0, @b01184e0,
   @b0118600). The Rage XL's ATIMIAAE maps the same logical 1F88h/1F8Ch to
   MM 1_E2/1_E3. The sequence, with the STATUS value each step checks:

     write 4 then 0 to STATUS   reset; STATUS must read 8
     read DATA                  the chip's challenge; atimiaxx.dll fails on 0
     write DATA = H(challenge)  STATUS[1:0] must read 1
     write DATA = host key      any nonzero value; STATUS[3:0] reads 9
     read DATA                  must equal H(host key); STATUS reads 1Ah

   A wrong 8, a wrong STATUS[1:0] or a wrong DATA value fails the session;
   the drivers poll for 9 and 1Ah but carry on when the poll times out.
   The decoder computes both H values and the drivers only pass them on.

   STATUS after a wrong response reads 0, which matches none of the values
   the drivers check for; what the chip returns then is not documented.

   ATI's R100 display driver runs the same sequence with one more wait: it
   polls STATUS for 0 between the 4 and the 0, with no time limit (RE:
   ati2dvag.dll 6.13.3276 @256a0). So the port held in reset reads 0. The
   Rage 128's and the XL's drivers read nothing there. */
static const uint32_t mia_status[] = { 8, 8, 1, 9, 0x1a, 0 };

/* H, the decoder's hash (RE: cinmst32.dll @4b246740; the Rage XL's
   installed CINMST32 2.0.36.6152 @4b1b9050): two fixed bit rearrangements
   (@4b2467a0, @4b246820), the second inverting some bits, then 31 rounds
   of a shift-and-XOR step (@4b246880). No driver binary contains it, so it
   is transcribed from the decoder alone; it was checked by running the
   three routines from that image on 47 inputs. The masks and shifts are
   the routines' own; no document names them. */
static uint32_t
mia_p1(uint32_t c)
{
    uint32_t a = ((c >> 5) & 0x07000000u) | (c & 0x0000e000u);
    uint32_t d;

    a = ((a >> 8) | (c & 0x00001f00u)) >> 2;
    a = ((a | (c & 0x000e0000u)) >> 1) | (c & 0x00000400u);
    d = ((c & 0x0000000fu) << 8) | (c & 0x000000f0u);
    d = ((d << 13) | (c & 0xfe01c000u)) << 1;
    d |= c & 0x00000100u;
    return (a >> 2) | (d << 2) | (c & 0x00000200u);
}

static uint32_t
mia_p2(uint32_t c)
{
    const uint32_t n = ~c;
    uint32_t       a = ((c >> 4) & 0x00ff0000u) | (c & 0xf00000ffu);
    uint32_t       e;

    a = ((a >> 2) | (n & 0x003fc000u)) >> 2;
    a |= c & 0x00000ff0u;
    e = ((c & 0x0000000fu) << 9) | (n & 0xffffe000u);
    return (a >> 4) | (e << 11) | (n & 0x000f0000u);
}

/* The round step, which also steps the scramble key once a block. */
uint32_t
ati_mia_step(uint32_t c)
{
    uint32_t a = (c & 0x40u) ^ (c >> 25);

    a = (a >> 1) ^ (c & 0x20u);
    a = (a >> 4) ^ (c & 0x02u);
    return (a >> 1) | (c << 1);
}

uint32_t
ati_mia_hash(uint32_t v)
{
    uint32_t h = mia_p2(mia_p1(v));

    for (int i = 0; i < 31; i++)
        h = ati_mia_step(h);
    return h;
}

uint32_t
ati_mia_status(const ati_mia_t *mia)
{
    return mia->reset_armed ? 0 : mia_status[mia->state];
}

/* Both drivers open a session by writing 4 and then 0, and atimiaxx.dll
   closes one the same way; they write no other value. The port resets on a
   0 that follows a 4. */
void
ati_mia_write_status(ati_mia_t *mia, uint32_t val)
{
    if (val == 4)
        mia->reset_armed = 1;
    else if (!val && mia->reset_armed) {
        const uint32_t seq = mia->seq;

        memset(mia, 0, sizeof(*mia));
        mia->seq = seq;
    }
}

/* A read of DATA. The challenge must not be zero: atimiaxx.dll fails the
   session on a zero read (RE: atimiaxx.dll @10001a70). It is H of a counter,
   and H is zero for no input (every 32-bit one checked). The counter steps
   by 9E3779B9h rather than by 1, because H gives the same result for very
   small inputs (H(0), H(1) and H(2) are equal). The counter starts
   at zero at power-on, so the same register traffic always makes the same
   session. Reading the key's response arms the session and keys the
   coefficient scramble: the decoder starts its running key at
   H(H(host key) ^ (H(challenge) & 9009000Ch)) (RE: cinmst32.dll
   @4b246c00). */
uint32_t
ati_mia_read(ati_mia_t *mia)
{
    switch (mia->state) {
        case ATI_MIA_RESET:
            mia->seq += 0x9e3779b9u;
            mia->challenge = ati_mia_hash(mia->seq);
            mia->state     = ATI_MIA_CHALLENGE;
            return mia->challenge;
        case ATI_MIA_CHALLENGE:
        case ATI_MIA_ACK:
            return mia->challenge;
        case ATI_MIA_RESPONSE:
            mia->key   = ati_mia_hash(mia->host_response ^ (mia->response & 0x9009000cu));
            mia->state = ATI_MIA_ARMED;
            return mia->host_response;
        case ATI_MIA_ARMED:
            return mia->host_response;
        default:
            return 0;
    }
}

/* A write of DATA. Both drivers can write 0, 0, 78D828AFh before reading
   the challenge, each behind a flag of its own (RE: atimiaxx.dll @10001a70;
   RE: ati3draa.dll @b01183c0); what those select is not known, and they are
   ignored. */
void
ati_mia_write(ati_mia_t *mia, uint32_t val)
{
    switch (mia->state) {
        case ATI_MIA_CHALLENGE:
            mia->response = val;
            mia->state    = (val == ati_mia_hash(mia->challenge)) ? ATI_MIA_ACK : ATI_MIA_FAILED;
            break;
        case ATI_MIA_ACK:
            if (!val) {
                mia->state = ATI_MIA_FAILED;
                break;
            }
            mia->host_response = ati_mia_hash(val);
            mia->state         = ATI_MIA_RESPONSE;
            break;
        default:
            break;
    }
}

/* The inverse of the decoder's coefficient scramble (RE: cinmst32.dll
   @4b246e80; the XL's CINMST32 @4b1b95b0). It XORs a coefficient record's
   run word with the running key masked to 7F7F7F7Fh, but leaves a word of
   FFFFFFFFh in the clear.

   The mask leaves bit 7 of every byte alone, so a scrambled word reads
   FFFFFFFFh only if every byte of its plaintext has bit 7 set. A run byte
   is 0..63 or FFh, so that plaintext is FFFFFFFFh itself, and a clear word
   is told from a scrambled one without error. */
uint32_t
ati_mia_unscramble(const ati_mia_t *mia, uint32_t c)
{
    return (c == 0xffffffffu) ? c : (c ^ (mia->key & 0x7f7f7f7fu));
}

/* The same, stepping the key once for each plaintext run word with an FFh
   byte: FFh ends a block, so that is once a block. */
uint32_t
ati_mia_descramble(ati_mia_t *mia, uint32_t c)
{
    const uint32_t p = ati_mia_unscramble(mia, c);

    for (int i = 0; i < 32; i += 8)
        if (((p >> i) & 0xff) == 0xff) {
            mia->key = ati_mia_step(mia->key);
            break;
        }
    return p;
}
