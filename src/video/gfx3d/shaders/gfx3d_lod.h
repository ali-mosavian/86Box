/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the thresholds of a level of detail, for
 *          the software sampler in C and the host backends' shaders in
 *          GLSL alike. A footprint's level of detail is half its log2,
 *          rounded down to 1/256: its exponent, and how many of these
 *          its mantissa reaches. Threshold k is the least 23-bit mantissa
 *          m with 1 + m / 2^23 at or above 2^(k / 128); none lies near a
 *          whole mantissa.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_LOD_H
#define VIDEO_GFX3D_LOD_H

#define GFX3D_LOD_THRESHOLDS                                                                    \
    0x000000u, 0x00b1eeu, 0x0164d2u, 0x0218b0u, 0x02cd87u, 0x03835au, 0x043a29u, 0x04f1f7u,     \
        0x05aac4u, 0x066492u, 0x071f62u, 0x07db36u, 0x08980fu, 0x0955efu, 0x0a14d6u, 0x0ad4c7u, \
        0x0b95c2u, 0x0c57cau, 0x0d1ae0u, 0x0ddf05u, 0x0ea43au, 0x0f6a82u, 0x1031ddu, 0x10fa4du, \
        0x11c3d4u, 0x128e73u, 0x135a2cu, 0x142700u, 0x14f4f0u, 0x15c3ffu, 0x16942eu, 0x17657eu, \
        0x1837f1u, 0x190b88u, 0x19e046u, 0x1ab62bu, 0x1b8d3au, 0x1c6574u, 0x1d3edau, 0x1e196fu, \
        0x1ef533u, 0x1fd229u, 0x20b052u, 0x218fafu, 0x227044u, 0x235210u, 0x243516u, 0x251958u, \
        0x25fed7u, 0x26e595u, 0x27cd94u, 0x28b6d6u, 0x29a15bu, 0x2a8d27u, 0x2b7a3au, 0x2c6897u, \
        0x2d583fu, 0x2e4935u, 0x2f3b79u, 0x302f0eu, 0x3123f6u, 0x321a32u, 0x3311c5u, 0x340aafu, \
        0x3504f4u, 0x360094u, 0x36fd92u, 0x37fbf0u, 0x38fbb0u, 0x39fcd3u, 0x3aff5bu, 0x3c034bu, \
        0x3d08a4u, 0x3e0f69u, 0x3f179au, 0x40213bu, 0x412c4du, 0x4238d3u, 0x4346cdu, 0x44563fu, \
        0x45672bu, 0x467991u, 0x478d75u, 0x48a2d9u, 0x49b9beu, 0x4ad227u, 0x4bec15u, 0x4d078cu, \
        0x4e248du, 0x4f4319u, 0x506334u, 0x5184e0u, 0x52a81eu, 0x53ccf1u, 0x54f35bu, 0x561b5eu, \
        0x5744fdu, 0x58703au, 0x599d16u, 0x5acb95u, 0x5bfbb8u, 0x5d2d82u, 0x5e60f5u, 0x5f9613u, \
        0x60ccdfu, 0x62055bu, 0x633f8au, 0x647b6du, 0x65b907u, 0x66f85bu, 0x68396bu, 0x697c39u, \
        0x6ac0c7u, 0x6c0719u, 0x6d4f31u, 0x6e9910u, 0x6fe4bau, 0x713231u, 0x728178u, 0x73d290u, \
        0x75257eu, 0x767a42u, 0x77d0e0u, 0x79295au, 0x7a83b3u, 0x7bdfeeu, 0x7d3e0du, 0x7e9e12u

#endif /*VIDEO_GFX3D_LOD_H*/
