#!/usr/bin/env python3
"""Boot a minimal NV4 firmware or graphics-engine probe in headless 86Box."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/headless"))
from hl86 import Client, Error

SETUP_CLASSES = {
    "chroma": 0x57,
    "line": 0x5C,
    "solid-rectangle": 0x5E,
    "indexed-upload": 0x60,
    "upload": 0x61,
    "stretched-upload": 0x76,
    "scaled-copy": 0x77,
}

BOARDS = {
    "nv4": ("Creative TNT", "nv4_creative_tnt", "nv4/creative-tnt-agp.rom",
            "82d4a9ce45330baf5453a1be26ae9b97343921de25f06f4a76de50a0bf3e515b"),
    "nv5": ("ASUS TNT2 Ultra", "nv5_asus_v3800_ultra", "nv5/asus-v3800-ultra.rom",
           "c8eea9f9d44d0a26583048685df7a3b6bfd85ca224643a38576d9fdd365321a0"),
    "nv10": ("ASUS GeForce 256 SDR", "nv10_asus_v6600", "nv10/asus-v6600-sdram.rom",
             "d00325f81beaf022e7e3e201db8198b7ef7916add9a3680bf8bb79cadd22164e"),
    "nv15": ("ASUS GeForce2 GTS 32 MiB", "nv15_asus_v7700_tvr", "nv15/asus-v7700-tvr.rom",
             "a2bd9eebe3d96e1ced0817f707b30fecf3def03f5989bd0de03f23893da88604"),
}
STAGES = {
    '"X': "NV10 PFIFO exposes a valid reset DMA context with the pusher stopped",
    '"0': "NV10 PFB refresh control",
    '"1': "NV10 flat-panel controls through BAR0 and RMA",
    '"D': "NV10 exposes eight-bit palette data when PRAMDAC selects it",
    '"B': "NV10 BAR1 advertises a 128 MiB prefetchable aperture",
    '"A': "NV10 PCI capability chain and AGP command readback",
    '"u': "NV10 PBUS latency timer write reaches PCI configuration",
    '"6': "NV10 PBUS mirror writes reach COMMAND, the ROM BAR and PCI 50h",
    '"8': "NV10 PGRAPH keeps the Celsius target clip at 400550h-40055Ch",
    '"9': "NV10 PGRAPH 2D context words read back what the driver restored",
    '"7': "NV10 PBUS 1084h-108Ch keep the values written to them",
    '"c': "PTIMER remains readable and advances during the PMC reset pulse",
    '"b': "PFIFO fetches a method from VRAM",
    '"v': "PFIFO exposes the fetched pushbuffer DMA context",
    '"E': "PFIFO loads the DMA context before fetching pushbuffer data",
    '"P': "PFIFO reports the last active engine during a software object trap",
    '"K': "PFIFO selects the software engine when trapping a method on the bound subchannel",
    '"M': "PFIFO reports the trapped engine and replays a replaced CACHE1 entry",
    '"1': "CACHE1 preserves a full queue when the driver rewinds GET",
    '"2': "Celsius applies stencil operations for each test outcome",
    '"Q': "Celsius compares depth and preserves the low stencil byte in Z24S8",
    '"J': "PVIDEO retires the previous slot and reports the displayed slot's interrupt",
    '"L': "NV10 binds a class 62 render target to a class 5C line",
    '"I': "NV10 class 65 binds a notifier and uploads packed RGB565 pixels",
    '"H': "NV10 class 8A binds a notifier and commits an IFC pair",
    '"T': "NV10 class 5D binds clip and surface, and sets operation and format",
    '"R': "NV10 class 5D covers pixels with integer top-left triangle rules",
    '"n': "PGRAPH notifier copies the PTIMER register representation",
    '"i': "PTIMER alarm latches while masked and asserts PMC if unmasked",
    '"w': "PTIMER accepts writes to both halves of the time counter",
    '"t': "NV10 PFB tile-region masks and pitch status",
    '"U': "NV10 framebuffer aperture translates tiled reads and writes",
    '"V': "NV10 PGRAPH blits across tiled memory blocks",
    '"k': "class 5F RGB565 uses the source color key when active",
    '"q': "Celsius positional light applies its position and attenuation",
    '"Z': "NV10 Celsius draws into PGRAPH-tiled color and depth surfaces",
    '"W': "NV10 Celsius forwards a driver-handled method through the PGRAPH interrupt",
    '"Y': "NV10 PIPE reads and writes the distant eye vector in order",
    '"F': "NV10 fog-plane methods and PIPE share transform context",
    '"N': "NV10 fetches a vertex array configured through PIPE",
    '"C': "class 57 or class 72 binds its notifier DMA object",
    '"z': "NV10 PGRAPH stays busy while the rectangle is in flight",
    '"m': "PGRAPH DMA registers restore the class 39 transfer",
    '"j': "NV10 draws and preserves zeta with depth testing disabled",
    '"G': "NV10 PGRAPH tile-region masks, pitch status and reset",
    '"a': "PRMDIO and VGA port I/O share the palette mask",
    '"g': "NV10 clears PGRAPH context on a PMC reset",
    '"f': "NV10 discards queued PFIFO methods on a PMC reset",
    '"x': "XP 2D upload, blit and GDI formats",
    '"y': "XP packed GDI line clipping and endpoint",
    '"o': "XP signed 32-bit GDI line draw",
    '"O': "NV15 image blit clip binding and draw",
    '"5': "NV15 Celsius flip wait and display-index increment",
    '"S': "class 66 stretched CPU image upload",
    '"p': "NV10 fetches vertices from a paged PCI DMA object",
    '"r': "NV10 accepts the directional-light local range",
    '"h': "NV10 accepts the directional-light half vector",
    '"s': "NV10 accepts directional-light specular color setup",
    '"d': "NV10 preserves depth ordering for pretransformed vertices",
    '"l': "NV10 assembles standalone lines and connected line strips",
    '"e': "NV10 clips a projected triangle crossing the eye plane",
    "`": "NV10 class 56 draws into a packed XRGB8888 render target",
    "'": "NV10 2D clipping leaves the Celsius render-target clip intact",
    ";": "NV10 class 56 selects Z16 for an RGB565 target",
    "\\": "NV10 class 56 programs the lighting eye position",
    ".": "NV10 vertex batches validate their full DMA span before rendering",
    "{": "NV10 class 56 draws a packed inline vertex stream",
    "}": "NV10 class 56 updates the idle raster control",
    "|": "NV10 class 56 completes transform synchronization",
    "=": "NV10 point-size setup before vertex submission",
    "_": "NV10 class 56 samples and combines a texture",
    ",": "NV10 class 7B clips a Y8 upload to a pitched surface",
    "?": "NV10 class 56 fetches and projects a DMA vertex array",
    "#": "NV10 class 7B uploads a clipped Y8 texture",
    "$": "NV10 class 56 transforms and lights object-space vertices",
    "(": "NV10 class 89 hardware operation selection",
    ")": "NV10 class 7B uploads a clipped RGB565 pair into Morton order",
    "/": "NV10 class 89 pattern-object context binding",
    ":": "NV10 Celsius class 56 DMA and render target setup",
    "~": "NV10 class 89 notifier DMA binding",
    "<": "NV10 class 66 pattern-object context binding",
    ">": "NV10 class 7B notifier DMA binding",
    "]": "NV10 non-increasing DMA packet retains the method address",
    "[": "NV10 DMA reference method retires without a bound object",
    "^": "upper VRAM alias through RMA and BAR1",
    "&": "class 42 surface offsets and PGRAPH readback",
    "%": "independent secondary DDC bus line state",
    "P": "PCI identity",
    "R": "mapped option ROM",
    "I": "INT 10h text mode",
    "T": "VGA input-status VBLANK transition",
    "A": "RMA framebuffer size register readback",
    "V": "VBE controller information",
    "M": "VBE mode set and readback",
    "F": "VGA aperture readback",
    "B": "BAR0 CRTC byte-port alias",
    "D": "DDC clock and data readback",
    "H": "PRAMIN write and readback",
    "J": "PRAMIN writes visible through BAR1",
    "L": "BAR1 writes visible through PRAMIN",
    "q": "PFIFO fetches from the adjusted DMA object base",
    "@": "PFIFO software trap follows a posted USER DMA PUT",
    "Q": "PFIFO PCI DMA jump and page-fault handling",
    "Z": "BIOS loads the second sector of the test",
    "p": "class 43 stores the low eight bits of its raster operation",
    "n": "class 60 expands eight four-bit indexes per word",
    "l": "class 60 CPU upload reads an XRGB8888 VRAM palette",
    "h": "class 61 CPU upload applies ROP 88 to the destination",
    "i": "class 61 CPU upload writes little-endian RGB565 in destination pitch",
    "a": "class 44 expands packed RGB565 color pattern entries",
    "t": "GDI pattern fill selects two mono pattern colors by screen position",
    "x": "class 5F applies ROP 66 to a clipped overlapping blit",
    "j": "class 38 notifier, source and destination DMA bindings",
    "s": "3D surface color and depth DMA bindings",
    "z": "3D surface pitched and swizzled format",
    "3": "class 54 texture DMA and 3D surface bindings",
    "2": "class 52 swizzled surface DMA binding",
    "4": "3D surface clip, pitch and offset",
    "5": "class 52 swizzled format and offset",
    "6": "class 5E pitched RGB565 rectangle",
    "7": "class 5E Y16 depth surface clear",
    "8": "SIFM DMA upload to a swizzled surface",
    "9": "class 5E raw Y32 fill",
    "0": "3D surface clipping methods",
    "c": "class 54 textured triangle writes RGB565 pixels",
    "K": "class 55 combines two textures into an RGB565 triangle",
    "o": "class 5F copies raw Y16 surface rows",
    "u": "class 42 notifier DMA binding",
    "1": "class 5F notifier DMA binding",
    "w": "PIO FIFO credits and subchannel submission",
    "y": "PCRTC latches vblank and signals the PMC interrupt summary",
    "v": "class 5F copies an overlapping RGB565 rectangle with clipping",
    "g": "class 4A GDI E uses a pattern as the masked background",
    "e": "class 4A GDI E applies a two-color monochrome mask with ROP 88",
    "m": "class 4A GDI C expands its transparent CGA6 monochrome bitmap",
    "b": "class 4A clips its two-corner GDI B rectangle",
    "f": "class 4A draws a pitched RGB565 solid rectangle",
    "G": "PGRAPH context switch and RAMIN class binding",
    "-": "class 4A clears pitched XRGB8888 with ROP zero",
    "+": "PCRTC changes the displayed framebuffer base",
    "*": "PCRTC raster line and vertical blank status",
    "r": "NV4 2D upload or line boot methods",
    "k": "class 4A GDI font DMA, color and bitmap formats",
    "S": "NV4 PGRAPH software-method trap and FIFO resume",
    "O": "PGRAPH current and cached instance registers are 16-bit",
    "E": "class 44 pattern formats, shape, select and colors",
    "W": "PGRAPH Notify retires a PCI DMA notifier after the next method",
    "U": "class 19 clip origin, extent and notifier binding",
    "d": "class 39 copies pitched VRAM rows to PCI DMA and signals slot 1",
    "N": "class 39 DMA notifier, input and output binding",
    "Y": "PFIFO schedules an inactive DMA channel through RAMFC",
    "X": "PFIFO software object trap and PMC interrupt aggregation",
    "C": "PTIMER advancement at the Detonator clock ratio",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emulator", type=Path, required=True)
    parser.add_argument("--roms", type=Path, required=True, help="86Box ROM set with the AOpen AX6BC system ROM")
    parser.add_argument("--vbios", type=Path, required=True, help="Option ROM for the selected board")
    parser.add_argument("--replay", action="store_true",
                        help="Record the run with NV_TRACE_RECORD, then replay it and require every digest to match")
    parser.add_argument("--video-bus-trace", action="store_true",
                        help="Check firmware, PCI/AGP (--agp-cap), DMA (--m2mf-copy), or FIFO (--nv15-flip-index) tracing")
    probes = parser.add_mutually_exclusive_group()
    probes.add_argument("--cache-method", action="store_true", help="Run the software subchannel method regression")
    probes.add_argument("--cache-pull-engine", action="store_true", help="Check CACHE1 puller engine state and method replay during software traps")
    probes.add_argument("--cache-error", action="store_true", help="Run the software-object trap regression")
    probes.add_argument("--surface2d", action="store_true", help="Run the class 42 surface format and pitch regression")
    probes.add_argument("--rop", action="store_true", help="Run the class 43 raster-operation regression")
    probes.add_argument("--indexed-upload-4", action="store_true", help="Run a class 60 upload with four-bit indexes")
    probes.add_argument("--indexed-upload", action="store_true", help="Run a class 60 upload with a VRAM palette")
    probes.add_argument("--cpu-upload-rop", action="store_true", help="Run a class 61 upload using ROP 88")
    probes.add_argument("--cpu-upload", action="store_true", help="Run a pitched RGB565 class 61 upload")
    probes.add_argument("--native-ifc", action="store_true", help="Run a pitched RGB565 class 65 upload")
    probes.add_argument("--ifc-y32", action="store_true", help="Copy one packed ARGB word into a raw Y32 surface")
    probes.add_argument("--ifc-premult", action="store_true", help="Blend a paired class 8A ARGB upload with BETA4")
    probes.add_argument("--xp-2d-formats", action="store_true", help="Exercise packed upload, palette, blit and GDI formats used by XP")
    probes.add_argument("--xp-gdi-line", action="store_true", help="Draw a clipped NV10 GDI line with an exclusive end point")
    probes.add_argument("--xp-gdi-line32", action="store_true", help="Draw a clipped NV10 GDI line from four signed 32-bit coordinates")
    probes.add_argument("--nv15-blit", action="store_true", help="Bind an NV15 class 9F clip and blit a row")
    probes.add_argument("--sifc-stretch", action="store_true", help="Stretch a packed RGB565 CPU upload with clipping")
    probes.add_argument("--ifc-paired", action="store_true", help="Run a paired RGB565 class 8A upload")
    probes.add_argument("--color-pattern", action="store_true", help="Run a packed RGB565 color pattern fill")
    probes.add_argument("--pattern-fill", action="store_true", help="Run a two-color mono pattern fill")
    probes.add_argument("--blit-xor", action="store_true", help="Run an overlapping class 5F XOR blit")
    probes.add_argument("--blit", action="store_true", help="Run an overlapping class 5F RGB565 blit")
    probes.add_argument("--blit-y16", action="store_true", help="Run an overlapping class 5F raw Y16 blit")
    probes.add_argument("--blit-chroma", action="store_true", help="Check class 5F RGB565 source color keying")
    probes.add_argument("--gdi-pattern-mask", action="store_true", help="Run the GDI E three-input pattern mask")
    probes.add_argument("--gdi-mask", action="store_true", help="Run the class 4A two-color monochrome mask")
    probes.add_argument("--gdi-mono", action="store_true", help="Run a class 4A monochrome bitmap upload")
    probes.add_argument("--gdi-tiled-depth", action="store_true", help="Clear two raw Y16 words across a tile boundary")
    probes.add_argument("--gdi-rgb888-to-565", action="store_true", help="Convert one NV10 GDI source word into RGB565")
    probes.add_argument("--gdi-clear-depth", action="store_true", help="Copy a raw Y16 word through the NV10 GDI B clip")
    probes.add_argument("--clipped-rect", action="store_true", help="Run a clipped RGB565 class 4A fill")
    probes.add_argument("--solid-rect", action="store_true", help="Run a pitched RGB565 class 4A fill")
    probes.add_argument("--gdi-clear-32", action="store_true", help="Run a pitched XRGB8888 class 4A clear")
    probes.add_argument("--draw-rect", action="store_true", help="Run a pitched RGB565 class 5E fill")
    probes.add_argument("--clear-depth", action="store_true", help="Run an NV4 class 5E clear into a Y16 surface")
    probes.add_argument("--pgraph-timing", action="store_true", help="Check the NV10 PGRAPH busy interval for a rectangle")
    probes.add_argument("--fill-y32", action="store_true", help="Run a class 5E raw fill into a Y32 surface")
    probes.add_argument("--fill-y32-rop", action="store_true", help="Clear one Y32 pixel through ROP zero")
    probes.add_argument("--fill-y32-pattern-rop", dest="fill_y32_pattern_rop", action="store_true",
                        help="Clear selected bits of one Y32 pixel through ROP CA")
    probes.add_argument("--2d-setup", dest="setup_2d", choices=SETUP_CLASSES, help="Run the class setup regression")
    probes.add_argument("--gdi-setup", action="store_true", help="Run the class 4A GDI setup regression")
    probes.add_argument("--line-surface", action="store_true", help="Bind a class 62 surface to an NV10 class 5C line")
    probes.add_argument("--solid-triangle-setup", action="store_true", help="Program an NV10 class 5D triangle object")
    probes.add_argument("--draw-solid-triangle", action="store_true", help="Draw one NV10 class 5D triangle")
    probes.add_argument("--draw-solid-mesh", action="store_true", help="Continue one NV10 class 5D triangle with a TRIMESH_XY vertex")
    probes.add_argument("--graph-software", action="store_true", help="Run the PGRAPH software-method trap regression")
    probes.add_argument("--dvd-dma", action="store_true", help="Run the class 38 DMA setup regression")
    probes.add_argument("--surface3d-dma", action="store_true", help="Check 3D surface color and depth DMA bindings")
    probes.add_argument("--surface3d-format", action="store_true", help="Check 3D surface format")
    probes.add_argument("--textured-dma", action="store_true", help="Run the class 54 texture DMA and surface binding regression")
    probes.add_argument("--textured-triangle", action="store_true", help="Draw one indexed class 54 triangle")
    probes.add_argument("--multitex-triangle", action="store_true", help="Draw one indexed class 55 triangle with two textures")
    probes.add_argument("--swizzled-dma", action="store_true", help="Run the class 52 swizzled surface DMA regression")
    probes.add_argument("--surface3d-geometry", action="store_true", help="Check 3D surface clip, pitch and offset")
    probes.add_argument("--surface3d-clip", action="store_true", help="Check the 3D surface clipping methods")
    probes.add_argument("--swizzled-format", action="store_true", help="Run the class 52 format and offset regression")
    probes.add_argument("--scaled-swizzled-pitch", action="store_true", help="Copy across the input pitch through native SIFM")
    probes.add_argument("--scaled-swizzled-center", action="store_true", help="Use center-origin sampling for a native RGB565 upload")
    probes.add_argument("--scaled-swizzled-upload", action="store_true", help="Copy two ARGB pixels using the native class 89 surface binding")
    probes.add_argument("--scaled-linear-bilinear", action="store_true", help="Filter ARGB pixels into a linear NV10 surface")
    probes.add_argument("--swizzled-upload", action="store_true", help="Run a class 77 upload to a swizzled surface")
    probes.add_argument("--surface2d-notify", action="store_true", help="Run the class 42 notifier DMA regression")
    probes.add_argument("--beta4-notify", action="store_true", help="Run the class 72 notifier DMA regression")
    probes.add_argument("--chroma-notify", action="store_true", help="Run the class 57 notifier DMA regression")
    probes.add_argument("--celsius-xrgb-target", action="store_true", help="Run NV10 drawing into a packed XRGB8888 target")
    probes.add_argument("--celsius-eye-clip", action="store_true", help="Keep the visible part of a projected triangle crossing the eye plane")
    probes.add_argument("--celsius-line-strip", action="store_true", help="Draw NV10 line lists and line strips")
    probes.add_argument("--celsius-line-loop", action="store_true", help="Close a Celsius line loop at END")
    probes.add_argument("--celsius-polygons", action="store_true", help="Draw Celsius quads, quad strips, and polygons")
    probes.add_argument("--celsius-fog", action="store_true", help="Blend Celsius vertex and W fog into RGB565")
    probes.add_argument("--celsius-clip", action="store_true", help="Keep NV10 render-target clipping independent of 2D clipping")
    probes.add_argument("--celsius-timing", action="store_true", help="Observe PGRAPH busy and idle around one Celsius triangle")
    probes.add_argument("--celsius-depth16", action="store_true", help="Use Z16 storage with an NV10 RGB565 target")
    probes.add_argument("--celsius-depth24", action="store_true", help="Check packed Celsius Z24S8 depth reads and writes")
    probes.add_argument("--celsius-stencil", action="store_true", help="Draw through the Celsius stencil and depth tests")
    probes.add_argument("--celsius-depth-disabled", action="store_true", help="Ignore zeta pitch and write mask when depth testing is disabled")
    probes.add_argument("--celsius-passthrough-depth", action="store_true", help="Use the normalized Z of NV10 pretransformed vertices")
    probes.add_argument("--celsius-eye-position", action="store_true", help="Program the NV10 lighting eye position")
    probes.add_argument("--celsius-light-specular-setup", action="store_true", help="Program a Celsius light's specular color")
    probes.add_argument("--celsius-light-range", action="store_true", help="Program a Celsius light's range")
    probes.add_argument("--celsius-light-half-vector", action="store_true", help="Program a Celsius light's half vector")
    probes.add_argument("--celsius-inline", action="store_true", help="Run an NV10 packed inline vertex triangle")
    probes.add_argument("--celsius-inline-dma", action="store_true", help="Submit a packed inline packet larger than CACHE1")
    probes.add_argument("--celsius-deferred-flip", action="store_true", help="Present a deferred OpenGL draw on its first scanout")
    probes.add_argument("--celsius-raster-control", action="store_true", help="Run NV10 idle raster control setup")
    probes.add_argument("--celsius-transform-sync", action="store_true", help="Run NV10 transform pipeline synchronization")
    probes.add_argument("--celsius-point-size", action="store_true", help="Run NV10 point-size setup before drawing")
    probes.add_argument("--celsius-points", action="store_true", help="Draw a sized Celsius point")
    probes.add_argument("--celsius-validate", action="store_true", help="Run the NV10 vertex setup and idle validation sequence")
    probes.add_argument("--celsius-combiner", action="store_true", help="Run an NV10 textured triangle through its combiner")
    probes.add_argument("--celsius-xrgb1555-texture", action="store_true", help="Draw a triangle textured with opaque X1R5G5B5")
    probes.add_argument("--celsius-dma-texture", action="store_true", help="Sample a texture through a paged system-memory DMA object")
    probes.add_argument("--celsius-array-limit", action="store_true", help="Reject a batch crossing its vertex DMA limit")
    probes.add_argument("--celsius-array", action="store_true", help="Run an NV10 DMA vertex array triangle")
    probes.add_argument("--celsius-paged-array", action="store_true", help="Fetch NV10 vertex arrays from paged PCI memory")
    probes.add_argument("--celsius-light", action="store_true", help="Run an NV10 projected and directionally lit triangle")
    probes.add_argument("--celsius-local-light", action="store_true", help="Run an NV10 triangle lit by a positional light")
    probes.add_argument("--celsius-transform", action="store_true", help="Run an immediate-mode NV10 projected triangle")
    probes.add_argument("--nv15-celsius-class", action="store_true", help="Render an NV15 class 96 projected triangle")
    probes.add_argument("--nv15-flip-index", action="store_true", help="Verify NV15 flip counters and the display-index wait")
    probes.add_argument("--nv15-host-gpu", choices=("vulkan", "opengl", "metal"),
                        help="Render an NV15 class 96 DMA packet through the selected gfx3d backend")
    probes.add_argument("--celsius-setup", action="store_true", help="Run the NV10 class 56 render target setup regression")
    probes.add_argument("--scaled-notify", action="store_true", help="Run the NV10 class 89 notifier DMA regression")
    probes.add_argument("--scaled-operation", action="store_true", help="Run the NV10 class 89 operation regression")
    probes.add_argument("--scaled-context", action="store_true", help="Run the NV10 class 89 pattern context regression")
    probes.add_argument("--tfc-linear-y8", action="store_true", help="Run a clipped NV10 class 7B linear Y8 upload")
    probes.add_argument("--tfc-y8", action="store_true", help="Run an NV10 class 7B Y8 texture upload")
    probes.add_argument("--tfc-upload", action="store_true", help="Run a clipped NV10 class 7B texture upload")
    probes.add_argument("--sifc-context", action="store_true", help="Run the NV10 class 66 pattern context regression")
    probes.add_argument("--tfc-notify", action="store_true", help="Run the NV10 class 7B notifier DMA regression")
    probes.add_argument("--blit-notify", action="store_true", help="Run the class 5F notifier DMA regression")
    probes.add_argument("--pio", action="store_true", help="Run the PIO submission and FIFO credits regression")
    probes.add_argument("--fifo-reset", action="store_true", help="Clear the NV10 PFIFO queue on an engine reset")
    probes.add_argument("--graph-reset", action="store_true", help="Clear NV10 PGRAPH context on an engine reset")
    probes.add_argument("--vblank-irq", action="store_true", help="Run the PCRTC vblank interrupt regression")
    probes.add_argument("--scanout-start", action="store_true", help="Verify that PCRTC START changes the visible framebuffer")
    probes.add_argument("--scanout-hsync", action="store_true", help="Verify Celsius PCRTC START in HSYNC mode")
    probes.add_argument("--rgb555-scanout", action="store_true", help="Verify PRAMDAC selects RGB555 in high color")
    probes.add_argument("--nv10-cursor", action="store_true", help="Check NV10 hardware cursor scanout")
    probes.add_argument("--nv15-cursor32", action="store_true", help="Check a 64x64 premultiplied ARGB8888 NV15 cursor")
    probes.add_argument("--pvideo", action="store_true", help="Check NV10 packed video overlay, buffer flip and stop")
    probes.add_argument("--pvideo-irq", action="store_true", help="Check PVIDEO buffer retirement and masked interrupt")
    probes.add_argument("--raster-status", action="store_true", help="Verify that PCRTC raster status tracks vertical blank")
    probes.add_argument("--ctx-instance", action="store_true", help="Run the PGRAPH instance register mask regression")
    probes.add_argument("--pattern-formats", action="store_true", help="Check the four class 44 color-pattern formats")
    probes.add_argument("--pattern", action="store_true", help="Run the class 44 pattern state regression")
    probes.add_argument("--notify", action="store_true", help="Run the PGRAPH PCI DMA notifier regression")
    probes.add_argument("--notify-event", action="store_true", help="Check the source and acknowledgement of a PGRAPH notifier interrupt")
    probes.add_argument("--notify-method", action="store_true", help="Check that a regular PGRAPH method completes an armed notifier")
    probes.add_argument("--notify-timestamp", action="store_true", help="Check the timestamp in a PGRAPH notifier")
    probes.add_argument("--clip", action="store_true", help="Run the class 19 clip state regression")
    probes.add_argument("--m2mf-protection", action="store_true", help="Check the NV10 copy notifier after a DMA range fault")
    probes.add_argument("--m2mf-copy", action="store_true", help="Run the class 39 pitched copy regression")
    probes.add_argument("--m2mf-context", action="store_true", help="Restore the class 39 row count via its DMA register")
    probes.add_argument("--m2mf-bind", action="store_true", help="Run the class 39 DMA binding regression")
    probes.add_argument("--graph-context", action="store_true", help="Run the PGRAPH context switch and bind regression")
    probes.add_argument("--ramfc", action="store_true", help="Run the inactive DMA channel scheduling regression")
    probes.add_argument("--fifo-adjust", action="store_true", help="Run the DMA descriptor adjustment regression")
    probes.add_argument("--fifo-dma-context", action="store_true", help="Check the fetched PFIFO DMA context")
    probes.add_argument("--fifo-empty-context", action="store_true", help="Load DMA context with an empty pushbuffer")
    probes.add_argument("--fifo-vram", action="store_true", help="Fetch one PFIFO method from VRAM")
    probes.add_argument("--fifo-post", action="store_true", help="Verify that USER PUT posts DMA work asynchronously")
    probes.add_argument("--fifo-noninc", action="store_true", help="Verify NV10 non-increasing DMA packet submission")
    probes.add_argument("--fifo-ref", action="store_true", help="Verify NV10 FIFO reference marker retirement")
    probes.add_argument("--fifo", action="store_true", help="Run the PCI DMA pusher regression")
    probes.add_argument("--ramin", action="store_true", help="Run the PRAMIN and VRAM alias regression")
    probes.add_argument("--ddc", action="store_true", help="Run the BAR0 and DDC byte-port regression")
    probes.add_argument("--dac-alias", action="store_true", help="Check the PRMDIO VGA palette alias")
    probes.add_argument("--dac-width", action="store_true", help="Check the NV10 eight-bit DAC palette mode")
    probes.add_argument("--agp-cap", action="store_true", help="Check the NV10 PCI AGP capability")
    probes.add_argument("--pfifo-reset-ready", action="store_true", help="Check the reset DMA context with the pusher stopped")
    probes.add_argument("--board-controls", action="store_true", help="Check NV10 PFB refresh and flat-panel controls")
    probes.add_argument("--pbus-pci-latency", action="store_true", help="Check the NV10 PBUS PCI latency timer alias")
    probes.add_argument("--graph-saved-words", action="store_true",
                        help="Restore the PGRAPH words NVIDIA's resource manager saves with each channel")
    probes.add_argument("--pbus-mirror", action="store_true",
                        help="Write PCI configuration through the PBUS mirror as NVIDIA's drivers do")
    probes.add_argument("--bar1-aperture", action="store_true", help="Probe NV10 BAR1 size through PCI config")
    probes.add_argument("--pfb-tile", action="store_true", help="Check NV10 tile control and pitch status")
    probes.add_argument("--pfb-tile-address", action="store_true", help="Check NV10 tile translation through the framebuffer aperture")
    probes.add_argument("--tiled-scanout", action="store_true", help="Check NV10 scanout through tiled VRAM")
    probes.add_argument("--tiled-blit", action="store_true", help="Blit across a tiled NV10 memory block boundary")
    probes.add_argument("--celsius-tiled", action="store_true", help="Draw and depth-test into tiled NV10 surfaces")
    probes.add_argument("--celsius-software-window", action="store_true", help="Check the NV10 Celsius software window-method trap")
    probes.add_argument("--celsius-software", action="store_true", help="Check a driver-handled NV10 Celsius method")
    probes.add_argument("--celsius-pipe-components", action="store_true", help="Read the packed Celsius vertex component counts used for restore")
    probes.add_argument("--celsius-pipe-vertex-state", action="store_true", help="Expose the current Celsius vertex state in PIPE")
    probes.add_argument("--celsius-pipe", action="store_true", help="Check NV10 PIPE access to lighting context")
    probes.add_argument("--celsius-pipe-array", action="store_true", help="Draw from a Celsius vertex array configured through PIPE")
    probes.add_argument("--celsius-fog-plane", action="store_true", help="Check NV10 fog-plane methods and PIPE readback")
    probes.add_argument("--pgraph-tile", action="store_true", help="Check the NV10 PGRAPH tile registers")
    probes.add_argument("--ptimer", action="store_true", help="Run just the Detonator PTIMER regression")
    probes.add_argument("--ptimer-alarm", action="store_true", help="Test a PTIMER alarm and its IRQ mask")
    probes.add_argument("--ptimer-write", action="store_true", help="Set both halves of the PTIMER counter")
    probes.add_argument("--ptimer-pmc-reset", action="store_true", help="Keep PTIMER advancing during a PMC reset pulse")
    parser.add_argument("--trace", type=Path, help="Keep the emulator console log")
    parser.add_argument("--nv15-tiled-target", action="store_true", help="Use tiled VRAM with --nv15-host-gpu")
    parser.add_argument("--celsius-hsync-flip", action="store_true",
                        help="Write PCRTC START after retrace begins in the deferred flip probe")
    parser.add_argument("--nv15-register-combiner", action="store_true",
                        help="Use the Celsius register combiner with --nv15-host-gpu")
    parser.add_argument("--nv15-dma-texture", action="store_true",
                        help="Sample a paged system-memory texture with --nv15-host-gpu")
    boards = parser.add_mutually_exclusive_group()
    boards.add_argument("--nv5", dest="board", action="store_const", const="nv5", help="Use the ASUS AGP-V3800 Ultra Deluxe")
    boards.add_argument("--nv10", dest="board", action="store_const", const="nv10", help="Use the ASUS AGP-V6600 SDRAM")
    parser.set_defaults(board="nv4")
    boards.add_argument("--nv15", dest="board", action="store_const", const="nv15", help="Use the ASUS AGP-V7700/32M TVR")
    args = parser.parse_args()
    if args.nv15_tiled_target and not args.nv15_host_gpu:
        parser.error("--nv15-tiled-target requires --nv15-host-gpu")
    if args.celsius_hsync_flip and not args.celsius_deferred_flip:
        parser.error("--celsius-hsync-flip requires --celsius-deferred-flip")
    if args.nv15_register_combiner and not args.nv15_host_gpu:
        parser.error("--nv15-register-combiner requires --nv15-host-gpu")
    if args.nv15_dma_texture:
        if not args.nv15_host_gpu or args.nv15_register_combiner:
            parser.error("--nv15-dma-texture requires --nv15-host-gpu and sets its own combiner state")
        args.celsius_dma_texture = True
    celsius_board = args.board in ("nv10", "nv15")
    if (args.nv15_celsius_class or args.nv15_host_gpu or args.nv15_blit or args.nv15_flip_index) and args.board != "nv15":
        parser.error("NV15-specific probes require --nv15")
    if (args.gdi_clear_depth or args.gdi_tiled_depth or args.gdi_rgb888_to_565) and not celsius_board:
        parser.error("NV10 GDI probes require --nv10 or --nv15")
    if args.m2mf_protection and not celsius_board:
        parser.error("--m2mf-protection requires --nv10 or --nv15")
    if args.pgraph_timing and not celsius_board:
        parser.error("--pgraph-timing requires --nv10 or --nv15")
    y32_rop_probe = args.fill_y32_rop or args.fill_y32_pattern_rop
    celsius_setup_probes = any((
        args.celsius_validate, args.celsius_point_size, args.celsius_raster_control, args.celsius_transform_sync,
        args.celsius_eye_position, args.celsius_light_specular_setup, args.celsius_light_range,
        args.celsius_fog_plane,
        args.celsius_light_half_vector,
        args.celsius_pipe_components,
    ))
    celsius_draw_probes = any((
        args.celsius_transform, args.nv15_celsius_class, args.nv15_host_gpu, args.nv15_flip_index,
        args.celsius_light, args.celsius_local_light,
        args.celsius_array, args.celsius_array_limit, args.celsius_paged_array,
        args.celsius_combiner, args.celsius_xrgb1555_texture, args.celsius_dma_texture,
        args.celsius_inline, args.celsius_inline_dma, args.celsius_deferred_flip,
        args.celsius_depth16, args.celsius_depth24, args.celsius_stencil, args.celsius_clip,
        args.celsius_xrgb_target, args.celsius_eye_clip, args.celsius_line_strip, args.celsius_line_loop,
        args.celsius_fog, args.celsius_points, args.celsius_polygons, args.celsius_passthrough_depth,
        args.celsius_tiled, args.celsius_depth_disabled, args.celsius_pipe_array, args.celsius_timing,
    ))
    nv10_class_probe = any((
        args.celsius_setup, celsius_setup_probes, celsius_draw_probes, args.celsius_software, args.celsius_pipe,
        args.scaled_notify, args.scaled_operation, args.scaled_context, args.sifc_context, args.scaled_linear_bilinear,
        args.celsius_software_window, args.celsius_pipe_vertex_state, args.scaled_swizzled_upload, args.scaled_swizzled_center, args.scaled_swizzled_pitch,
        args.tfc_notify, args.tfc_upload, args.tfc_y8, args.tfc_linear_y8, args.graph_reset,
        args.xp_2d_formats, args.xp_gdi_line, args.xp_gdi_line32, args.nv15_blit, args.sifc_stretch,
    ))
    if nv10_class_probe and not celsius_board:
        parser.error("NV10 class probes require --nv10 or --nv15")
    if args.cache_pull_engine and not celsius_board:
        parser.error("--cache-pull-engine requires --nv10 or --nv15")
    if args.line_surface and not celsius_board:
        parser.error("--line-surface requires --nv10 or --nv15")
    if (args.native_ifc or args.ifc_paired or args.ifc_y32 or args.ifc_premult) and not celsius_board:
        parser.error("native IFC probes require --nv10 or --nv15")
    if (args.solid_triangle_setup or args.draw_solid_triangle or args.draw_solid_mesh) and not celsius_board:
        parser.error("solid triangle probes require --nv10 or --nv15")
    if (args.pfb_tile or args.pfb_tile_address or args.pgraph_tile or args.tiled_scanout or args.tiled_blit) and not celsius_board:
        parser.error("PFB and PGRAPH tile probes require --nv10 or --nv15")
    if args.agp_cap and not celsius_board:
        parser.error("--agp-cap requires --nv10 or --nv15")
    if args.pattern_formats and not celsius_board:
        parser.error("--pattern-formats requires --nv10 or --nv15")
    if args.pfifo_reset_ready and not celsius_board:
        parser.error("--pfifo-reset-ready requires --nv10 or --nv15")
    if args.board_controls and not celsius_board:
        parser.error("--board-controls requires --nv10 or --nv15")
    if args.pbus_pci_latency and not celsius_board:
        parser.error("--pbus-pci-latency requires --nv10 or --nv15")
    if args.graph_saved_words and not celsius_board:
        parser.error("--graph-saved-words requires --nv10 or --nv15")
    if args.pbus_mirror and not celsius_board:
        parser.error("--pbus-mirror requires --nv10 or --nv15")
    if args.bar1_aperture and not celsius_board:
        parser.error("--bar1-aperture requires --nv10 or --nv15")
    if args.scanout_hsync and not celsius_board:
        parser.error("--scanout-hsync requires --nv10 or --nv15")
    if args.rgb555_scanout and not celsius_board:
        parser.error("--rgb555-scanout requires --nv10 or --nv15")
    if args.nv10_cursor and not celsius_board:
        parser.error("--nv10-cursor requires --nv10 or --nv15")
    if args.nv15_cursor32 and args.board != "nv15":
        parser.error("--nv15-cursor32 requires --nv15")
    if (args.pvideo or args.pvideo_irq) and not celsius_board:
        parser.error("--pvideo and --pvideo-irq require --nv10 or --nv15")
    if args.dac_width and not celsius_board:
        parser.error("--dac-width requires --nv10 or --nv15")
    if args.fifo_vram and args.board == "nv4":
        parser.error("--fifo-vram requires --nv5 or --nv10")
    if (args.fifo_noninc or args.fifo_ref or args.fifo_reset or args.fifo_empty_context) and not celsius_board:
        parser.error("--fifo-noninc, --fifo-ref, --fifo-reset and --fifo-empty-context require --nv10 or --nv15")
    name, device, rom_path, rom_hash = BOARDS[args.board]
    vbios = args.vbios.read_bytes()
    if hashlib.sha256(vbios).hexdigest() != rom_hash:
        raise SystemExit(f"Unexpected {name} ROM SHA-256")

    with tempfile.TemporaryDirectory(prefix="nv4-", dir="/tmp") as directory:
        root = Path(directory)
        roms = root / "roms"
        roms.mkdir()
        (roms / "machines").symlink_to(args.roms.resolve() / "machines", target_is_directory=True)
        video_rom = roms / "video/nvidia" / rom_path
        video_rom.parent.mkdir(parents=True)
        video_rom.write_bytes(vbios)
        disk = root / "probe.img"
        defines = []
        if args.ptimer:
            defines = ["-DTEST_PTIMER=1"]
        elif args.ptimer_alarm:
            defines = ["-DTEST_PTIMER_ALARM=1"]
        elif args.ptimer_pmc_reset:
            defines = ["-DTEST_PTIMER_PMC_RESET=1"]
        elif args.ptimer_write:
            defines = ["-DTEST_PTIMER_WRITE=1"]
        elif args.celsius_pipe or args.celsius_pipe_vertex_state:
            defines = ["-DTEST_CELSIUS_PIPE=1"]
            if args.celsius_pipe_vertex_state:
                defines.append("-DTEST_CELSIUS_PIPE_VERTEX_STATE=1")
        elif args.cache_pull_engine:
            defines = ["-DTEST_CACHE_PULL_ENGINE=1"]
        elif args.cache_error or args.cache_method or args.fifo_post:
            defines = ["-DTEST_CACHE_ERROR=1"]
            if args.cache_method:
                defines.append("-DTEST_CACHE_METHOD=1")
            elif args.fifo_post:
                defines.append("-DTEST_FIFO_POST=1")
        elif args.rop:
            defines = ["-DTEST_ROP=1"]
        elif args.indexed_upload or args.indexed_upload_4:
            defines = ["-DTEST_INDEXED_UPLOAD=1"]
            if args.indexed_upload_4:
                defines.append("-DTEST_INDEX4=1")
        elif args.cpu_upload or args.cpu_upload_rop or args.native_ifc or args.ifc_paired or args.ifc_y32 or args.ifc_premult:
            defines = ["-DTEST_CPU_UPLOAD=1"]
            if args.cpu_upload_rop:
                defines.append("-DTEST_CPU_UPLOAD_ROP=1")
            elif args.native_ifc or args.ifc_paired or args.ifc_y32 or args.ifc_premult:
                defines.append(f"-DTEST_NATIVE_IFC={0x8a if args.ifc_paired or args.ifc_premult else 0x65}")
                if args.ifc_y32 or args.ifc_premult:
                    defines.append("-DTEST_IFC_Y32=1")
                if args.ifc_premult:
                    defines.append("-DTEST_IFC_PREMULT=1")
        elif args.color_pattern:
            defines = ["-DTEST_COLOR_PATTERN=1"]
        elif args.pattern_fill:
            defines = ["-DTEST_PATTERN_FILL=1"]
        elif args.blit or args.blit_xor or args.blit_y16 or args.blit_chroma or args.tiled_blit:
            defines = ["-DTEST_BLIT=1"]
            if args.blit_xor:
                defines.append("-DTEST_BLIT_XOR=1")
            elif args.blit_y16:
                defines.append("-DTEST_BLIT_Y16=1")
            elif args.blit_chroma:
                defines.append("-DTEST_BLIT_CHROMA=1")
            elif args.tiled_blit:
                defines.append("-DTEST_TILED_BLIT=1")
        elif args.gdi_mask or args.gdi_pattern_mask:
            defines = ["-DTEST_GDI_MASK=1"]
            if args.gdi_pattern_mask:
                defines.append("-DTEST_GDI_PATTERN_MASK=1")
        elif args.gdi_mono:
            defines = ["-DTEST_GDI_MONO=1"]
        elif args.line_surface or args.solid_triangle_setup:
            defines = ["-DTEST_NV10_LINE_SURFACE=1"]
            if args.solid_triangle_setup:
                defines.append("-DTEST_NV10_TRI_SETUP=1")
        elif args.clipped_rect or args.gdi_clear_depth or args.gdi_tiled_depth or args.gdi_rgb888_to_565:
            defines = ["-DTEST_CLIPPED_RECT=1"]
            if args.gdi_clear_depth or args.gdi_tiled_depth:
                defines.append("-DTEST_GDI_CLEAR_DEPTH=1")
            if args.gdi_tiled_depth:
                defines.append("-DTEST_GDI_TILED_DEPTH=1")
            if args.gdi_rgb888_to_565:
                defines.append("-DTEST_GDI_RGB888_TO_565=1")
        elif args.draw_solid_triangle or args.draw_solid_mesh:
            defines = ["-DTEST_SOLID_RECT=1", "-DTEST_NV10_TRI_DRAW=1"]
            if args.draw_solid_mesh:
                defines.append("-DTEST_NV10_TRI_MESH=1")
        elif args.pgraph_timing:
            defines = ["-DTEST_SOLID_RECT=1", "-DTEST_DRAW_RECT=1", "-DTEST_CLEAR_DEPTH=1",
                       "-DTEST_NV10_DEPTH_CLEAR=1", "-DTEST_PGRAPH_TIMING=1"]
        elif args.solid_rect or args.draw_rect or args.clear_depth or args.fill_y32 or y32_rop_probe or args.gdi_clear_32:
            defines = ["-DTEST_SOLID_RECT=1"]
            if celsius_board and args.solid_rect:
                defines.append("-DTEST_NV10_SOLID_RECT=1")
            if args.draw_rect or args.clear_depth or args.fill_y32 or y32_rop_probe:
                defines.append("-DTEST_DRAW_RECT=1")
            if args.clear_depth:
                defines.append("-DTEST_CLEAR_DEPTH=1")
                if celsius_board:
                    defines.append("-DTEST_NV10_DEPTH_CLEAR=1")
            elif args.fill_y32 or y32_rop_probe:
                defines.append("-DTEST_FILL_Y32=1")
                if y32_rop_probe:
                    defines.append("-DTEST_FILL_Y32_ROP=1")
                    if args.fill_y32_pattern_rop:
                        defines.append("-DTEST_FILL_Y32_PATTERN_ROP=1")
                    if celsius_board:
                        defines.append("-DTEST_NV10_DEPTH_CLEAR=1")
            elif args.gdi_clear_32:
                defines.append("-DTEST_GDI_CLEAR_32=1")
        elif args.setup_2d:
            defines = [f"-DTEST_2D_SETUP={SETUP_CLASSES[args.setup_2d]}"]
        elif args.gdi_setup:
            defines = ["-DTEST_GDI_SETUP=1"]
        elif args.graph_software or args.celsius_software or args.celsius_software_window:
            defines = ["-DTEST_GRAPH_SOFTWARE=1"]
            if args.celsius_software or args.celsius_software_window:
                method = 0x1638 if args.celsius_software_window else 0x72c
                defines.append(f"-DTEST_CELSIUS_SOFTWARE={method:#x}")
        elif (args.pio or args.fifo_reset or args.dvd_dma or args.surface3d_dma or args.surface3d_format or
              args.surface2d_notify or args.chroma_notify or args.beta4_notify or args.textured_dma or args.swizzled_dma or args.blit_notify or
              args.surface3d_geometry or args.surface3d_clip or args.swizzled_format or
              args.swizzled_upload or args.textured_triangle or args.multitex_triangle or
              nv10_class_probe):
            defines = ["-DTEST_PIO=1"]
            if args.fifo_reset:
                defines.append("-DTEST_FIFO_RESET=1")
            elif args.graph_reset:
                defines.append("-DTEST_GRAPH_RESET=1")
            elif args.xp_2d_formats or args.xp_gdi_line or args.xp_gdi_line32 or args.nv15_blit or args.sifc_stretch:
                defines.append("-DTEST_XP_2D_FORMATS=1")
                if args.nv15_blit:
                    defines.append("-DTEST_NV15_BLIT=1")
                if args.sifc_stretch:
                    defines.append("-DTEST_SIFC_STRETCH=1")
                if args.xp_gdi_line or args.xp_gdi_line32:
                    defines.append("-DTEST_XP_GDI_LINE=1")
                if args.xp_gdi_line32:
                    defines.append("-DTEST_XP_GDI_LINE32=1")
            elif args.celsius_setup or celsius_setup_probes or celsius_draw_probes:
                defines.append("-DTEST_CELSIUS_SETUP=1")
                if celsius_setup_probes:
                    defines.append("-DTEST_CELSIUS_VALIDATE=1")
                    if args.celsius_point_size:
                        defines.append("-DTEST_CELSIUS_POINT_SIZE=1")
                    if args.celsius_raster_control:
                        defines.append("-DTEST_CELSIUS_RASTER_CONTROL=1")
                    if args.celsius_transform_sync:
                        defines.append("-DTEST_CELSIUS_XF_SYNC=1")
                    if args.celsius_eye_position:
                        defines.append("-DTEST_CELSIUS_EYE_POSITION=1")
                    if args.celsius_pipe_components:
                        defines.append("-DTEST_CELSIUS_PIPE_COMPONENTS=1")
                    if args.celsius_fog_plane:
                        defines.append("-DTEST_CELSIUS_FOG_PLANE=1")
                    if args.celsius_light_specular_setup:
                        defines.append("-DTEST_CELSIUS_LIGHT_SPECULAR_SETUP=1")
                    if args.celsius_light_range:
                        defines.append("-DTEST_CELSIUS_LIGHT_RANGE=1")
                    if args.celsius_light_half_vector:
                        defines.append("-DTEST_CELSIUS_LIGHT_HALF_VECTOR=1")
                if celsius_draw_probes:
                    defines.append("-DTEST_CELSIUS_TRANSFORM=1")
                if args.nv15_celsius_class or args.nv15_host_gpu or args.nv15_flip_index:
                    defines.append("-DTEST_NV15_CELSIUS_CLASS=1")
                if args.nv15_host_gpu:
                    if args.nv15_tiled_target:
                        defines.append("-DTEST_NV15_HOST_TILED=1")
                    elif not args.celsius_dma_texture and not args.nv15_register_combiner:
                        defines.append("-DTEST_NV15_HOST_TEXTURE=1")
                    if args.nv15_dma_texture:
                        defines.append("-DTEST_NV15_DMA_TEXTURE=1")
                    if args.nv15_register_combiner:
                        defines.append("-DTEST_NV15_HOST_COMBINER=1")
                if args.nv15_flip_index:
                    defines.append("-DTEST_NV15_FLIP_INDEX=1")
                if args.celsius_timing:
                    defines.append("-DTEST_CELSIUS_TIMING=1")
                if args.celsius_inline or args.celsius_inline_dma or args.celsius_deferred_flip or args.nv15_host_gpu:
                    defines.append("-DTEST_CELSIUS_INLINE=1")
                if args.celsius_inline_dma or args.celsius_deferred_flip or args.nv15_host_gpu:
                    defines.append("-DTEST_CELSIUS_INLINE_DMA=1")
                if args.celsius_deferred_flip:
                    defines.append("-DTEST_CELSIUS_DEFERRED_FLIP=1")
                    if args.celsius_hsync_flip:
                        defines.append("-DTEST_CELSIUS_HSYNC_FLIP=1")
                if args.celsius_depth16:
                    defines.append("-DTEST_CELSIUS_DEPTH16=1")
                if args.celsius_depth24 or args.celsius_stencil:
                    defines.extend(("-DTEST_CELSIUS_XRGB_TARGET=1", "-DTEST_CELSIUS_DEPTH24=1"))
                if args.celsius_stencil:
                    defines.append("-DTEST_CELSIUS_STENCIL=1")
                if args.celsius_depth_disabled:
                    defines.append("-DTEST_CELSIUS_DEPTH_DISABLED=1")
                if args.celsius_passthrough_depth or args.celsius_tiled:
                    defines.append("-DTEST_CELSIUS_PASSTHROUGH_DEPTH=1")
                    if args.celsius_tiled:
                        defines.append("-DTEST_CELSIUS_TILED=1")
                if args.celsius_clip:
                    defines.append("-DTEST_CELSIUS_CLIP=1")
                if args.celsius_xrgb_target:
                    defines.append("-DTEST_CELSIUS_XRGB_TARGET=1")
                if args.celsius_eye_clip:
                    defines.append("-DTEST_CELSIUS_EYE_CLIP=1")
                if args.celsius_line_strip:
                    defines.append("-DTEST_CELSIUS_LINE_STRIP=1")
                if args.celsius_line_loop:
                    defines.append("-DTEST_CELSIUS_LINE_LOOP=1")
                if args.celsius_polygons:
                    defines.append("-DTEST_CELSIUS_POLYGONS=1")
                if args.celsius_fog:
                    defines.append("-DTEST_CELSIUS_FOG=1")
                if args.celsius_points:
                    defines.append("-DTEST_CELSIUS_POINTS=1")
                if args.celsius_combiner or args.celsius_xrgb1555_texture or args.celsius_dma_texture:
                    defines.append("-DTEST_CELSIUS_COMBINER=1")
                if args.celsius_xrgb1555_texture:
                    defines.append("-DTEST_CELSIUS_XRGB1555_TEXTURE=1")
                if args.celsius_dma_texture:
                    defines.append("-DTEST_CELSIUS_DMA_TEXTURE=1")
                if args.celsius_light or args.celsius_local_light:
                    defines.append("-DTEST_CELSIUS_LIGHT=1")
                if args.celsius_local_light:
                    defines.append("-DTEST_CELSIUS_LOCAL_LIGHT=1")
                if args.celsius_array or args.celsius_array_limit or args.celsius_paged_array or args.celsius_pipe_array:
                    defines.append("-DTEST_CELSIUS_ARRAY=1")
                if args.celsius_pipe_array:
                    defines.append("-DTEST_CELSIUS_PIPE_ARRAY=1")
                if args.celsius_paged_array:
                    defines.append("-DTEST_CELSIUS_PAGED_ARRAY=1")
                if args.celsius_array_limit:
                    defines.append("-DTEST_CELSIUS_ARRAY_LIMIT=1")
            elif args.scaled_notify:
                defines.append("-DTEST_OBJECT_NOTIFY=0x89")
            elif args.sifc_context or args.scaled_context or args.scaled_operation:
                defines.append(f"-DTEST_IMAGE_CONTEXT={0x66 if args.sifc_context else 0x89}")
                if args.scaled_operation:
                    defines.append("-DTEST_IMAGE_OPERATION=1")
            elif args.tfc_upload or args.tfc_y8 or args.tfc_linear_y8:
                defines.append("-DTEST_TFC_UPLOAD=1")
                if args.tfc_y8 or args.tfc_linear_y8:
                    defines.append("-DTEST_TFC_Y8=1")
                if args.tfc_linear_y8:
                    defines.append("-DTEST_TFC_LINEAR=1")
            elif args.tfc_notify:
                defines.append("-DTEST_OBJECT_NOTIFY=0x7b")
            elif args.dvd_dma:
                defines.append("-DTEST_DVD_DMA=1")
            elif args.surface3d_dma or args.surface3d_format or args.surface3d_geometry or args.surface3d_clip:
                defines.append("-DTEST_SURFACE3D_PROBE=1")
                for kind in ("dma", "format", "geometry", "clip"):
                    if getattr(args, f"surface3d_{kind}"):
                        defines.append(f"-DTEST_SURFACE3D_{kind.upper()}=1")
            elif args.textured_dma:
                defines.append("-DTEST_TEXTURED_DMA=1")
            elif args.textured_triangle or args.multitex_triangle:
                defines.append("-DTEST_TEXTURED_TRIANGLE=1")
                if args.multitex_triangle:
                    defines.append("-DTEST_MULTITEX_TRIANGLE=1")
            elif args.swizzled_dma:
                defines.append("-DTEST_SWIZZLED_DMA=1")
            elif args.swizzled_format:
                defines.append("-DTEST_SWIZZLED_FORMAT=1")
            elif (args.swizzled_upload or args.scaled_swizzled_upload or args.scaled_swizzled_center or
                  args.scaled_swizzled_pitch or args.scaled_linear_bilinear):
                defines.append("-DTEST_SWIZZLED_UPLOAD=1")
                if args.scaled_swizzled_upload or args.scaled_swizzled_center or args.scaled_swizzled_pitch or args.scaled_linear_bilinear:
                    defines.append("-DTEST_SIFM_NATIVE=1")
                if args.scaled_linear_bilinear:
                    defines.append("-DTEST_SIFM_LINEAR_BILINEAR=1")
                if args.scaled_swizzled_center or args.scaled_swizzled_pitch:
                    defines.append("-DTEST_SIFM_CENTER=1")
                if args.scaled_swizzled_pitch:
                    defines.append("-DTEST_SIFM_OVERLAP_PITCH=1")
            elif args.surface2d_notify:
                defines.append("-DTEST_OBJECT_NOTIFY=0x42")
            elif args.chroma_notify or args.beta4_notify:
                defines.append(f"-DTEST_OBJECT_NOTIFY={0x72 if args.beta4_notify else 0x57}")
            elif args.blit_notify:
                defines.append("-DTEST_OBJECT_NOTIFY=0x5f")
        elif args.vblank_irq:
            defines = ["-DTEST_VBLANK_IRQ=1"]
        elif args.scanout_start or args.scanout_hsync or args.rgb555_scanout or args.tiled_scanout:
            defines = ["-DTEST_SCANOUT_START=1"]
            if args.scanout_hsync:
                defines.append("-DTEST_SCANOUT_HSYNC=1")
            if args.rgb555_scanout or args.tiled_scanout:
                defines.append("-DTEST_RGB555_SCANOUT=1")
            if args.tiled_scanout:
                defines.append("-DTEST_TILED_SCANOUT=1")
        elif args.nv10_cursor:
            defines = ["-DTEST_NV10_CURSOR=1"]
        elif args.nv15_cursor32:
            defines = ["-DTEST_NV15_CURSOR32=1"]
        elif args.pvideo:
            defines = ["-DTEST_PVIDEO=1"]
        elif args.pvideo_irq:
            defines = ["-DTEST_PVIDEO_IRQ=1"]
        elif args.raster_status:
            defines = ["-DTEST_RASTER_STATUS=1"]
        elif args.ctx_instance:
            defines = ["-DTEST_CTX_INSTANCE=1"]
        elif args.pattern_formats:
            defines = ["-DTEST_PATTERN_FORMATS=1"]
        elif args.pattern:
            defines = ["-DTEST_PATTERN=1"]
        elif args.notify or args.notify_timestamp or args.notify_event or args.notify_method:
            defines = ["-DTEST_NOTIFY=1"]
            if args.notify_timestamp:
                defines.append("-DTEST_NOTIFY_TIMESTAMP=1")
            if args.notify_event or args.notify_method:
                defines.append("-DTEST_NOTIFY_EVENT=1")
            if args.notify_method:
                defines.append("-DTEST_NOTIFY_METHOD=1")
        elif args.clip:
            defines = ["-DTEST_CLIP=1"]
        elif args.m2mf_bind or args.m2mf_copy or args.m2mf_context or args.m2mf_protection:
            defines = ["-DTEST_M2MF_BIND=1"]
            if args.m2mf_copy or args.m2mf_context or args.m2mf_protection:
                defines.append("-DTEST_M2MF_COPY=1")
            if args.m2mf_context:
                defines.append("-DTEST_M2MF_CONTEXT=1")
            if args.m2mf_protection:
                defines.append("-DTEST_M2MF_PROTECTION=1")
        elif args.graph_context or args.surface2d:
            defines = ["-DTEST_GRAPH_CONTEXT=1"]
            if args.surface2d:
                defines.append("-DTEST_SURFACE2D=1")
        elif args.ramfc:
            defines = ["-DTEST_RAMFC=1"]
        elif (args.fifo or args.fifo_adjust or args.fifo_noninc or args.fifo_ref or args.fifo_dma_context
              or args.fifo_empty_context or args.fifo_vram):
            defines = ["-DTEST_FIFO=1"]
            if args.fifo_adjust:
                defines.append("-DTEST_FIFO_ADJUST=1")
            elif args.fifo_noninc:
                defines.append("-DTEST_FIFO_NONINC=1")
            elif args.fifo_ref:
                defines.append("-DTEST_FIFO_REF=1")
            elif args.fifo_dma_context:
                defines.append("-DTEST_FIFO_DMA_CONTEXT=1")
            elif args.fifo_empty_context:
                defines.append("-DTEST_FIFO_EMPTY_CONTEXT=1")
            elif args.fifo_vram:
                defines.append("-DTEST_FIFO_VRAM=1")
        elif args.ramin:
            defines = ["-DTEST_RAMIN=1"]
        elif args.bar1_aperture:
            defines = ["-DTEST_BAR1_APERTURE=1"]
        elif args.agp_cap:
            defines = ["-DTEST_AGP_CAP=1"]
            if args.video_bus_trace:
                defines.append("-DTEST_AGP_TRACE=1")
        elif args.pfifo_reset_ready:
            defines = ["-DTEST_PFIFO_RESET_READY=1"]
        elif args.board_controls:
            defines = ["-DTEST_BOARD_CONTROLS=1"]
        elif args.pbus_pci_latency:
            defines = ["-DTEST_PBUS_PCI_LATENCY=1"]
        elif args.pbus_mirror:
            defines = ["-DTEST_PBUS_MIRROR=1"]
        elif args.graph_saved_words:
            defines = ["-DTEST_GRAPH_SAVED_WORDS=1"]
        elif args.pfb_tile_address:
            defines = ["-DTEST_PFB_TILE_ADDRESS=1"]
        elif args.pfb_tile or args.pgraph_tile:
            defines = ["-DTEST_PFB_TILE=1"]
            if args.pgraph_tile:
                defines.append("-DTEST_PGRAPH_TILE=1")
        elif args.dac_width:
            defines = ["-DTEST_DAC_WIDTH=1"]
        elif args.dac_alias:
            defines = ["-DTEST_DAC_ALIAS=1"]
        elif args.ddc:
            defines = ["-DTEST_DDC=1"]
        if args.board != "nv4":
            defines.append(f"-DTEST_{args.board.upper()}=1")
        subprocess.run(["nasm", *defines, "-f", "bin", str(Path(__file__).with_suffix(".asm")),
                        "-o", str(disk)], check=True)
        with disk.open("r+b") as image:
            image.truncate(63 * 16 * 16 * 512)
        (root / "86box.cfg").write_text(f"""[General]
confirm_exit = 0
[Machine]
machine = ax6bc
cpu_family = pentium2_klamath
cpu_multi = 4.5
cpu_speed = 300000000
cpu_use_dynarec = 1
mem_size = 32768
[Video]
gfxcard = {device}
[Hard disks]
hdd_01_fn = probe.img
hdd_01_ide_channel = 0:0
hdd_01_parameters = 63, 16, 16, 0, ide
hdd_01_speed = ramdisk
[Floppy and CD-ROM drives]
fdd_01_type = none
fdd_02_type = none
""")
        socket = root / "control.sock"
        log_path = args.trace or root / "console.log"
        with log_path.open("wb") as log:
            command = [str(args.emulator.resolve()), "--vm", str(root), "--roms", str(roms),
                       "--socket", str(socket), "--unthrottled"]
            environment = None
            if args.celsius_deferred_flip:
                environment = dict(os.environ, NV10_OPENGL="1", NV10_OPENGL_DEFER="1")
            elif args.nv15_host_gpu:
                environment = dict(os.environ, NV15_GFX3D=args.nv15_host_gpu)
            if args.video_bus_trace:
                environment = dict(environment or os.environ, BOX_VIDEO_TRACE="1")
            recording = root / "recording"
            if args.replay:
                environment = dict(environment or os.environ, NV_TRACE_RECORD=str(recording))
            with subprocess.Popen(command, stdout=log, stderr=log, env=environment) as emulator:
                output = ""
                text = []
                try:
                    deadline = time.monotonic() + 10
                    while not socket.exists():
                        if emulator.poll() is not None or time.monotonic() >= deadline:
                            raise TimeoutError("86Box control socket did not open")
                        time.sleep(0.05)
                    with Client(socket, timeout=8) as client:
                        deadline = time.monotonic() + 75
                        # Award can show its CMOS prompt in a graphics mode.
                        next_continue_ms = 8000
                        while time.monotonic() < deadline:
                            emu_ms = client.status()["emu_ms"]
                            if emu_ms >= 100000:
                                break
                            if emu_ms >= next_continue_ms:
                                client.keys(keys=["F1"])
                                next_continue_ms = emu_ms + 2000
                            client.sleep(500)
                            output += client.debug_out()
                            if "SK" in output or ("S!" in output and output[-1] not in '!"'):
                                break
                        text = client.screen_text()
                        if "SK" in output and args.nv10_cursor:
                            from PIL import Image

                            blue, red = (0, 0, 255), (255, 0, 0)
                            frame = root / "cursor.png"
                            for phase, expected in enumerate(((red, blue), (blue, blue), (red, blue))):
                                client.sleep(160)
                                client.screenshot(frame)
                                with Image.open(frame) as screenshot:
                                    rgb = screenshot.convert("RGB")
                                    actual = (rgb.getpixel((20, 30)), rgb.getpixel((21, 30)))
                                if actual != expected:
                                    if args.trace:
                                        shutil.copyfile(frame, args.trace.with_suffix(".png"))
                                    raise SystemExit(f"FAIL: cursor phase {phase} has RGB {actual}, expected {expected}")
                                if phase < 2:
                                    client.keys(keys=["Space"])
                        if "SK" in output and args.nv15_cursor32:
                            from PIL import Image

                            # Opaque red, transparent, and half-alpha red over blue.
                            expected = ((255, 0, 0), (0, 0, 255), (128, 0, 127))
                            frame = root / "cursor32.png"
                            client.sleep(160)
                            client.screenshot(frame)
                            with Image.open(frame) as screenshot:
                                rgb = screenshot.convert("RGB")
                                actual = tuple(rgb.getpixel((x, 30)) for x in (20, 21, 22))
                            if actual != expected:
                                if args.trace:
                                    shutil.copyfile(frame, args.trace.with_suffix(".png"))
                                raise SystemExit(f"FAIL: 32-bit cursor has RGB {actual}, expected {expected}")
                        if "SK" in output and args.pvideo:
                            from PIL import Image

                            black, white, red = (0, 0, 0), (255, 255, 255), (255, 0, 0)
                            frame = root / "overlay.png"
                            points = ((20, 30), (21, 30), (29, 30), (30, 30), (31, 30), (32, 30), (33, 30), (34, 30))
                            for phase, expected in enumerate((
                                (white, black, black, black, black, black, black, black),
                                (red, black, black, black, black, white, white, black),
                                (red, black, black, black, black, black, black, black),
                            )):
                                client.sleep(160)
                                client.screenshot(frame)
                                with Image.open(frame) as screenshot:
                                    rgb = screenshot.convert("RGB")
                                    actual = tuple(rgb.getpixel(point) for point in points)
                                if actual != expected:
                                    if args.trace:
                                        shutil.copyfile(frame, args.trace.with_suffix(".png"))
                                    raise SystemExit(f"FAIL: overlay phase {phase} has RGB {actual}, expected {expected}")
                                if phase < 2:
                                    client.keys(keys=["Space"])
                        if "SK" in output and args.celsius_deferred_flip:
                            from PIL import Image

                            client.sleep(160)
                            frame = root / "deferred-flip.png"
                            client.screenshot(frame)
                            with Image.open(frame) as screenshot:
                                actual = screenshot.convert("RGB").getpixel((2, 2))
                            if actual != (0, 255, 0):
                                if args.trace:
                                    shutil.copyfile(frame, args.trace.with_suffix(".png"))
                                raise SystemExit(f"FAIL: deferred framebuffer pixel is {actual}, expected green")
                        if "SK" in output and (args.scanout_start or args.scanout_hsync or args.rgb555_scanout or args.tiled_scanout):
                            from PIL import Image

                            client.sleep(160)
                            frame = root / "scanout.png"
                            client.screenshot(frame)
                            with Image.open(frame) as screenshot:
                                sample_y = 0 if args.tiled_scanout else 240
                                actual = screenshot.convert("RGB").getpixel((320, sample_y))
                            expected = (255, 0, 0) if args.rgb555_scanout else (0, 255, 0)
                            if actual != expected:
                                if args.trace:
                                    shutil.copyfile(frame, args.trace.with_suffix(".png"))
                                raise SystemExit(f"FAIL: scanout sampled RGB {actual}, expected {expected}")
                        if "SK" not in output and args.trace:
                            client.screenshot(args.trace.with_suffix(".png").resolve())
                            client.mem_read(0x500, 32, args.trace.with_suffix(".vbe").resolve())
                            print(client.call("registers"), file=sys.stderr)
                        client.quit()
                except (Error, TimeoutError) as error:
                    print(error, file=sys.stderr)
                finally:
                    if emulator.poll() is None:
                        try:
                            emulator.wait(timeout=3)
                        except subprocess.TimeoutExpired:
                            emulator.terminate()

        if "SK" not in output:
            stage = output.split("S!", 1)[-1] if "S!" in output else ""
            stage = stage[:2] if stage.startswith('"') else stage[:1]
            print(text, file=sys.stderr)
            raise SystemExit(f"FAIL: {STAGES.get(stage, 'system ROM did not boot the probe')}, guest output {output!r}")
        if args.replay:
            replay = subprocess.run([sys.executable, str(Path(__file__).with_name("nv_trace_replay.py")),
                                     "--emulator", str(args.emulator), "--roms", str(roms),
                                     "--config", str(root / "86box.cfg"), "--recording", str(recording)],
                                    capture_output=True, text=True)
            if replay.returncode:
                raise SystemExit(f"FAIL: the recorded run does not replay identically\n{replay.stdout}{replay.stderr}")
        if args.nv15_host_gpu and not args.replay:
            expected = f"gfx3d: drawing with {args.nv15_host_gpu}"
            if expected not in log_path.read_text(errors="replace"):
                raise SystemExit(f"FAIL: the renderer did not open the {args.nv15_host_gpu} backend")
        if args.video_bus_trace:
            trace = log_path.read_text(errors="replace")
            expected = ["PCI CFG R ", "PCI CFG W "]
            if args.agp_cap:
                expected.extend(("NV MMIO R BAR0 ", "NV MMIO W BAR0 ",
                                 "NV MMIO W BAR1 off=00000170 size=1 value=ad",
                                 "NV MMIO R BAR1 off=00000170 size=1 value=ad",
                                 "AGP W addr=d0000000 phys=0000b000 size=4 value=12345678",
                                 "AGP R addr=d0000000 phys=0000b000 size=4 value=12345678"))
            elif args.m2mf_copy:
                expected.extend(("NV DMA R addr=00009000 size=4 value=0004c000",
                                 "NV DMA W addr=0000a020 size=1 value=34"))
            elif args.nv15_flip_index:
                expected.append("NV PFIFO W ch=2 subch=2 method=0120 value=00000001")
            elif args.vblank_irq:
                expected.extend(("NV IRQ INTA level=1 pending=01000000",
                                 "NV IRQ INTA level=0 pending=00000000"))
            else:
                expected.extend(("INT10 CALL ", "INT10 RETURN ", "NV MMIO R RMA ", "NV MMIO W RMA "))
            for event in expected:
                if event not in trace:
                    raise SystemExit(f"FAIL: video bus trace is missing {event!r}")
        if args.ptimer:
            print("PASS: PTIMER advances at the Detonator 3.68 clock ratio")
        elif args.cache_method:
            print("PASS: the software subchannel traps a DMA-object method for the driver")
        elif args.cache_pull_engine:
            print("PASS: CACHE1 reports the trapped engine, replays the replacement, and preserves queued methods")
        elif args.cache_error:
            print("PASS: software object raises a PFIFO cache error with the trapped method and data")
        elif args.rop:
            print("PASS: class 43 programs the eight-bit raster operation")
        elif args.indexed_upload_4:
            print("PASS: class 60 expands eight four-bit indexes in high-nibble-first order")
        elif args.indexed_upload:
            print("PASS: class 60 expands four indexes through the selected VRAM palette")
        elif args.cpu_upload_rop:
            print("PASS: class 61 implements the same source AND destination ROP as GDI")
        elif args.cpu_upload:
            print("PASS: class 61 transfers two packed RGB565 pixels per word and preserves row padding")
        elif args.ifc_premult:
            print("PASS: class 8A blends the paired ARGB upload with the destination on the high write")
        elif args.xp_2d_formats:
            print("PASS: Celsius IFC chroma, Y8 and class 61 XRGB/Y32 uploads, RGB565 LUT, blits, and GDI drawing")
        elif args.xp_gdi_line:
            print("PASS: NV10 GDI draws the clipped line and preserves its exclusive end point")
        elif args.xp_gdi_line32:
            print("PASS: NV10 GDI draws a signed 32-bit line after its fourth coordinate")
        elif args.nv15_blit:
            print("PASS: NV15 class 9F wraps both flip indices and copies the clipped row")
        elif args.sifc_stretch:
            print("PASS: class 66 stretches a packed RGB565 row and clips its destination")
        elif args.ifc_y32:
            print("PASS: class 65 uploads one packed ARGB word into Y32 and preserves adjacent pixels")
        elif args.native_ifc:
            print("PASS: class 65 binds a notifier and uses the shared packed RGB565 upload path")
        elif args.ifc_paired:
            print("PASS: class 8A binds a notifier and commits both IFC words on the high write")
        elif args.color_pattern:
            print("PASS: class 44 latches expanded RGB colors and GDI uses the four RGB565 entries")
        elif args.pattern_fill:
            print("PASS: GDI uses both mono pattern colors at the programmed positions")
        elif args.blit_xor:
            print("PASS: the overlapping class 5F blit combines original pixels with XOR")
        elif args.tiled_blit:
            print("PASS: class 5F transfers packed pixels across a tiled block boundary")
        elif args.blit:
            print("PASS: class 5F clips a bottom-up overlapping RGB565 blit")
        elif args.blit_y16:
            print("PASS: class 5F copies raw Y16 rows without converting their words")
        elif args.blit_chroma:
            print("PASS: class 5F RGB565 skips the active source color key and copies with an inactive key")
        elif args.gdi_pattern_mask:
            print("PASS: class 4A GDI E applies the pattern through ROP B8")
        elif args.gdi_mask:
            print("PASS: class 4A GDI E applies the two-color mask to the destination")
        elif args.gdi_mono:
            print("PASS: class 4A GDI C expands CGA6 bits and preserves transparent pixels")
        elif args.gdi_tiled_depth:
            print("PASS: the NV10 depth fill writes two Y16 words across a tile block and preserves their neighbors")
        elif args.gdi_rgb888_to_565:
            print("PASS: NV10 GDI converts one XRGB8888 source pixel into RGB565")
        elif args.gdi_clear_depth:
            print("PASS: NV10 GDI B clears one raw depth word through the clip and preserves its neighbors")
        elif args.clipped_rect:
            print("PASS: class 4A GDI B fill preserves pixels outside the object clip")
        elif args.solid_rect:
            print("PASS: class 4A writes the pitched RGB565 rectangle and preserves its neighbors")
        elif args.gdi_clear_32:
            print("PASS: class 4A clears an XRGB8888 rectangle and preserves neighboring pixels")
        elif args.draw_rect:
            print("PASS: class 5E fills a non-square RGB565 rectangle and preserves adjacent pixels")
        elif args.clear_depth:
            print("PASS: class 5E copies the raw 16-bit clear value to Y16 and preserves its neighbors")
        elif args.pgraph_timing:
            print("PASS: the NV10 rectangle raises PGRAPH busy and the engine returns to idle on its clock")
        elif args.fill_y32:
            print("PASS: class 5E writes raw Y32 pixels including the first DWORD of the next pitch row")
        elif args.fill_y32_rop:
            print("PASS: class 5E applies ROP zero to one Y32 pixel and preserves its neighbors")
        elif args.fill_y32_pattern_rop:
            print("PASS: class 5E clears only the patterned bits of a Y32 pixel")
        elif args.setup_2d == "chroma":
            print("PASS: NV4 class 57 programs its color format and key")
        elif args.setup_2d:
            print(f"PASS: NV4 {args.setup_2d} patches trap and the format executes")
        elif args.gdi_setup:
            print("PASS: GDI font DMA and formats execute, while operation setup traps")
        elif args.line_surface:
            print("PASS: NV10 patches a class 5C line's class 62 surface in hardware")
        elif args.solid_triangle_setup:
            print("PASS: NV10 class 5D installs its clip, surface, pixel format and operation in hardware")
        elif args.draw_solid_mesh:
            print("PASS: NV10 class 5D continues a solid triangle at TRIMESH_XY")
        elif args.draw_solid_triangle:
            print("PASS: NV10 class 5D draws a solid triangle with integer top-left coverage")
        elif args.celsius_software or args.celsius_software_window:
            print("PASS: Celsius reports the software method and payload, and resumes after acknowledgement")
        elif args.graph_software:
            print("PASS: PGRAPH traps a software method with its resolved instance and resumes after acknowledgement")
        elif args.celsius_line_strip:
            print("PASS: Celsius renders a connected line strip and independent line pairs")
        elif args.celsius_line_loop:
            print("PASS: Celsius draws the closing edge of a line loop at END")
        elif args.celsius_polygons:
            print("PASS: Celsius draws quads, two connected quads in a strip, and a polygon")
        elif args.celsius_fog:
            print("PASS: Celsius blends the programmed vertex and W fog with the triangle color")
        elif args.celsius_points:
            print("PASS: Celsius draws a 3-by-3 point and preserves the neighboring pixels")
        elif args.celsius_eye_clip:
            print("PASS: Celsius draws only the visible portion of a projected triangle crossing the eye plane")
        elif args.celsius_xrgb_target:
            print("PASS: Celsius draws into the XRGB8888 target and preserves its masked byte")
        elif args.celsius_clip:
            print("PASS: class 19's 2D clip leaves the active Celsius render-target clip intact")
        elif args.celsius_tiled:
            print("PASS: Celsius writes bank-mapped color and depth pixels and preserves occlusion")
        elif args.celsius_passthrough_depth:
            print("PASS: the far pretransformed triangle cannot overwrite a nearer triangle")
        elif args.celsius_timing:
            print("PASS: one Celsius triangle holds BUSY and completes its notifier at the programmed engine delay")
        elif args.celsius_stencil:
            print("PASS: Celsius writes distinct stencil operations for stencil failure, depth failure and depth pass")
        elif args.celsius_depth24:
            print("PASS: Celsius compares and writes the high 24 bits of Z24S8 while preserving stencil")
        elif args.celsius_depth16:
            print("PASS: Celsius writes Z16 depth for RGB565 with 16-bit color and depth pitches")
        elif args.celsius_depth_disabled:
            print("PASS: Celsius draws color and preserves zeta with depth testing disabled and the depth write mask set")
        elif args.celsius_pipe_components:
            print("PASS: PIPE exposes the packed component count for the active texture attribute")
        elif args.celsius_pipe_vertex_state:
            print("PASS: PIPE exposes BEGIN_END and the current last vertex attribute")
        elif args.celsius_pipe:
            print("PASS: PIPE writes and reads advance through the Celsius eye vector")
        elif args.celsius_pipe_array:
            print("PASS: Celsius draws using the offset and format written through PIPE")
        elif args.celsius_fog_plane:
            print("PASS: Celsius fog-plane methods update the transform vector visible through PIPE")
        elif args.celsius_eye_position:
            print("PASS: Celsius installs the lighting eye position and executes the next method")
        elif args.celsius_light_specular_setup:
            print("PASS: Celsius accepts the light's specular color and executes the next method")
        elif args.celsius_light_range:
            print("PASS: Celsius accepts the light's range and executes the next method")
        elif args.celsius_light_half_vector:
            print("PASS: Celsius accepts the light's half vector and executes the next method")
        elif args.celsius_deferred_flip:
            when = "after vsync begins" if args.celsius_hsync_flip else "between vblank and vsync"
            print(f"PASS: scanout presents the deferred back buffer selected {when}")
        elif args.celsius_inline_dma:
            print("PASS: Celsius drains an inline DMA packet larger than CACHE1 in order")
        elif args.celsius_inline:
            print("PASS: Celsius draws a triangle from packed inline texture, color and position fields")
        elif args.celsius_raster_control:
            print("PASS: Celsius retires the idle raster control method")
        elif args.celsius_transform_sync:
            print("PASS: Celsius retires transform synchronization before the next method")
        elif args.celsius_point_size:
            print("PASS: Celsius applies point size during idle raster setup")
        elif args.celsius_validate:
            print("PASS: Celsius retires the vertex setup validation method while idle")
        elif args.celsius_xrgb1555_texture:
            print("PASS: class 56 draws with an opaque X1R5G5B5 texture")
        elif args.celsius_dma_texture:
            renderer = f" via gfx3d {args.nv15_host_gpu}" if args.nv15_host_gpu else ""
            print(f"PASS: Celsius samples a texture spanning noncontiguous system-memory pages{renderer}")
        elif args.celsius_combiner:
            print("PASS: Celsius samples a VRAM texture and routes it through a general and final combiner")
        elif args.celsius_array_limit:
            print("PASS: Celsius rejects a batch crossing the vertex DMA limit without drawing its first triangle")
        elif args.celsius_paged_array:
            print("PASS: Celsius fetches a vertex array spanning nonadjacent PCI DMA pages")
        elif args.celsius_array:
            print("PASS: Celsius fetches a DMA vertex array and projects its triangle")
        elif args.celsius_local_light:
            print("PASS: Celsius projects a triangle and applies its positional light and attenuation")
        elif args.celsius_light:
            print("PASS: Celsius projects object-space vertices and lights them with a transformed normal")
        elif args.nv15_host_gpu:
            if args.nv15_register_combiner:
                operation = "samples only texture unit 1 through the Celsius register combiner"
            else:
                operation = "samples a rectangular Morton texture"
            if args.nv15_tiled_target:
                operation += " and draws into tiled VRAM"
            print(f"PASS: NV15 class 96 {operation} via gfx3d {args.nv15_host_gpu}")
        elif args.nv15_celsius_class:
            print("PASS: NV15 class 96 projects and draws an RGB565 triangle")
        elif args.nv15_flip_index:
            print("PASS: NV15 class 96 flip waits for the display index and wraps its counters")
        elif args.celsius_transform:
            print("PASS: Celsius projects object-space positions and draws into the RGB565 render target")
        elif args.celsius_setup:
            print("PASS: Celsius class 56 binds DMA and programs an RGB565 render target")
        elif args.scaled_notify:
            print("PASS: class 89 installs its notifier DMA object")
        elif args.beta4_notify:
            print("PASS: class 72 binds its notifier DMA object and stores the BETA4 factors")
        elif args.chroma_notify:
            print("PASS: class 57 installs its notifier DMA object")
        elif args.scaled_operation:
            print("PASS: class 89 records its operation in the active object")
        elif args.scaled_context:
            print("PASS: class 89 binds a pattern object and clears the binding for a null object")
        elif args.tfc_linear_y8:
            print("PASS: class 7B writes a clipped Y8 span into its pitched surface")
        elif args.tfc_y8:
            print("PASS: class 7B extracts byte texels from packed halfwords and writes Morton order")
        elif args.tfc_upload:
            print("PASS: class 7B commits a clipped RGB565 pair into Morton order")
        elif args.sifc_context:
            print("PASS: class 66 binds a pattern object and clears the binding for a null object")
        elif args.tfc_notify:
            print("PASS: class 7B installs its notifier DMA object")
        elif args.dvd_dma:
            print("PASS: class 38 binds its notifier, two inputs and destination surface")
        elif args.surface3d_dma:
            print("PASS: 3D surface binds distinct color and depth DMA objects")
        elif args.surface3d_format:
            print("PASS: 3D surface programs color format, surface mode and swizzle dimensions")
        elif args.textured_dma:
            print("PASS: class 54 binds texture DMA objects and sets and clears its surface link")
        elif args.textured_triangle:
            print("PASS: class 54 draws a textured RGB565 triangle and preserves pixels outside it")
        elif args.multitex_triangle:
            print("PASS: class 55 combines two independently addressed textures into a triangle")
        elif args.swizzled_dma:
            print("PASS: class 52 binds DMA to the swizzled surface slot")
        elif args.swizzled_format:
            print("PASS: class 52 programs swizzled format, dimensions and offset")
        elif args.scaled_linear_bilinear:
            print("PASS: class 89 filters ARGB pixels and clamps samples at the right edge")
        elif args.scaled_swizzled_pitch:
            print("PASS: native SIFM copies two RGB565 words spanning the input pitch")
        elif args.scaled_swizzled_center:
            print("PASS: class 89 copies two RGB565 pixels with center-origin nearest sampling")
        elif args.scaled_swizzled_upload:
            print("PASS: class 89 copies two ARGB pixels through its native swizzled surface binding")
        elif args.swizzled_upload:
            print("PASS: class 77 copies padded PCI DMA rows into rectangular Morton order in VRAM")
        elif args.surface3d_geometry:
            surface_class = "93" if args.board in ("nv10", "nv15") else "53"
            print(f"PASS: class {surface_class} programs the format, clip and separate color and depth pitches and offsets")
        elif args.surface3d_clip:
            if args.board in ("nv10", "nv15"):
                print("PASS: class 93 sets the clip from both clipping methods")
            else:
                print("PASS: class 53 traps both clipping methods in order without DEBUG_3 bit 25")
        elif args.surface2d_notify:
            print("PASS: class 42 binds its PCI notifier DMA object")
        elif args.blit_notify:
            print("PASS: class 5F binds its PCI notifier DMA object")
        elif args.fifo_reset:
            print("PASS: clearing the PMC PFIFO enable bit discards queued methods")
        elif args.graph_reset:
            print("PASS: clearing the PMC PGRAPH enable bit clears the engine context")
        elif args.pio:
            print("PASS: PIO admits commands on an idle channel and returns byte credits when they retire")
        elif args.vblank_irq:
            print("PASS: PCRTC reports masked vblank and clears the interrupt on acknowledgement")
        elif args.rgb555_scanout:
            print("PASS: PRAMDAC selects RGB555 in high color")
        elif args.nv10_cursor:
            print("PASS: NV10 cursor composites through both enable controls and restores the background")
        elif args.nv15_cursor32:
            print("PASS: NV15 composites a premultiplied ARGB8888 cursor enabled through CURSOR_CONFIG")
        elif args.pvideo:
            print("PASS: PVIDEO composes keyed YUYV and scaled UYVY, and redraws the background on stop")
        elif args.pvideo_irq:
            print("PASS: PVIDEO retires the buffer and acknowledges its masked completion interrupt")
        elif args.tiled_scanout:
            print("PASS: PCRTC scanout resolves tiled VRAM through PFB")
        elif args.scanout_hsync:
            print("PASS: Celsius HSYNC mode selects PCRTC START for scanout")
        elif args.scanout_start:
            print("PASS: PCRTC selects the green page for scanout instead of the red page at VRAM zero")
        elif args.raster_status:
            print("PASS: PCRTC raster status follows the scanline and enters and leaves vertical blank")
        elif args.ctx_instance:
            print("PASS: both PGRAPH instance registers mask writes to 16 bits")
        elif args.pattern_formats:
            print("PASS: class 44 stores Y8, R5G6B5, X1R5G5B5 and X8R8G8B8 patterns")
        elif args.pattern:
            print("PASS: class 44 programs formats, shape, select and mono pattern colors")
        elif args.notify_timestamp:
            print("PASS: PGRAPH writes PTIMER TIME_LOW and TIME_HIGH into the notifier")
        elif args.notify_method:
            print("PASS: setting clip coordinates completes the armed PGRAPH notifier")
        elif args.notify_event:
            print("PASS: Notify and Nop report a normal notification until the interrupt is acknowledged")
        elif args.notify:
            print("PASS: PGRAPH Notify and Nop complete the adjusted PCI notifier in order")
        elif args.clip:
            print("PASS: class 19 binds its notifier and programs clip bounds")
        elif args.m2mf_protection:
            print("PASS: an out-of-range NV10 copy retires with the protection status and preserves its destination")
        elif args.m2mf_copy:
            print("PASS: class 39 transfers pitched VRAM rows and completes buffer notifier slot 1")
        elif args.m2mf_context:
            print("PASS: PGRAPH DMA register restore limits a class 39 copy to the selected row")
        elif args.m2mf_bind:
            print("PASS: class 39 binds and retires all three DMA-object methods")
        elif args.surface2d:
            print("PASS: class 42 programs 2D format, pitches and surface offsets")
        elif args.graph_context:
            print("PASS: PGRAPH requests a context switch and binds the pending RAMIN object")
        elif args.ramfc:
            print("PASS: USER PUT schedules an inactive RAMFC channel and advances GET")
        elif args.fifo_vram:
            print("PASS: PFIFO fetches a method from VRAM")
        elif args.fifo_dma_context:
            print("PASS: PFIFO reports a fetched DMA context and invalidates it when the instance changes")
        elif args.fifo_empty_context:
            print("PASS: CACHE1 loads the DMA context without fetching pushbuffer words")
        elif args.fifo_adjust:
            print("PASS: PFIFO fetches from the DMA object adjustment")
        elif args.fifo_noninc:
            print("PASS: NV10 PFIFO queues two parameters at one method address")
        elif args.fifo_ref:
            print("PASS: NV10 PFIFO retires a channel reference marker")
        elif args.fifo_post:
            print("PASS: PFIFO reports a software trap after the posted USER DMA PUT")
        elif args.fifo:
            print("PASS: PFIFO fetches PCI DMA, executes a jump and faults on a missing PTE")
        elif args.ramin and args.board == "nv5":
            print("PASS: PRAMIN aliases the top of VRAM and RMA matches BAR1 above 16 MiB")
        elif args.ramin:
            print("PASS: PRAMIN aliases the top of VRAM in reverse block order")
        elif args.ptimer_alarm:
            print("PASS: PTIMER latches a masked alarm, asserts PMC when enabled, and acknowledges it")
        elif args.ptimer_pmc_reset:
            print("PASS: PTIMER time advances while the PMC alarm is disabled")
        elif args.ptimer_write:
            print("PASS: PTIMER accepts writes to both halves of the time counter")
        elif args.bar1_aperture:
            print("PASS: NV10 BAR1 advertises a 128 MiB prefetchable aperture")
        elif args.agp_cap:
            print("PASS: NV10 advertises AGP 2.0 and shares AGP_COMMAND through PCI and PBUS")
        elif args.pfifo_reset_ready:
            print("PASS: NV10 masks FIFO timing fields and exposes a valid DMA context after reset")
        elif args.board_controls:
            print("PASS: NV10 retains refresh and flat-panel control fields across BAR0 and RMA")
        elif args.pbus_pci_latency:
            print("PASS: NV10 PCI config reads the latency timer written through PBUS")
        elif args.graph_saved_words:
            print("PASS: NV10 PGRAPH reads back the target clip and 2D context words the driver restores")
        elif args.pbus_mirror:
            print("PASS: NV10 PBUS mirror writes reach PCI configuration and PBUS keeps its POST registers")
        elif args.pfb_tile:
            print("PASS: NV10 PFB tile region masks fields and reports valid pitch status")
        elif args.pfb_tile_address:
            print("PASS: NV10 PFB translates tiled aperture reads and writes while preserving the raw backing")
        elif args.pgraph_tile:
            print("PASS: NV10 PGRAPH tile state is separate from PFB and clears on reset")
        elif args.dac_width:
            print("PASS: NV10 PRAMDAC selects eight-bit VGA palette data")
        elif args.dac_alias:
            print("PASS: the PRMDIO palette mask is visible through the VGA DAC port")
        elif args.ddc:
            print("PASS: BAR0 CRTC byte writes and DDC line readback")
        else:
            print(f"PASS: {name} PCI identity, mapped ROM, INT 10h, VBE 640x480x8 and VRAM readback")


if __name__ == "__main__":
    main()
