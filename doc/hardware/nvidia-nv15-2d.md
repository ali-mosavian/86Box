# NV15 2D object programming

[Board and MMIO map](nvidia-nv15.md) · [PFIFO setup](nvidia-nv15-pfifo.md) · [Celsius 3D](nvidia-nv15-celsius.md)

A 2D driver creates objects in PRAMIN, names them in RAMHT, and sends FIFO
methods through a subchannel. State objects describe destinations, clip and
pixel operations. Drawing objects consume that state and write pixels. Use
method offsets within the bound class. Hexadecimal values end in `h`.

```text
                         driver
                           |
                 create handles in RAMHT
                           |
   +-----------------------+-------------------------+
   |                       |                         |
 surface pair 62h       clip 19h           ROP 43h / pattern 44h /
 or swizzled 52h                           chroma 57h / beta objects
   |                       |                         |
   +---------------> bind by handle <----------------+
                           |
   CPU image -----------> drawing object <----- source VRAM or DMA
               methods    (fill / blit / stretch)
                           |
                    operation + clipping
                           |
                   destination VRAM
                    |              |
               BAR1 readback    PCRTC scanout
```

For a first driver, use one channel, one linear RGB565 target and source-copy
operations. Get that working before adding masking, blending, tiling, or
overlapping source and destination. Method coverage below describes the
current model and separately identifies remaining hardware work.

## Shared state

| Class | Setup methods | Effect |
| --- | --- | --- |
| `62h` linear surfaces | `0184h` source DMA, `0188h` destination DMA, `0300h` format, `0304h` pitches, `0308h/030Ch` source/destination offsets | Both pitches and offsets align to 64 bytes. The pitch word has source low, destination high. Use local `03Dh` read/write DMA if sharing the storage. A source-only read object can use `002h`. |
| `42h` legacy linear surfaces | Same basic method offsets | This path uses 32-byte alignment. Use the `62h` path in new Celsius-era code. |
| `52h` swizzled surface | `0184h` DMA, `0300h` format and dimensions, `0304h` offset | Color enum low 16 bits, log2 width in 23:16 and log2 height in 31:24. The modeled setter accepts exponents 1–11 and 32-byte-aligned offsets. Swizzle layout is independent of PFB tile regions. |
| `19h` clip | `0300h` origin, `0304h` extent | Origin is signed X/Y. Extent is unsigned width/height. The destination rectangle uses exclusive right and bottom edges. |
| `43h` ROP | `0300h` | Low eight bits specify the Boolean operation on pattern, source and destination. |
| `44h` pattern | `0300h` format, `0304h` mono bit order, `0308h` shape, `0310h/0314h` mono colors, `0318h/031Ch` bitmap | Selects the repeating pattern for ROPs that depend on it. The model also includes a color-pattern window. |
| `57h` chroma | `0300h` format, `0304h` key | RGB565 is supported for the observed keyed blit and transfer paths. A matching source pixel preserves destination. |
| `72h` beta4 | `0300h` factor | Per-component factor for the modeled premultiplied image operations. |

Unless specified differently, coordinate words pack signed X in bits 15:0
and signed Y in 31:16. Size words pack unsigned width low and height high.
On a linear surface, the address before tile mapping is
`DMA base + surface offset + y*pitch + x*bytes_per_pixel`. Enforce the
DMA limit and clip before touching memory. Compile source and destination
formats separately. For example, class `62h` method `0300h=4` selects
RGB565 and yields format nibbles `55h` in PGRAPH `400724h`. IFC method
`0300h=1` instead selects RGB565 input, with internal source code `Ah`.
A format number in one object class cannot be carried blindly into another.

The common native image bindings at `0184h–0198h` are chroma, clip,
pattern, ROP, beta class `12h` and beta4. Use the class-specific surface
and operation methods below. Operation 3 is source copy where the
class accepts it. Operation 1 uses the bound ROP. For each
output bit the ROP3 truth table index is `(P << 2) | (S << 1) | D`.
`CCh` copies source, `AAh` retains destination, `F0h` copies pattern,
and `66h` XORs source and destination. The accepted operation and format
combinations depend on the object. Several legacy bindings, including
class `61h` operation setup and class `77h` image state, can trap to the
driver on the Celsius path. In the model PGRAPH reports the method and data,
raises NOTIFY with an illegal-method source and disables ACCESS. The
driver patches context and resumes access after servicing the interrupt.
Use native classes for an initial driver to minimize such fixups.
[2D method definitions](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_2d.xml)

## Programs by drawing object

### Solid geometry and GDI

```text
bind linear target + optional clip/ROP/pattern
  -> set operation and color format
  -> set solid color
  -> write geometry                 [last point/extent commits]
  -> read back inside and outside the clip
```

| Object | Binding and operation | Geometry and trigger |
| --- | --- | --- |
| `5Ch` line | Surface at `0198h`, clip at `0184h`, operation `02FCh`, color format `0300h`, color `0304h` | Packed endpoint pairs at `0400h–047Ch`. Second word draws. At `0480h–04FCh`, write four signed 32-bit words x0/y0/x1/y1. The modeled line excludes the final endpoint. |
| `5Dh` triangle | Same common solid setup | Three packed points at `0310h/0314h/0318h`. The last point commits. In the `0400h–047Ch` mesh range a new point reuses the preceding two. |
| `5Eh` rectangle | Same common solid setup | Origin/extent pairs at `0400h + 10h*n` and +4. Extent commits the clipped fill. |
| `4Ah` GDI rectangles | Surface at `0198h`, color format `0300h`, color at `03FCh` or `05FCh` | `0400h–04FCh` point/extent pairs use **Y low and X high**, height low and width high. `0600h–06FCh` pairs use normal packed XY and supply two corners clipped by object bounds. |
| `4Ah` GDI monochrome | Surface as above, bit order `0304h` | Transparent stream uses clip `07ECh/07F0h`, foreground `07F4h`, size `07F8h`, position `07FCh`, data `0800h–09FCh`. Opaque stream uses clip `0BE4h/0BE8h`, background/foreground `0BECh/0BF0h`, input/output sizes `0BF4h/0BF8h`, position `0BFCh`, data `0C00h–0DFCh`. Select mono order before submitting bits. |

For a rectangle smoke test use a valid RGB565 destination, solid class
`5Eh` color method `0304h=0000F800h` after selecting solid format method
`0300h=1`, and send `0400h=00020001h`, `0404h=00020003h`. A copy
operation inside the clip covers X 1–3 and Y 2–3. A clip whose right edge
is 3 preserves column 3. GDI rectangle results and degenerate lines are
separate from Celsius primitives.

### VRAM copy and present

| Object | Setup | Trigger and postcondition |
| --- | --- | --- |
| `9Fh` NV15 blit | Clip handle `0188h`, surface pair `019Ch`, operation `02FCh`. Source point `0300h` and destination `0304h`. | Extent `0308h` commits. Source/destination advance by their own pitches, pixels outside clip are preserved. `0108h=0` waits for engine idle. |
| `5Fh` legacy blit | Same geometry and surface-pair commands | Use the class's tested key and ROP paths. NV15 flip methods belong to `9Fh`. |

For `9Fh`, program display-read, render-write and modulus at
`0120h/0124h/0128h`. `012Ch` advances write, `0134h=0` advances
display-read for the single head. `0130h=0` stalls until they differ.
CPU may advance the same read bank at MMIO `40071Ch=1`. The actual
visible page is selected by PCRTC START at `600800h`. The driver must
coordinate the index update with the page-latch window. A new index
alone does not establish which VRAM address is displayed.

```text
render to back -> wait for pixel completion
   -> enter display blank/latch window
   -> PCRTC START = new page
   -> advance read index -> waiting FIFO can retire
   -> next active line uses the selected page in HSYNC mode
```

### CPU image, indexed upload and stretch

| Object | Setup in order | Data and result |
| --- | --- | --- |
| `61h` legacy IFC, `65h` IFC, `8Ah` paired IFC | Surface `019Ch`, format `0300h`, operation where defined. Position `0304h`, output size `0308h`, input size `030Ch` resets cursor. | Stream at `0400h+`. RGB565 packs two pixels per DWORD, low half first. `8Ah` latches an even DWORD and executes on the odd DWORD. `61h` also supports the captured XRGB and raw Y32 paths. |
| `60h/64h` indexed IFC | Palette/read DMA `0184h`. For `64h` bind destination at `01A0h`, operation `03E4h`, format `03E8h`, index format `03ECh`, palette offset `03F0h`, point and output/input sizes `03F4h/03F8h/03FCh`. | Stream indices at `0400h+`. Lookup pixels through palette DMA. The tested RGB565 palette uses two-byte entries. |
| `66h` CPU stretch | Surface `0198h`, `0300h` input format, `0304h` source size, `0308h/030Ch` dX/dU and dY/dV, `0310h/0314h` clip point/size, `0318h` destination point and cursor reset. | Stream packed pixels at `0400h+`. Scale steps use 20 fractional bits, destination point has four fractional bits per component. For 2x horizontal and 1x vertical write `00200000h/00100000h`. |
| `7Bh` CPU texture transfer | Bind target at `0184h`. Format `0300h`, point `0304h`, size `0308h`, clip X and Y at `030Ch/0310h` (origin low, extent high per axis). | Pair DWORDs starting at `0400h`, second commits. Use a `52h` swizzled target or linear surface where supported. |

Upload loops advance source position even when a pixel is clipped. For
`66h` the model maps each source sample into an output box, rounds its
edges up, intersects with clip and writes the remaining pixels. For a
4×2 swizzled image, compact Morton indexing interleaves X/Y bits while both
axes still have bits, then appends the remaining bits of the longer axis.
Texel (2,0) has index 4. Its byte address is surface start plus index
times bytes per pixel. Use this case to distinguish compact rectangular
Morton layout from square tiles with unused slots.

### DMA scaling and raw copies

```text
  scaled image 77h/89h                         memory copy 39h
 source DMA + pitch + format               source and destination DMA
             |                                       |
 source point and sample increments          offsets, pitches, width, rows
             |                                       |
 destination point/size + clip                FORMAT -> launch
             |                                       |
 nearest/bilinear -> ROP -> surface          copy rows -> notifier slot 1
```

For `77h/89h` bind source DMA at `0184h`. The native `89h` surface
binding is `0198h`. Set input color at `0300h` and operation at
`0304h` for the native class. Set clip point/size at `0308h/030Ch`,
destination point/size at `0310h/0314h` and source increments at
`0318h/031Ch` using 20 fractional bits. Set source size `0400h`,
format `0404h` (pitch low 16, origin in 23:16, filter in 31:24),
offset `0408h`, then source point `040Ch` to launch. Source point
has four fractional bits per component. Filter 0 is nearest, 1 is
bilinear. Origin controls sample bias. A first swizzled upload should use
copy, unit increments and nearest, with integer source point.

For `39h` bind notifier, source and destination DMA at
`0180h/0184h/0188h`. Send input/output offsets `030Ch/0310h`,
input/output pitches `0314h/0318h`, row width in bytes `031Ch`,
row count `0320h`, and byte-copy format `0324h=0101h`. Write
`0328h=0` to launch with polling or `1` for notification interrupt.
Poll status at notifier slot 1 (+16 bytes from record base).
Zero is success and `4000h` is the modeled protection-fault result
on NV15. Source and destination can be VRAM, system pages or AGP.

## Windows request sequences and verification

| Driver workload | Requests and expected effect |
| --- | --- |
| Win98 Detonator GDI / mode setup | Bind linear surfaces and clipping. Upload through `66h` for the traced stretched RGB565 path. Check exact clip and the untouched neighbor. |
| Win98 ForceWare setup / NFS III | The `61h` raw Y32 setup copy preserves all four source bytes. The separate hardware vertex diagnostic uses class `61h` XRGB image upload with a ROP. Test that combination independently of the game's stock texture failure. |
| XP inbox DirectDraw | Bind `9Fh` clip and surface pair, copy VRAM rectangles and coordinate FIFO flip waits with display-read advancement. Check destination pixels, the retained source, and the visible page. |
| XP ForceWare OpenGL swap | The swap uses `9Fh` write/read advancement including `0134h`, then presents the selected page. The 2D bank advances independently of the class `96h` bank. |

The [firmware probe](../../tests/video/nv4_bios_smoke.py) includes
`--nv15-blit`, `--sifc-stretch`, `--ifc-y32` and `--m2mf-copy`.
Run each on a separate invocation. The [probe assembly](../../tests/video/nv4_bios_smoke.asm)
shows the object words, method writes and expected pixels. Targeted cases
cover common formats and layouts. Physical measurements are still needed
for complete format/ROP cross-products, uncommon classes, line/triangle edge
rules, overlapping copies, DMA conversion modes, and stretch/scale rounding.

[Image and IFC methods](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_ifc.xml) · [Blit methods](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_blit.xml) · [Object dispatch and pixel logic](../../src/video/vid_nv4.c)
