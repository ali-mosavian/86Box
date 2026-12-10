# nvclass

Guest programs that create NVIDIA PGRAPH objects through the resource manager (RM) of NVIDIA's own driver, push
their methods, read the pixels back and compare them with a CPU reference built from
`doc/hardware/nvidia-*.md`. The RM decides which classes exist on a chip; the emulator decides what they draw.

| Program | Guest | Path to the RM |
| --- | --- | --- |
| `nvclass9.exe` | Windows 95/98, NV4 and later | `nvarch32.dll` `NvIoControl` (Detonator 3.68 to ForceWare 71.84) |
| `nvclass3.exe` | Windows 95/98 and 2000/XP, NV3 | `NV3RM.VXD` (`DeviceIoControl` 15h), else `nv3api.dll` (3.37); `nv3.dll` `ExtEscape` 7022h-7029h (3.43) |
| `nvclassx.exe` | Windows 2000/XP | `ExtEscape` 7022h-7054h into `nv4_disp.dll` (6.50 to 72.14) |
| `nvclass` | Linux i386 | `/dev/nvidiactl` and `/dev/nvidia0` ioctls (71.86 and 96.43 legacy drivers) |

All are C without a C library (Windows system DLLs, or Linux system calls), so one binary runs on every version
of its OS. On Windows 95/98 with drivers whose RM maps no frame buffer (71.84), the test VRAM is a DirectDraw
off-screen surface in video memory, placed against the primary-surface lock. Build with `sh build.sh OUTDIR`
(needs `i686-w64-mingw32-gcc` and `gcc -m32`).

## Running

    nvclass9.exe -chip 15 -driver 71.84 -o D:\OUT\ [-timeout MS] [-resume CASE] [SUITE...]

`-chip` is hex (3, 4, 5, 10, 15). Without suite names every suite runs, in two phases: phase 0 holds what
NVIDIA's drivers send on that chip, phase 1 the rest, so a channel that stops in phase 1 costs only phase-1 cases.
The `rm` suite allocates and frees every graphics class number and logs the RM's status. `nvclass3.exe` always
runs it; the others run it only when it is named, for chips whose drawing cases cannot all be reached.

## Output

`nvclass.log` has the RM status of every call, then per case `CASE id`, one line per sync step and
`RESULT id VERDICT methods=N diff=D/C`. A BMP per case shows, pixels doubled, the read-back pixels, the reference
and the difference (red differs, green matches, grey is left out of the comparison).

| Verdict | Meaning |
| --- | --- |
| `PASS` | the methods completed and the pixels match |
| `PIXELS-DIFFER` | the methods completed and the pixels do not match |
| `METHOD-ERROR` | the notifier came back with an error status |
| `CHECK-FAILED` | a check besides the pixels failed (an event, a notifier record); its `check FAILED` line says which |
| `STUCK` | no notifier within the timeout (1500 ms of guest time); the channel is reopened |
| `REFUSED` | the RM refused an object the case needs |
| `SKIP` | not run, for the reason given |

A stuck channel is freed and a fresh one opened (on XP the free can take the guest down). When the fresh channel
does not complete a clip rectangle either, the log says `WEDGED after id` and no further case runs;
`-resume id` on a fresh boot runs the cases after it. A case whose channel was lost sends nothing more: its
remaining steps log `not run`, since its objects belong to the old channel. A fault ends the Windows programs
with an `EXCEPTION code at address` line.

On NV4 and later each case begins with a NOP (method 100h) on the clip object whose data is `4E5Cxxxx`, the number
the log gives as `trace mark`, so an emulator trace of the methods PFIFO passes (`NV4_TRACE=1`) splits by case.

On NV4 and later a case's objects are freed when it ends, in both channels, after a notify on the channel's clip
object runs out what the case sent; nothing a case made reaches the next. The 7x RMs (71.84, 71.86, 71.89, 72.14)
take one object of a kind in a channel and refuse a second with 02010106h (the kinds are in the 2D chapter), so
objects kept for later cases made those cases REFUSED; freed, the RM's tables hold what an application's would.
A bind of a freed object's handle, or a method on a subchannel whose object went, is logged `STALE` and not sent,
and fails the case it falls in.

## Two channels

The `chan` suite (`nvclass_chan.c`, NV4 and later) opens a second DMA channel in the same client, with its own
1 MB push buffer, and runs last, since its final case frees the client:

| Case | Phase | What it checks |
| --- | --- | --- |
| `5E-chan-split-color`, `5C-chan-split-polyline`, `61-chan-split-ifc-rows`, `4A-chan-split-color1a` | 0 | Channel A begins a drawing (a colour, a line's first vertex pair, an image's first rows), channel B draws its own, A finishes. The RM saves and loads the 2D state at each PGRAPH context switch, so A's drawing comes out whole. |
| `4A-chan-split-bitmap-c`, `4A-chan-split-bitmap-e`, `5F-chan-split-points`, `66-chan-split-sifc` (76h on the TNT), `77-chan-split-sifm`, `64-chan-split-palette` (60h on the TNT), `5D-chan-split-mesh` | 0 | The same for the rest of the 2D state: a bitmap's colours, point and sizes; a blit's points; a stretched image's steps, clip and point; a scaled image's every method before POINT; an indexed image's palette offset and index width; which of a triangle mesh's vertices are in. |
| `56-chan-fresh-after-96-xor` (NV15) | 1 | Channel B turns 96h's logic op on and is freed; channel A takes PGRAPH; a fresh channel draws with 56h. The RM cleared the fresh channel's saved context, so the triangle is plain. |
| `fifo-chan-free-client-pending` | 1 | Channel B's large kick is still on the bus, with channel A in CACHE1, when the client is freed. The 29.57 and later RMs switch CACHE1 to B by hand and wait for CACHE1_DMA_CTL bit 31; a free that takes 1 s or more is `STUCK`. The guest clock times it; the time stamp counter cycles are logged beside it. Under 29.57 the free never returns and the runner resumes after the case. |

The core uses the second channel outside the suite too. Making a Celsius object (56h, 96h) makes the RM reset its
saved copy of the channel's PGRAPH context, bindings and 2D state included, to the class's defaults, PIPE rows that
no method writes among them; the 3.68, 5.32 and 6.50 RMs only load that copy at the channel's next switch, so with
the channel on PGRAPH the next save overwrites the defaults with what PGRAPH held. Before such an object, the core
waits for the channel's methods and runs a NOP through the other channel (two `step` lines in the log), so the
channel's next load carries the defaults whatever ran before; a case makes its Celsius object before it binds or sets
anything it uses.

## NV3

The RIVA 128's RM (3.37, 3.43) has the NV1-style classes: objects are joined by patchcords (0Eh image, 33h ROP,
31h beta, 46h zeta), stages (10h clip, 11h blend, 13h ROP, 15h colour key, 16h plane) stay in the RM and fold into
the drawing object's context. `nvclass3.exe` reaches every PGRAPH class but 04h (plane) this way:

| RM class | PGRAPH class | RM class | PGRAPH class | RM class | PGRAPH class |
| --- | --- | --- | --- | --- | --- |
| 12h beta | 01h | 1Ah point | 08h | 25h image to memory | 14h |
| 43h ROP | 02h | 1Bh line | 09h | 36h stretched image from CPU | 15h |
| 17h image solid | 03h | 1Ch lin | 0Ah | 37h scaled image from memory | 0Eh |
| 19h clip | 05h | 1Dh triangle | 0Bh | 39h memory to memory | 0Dh |
| 18h pattern | 06h | 1Eh rectangle | 07h | 47h D3D points with zeta | 18h |
| 1Fh blit | 10h | 21h image from CPU | 11h | 48h D3D triangles | 17h |
| 22h bitmap | 12h | 4Bh GDI | 0Ch | 3Eh, 45h surfaces | 1Ch |

The RM keeps an object in software until it has what it needs: 37h takes its image DMA at 304h (108h does
nothing), 47h needs its colour format (300h), a pattern's monochrome format (304h: 0 LE, else CGA6) is applied when
the patch is built. The RM sets PGRAPH DEBUG_2 bit 28, so an object switch drops the D3D state.

3.37 leaves a freed surface in any patch other than the channel's current one, and in its current one too when the
surface sits in a slot other than its index (a surface patched into an input). A later unload of that patch then
faults and Windows restarts. Case objects join the sync rectangle's patch, so each case frees its surfaces after
its other objects and the sync rectangle, and the sync objects are made again and drawn at once: an image to memory
made while they had not drawn has a patch without the record the RMs load a channel's clip state from at a switch
to it (3.37 reads the real-mode vector table and drops the store, 3.43 faults). `25-itm-two-channels-new-sync` has
the second channel make and draw new sync objects between the first channel's two stores.

Phase-1 suites of `nvclass3.exe` test what the RM does with the state the chip leaves:

| Suite | Cases |
| --- | --- |
| `notify` | `104h` style 1 with an event (9x call 10, a Win32 event through `OpenVxDHandle`; the NT RM has none, so the case is refused there); `104h` then a trapped `300h`, after which a draw must not notify again; M2MF `328h` = 1, whose record the RM writes into the buffer notifier (`308h`), not the object's own (`100h`) |
| `chan` | SIFM and image to memory in two PIO channels of one client: the first channel's parameters hold across the second's draw |
| `probe` | CTX_SWITCH as the RM builds it: a rectangle into 16- and 32-bit targets whose pixels have the high bit set (the RM never sets bit 9, so it is cleared); a pattern in either input of the blend stage (operations 1Bh and 1Ch, pixels logged only); `104h` style 1 with no event (INTR bit 28, the record written, the channel goes on) |
| `media` | the media port 4Fh: Write and Read through PME 200E00h on, the value back in slot 1; SetInterruptNotify (PME INTR_EN bit 16) with no device on the port, so no slot-2 record |
| `fifo` | a handle the channel has no object for (a CACHE1 cache error); an overrun, 262 writes without reading the free count, for the RM's runout handler to resend from RAMRO |

`2d` phase 1 also runs `16-plane-s7-saved`: the mask image solid set and a second one loaded as colour key before
the links, so the RM has the mask in the object (from CHROMA) when it writes PLANE (400628h) for the patch.

## NV4

The TNT's RMs (3.68, 71.84, 6.50, 72.14) hand the NV1- and NV3-style classes (17h, 18h, 1Ch-1Fh, 21h, 36h, 37h, 4Bh
and the surfaces 58h-5Bh) to PGRAPH under the same class numbers. What they require:

- RMs after 3.68 give a channel one of 58h and 59h and one of 5Ah and 5Bh at a time, and refuse the second while
  the first lives. So 1Fh's cases free 58h once it is bound to the blit and then make 59h, and 48h's free 5Ah once
  bound before making 5Bh: the bind and the surface's PGRAPH state stay.
- PGRAPH traps 48h's binds (188h-190h) and the RM runs them: word A bit 13 for the clip, PATCH_VALID (bit 24) once
  both surfaces are bound; then every RM draws 48h. 72.14 also set it at the colour bind alone in two of four runs.
- The NV1- and NV3-style classes take operations 0-2. PGRAPH raises ILLEGAL on their operation (2FCh, 304h on 37h)
  and context binds, and the RM writes the object's word A and goes on. On operation 3 the RMs after 3.68 stop the
  channel.
- Every RM sets PGRAPH's data check (DEBUG_3 bit 20). 3.68 and 6.50 acknowledge a data error and go on; 71.84 stops
  the channel. So each value must be one the method takes. 71.84 and 72.14 also stop it on 48h's patch slot
  (200h, MISSING_HW) and on a draw without PATCH_VALID.
- 71.84 and 72.14 refuse 36h and 76h. On XP, 72.14's display driver takes 80h-87h as device classes: it writes
  through the allocation's parameter pointer, then the RM refuses them with 1Dh. With a null pointer Windows stops
  (`fe_alloc` passes a scratch one).

## NV5

The TNT2's RMs (3.68, 71.84, 6.50, 72.14) also give 63h, 64h and 65h, and 3.68 and 6.50 give 66h. They hand these
to PGRAPH as 77h, 60h, 61h and 76h. The colour conversion (2FCh on 63h, 3E0h on 64h, 2F8h on 65h and 66h) is
ILLEGAL on those hardware classes, and the RM writes it into the object's word A (bits 21:20; on 64h only 3.68
does). 6.50, 71.84 and 72.14 write word A without bit 25, which the emulator takes as no surface bound, so it draws
nothing after the write. What else differs from NV4:

- PGRAPH takes the NV1- and NV3-style operation and context methods itself. Binding 17h as the colour key of an
  NV1-style class is a data error (they take 57h). 3.68, 71.84 and 72.14 then set the key bit themselves; 6.50 goes
  on without it, so the class draws unkeyed there (`1F-blit-s3-op0-rCC-key`).
- 71.84 and 72.14 refuse 36h, 66h and 76h; 3.68 alone gives 7Ah. The 58h-5Bh rule, the data check and 72.14's
  device classes are as on NV4.
- PGRAPH runs 48h's binds, and 48h draws under every RM. 71.84 and 72.14 stop the channel on its patch slot as on
  NV4.

## NV10

The GeForce 256's RMs (3.68, 71.84, 6.50, 71.89) drop 54h and 55h and add 56h, 62h, 67h, 7Ah, 7Bh, 88h-8Ah and
93h-95h; 3.68 alone keeps 60h. Every class but 67h reaches PGRAPH under its own number, and no NV1- or NV3-style
method raises ILLEGAL or a data error. What else differs from NV5:

- With a 56h object in the channel the RMs refuse 94h and 95h, with a status other than the one for a missing
  class. The 94h and 95h cases free the 56h object first.
- With a 93h object in the channel 71.84, 6.50, 71.89 and the Linux RM refuse 53h (6.50 with status 6, the others
  with 02010106h); 3.68 gives both. The `tnt-matrix` 53h cases free 93h first.
- 67h is a software object (RAMHT engine 0). PFIFO traps each of its methods to the RM, which steps past them all
  but writes no notifier.
- 48h draws as on NV5. 71.84, 71.89 and the Linux RM stop the channel on its patch slot.
- With a 5Ah object in the channel the RMs but 3.68 refuse 93h, as they refuse 53h with 93h. The `48` suite frees
  48h, 5Ah and 5Bh at its end.
- 71.84 and 71.89 refuse 36h, 66h and 76h. The 58h-5Bh rule is as on NV4, and 71.89 takes 80h-87h as
  device classes as 72.14 does.

## NV15

The GeForce2's RMs (5.32, 71.84, 6.50, 71.89 and the Linux 71.86.15) add 96h and 9Fh to the GeForce 256's classes
and keep 56h; none gives 9Eh or 60h. Every class but 67h reaches PGRAPH under its own number, and 67h is a software
object as on NV10. What else differs from NV10:

- With a 96h object in the channel 5.32, 71.84, 6.50 and the Linux RM refuse 94h and 95h, as with 56h. The 94h and
  95h cases free both.
- With a 93h object in the channel every RM refuses 53h, 5.32 with status 5, the others as on NV10.
- 56h has no method that turns off 96h's logic op (D40h). After a stuck `96-logic-xor`, the fresh channel of the
  Windows RMs still had it on (the Linux RM's did not), so the 56h case runs before the 96h cases.
- The 58h-5Bh rule is as on NV4 on every RM, 5.32 included. 71.84, 71.89 and the Linux RM refuse 36h, 66h and 76h.
  71.89 takes 80h-87h as device classes (1Dh); the Linux RM refuses them.
- Every RM grants 48h, but PGRAPH has none: its methods raise ILLEGAL, so `48-flat` skips. 5.32 replays 0304h
  through CACHE0 and may do so for good (`nvc_rm_replays`), so `48-illegal-nv15` skips there. 5Ah keeps 93h out as
  on NV10, 5.32 with status 5.

## TNT matrix

The `tnt-matrix` suite (`nvclass_3d.c`, the `tm_` cases) sends the legacy fields of 54h/55h (94h/95h on NV10 and
NV15, and 95h on 53h too) one at a time: texture formats, address modes, filters, texture functions, specular, fog,
blend factors, alpha, depth, dither, origins, the W buffer and the 3D surface clip and formats. Where the TNT's
reading is an open hardware check, a case compares what every reading agrees on and logs the rest as `INFO`.
`tnt-errors` runs last: 95h's argument 7, which NV10 refuses as a data error, and 48h's patch slot.
