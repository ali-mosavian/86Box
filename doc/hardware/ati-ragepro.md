# ATI Rage Pro family

The Rage Pro (GB, GD, GP), Rage LT Pro and Rage XL share the Mach64 code
in `src/video/ati`. Each chip definition states what the chip has. This
page records where the family differs from the earlier Mach64 chips and
what ATI's drivers rely on.

## Clocks

Every Pro has the extended VPLL (PLL 19h-1Ch). With EXT_VPLL_EN (19h bit
2), the pixel clocks take the 10-bit reference and 11-bit feedback
dividers in 1Ah-1Ch, and the feedback is not doubled. ATI's 4.13 Windows 9x
driver sets every mode clock this way. For 640x480 it writes reference 31,
feedback 437 and post divider 8, which gives 25.23 MHz. EXT_VPLL_UPDATE
(1Ch bit 3) reads back clear at once; the driver polls it.

## Boards

The PCI Rage Pro board defaults to 8 MB, as the AGP board does. A game
at 32 bpp, such as Need for Speed III, needs more than 4 MB.

## Draw engine

SRC_8x8x8_BRUSH tiles an 8 bpp linear source as an 8x8 brush
(RRG-G03300 5-20). The DP_PIX_WIDTH fields take all the 4-bit formats:
7, 8 and 9 as bytes, 11, 12 and 14 as dwords, and 15 as words (XL RRG
5-49). SCALE_3D_CNTL bit 13 is ALPHA_BLEND_SAT. It is not the 3D Rage's
COLOR_OVERRIDE.

With TEX_MAP_AEN set, ALPHA_MOD_MSB (ALPHA_TST_CNTL bit 7) lets the texel
alpha's top bit pick the blend's source alpha: 00h when it is 0, the
interpolated alpha when it is 1 (RRG-G03300 5-18). Setting it together
with TEX_AMASK_AEN is invalid, and the mask then applies alone.

References: the [3D RAGE LT PRO Register Reference Guide (RRG-G03300),
1998](https://www.bitsavers.org/components/ati/RAGE_PRO/RRG-G03300_Rev2.01x_3D_RAGE_LT_PRO_Register_Reference_Guide_199804.pdf)
and the [RAGE PRO and Derivatives Programmer's Guide (PRG-215R3),
2000](https://www.bitsavers.org/components/ati/RAGE_PRO/PRG-215R3-00-10_RAGE_PRO_and_Derivatives_Programmers_Guide_Rev_1.0_200003.pdf).
