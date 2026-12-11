/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The IDCT and the authentication port the Rage XL and the Rage
 *          128 share (vid_ati_idct.c): the scan tables, the transform
 *          against the direct two-dimensional sum, and the port's
 *          sessions, failures and scramble.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/video/ati/vid_ati.h"

static unsigned failures;

#define CHECK(c)                                       \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "%d: %s\n", __LINE__, #c); \
            failures++;                                \
        }                                              \
    } while (0)

static uint32_t rng = 0x2545f491u;

static uint32_t
next(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

/* The scans: the zigzag walked along the diagonals, and the alternate scan
   as ISO/IEC 13818-2 figure 7-3 gives it, the scan position of each
   coefficient by row. */
static void
scan_tests(void)
{
    /* clang-format off */
    static const uint8_t alternate[64] = {
        0,  4,  6,  20, 22, 36, 38, 52,
        1,  5,  7,  21, 23, 37, 39, 53,
        2,  8,  19, 24, 34, 40, 50, 54,
        3,  9,  18, 25, 35, 41, 51, 55,
        10, 17, 26, 30, 42, 46, 56, 60,
        11, 16, 27, 31, 43, 47, 57, 61,
        12, 15, 28, 32, 44, 48, 58, 62,
        13, 14, 29, 33, 45, 49, 59, 63
    };
    /* clang-format on */
    int n = 0;

    for (int d = 0; d < 15; d++)
        for (int i = 0; i <= d; i++) {
            const int v = (d & 1) ? i : (d - i);
            const int u = d - v;

            if ((u < 8) && (v < 8)) {
                CHECK(ati_idct_scan[0][n] == v * 8 + u);
                n++;
            }
        }
    CHECK(n == 64);
    for (int r = 0; r < 64; r++)
        CHECK(ati_idct_scan[1][alternate[r]] == r);
}

/* f(x, y) = sum over u, v of C(u) C(v) / 4 F(u, v) cos((2x + 1) u pi / 16)
   cos((2y + 1) v pi / 16), C(0) = 1 / sqrt(2), else 1. */
static void
direct_idct(const int16_t *in, int16_t *out)
{
    const long double pi = 3.14159265358979323846264338327950288L;

    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            long double s = 0;

            for (int v = 0; v < 8; v++)
                for (int u = 0; u < 8; u++) {
                    const long double cu = u ? 1 : 1 / sqrtl(2);
                    const long double cv = v ? 1 : 1 / sqrtl(2);

                    s += cu * cv / 4 * in[v * 8 + u] * cosl((2 * x + 1) * u * pi / 16) * cosl((2 * y + 1) * v * pi / 16);
                }
            out[y * 8 + x] = (int16_t) lrintl(s);
        }
}

static void
idct_tests(void)
{
    int16_t b[64];
    int16_t want[64];
    int     wrong = 0;

    ati_idct_init();

    /* DC alone: DC / 8 everywhere, rounded to nearest. */
    memset(b, 0, sizeof(b));
    b[0] = 80;
    ati_idct(b);
    CHECK(b[0] == 10 && b[63] == 10);
    memset(b, 0, sizeof(b));
    b[0] = -2044;
    ati_idct(b);
    CHECK(b[0] == -256 && b[27] == -256);

    /* Sparse blocks, as MPEG's are, and dense ones: rows with no
       coefficient are skipped by the transform. */
    for (int n = 0; n < 2000; n++) {
        const int dense = n & 1;

        memset(b, 0, sizeof(b));
        for (int i = 0; i < (dense ? 64 : 1 + (int) (next() % 6)); i++)
            b[dense ? i : (next() % 64)] = (int16_t) ((int) (next() % 4096) - 2048);
        direct_idct(b, want);
        ati_idct(b);
        wrong += memcmp(b, want, sizeof(b)) != 0;
    }
    CHECK(wrong == 0);
}

/* A session as both drivers run it; returns the challenge. */
static uint32_t
open_session(ati_mia_t *mia, uint32_t host_key)
{
    uint32_t challenge;

    ati_mia_write_status(mia, 4);
    ati_mia_write_status(mia, 0);
    CHECK(ati_mia_status(mia) == 8);
    challenge = ati_mia_read(mia);
    CHECK(challenge != 0 && ati_mia_status(mia) == 8);
    ati_mia_write(mia, ati_mia_hash(challenge));
    CHECK(ati_mia_status(mia) == 1 && ati_mia_read(mia) == challenge);
    ati_mia_write(mia, host_key);
    CHECK(ati_mia_status(mia) == 9 && !ati_mia_armed(mia));
    CHECK(ati_mia_read(mia) == ati_mia_hash(host_key));
    CHECK(ati_mia_status(mia) == 0x1a && ati_mia_armed(mia));
    return challenge;
}

static void
mia_tests(void)
{
    /* H as the decoder computes it (CINMST32 2.0.36.6152). */
    static const uint32_t vectors[][2] = {
        { 0x00000000u, 0x6711e308u },
        { 0xffffffffu, 0xff9e9f65u },
        { 0x12345678u, 0x9f4ece9du },
        { 0x9e3779b9u, 0x54abc694u },
        { 0x80000000u, 0x67b87225u },
        { 0x01020304u, 0xe5e36fbeu }
    };
    ati_mia_t mia;
    uint32_t  challenge;
    uint32_t  key;

    for (unsigned i = 0; i < sizeof(vectors) / sizeof(vectors[0]); i++)
        CHECK(ati_mia_hash(vectors[i][0]) == vectors[i][1]);

    /* At power-on the first challenge is H(9E3779B9h); the key is
       H(H(host key) ^ (response & 9009000Ch)). */
    memset(&mia, 0, sizeof(mia));
    CHECK(ati_mia_status(&mia) == 8);
    challenge = open_session(&mia, 0x12345678u);
    CHECK(challenge == 0x54abc694u);
    CHECK(mia.key == ati_mia_hash(0x9f4ece9du ^ (ati_mia_hash(challenge) & 0x9009000cu)));
    CHECK(ati_mia_read(&mia) == 0x9f4ece9du && ati_mia_armed(&mia));

    /* A 0 resets only after a 4; the counter goes on, so the next
       session's challenge differs. */
    ati_mia_write_status(&mia, 0);
    CHECK(ati_mia_armed(&mia));
    challenge = open_session(&mia, 0x01020304u);
    CHECK(challenge == ati_mia_hash(2 * 0x9e3779b9u));
    CHECK(mia.key == ati_mia_hash(0xe5e36fbeu ^ (ati_mia_hash(challenge) & 0x9009000cu)));
    for (int i = 0; i < 8; i++) {
        const uint32_t host_key = next() | 1;

        challenge = open_session(&mia, host_key);
        CHECK(mia.key == ati_mia_hash(ati_mia_hash(host_key) ^ (ati_mia_hash(challenge) & 0x9009000cu)));
    }
    ati_mia_write_status(&mia, 4);
    ati_mia_write_status(&mia, 1);
    CHECK(ati_mia_armed(&mia));
    ati_mia_write_status(&mia, 0);
    CHECK(!ati_mia_armed(&mia) && mia.key == 0 && ati_mia_status(&mia) == 8);

    /* Held in reset, a 4 written and its 0 not yet, STATUS reads 0: ATI's
       R100 driver waits for that before it writes the 0. */
    ati_mia_write_status(&mia, 4);
    CHECK(ati_mia_status(&mia) == 0);
    ati_mia_write_status(&mia, 0);
    CHECK(ati_mia_status(&mia) == 8);

    /* Writes before the challenge is read are ignored. */
    ati_mia_write(&mia, 0x78d828afu);
    CHECK(ati_mia_status(&mia) == 8);

    /* A wrong response fails the session: STATUS and DATA read 0 until a
       reset. */
    challenge = ati_mia_read(&mia);
    ati_mia_write(&mia, ati_mia_hash(challenge) ^ 1);
    CHECK(ati_mia_status(&mia) == 0 && ati_mia_read(&mia) == 0);
    ati_mia_write(&mia, 0x12345678u);
    CHECK(ati_mia_status(&mia) == 0);

    /* So does a zero response, and a zero host key. */
    ati_mia_write_status(&mia, 4);
    ati_mia_write_status(&mia, 0);
    ati_mia_read(&mia);
    ati_mia_write(&mia, 0);
    CHECK(ati_mia_status(&mia) == 0);
    ati_mia_write_status(&mia, 4);
    ati_mia_write_status(&mia, 0);
    ati_mia_write(&mia, ati_mia_hash(ati_mia_read(&mia)));
    ati_mia_write(&mia, 0);
    CHECK(ati_mia_status(&mia) == 0 && !ati_mia_armed(&mia));

    /* The scramble: a run word XORed with the key's 7F7F7F7Fh, a clear
       FFFFFFFFh, and a key step for each plaintext word with an FFh run. */
    key     = 0x12345678u;
    mia.key = key;
    CHECK(ati_mia_descramble(&mia, 0x00ffffffu ^ (key & 0x7f7f7f7fu)) == 0x00ffffffu);
    CHECK(mia.key == ati_mia_step(key));
    key = mia.key;
    CHECK(ati_mia_descramble(&mia, 0x01020304u ^ (key & 0x7f7f7f7fu)) == 0x01020304u);
    CHECK(mia.key == key);
    CHECK(ati_mia_descramble(&mia, 0xffffffffu) == 0xffffffffu);
    CHECK(mia.key == ati_mia_step(key));
    key = mia.key;
    CHECK(ati_mia_descramble(&mia, 0x3f3f3fffu ^ (key & 0x7f7f7f7fu)) == 0x3f3f3fffu);
    CHECK(mia.key == ati_mia_step(key));

    /* Unscrambled alone, an FFh run leaves the key for the caller to step. */
    key = mia.key;
    CHECK(ati_mia_unscramble(&mia, 0x00ffffffu ^ (key & 0x7f7f7f7fu)) == 0x00ffffffu);
    CHECK(ati_mia_unscramble(&mia, 0xffffffffu) == 0xffffffffu);
    CHECK(mia.key == key);
}

int
main(void)
{
    scan_tests();
    idct_tests();
    mia_tests();
    printf("ATI IDCT/authentication: %u failures\n", failures);
    return failures != 0;
}
