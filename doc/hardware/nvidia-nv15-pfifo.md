# NV15 PFIFO and DMA programming

[Board and MMIO map](nvidia-nv15.md) · [2D engines](nvidia-nv15-2d.md) · [Celsius 3D](nvidia-nv15-celsius.md)

PFIFO consumes commands on 32 channels. Each channel has eight subchannels.
A channel supplies a command stream. A subchannel holds a binding to an
object, and that object's class defines what its methods do. A method is a
byte offset aligned to four bytes. A handle is a driver-assigned 32-bit
name in that channel's object table. An instance is a 16-byte block index
in PRAMIN. All numbers with an `h` suffix are hexadecimal.

```text
PIO write to USER                          DMA pushbuffer in VRAM/RAM
 entry = subchannel + method                CPU stores words, then publishes PUT
             |                                       |
             |                              DMA pusher, GET -> PUT
             |                                       |
             +------------> CACHE1 ring <------------+
                             METHOD / DATA
                                    |
                             PFIFO puller
                  handle methods -> RAMHT -> instance
                                    |
                   +----------------+-----------------+
                   |                                  |
             PFIFO REF / trap                     PGRAPH object
                                                      |
                                           DMA / pixels / notifier
```

The recipes give the current, tested NV15 model. Known hardware features
outside that implementation are listed at the end of the chapter.

## Allocate instance memory and name objects

PRAMIN is accessible at BAR0+`700000h`. Lay out tables and objects at
disjoint PRAMIN byte offsets. A context instance `i` starts at byte offset
`i << 4`. Refer to the [board map](nvidia-nv15.md#bar0-register-map) for
the physical VRAM mapping behind this aperture.

| Structure | Format |
| --- | --- |
| RAMHT at `2210h` | Base `(reg & 01F0h) << 8`, index width `9 + bits[17:16]`, search length `16 << bits[25:24]`. Each eight-byte slot holds handle and context. Context bit 31 means valid, bits 28:24 are channel, bits 17:16 are engine (1 for PGRAPH), bits 15:0 are instance. |
| RAMFC at `2214h` | Base `reg << 8`, channel stride 32 bytes. The model masks the register to `01FCh`. |
| RAMRO at `2218h` | Runout configuration. The model retains bits under mask `000101FEh`. Runout execution and DMA spill behavior need verification. |
| PGRAPH instance | Four DWORDs. Instance +0 supplies CTX_SWITCH word 0, including class in bits 7:0. +4 and +8 supply words 1 and 2, including resolved DMA state. Instance number itself supplies word 3. +C supplies word 4. Zero unused words for a new simple object. |
| DMA instance | +0 flags, +4 inclusive byte limit, +8 first PTE. Further PTEs follow at stride 4 for a paged object. See the next section. |

RAMHT hash for the tested model is channel shifted left by `index_bits - 4`
XOR each `index_bits`-wide chunk of the handle. Mask the result to the index
width. Probe forward, wrapping at the table end. A match requires valid,
same channel, and same handle. A missing match raises a CACHE error. The
first method after binding a graphics handle can require PGRAPH context
service if the active context belongs to a different channel.

```text
RAMFC byte offset within channel record
 +00   PUT         byte offset past published commands
 +04   GET         byte offset of next word
 +08   REF         last marker retired by puller
 +0C   INSTANCE    low 16 bits
 +10   STATE       in-flight method, count, packet flags and error
 +14   FETCH       DMA fetch parameters
 +18   ENGINE      one four-bit field per subchannel
 +1C   PULL1       last pull-engine state
```

The model saves active state when it switches channels. Reassignment needs
`2500h[0]=1`, the pusher enabled, an empty CACHE1, no CACHE error and a
drained active DMA stream. It selects the next pending DMA channel by
walking channel numbers from the current one plus one, wrapping at 31.
For an initial driver, use one channel. Add scheduling once that path works.

### DMA address translation

```text
Instance flags
31          20 19 18 17 16 15 14 13 12 11              0
+-------------+-----+-----+-----+--+--+-----------------+
| byte adjust |     |target|     | L| V|     class       |
+-------------+-----+-----+-----+--+--+-----------------+

logical offset + adjust
   |-- L=1 -> PTE[0] + entire adjusted offset
   '-- L=0 -> PTE[adjusted >> 12] + (adjusted & FFFh)
                               |
                               +-- target 0: local VRAM
                               '-- target 2/3: bus address -> GART if in aperture
```

PTE bit 0 is valid, bit 1 permits writes, and bits 31:12 are the page base.
V is descriptor-valid and L is linear. Enforce the inclusive logical limit
before adding the adjustment. Split transfers at physical page boundaries.
Class `002h` is used for read objects, `003h` for write objects, and
`03Dh` for read/write objects. `030h` is null where a binding accepts it.
A pushbuffer requires PCI bus mastering in this model even when in VRAM.
PIO can submit directly without allocating a pushbuffer.

## Register controls and status

| BAR0 | Access | Fields and side effects |
| --- | --- | --- |
| `2100h / 2140h` | W1C / RW | Interrupt and mask. Bit 0 CACHE error, bit 12 DMA error and bit 16 DMA PTE fault. Mask register retains `00011111h`. |
| `2500h / 2504h / 2508h` | RW | Reassign enable bit 0, per-channel DMA enable mask, pending channel mask. |
| `3200h / 3204h` | RW | PUSH0 bit 0 enables pusher. PUSH1 bit 8 selects DMA and bits 4:0 select channel. |
| `3210h / 3214h / 3270h` | RW / R / RW | CACHE1 byte PUT, status and byte GET. Status `10h` empty, `100h` full. |
| `3220h` | RW | DMA_PUSH bit 0 enable, bit 8 idle readback (DMA PUT equals GET), bit 12 suspended by error. |
| `3224h / 3228h / 322Ch` | RW | FETCH, parser STATE, descriptor instance. Current FETCH mask `000FE0F8h`. Changing instance invalidates the cached descriptor. |
| `3230h / 3234h / 323Ch` | RW | Cached descriptor control, inclusive limit and last PTE. Control bit 31 marks valid. On model reset, bit 31 reads set with pusher stopped. |
| `3240h / 3244h / 3248h` | RW | Active DMA PUT, GET and REF. PUT and GET align down to a DWORD. |
| `3250h / 3254h / 3258h` | RW | PULL0 bit 0 run. Trap readback is `10h` for missing handle or `100h` for software engine. PULL1 reports engine, HASH bit 16 means valid result and low 16 bits give its instance. |
| `3280h` | RW | One nibble per subchannel. This model keeps bit 0 of each nibble for graphics-engine binding. |
| `3800h + 8*i` | RW | CACHE1 METHOD at +0 and DATA at +4 for slot `i` (0–127). Raw slot writes do not consume the entry. |

CACHE1 GET and PUT name slots in units of four bytes. In normal operation
one slot is reserved to distinguish empty, leaving 127 writable entries.
The Win98/XP trap replay path can transiently restore a fully occupied
ring with GET equal to PUT. Keep a separate full flag for that case.

## Submit and synchronize

### One channel from reset

1. Enable PCI memory decode and bus mastering. Enable PMC PFIFO and PGRAPH
   with bits 8 and 12 at `0200h`. Keep push and pull off while programming
   tables. Clear old PFIFO and PGRAPH causes with W1C.
2. Allocate and initialize RAMHT, RAMFC and the selected instances. Set
   `2504h` bit for a DMA channel or clear it for PIO. On channel 0 select
   PUSH1 `100h` for DMA or `0` for PIO.
3. For DMA, install the instance at `322Ch`, program `3224h` and zero
   `3228h`, `3240h`, `3244h`, and `3248h`. Initialize CACHE PUT/GET
   to zero. Program PGRAPH `400148h` for channel/subchannel zero, set
   `400144h[16]` and enable `400720h[0]`.
4. Enable PUSH0 and PULL0 bit 0. For DMA set DMA_PUSH bit 0. Submit first
   the object binding, then its methods. A context-switch interrupt is
   serviced by restoring the requested channel, acknowledging PGRAPH
   `400100h` and re-enabling graph access, leaving the queued method for retry.

### PIO

Write DWORD methods at `800000h + channel*10000h + subchannel*2000h + method`.
Read available FIFO bytes at method `0010h` in the channel window and
reserve four bytes per method write. In the model method 0 sets the
object and other methods below `0100h` are ignored on this path.
Use the drawing class's idle method where available or a completion
notifier when memory must be visible to a reader.

### DMA packets and a worked control example

```text
 method header = (count << 18) | (subchannel << 13) | method
                 | (bit 30 if repeating the same method)

            31 30 29 28          18 17 16 15  13 12       2 1 0
            +--------+-------------+-----+------+----------+---+
 method     | opcode | DWORD count |  0  | subc |  method  | 0 |
            +--------+-------------+-----+------+----------+---+
 followed by exactly count DWORDs

 incrementing: method, method+4, method+8, ...
 repeated:     method, method,   method,   ...
 old jump:     20000000h | aligned byte offset (bits 28:2)
```

An incrementing header with count 1 and method 0 binds a handle. For a
controlled test, use channel 0, subchannel 0, RAMHT value `0100h` (base
`10000h`) and insert handle 1 at slot 1. Use instance `1400h` for a
class `62h` object, so the RAMHT context DWORD is `80011400h` and
PRAMIN byte offset `14000h` starts with `00000062h`. Use RAMFC
register `0120h` and a separate DMA instance `1401h`. For a
pushbuffer in the physical RAM page at `9000h`, its three DWORDs
are flags `00023002h`, limit `0000000Fh`, and PTE `00009001h`.
This example uses `3224h=0` and no channel reassignment.

| Pushbuffer offset | Value | Meaning |
| --- | --- | --- |
| `00h` | `00040000h` | One word to subchannel 0, method 0 |
| `04h` | `00000001h` | Handle to bind |
| `08h` | `00040050h` | One word to PFIFO REF method |
| `0Ch` | `CAFEBABEh` | Completion marker |

Publish the initialized buffer with the CPU's required ordering barrier,
then write `10h` to USER+`40h`. Expect USER+`44h` to reach `10h`,
USER+`48h` to reach `CAFEBABEh`, and active PGRAPH class to read `62h`.
DMA GET means input fetched. REF means the puller reached the marker.
For completed pixels, use the engine's synchronization or notifier.
The sample was exercised on emulated NV15 with all three readbacks checked.
The shipped [firmware assembly](../../tests/video/nv4_bios_smoke.asm)
contains the exercised wrap, replay, REF and DMA copy cases.

### Faults and retirement

```text
fetch failure      -> DMA_PUSH suspended, STATE error, PFIFO interrupt
lookup failure     -> CACHE error, PULL0 reports missing handle
software engine    -> CACHE error, METHOD/DATA remain at GET
PGRAPH context     -> PGRAPH interrupt, ACCESS clears, CACHE entry stays queued
flip wait / busy   -> PGRAPH returns wait, entry stays queued for retry
success            -> CACHE GET advances
```

STATE bits 31:29 report error class in the model. Code 4 is invalid command.
Code 6 means a bad descriptor, out-of-bounds read or missing PTE. Check the
interrupt cause to distinguish DMA error from PTE fault, fix the underlying
descriptor or stream, and clear the suspended/error state before resuming.
Keep the faulting input offset until the driver chooses to retry or skip it.

On ForceWare's software trap path, read METHOD and DATA at
`3800h + 2*CACHE_GET`. The driver can advance GET, handle in software,
stop the pusher and rewind GET to replace the trapped slot with
`0050h` and the current REF. Acknowledge CACHE error and resume.
If the pusher refilled the freed slot before the rewind, preserve the full
condition even though restored GET equals PUT.

For a PGRAPH notification, bind a writable DMA object at class method
`0180h`, arm `0104h=0` for polling or `1` for interrupt, then submit
a subsequent method (a NOP at `0100h` can trigger completion). The modeled
16-byte record has time in bytes 0–7, zero in 8–13, status in 14–15.
Initialize status to the driver's pending sentinel and expect zero for
success. An interrupt request raises PGRAPH NOTIFY. Keep the DMA record
mapped and writable through retirement.

## Hardware and implementation limits

Hardware research describes a second jump encoding (low bits `01b`),
CALL (low bits `10b`) and RETURN (`00020000h`) for NV1A and later.
Jump and call targets are the remaining aligned address bits. CALL saves
the next GET as its return address, and the parser tracks whether a
subroutine is active. The current decoder handles incrementing,
non-incrementing and the old jump shown here. Treat additional packet
encodings and precise fault restart semantics as separate hardware work.

| Hardware register group | Fields and open behavior |
| --- | --- |
| `2040h–2050h` scheduling | DELAY retains the retry count at 9:0. DMA and PIO timeslice controls at `2044h/2048h` retain select bits 16:0 and the timeout bit 24. `204Ch` reads back the written 18-bit timer value. The hardware description names `3FFFFh` as expired. Physical timer progression, arbitration and NEXT_CHANNEL behavior remain open. |
| `2080h` debug | Read-only CACHE0 and CACHE1 error indicators at bits 0 and 4. The model sets bit 4 while its CACHE1 error is pending. |
| `2400h/2410h/2420h`, `3000h–31FFh` | RUNOUT status/PUT/GET and CACHE0 controls. RUNOUT status has ran-out, empty and full indications in bits 0/4/8. Interrupt bits 4 and 8 are runout and overflow. These queues need hardware execution and limit tests. |
| `3224h/3238h/324Ch` | DMA_FETCH has trigger, request count, size and byte order fields in hardware research. DMA TLB tag and subroutine return/active state need implementation and readback checks. |
| Puller synchronization | The register description includes semaphore and acquire-timeout interrupts. Exact NV15 wait, owner and timeout behavior requires validation. |

The [validation notes](nvidia-nv15-validation.md#additional-observations-recovered-from-the-session-and-traces)
retain the actual ForceWare timing and status transactions. The
hardware register table is a starting point for measurements of reset,
masking and effects on this board.

[Envytools DMA pusher](https://github.com/envytools/envytools/blob/master/docs/hw/fifo/dma-pusher.rst) · [Envytools PFIFO registers](https://github.com/envytools/envytools/blob/master/rnndb/fifo/nv4_pfifo.xml) · [Emulator FIFO and DMA implementation](../../src/video/vid_nv4.c)
