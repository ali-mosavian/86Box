# NV15 PFIFO and DMA programming

[Board and MMIO map](nvidia-nv15.md) · [Bus, PMC and PRAMIN](nvidia-nv15-bus.md) · [PGRAPH](nvidia-nv15-pgraph.md) · [2D objects](nvidia-nv15-2d.md) · [Celsius 3D](nvidia-nv15-celsius.md) · [Validation](nvidia-nv15-validation.md) · [Bring-up](nvidia-nv15-bringup.md)

PFIFO is the command front end of NV15. Software gives it commands on one of
32 channels, either by writing each command to MMIO (PIO) or by filling a
buffer in memory that PFIFO fetches by DMA. PFIFO queues the commands, looks up
the objects they name and hands each one to the graphics engine, PGRAPH, or
raises an interrupt so that the driver can execute it. This page covers the
path from the CPU's write to the moment a method leaves PFIFO. It is enough to
write that half of a driver or an emulator. The [bus page](nvidia-nv15-bus.md)
covers PCI bus mastering, the PMC engine-enable and interrupt bits and how
PRAMIN maps onto VRAM. The [PGRAPH page](nvidia-nv15-pgraph.md) covers what
happens to a method after PFIFO: object state, graphics context switches and
notifiers. All numbers with an `h` suffix are hexadecimal.

Several sources describe neighbouring chips. Where a range such as "NV1A and
later" appears, it follows the envytools chip order, in which NV15 comes after
NV10 and before NV1A, NV11 and NV17. Features listed only for those later chips
are absent on NV15. [Model choices](#model-choices) lists emulator behaviour
that no hardware measurement backs. [Open hardware checks](#open-hardware-checks)
lists what is still unverified on NV15.

## Concepts

| Term | Meaning |
| --- | --- |
| Channel | An independent command stream with its own state. NV15 has 32 channels, 0–31. One channel at a time owns CACHE1; the state of the others waits in RAMFC. |
| Subchannel | One of eight slots, 0–7, in a channel. Each slot holds a binding to one object. A command names its subchannel, not its object. |
| Object | A block of state in instance memory, such as a 2D surface or a window onto memory. Its class decides what its methods do. |
| Class | The object type number in the object's first word, for example `62h` (2D surfaces) or `3Dh` (read/write DMA object). |
| Method | One command: a byte offset `0000h`–`1FFCh`, a multiple of 4, in the bound object's 8 KiB method space. Each method carries one 32-bit parameter, its data. |
| Handle | A 32-bit name the driver chooses for an object. RAMHT maps a channel and a handle to the object. |
| Instance | A 16-byte block of instance memory (PRAMIN). An instance number is the PRAMIN byte offset divided by 16. Hardware refers to objects by instance number. |
| Engine | The unit that executes a subchannel's methods: 1 is PGRAPH, 0 is software (the driver). |
| PIO submission | The CPU writes each method directly into the channel's USER window. |
| DMA submission | The CPU writes command words into a pushbuffer and then advances the channel's DMA PUT pointer. PFIFO fetches the words itself. |
| Pushbuffer | Memory holding command words. PFIFO reaches it through a DMA object. |
| DMA object | An instance that describes a window of VRAM or system memory: target, base, limit and page table. |
| Pusher | The DMA fetcher and decoder. It reads the pushbuffer from GET up to PUT and turns each data word into a queue entry. |
| CACHE1 | The 128-entry queue of subchannel, method and data between the pushers and the puller. |
| CACHE0 | A one-entry queue that the driver can fill to inject a single method. |
| Puller | The stage that takes entries from the caches, resolves handles in RAMHT, executes PFIFO's own methods and hands the rest to the engine bound to the subchannel. |
| Software object | An object whose RAMHT entry names engine 0. Binding it or calling its methods raises a CACHE error, so the driver can emulate the object. |
| RAMHT | Hash table in PRAMIN that maps a channel and a handle to an engine and an instance. |
| RAMFC | Array in PRAMIN with one 32-byte record per channel. It holds a channel's PFIFO state while the channel does not own CACHE1. |
| RAMRO | Runout area in PRAMIN: a ring where PFIFO stores PIO writes it could not accept. "Runout" is that diversion. |
| REF | A per-channel 32-bit reference counter. Method `0050h` sets it and software reads it through the USER window. |

### Method space

| Method | Handled by | Data |
| --- | --- | --- |
| `0000h` | PFIFO: OBJECT, binds the subchannel | Handle, looked up in RAMHT. PGRAPH receives the instance. |
| `0004h`–`004Ch`, `0054h`–`00FCh` | Reserved for PFIFO. NV15 implements none of them, and NVIDIA's drivers never submit them. | — |
| `0050h` | PFIFO: REF_CNT | New REF value |
| `0100h`–`017Ch` | The engine bound to the subchannel | Passed unchanged |
| `0180h`–`01FCh` | The engine bound to the subchannel | Handle. The puller replaces it with the object's instance. |
| `0200h`–`1FFCh` | The engine bound to the subchannel | Passed unchanged |

Methods are byte offsets, as in envytools: method 3Fh counted in words is
written `00FCh`.

### Data flow

```text
 CPU writes                                      memory (VRAM, PCI or AGP)
 ----------                                      -------------------------
 PIO: USER window 800000h                        pushbuffer: command, data,
   + channel*10000h + subchannel*2000h           command, data, ...
   + method                                              |
     |                                                   | DMA object 322Ch
     |                                   +----------------------------------+
     |       DMA: USER +40h = PUT ------>| DMA pusher: fetch GET up to PUT, |
     |                                   | decode commands (3220h-3248h)    |
     |                                   +----------------------------------+
     |  refused PIO write                                |
     +------------------> RAMRO ring (2218h)             |
     v                                                   v
 +--------------------------------------------------------------------------+
 | CACHE1 (3200h-3FFFh): 128 entries of subchannel, method and data         |
 | owned by one channel at a time (PUSH1 3204h), PUT 3210h, GET 3270h       |
 +--------------------------------------------------------------------------+
 | CACHE0 (3000h-31FFh): one entry, filled by the driver                    |
 +--------------------------------------------------------------------------+
                                     |
                                     v
 +--------------------------------------------------------------------------+
 | puller (PULL0 3250h)                                                     |
 |   0000h         RAMHT lookup, record the engine in ENGINE 3280h          |
 |   0050h         REF 3248h = data                                         |
 |   0180h-01FCh   RAMHT lookup, the instance replaces the handle           |
 |   other         to the engine bound to the subchannel                    |
 +--------------------------------------------------------------------------+
        |                             |                            |
        v                             v                            v
 engine 1: PGRAPH              engine 0: software            RAMHT miss:
 (PGRAPH page)                 CACHE_ERROR, the driver       CACHE_ERROR
                               runs the method

 switcher: parks the state of each inactive channel in RAMFC (2214h)
```

One command goes through these steps:

1. A PIO write, or the pusher decoding a pushbuffer word, produces one CACHE1
   entry: subchannel, method, data and a non-incrementing flag.
2. The puller takes the entry at CACHE1 GET and acts on the method as the
   method-space table says.
3. If the subchannel is bound to the software engine, or a RAMHT lookup fails,
   the puller stops with the entry still at GET and raises CACHE_ERROR.
4. PGRAPH either accepts the method, and GET advances past the entry, or holds
   it, and the entry stays at GET to be offered again.

## Register reference

PFIFO occupies MMIO `2000h`–`3FFFh`. Every register is a 32-bit word; use
aligned DWORD accesses. The tables list every register that the envytools
register database gives NV10 and NV15 in this range, sorted by offset, with its
field names. Access: R read-only, RW read/write, W1C write 1 to clear. Reset
"?" means that the value after reset has not been measured on NV15; the
emulator's values are in [Model choices](#model-choices). Do not write offsets
that are not listed. Clearing PMC_ENABLE bit 8 resets PFIFO; envytools lists
the registers that this zeroes on NV1 and NV3 only.

NV1A and later chips add registers that NV15 does not have: `2054h`, `2058h`,
`2220h`, `324Ch` (subroutine), `3260h`–`326Ch` (semaphore and acquire) and
`32B0h`–`32C0h`.

### Global control and interrupts

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `2040h` | DELAY | RW | ? | [9:0] WAIT_RETRY: a retry count. The event it counts is not documented. Nouveau and NVIDIA's drivers write `000000FFh`. |
| `2044h` | DMA_TIMESLICE | RW | ? | [16:0] SELECT, bit 24 TIMEOUT. Timeslice for DMA channels before the switcher considers another channel. Units unverified (the model's are in [Model choices](#model-choices)). Nouveau and NVIDIA's drivers write `0101FFFFh`. |
| `2048h` | PIO_TIMESLICE | RW | ? | [16:0] SELECT, bit 24 TIMEOUT, as `2044h` for PIO channels. |
| `204Ch` | TIMESLICE | RW | ? | [17:0] TIMER: the running timeslice counter. `3FFFFh` means expired. NVIDIA's drivers write `001FFFFFh` at initialization and never read it back. |
| `2050h` | NEXT_CHANNEL | RW | ? | [4:0] CHID, bit 8 MODE (0 PIO, 1 DMA), bit 12 SWITCH. By its name, the channel the switcher loads next. |
| `2080h` | DEBUG_0 | R | ? | Bit 0 CACHE_ERROR0: the puller error came from CACHE0. Bit 4 CACHE_ERROR1: it came from CACHE1. |
| `2100h` | INTR | W1C | ? | Bit 0 CACHE_ERROR, bit 4 RUNOUT, bit 8 RUNOUT_OVERFLOW, bit 12 DMA_PUSHER, bit 16 DMA_PTE. A bit reads 1 while its cause is pending; writing 1 clears it. See [Interrupts](#interrupts). |
| `2140h` | INTR_EN | RW | ? | Same bits as INTR. A disabled cause still latches in INTR but does not raise PMC_INTR bit 8. |

### Instance tables and runout

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `2210h` | RAMHT | RW | ? | [8:4] base in 4 KiB units: base = (value AND `1F0h`) << 8. [17:16] SIZE: 0 4 KiB, 1 8 KiB, 2 16 KiB, 3 32 KiB, that is 512 << SIZE entries of 8 bytes. [25:24] SEARCH: the puller probes 16, 32, 64 or 128 slots. |
| `2214h` | RAMFC | RW | ? | [8:2] base in 1 KiB units: base = (value AND `1FCh`) << 8. 32 records of 32 bytes. NV4 used [8:1] and 512-byte units. |
| `2218h` | RAMRO | RW | ? | [8:1] base in 512-byte units: base = (value AND `1FEh`) << 8. Bit 16 SIZE: 0 512 bytes (64 entries), 1 8 KiB (1024 entries). |
| `2400h` | RUNOUT_STATUS | R | ? | Bit 0 RANOUT, bit 4 EMPTY, bit 8 FULL. On NV1/NV3, bit 0 means RAMRO holds entries (GET differs from PUT), bit 4 means GET equals PUT and bit 8 means the ring is full. |
| `2410h` | RUNOUT_PUT | RW | ? | Byte offset in RAMRO where the next diverted write goes. Advances by 8. |
| `2420h` | RUNOUT_GET | RW | ? | Byte offset of the oldest entry. Software advances it after processing entries. |

```text
 RAMHT 2210h
 31    26 25    24 23  18 17  16 15    9 8          4 3   0
+--------+--------+------+------+-------+------------+-----+
|   -    | SEARCH |  -   | SIZE |   -   | base >> 12 |  -  |
+--------+--------+------+------+-------+------------+-----+
 RAMFC 2214h
 31                   9 8            2 1   0
+----------------------+--------------+-----+
|          -           |  base >> 10  |  -  |
+----------------------+--------------+-----+
 RAMRO 2218h
 31        17   16   15     9 8            1  0
+------------+------+--------+--------------+---+
|     -      | SIZE |   -    |  base >> 9   | - |
+------------+------+--------+--------------+---+
```

### Channel mode and switching

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `2500h` | CACHES | RW | ? | Bit 0 REASSIGN: the switcher may give CACHE1 to another channel. Bit 4 DMA_SUSPEND_BUSY: meaning undocumented. |
| `2504h` | CHANNEL_MODE | RW | ? | Bit n is the mode of channel n: 0 PIO, 1 DMA. |
| `2508h` | CHANNEL_DMA_PENDING | RW | ? | Bit n: DMA channel n has work pending. A USER DMA_PUT write sets it. |
| `250Ch` | CHANNEL_SIZE | RW | ? | Bit n: size class of channel n, 0 "124", 1 "512" (envytools names). This probably selects the CACHE1 credit a channel sees, in bytes. Rivafb and nvidiafb write `0000FFFFh`; NVIDIA's drivers, which use only DMA channels, write 0. |
| `2800h` | DEVICE | ? | ? | [4:0] CHID, bit 24 SWITCH_AVAILABLE. |

### CACHE0

CACHE0 holds one entry. Envytools describes it, for NV1 and NV3, as the place
where software injects a single PGRAPH method while it executes a software
method. Its registers mirror CACHE1's.

NVIDIA's 3.68 and 5.32 (Windows 98) use it from NV4 on. A method that raises
PGRAPH's ERROR with NSOURCE ILLEGAL_MTHD goes to the object's software method
table; for a method the table gives to the hardware, they replay it through
CACHE0 from the interrupt handler, with FIFO access (`400720h`) still off. They
wait for PGRAPH STATUS 0, write GET 0, PUT 4, PUSH1 the channel, HASH the
object's instance with VALID, ENGINE the subchannel's engine, DATA, METHOD and
PULL0 1. Then they poll STATUS until EMPTY and write PULL0 0 (9x `nvcore`
`C002593Dh` in 3.68, `C0021F8Eh` in 5.32). The handler turns FIFO access on
after the replay, so the puller must hand CACHE0's method to PGRAPH with the
access off. The subchannel comes from word 3 of the RM's object record,
which neither RM writes (the records come from `_HeapAllocate` without
zeroing), so the replay lands on whatever subchannel the heap held (traces:
words `6DF8h`, `1037Fh` and `28B56h` on 3.68, `1` and `ADh` on 5.32). 6.50,
29.57 and the 71.x RMs only disable CACHE0 (`nvHalFifoControl_NV04`).

The model pulls CACHE0's entry before CACHE1's, through the same RAMHT, engine
and error rules, for the channel in PUSH1. PGRAPH takes it without FIFO access
and checks it as any other method, so an illegal method raises the error again.
GET then equals PUT. PUT and GET keep bit 2; METHOD keeps `FFFCh`; PULL0, PULL1,
HASH and ENGINE take CACHE1's masks. STATUS reads EMPTY (`10h`) when PUT
equals GET and FULL (`100h`) otherwise. DEBUG_0 reads bit 0 when CACHE0's
puller holds the cache error. Real hardware may also queue the method until the
access comes back on; nothing seen so far tells the two apart.

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `3000h` | CACHE0_PUSH0 | RW | ? | Bit 0 ACCESS: CACHE0 accepts an entry. |
| `3004h` | CACHE0_PUSH1 | RW | ? | [4:0] CHID: the channel that owns CACHE0. |
| `3010h` | CACHE0_PUT | RW | ? | Put pointer. |
| `3014h` | CACHE0_STATUS | R | ? | Bit 0 RANOUT, bit 4 EMPTY, bit 8 FULL. |
| `3050h` | CACHE0_PULL0 | RW | ? | Bit 0 ACCESS, bit 4 HASH_FAILED, bit 8 DEVICE_SOFTWARE, bit 12 HASH_BUSY, as CACHE1's PULL0. |
| `3054h` | CACHE0_PULL1 | RW | ? | [3:0] ENGINE. |
| `3058h` | CACHE0_HASH | RW | ? | [15:0] INSTANCE, bit 16 VALID. |
| `3070h` | CACHE0_GET | RW | ? | Get pointer. |
| `3080h` | CACHE0_ENGINE | RW | ? | Eight 4-bit engine fields, one per subchannel. |
| `3100h` | CACHE0_METHOD | RW | ? | [12:2] method, [15:13] subchannel. |
| `3104h` | CACHE0_DATA | RW | ? | Parameter. |

### CACHE1 push side and DMA pusher

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `3200h` | PUSH0 | RW | ? | Bit 0 ACCESS: CACHE1 accepts PIO writes and pusher output. |
| `3204h` | PUSH1 | RW | ? | [4:0] CHID: the channel that owns CACHE1. Bit 8 MODE: 1 DMA, 0 PIO. |
| `3210h` | PUT | RW | ? | CACHE1 producer pointer in bytes, four per slot. The next entry goes to slot PUT / 4. |
| `3214h` | STATUS | R | ? | Bit 4 EMPTY (`10h`), bit 8 FULL (`100h`). Envytools also puts RANOUT in bit 0; NVIDIA's NV4 header (`nv4ref.h`) puts it in `3218h`. |
| `3218h` | STATUS1 | R | ? | Bit 0 RANOUT: the channel that owns CACHE1 has run out, so its writes go to RAMRO (`nv4ref.h`). |
| `3220h` | DMA_PUSH | RW | ? | Bit 0 ACCESS: the pusher may fetch. Bit 4 BUSY. Bit 8 EMPTY: DMA GET equals PUT. Bit 12 SUSPENDED: an error stopped the pusher. |
| `3224h` | DMA_FETCH | RW | ? | [7:3] TRIG: (TRIG + 1) × 8 bytes. [15:13] SIZE: (SIZE + 1) × 32 bytes. [20:16] MAX_REQS: outstanding requests. Fetch tuning; the exact use of each field is undocumented. Bit 31 (byte order) exists from NV1A on. |
| `3228h` | DMA_STATE | RW | ? | Pusher decoder state. Bit 0 NONINC, [12:2] METHOD, [15:13] SUBCHANNEL, [28:18] METHOD_COUNT, [31:29] ERROR. See [Pushbuffer commands](#pushbuffer-commands). |
| `322Ch` | DMA_INSTANCE | RW | ? | [15:0] instance of the pushbuffer DMA object. |
| `3230h` | DMA_CTL | RW | ? | The pusher's copy of the DMA object. [11:2] ADJUST, bit 12 PT_PRESENT, bit 13 PT_LINEAR, [17:16] TARGET, bit 31 VALID (nouveau: AT_INFO), set while the copy is current. The chip reloads the copy whenever bit 31 is clear, with the pusher off too. NVIDIA's drivers clear bit 31 (writing 0, `21000h`, or by read-modify-write) whenever they set PUSH1 or DMA_INSTANCE by hand, and some wait for it to set again. |
| `3234h` | DMA_LIMIT | RW | ? | The copy's inclusive limit. |
| `3238h` | DMA_TLB_TAG | RW | ? | Tag of the cached page-table entry. |
| `323Ch` | DMA_TLB_PTE | RW | ? | The cached page-table entry. |
| `3240h` | DMA_PUT | RW | ? | The active channel's PUT: byte offset in the pushbuffer object just past the last valid word. |
| `3244h` | DMA_GET | RW | ? | The active channel's GET: byte offset of the next word to read. |
| `3248h` | REF | RW | ? | The active channel's reference counter (REF_CNT). NV10 and later. |
| `32A0h` | DMA_DCOUNT_SHADOW | RW | ? | Data words already processed in the current command. RAMFC+`0Ch` saves it in [31:16]. |
| `32A4h` | DMA_GET_JMP_SHADOW | ? | ? | DMA GET before the last jump. Debug aid. |
| `32A8h` | DMA_RSVD_SHADOW | ? | ? | First word of the last command read. Debug aid. |
| `32ACh` | DMA_DATA_SHADOW | ? | ? | Last data word read. Debug aid. |

Envytools marks the four shadow registers as unverified.

```text
 PUSH1 3204h
 31                   9   8   7   5 4         0
+----------------------+-----+-----+-----------+
|          -           | DMA |  -  |  channel  |
+----------------------+-----+-----+-----------+
 DMA_PUSH 3220h: A access, B busy, E empty, S suspended
 31        13  12 11  9  8  7   5  4  3   1  0
+------------+---+-----+---+-----+---+-----+---+
|     -      | S |  -  | E |  -  | B |  -  | A |
+------------+---+-----+---+-----+---+-----+---+
 DMA_FETCH 3224h
 31     21 20      16 15   13 12    8 7      3 2   0
+---------+----------+-------+-------+--------+-----+
|    -    | MAX_REQS |  SIZE |   -   |  TRIG  |  -  |
+---------+----------+-------+-------+--------+-----+
 DMA_STATE 3228h
 31   29 28            18 17   16 15   13 12           2  1   0
+-------+----------------+-------+-------+--------------+---+----+
| ERROR |  METHOD_COUNT  |   -   | SUBCH |    METHOD    | - | NI |
+-------+----------------+-------+-------+--------------+---+----+
 DMA_CTL 3230h: P page table present, L linear
  31 30      18 17    16 15   14  13  12 11         2 1   0
+---+----------+--------+-------+---+---+------------+-----+
| V |    -     | TARGET |   -   | L | P |   ADJUST   |  -  |
+---+----------+--------+-------+---+---+------------+-----+
```

Drivers write DMA_FETCH as `000F0078h` (TRIG 128 bytes, SIZE 32 bytes,
MAX_REQS 15; nvidiafb and nouveau's reset code) or `00086078h` (TRIG 128 bytes,
SIZE 128 bytes, MAX_REQS 8; nouveau's channel records). NVIDIA's drivers write
the same two values: `000F0078h` on Windows 98 and at XP start-up,
`00086078h` in XP channel records. Both keep MAX_REQS within [19:16]; bit 20 is
never written. Nouveau clears DMA_CTL bit 31 itself after it loads a channel's
DMA_INSTANCE.

### CACHE1 pull side

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `3250h` | PULL0 | RW | ? | Bit 0 ACCESS: the puller runs. Bit 4 HASH_FAILED: the last RAMHT lookup missed. Bit 8 DEVICE_SOFTWARE: the trapped method is for the software engine. Bit 12 HASH_BUSY: a lookup is in progress. A trap sets bit 4 (`10h`, missing handle) or bit 8 (`100h`, software engine). |
| `3254h` | PULL1 | RW | ? | [3:0] ENGINE: the engine of the last method pulled. |
| `3258h` | HASH | RW | ? | [15:0] INSTANCE, bit 16 VALID: the result of the last RAMHT lookup. Software reads the instance here when it emulates methods `0180h`–`01FCh` and writes 0 to drop a stale result. |
| `3270h` | GET | RW | ? | CACHE1 consumer pointer in bytes, four per slot. The puller takes slot GET / 4, whose METHOD is at `3800h + 2*GET`. |
| `3280h` | ENGINE | RW | ? | Bits [4n+3:4n]: engine bound to subchannel n (0 software, 1 PGRAPH). |

```text
 PULL0 3250h: A access, HF hash failed, DS device software, HB hash busy
 31        13  12  11  9  8   7   5  4   3   1  0
+------------+----+-----+----+-----+----+-----+---+
|     -      | HB |  -  | DS |  -  | HF |  -  | A |
+------------+----+-----+----+-----+----+-----+---+
```

### CACHE1 entries

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `3800h + 8*i` | METHOD[i] | RW | ? | Slot i, 0–127. Bit 0 NONINC (the entry came from a non-incrementing command), [12:2] method, [15:13] subchannel. |
| `3804h + 8*i` | DATA[i] | RW | ? | Slot i parameter. |

```text
 CACHE1 METHOD[i] and CACHE0 METHOD
 31          16 15        13 12             2  1   0
+--------------+------------+----------------+---+----+
|      -       | subchannel |     method     | - | NI |
+--------------+------------+----------------+---+----+
```

The envytools database gives 256 slots at `3800h`–`3FFFh` and says the cache
holds 128 physically: the upper 128 alias the lower ones. Its comment explains
that this lets GET and PUT express both an empty ring and a full one. NVIDIA's
runout replay also wraps PUT with mask `3FCh`, that is over 256 slot
addresses. Writing a
slot directly does not consume or add an entry; software can replace a trapped
entry this way before it restarts the puller. The channel number is not stored
per entry: CACHE1 holds entries of the PUSH1 channel only.

A full ring can have GET and PUT on the same slot. Software trap recovery can
produce one (see [Software trap recovery](#software-trap-recovery)): the driver
advances GET past the trapped slot, the pusher refills it, and the driver then
rewinds GET onto PUT. The ring must then read as full, not empty.

## USER area

Each channel c has a 64 KiB window at MMIO `800000h + c*10000h`, so the USER
area spans `800000h`–`9FFFFFh`. A window holds eight 8 KiB subchannel windows
at stride `2000h`. All accesses must be aligned DWORDs; NV1 and NV3 divert a
partial write to RAMRO as an invalid access.

```text
 USER address
 31    24 23   21 20       16 15   13 12                 0
+--------+-------+-----------+-------+--------------------+
|   -    |  100  |  channel  | subch |  offset in window  |
+--------+-------+-----------+-------+--------------------+
```

| Offset in subchannel window | Name | Access | Meaning |
| --- | --- | --- | --- |
| `0000h` | method `0000h` | W | PIO: bind the handle written on this subchannel. |
| `0004h`–`000Ch` | — | — | Reserved. NV1 and NV3 divert a write here to RAMRO as a reserved access. |
| `0010h` | FREE | R | PIO credit: how many bytes of method writes CACHE1 will accept now, four per entry. |
| `0014h`–`003Ch` | — | — | Reserved. |
| `0040h` | DMA_PUT | W | DMA channel: byte offset in the pushbuffer object just past the last valid word. Writing it marks the channel pending and starts fetching. The envytools channel-area description lists it as readable too. |
| `0044h` | DMA_GET | R | DMA channel: byte offset of the next word the pusher reads. |
| `0048h` | REF | R | The channel's reference counter, set by method `0050h`. |
| `004Ch`–`00FCh` | — | — | Reserved. |
| `0100h`–`1FFCh` | methods | W | PIO: method of the object bound to this subchannel. |

DMA_PUT, DMA_GET and REF appear in every subchannel window; drivers use
subchannel 0's. For the channel that owns CACHE1 they are the CACHE1 registers
`3240h`, `3244h` and `3248h`. For any other channel they live in its RAMFC
record. Example: channel 2, subchannel 3, method `0304h` is MMIO `826304h`;
channel 1's DMA GET is MMIO `810044h`.

## Structures

### Instance memory

PRAMIN is a 1 MiB window at MMIO `700000h`–`7FFFFFh` onto the top of VRAM; the
[bus page](nvidia-nv15-bus.md) gives the exact mapping. Every in-memory
structure that PFIFO reads, except pushbuffers and the memory behind DMA
objects, lives in PRAMIN. Hardware names a structure in one of two ways:

- An instance number, which is the PRAMIN byte offset divided by 16. Instance
  `i` starts at PRAMIN `i << 4`. Instance numbers are 16 bits, so any 16-byte
  block of the 1 MiB window can hold an object. RAMHT contexts, DMA_INSTANCE
  `322Ch` and HASH `3258h` hold instance numbers.
- A table base in a configuration register. The register widths keep the
  bases of RAMHT, RAMFC and RAMRO below PRAMIN `20000h`.

Lay out tables and objects at disjoint byte offsets, in any order.

```text
 MMIO 700000h  PRAMIN
 +--------------------------+
 | RAMHT    2210h           |  base (reg & 01F0h) << 8, 8-byte slots
 | RAMFC    2214h           |  base (reg & 01FCh) << 8, 32 bytes per channel
 | RAMRO    2218h           |  base (reg & 01FEh) << 8, 8-byte entries
 | PGRAPH object instances  |  four DWORDs each
 | DMA object instances     |  flags, inclusive limit, PTEs
 +--------------------------+
```

Three layouts from real drivers. NVIDIA's own (Detonator 45.23 on Windows 98
and XP, ForceWare 71.84 and 71.89) is the same in every version:

| Structure | NVIDIA | nouveau | rivafb and nvidiafb |
| --- | --- | --- | --- |
| Reserved | PRAMIN `0` holds `00001000h`, the instance its software objects name | PRAMIN `0`–`FFFFh`, kept for the VBIOS image | — |
| RAMHT | `10000h`, 16 KiB: `2210h = 03020100h` | `10000h`, 32 KiB: `2210h = 03030100h` | `10000h`, 4 KiB: `2210h = 03000100h` |
| RAMFC | `14000h`: `2214h = 0140h` | `18000h`: `2214h = 0180h` | `11000h`: `2214h = 0110h` |
| RAMRO | `14400h`, 512 bytes: `2218h = 0144h` | `18800h`, 512 bytes: `2218h = 0188h` | `11200h`, 512 bytes: `2218h = 0112h` |
| Objects | From `14820h` | Allocated above `18A00h` | From `11400h` (rivafb) or `12010h` (nvidiafb) |

Both small layouts use only channel 0, so their RAMRO overlapping RAMFC records
16–31 does no harm.

### RAMHT

RAMHT has 512 << SIZE slots of 8 bytes. Slot s is at RAMHT base + 8s and holds
the handle at +0 and a context word at +4.

```text
 RAMHT context word (slot +4)
  31 30   29 28       24 23     18 17    16 15                   0
+---+-------+-----------+---------+--------+----------------------+
| V |   -   |  channel  |    -    | engine |       instance       |
+---+-------+-----------+---------+--------+----------------------+
```

| Field | Meaning |
| --- | --- |
| V, bit 31 | The slot is valid. |
| channel, [28:24] | Owning channel. A handle is private to one channel; to share an object, insert one slot per channel. |
| engine, [17:16] | 0 software, 1 PGRAPH. Other values are for later chips. A DMA object's entry uses 0, as nouveau writes it: the puller reads the engine only for method `0000h`, and DMA objects are named only by methods `0180h`–`01FCh`, whose translation ignores the engine (envytools). NVIDIA's drivers write only 0 and 1: 0 for DMA objects and software objects, 1 for graphics objects. |
| instance, [15:0] | Instance number of the object. |
| Other bits | Write zero. |

The hash uses n = 9 + SIZE bits. XOR the handle's n-bit chunks together,
starting at bit 0, then XOR in the channel shifted left by n − 4. The puller
probes from that slot upwards, wrapping at the end of the table, for at most
16 << SEARCH slots. A slot matches when V is set and both the channel and the
handle are equal.

```text
   method 0 on channel C with handle H:
   slot = ((C << (n - 4)) ^ each n-bit chunk of H) & ((1 << n) - 1)
                           |
         +---------------->|
         |                 v
         |   valid, channel C, handle H? --- yes ---> bind the slot's context
         |                 | no
         |                 v
         |   search length reached? -------- yes ---> CACHE error, PULL0 = 10h
         |                 | no
         |                 v
         +---- next slot, wrapping at the table end
```

| Channel | Handle | SIZE (n) | Chunks | Channel term | Slot | Slot address |
| --- | --- | --- | --- | --- | --- | --- |
| 0 | `80000010h` | 0 (9) | `010h`, `000h`, `000h`, `010h` | `000h` | `000h` | base + `0` |
| 0 | `80000011h` | 0 (9) | `011h`, `000h`, `000h`, `010h` | `000h` | `001h` | base + `8` |
| 0 | `00000001h` | 0 (9) | `001h` | `000h` | `001h` | base + `8` |
| 3 | `12345678h` | 3 (12) | `678h`, `345h`, `012h` | `300h` | `62Fh` | base + `3178h` |

The first two rows match the layout rivafb and nvidiafb write on NV10, with
handles `80000010h` and `80000011h` in slots 0 and 1. NVIDIA's drivers, with
SIZE 2, place every entry at the slot this formula gives or up to four slots
above it, for channels 0, 1, 2 and 30. To insert an object,
compute the slot, take the first slot within the search length whose V bit is
clear, write the handle and then the context word, as NVIDIA's drivers do. To
remove it, clear V; NVIDIA's drivers write context 0 and leave the handle,
nouveau writes handle 0 and context `00000040h`. A table with SIZE 0 is too
narrow for the channel term of channels 16–31: `C << 5` reaches bit 9, outside
the 9-bit index. The same overflow happens in NVIDIA's 16 KiB table, where
`30 << 7` reaches bit 11; its channel-30 entries sit where the formula puts
them with that bit dropped.

The first method after binding a graphics handle can require PGRAPH context
service if the active context belongs to a different channel.

### RAMFC

RAMFC has one 32-byte record per channel at RAMFC base + 32 × channel. It holds
the channel's pusher and puller state while another channel owns CACHE1. The
CACHE1 entries themselves are not saved, so a channel can only be switched out
when CACHE1 is empty. NV10 and NV15 share this layout. NV4 has no REF word,
and later chips add larger records (RAMFC bit 16, LARGE, from NV1A on).

| Offset | Field | Register | Contents |
| --- | --- | --- | --- |
| `+00h` | PUT | `3240h` | Byte offset past published commands |
| `+04h` | GET | `3244h` | Byte offset of next word |
| `+08h` | REF | `3248h` | Last marker retired by puller |
| `+0Ch` | INSTANCE, DCOUNT | `322Ch`, `32A0h` | [15:0] pushbuffer DMA instance, [31:16] DMA_DCOUNT_SHADOW |
| `+10h` | STATE | `3228h` | In-flight method, count, packet flags and error |
| `+14h` | FETCH | `3224h` | DMA fetch parameters |
| `+18h` | ENGINE | `3280h` | One four-bit field per subchannel |
| `+1Ch` | PULL1 | `3254h` | Last pull-engine state |

A new DMA channel needs PUT and GET equal to the start offset in the
pushbuffer, the pushbuffer instance at +`0Ch`, fetch parameters at +`14h` and
zero elsewhere. Nouveau writes exactly that, and so do NVIDIA's drivers: they
zero all 32 records at start-up and later write only +`00h`, +`04h`, +`0Ch`
and +`14h` of a new channel.

### RAMRO

RAMRO is a ring of 8-byte entries between RUNOUT_GET and RUNOUT_PUT. PFIFO adds
an entry when it refuses a PIO write, and raises RUNOUT; when the ring is full
it drops the write and raises RUNOUT_OVERFLOW. The entry format below comes
from envytools' hardware test for NV1 and NV3. NV15 keeps the same registers,
but its entry format is unverified. NVIDIA's runout handler for its pre-NV40
chips (XP 71.89; Linux 71.86 `nv004595rm`) decodes word 0 the same way and
also tests bit 23, dropping such entries; see
[Handle each interrupt cause](#handle-each-interrupt-cause). `nv4ref.h` gives
RUNOUT_PUT bits 12:3 and RUNOUT_GET bits 13:3.

```text
 RAMRO entry word 0 (NV1/NV3); word 1 is the data written
 31    28 27   23 22      16 15   13 12           2 1   0
+--------+-------+----------+-------+--------------+-----+
| reason |   -   | channel  | subch |    method    |  -  |
+--------+-------+----------+-------+--------------+-----+
```

| Reason | Cause on NV1/NV3 |
| --- | --- |
| 0 | Invalid access: not a 32-bit write |
| 1 | No cache available: PUSH0 off, the channel busy in CACHE0, or a switch not allowed (REASSIGN clear, CACHE1 not empty or RAMRO not empty) |
| 2 | The channel has already run out |
| 3 | Free count overrun: CACHE1 full |
| 4 | CACHE1 full although the credit promised space |
| 5 | Reserved access: write to a reserved offset |

Bits [22:0] of word 0 are the USER address of the refused write, bits
[27:24] the inverted byte mask and bit 23 a read.

### DMA objects

A DMA object describes a window of memory that PFIFO or PGRAPH reads or writes
through logical byte offsets. The pushbuffer, notifiers and every PGRAPH DMA
binding use one.

| Offset | Contents |
| --- | --- |
| DMA+`00h` | Flags |
| DMA+`04h` | Inclusive limit: the highest valid logical offset, that is length − 1 |
| DMA+`08h` | PTE 0 |
| DMA+`0Ch`… | PTE 1, 2, … for a paged object, at stride 4 |

```text
 DMA+00h flags
 31          20 19  18 17    16 15    14  13  12 11           0
+--------------+------+--------+--------+---+---+--------------+
|    adjust    |  -   | target | access | L | P |    class     |
+--------------+------+--------+--------+---+---+--------------+
 page-table entry
 31                                    12 11         2  1   0
+----------------------------------------+------------+---+---+
|    page frame (address bits 31:12)     |     -      | W | P |
+----------------------------------------+------------+---+---+
```

| Field | Meaning |
| --- | --- |
| class, [11:0] | `02h` read object (envytools NV1_DMA_R), `03h` write object (NV1_DMA_W), `3Dh` read/write object (NV3_DMA). Envytools gives NV4–NV25 classes 8 bits, so keep [11:8] zero. |
| P, bit 12 | Page table present (nouveau's old name, with a question mark). Drivers always set it, NVIDIA's included, in every DMA object they create; no source says what the hardware does with it clear. PGRAPH caches it at the same position (`DMA_A_CONTROL`, [PGRAPH chapter](nvidia-nv15-pgraph.md#m2mf-dma-engine)). |
| L, bit 13 | Linear: PTE 0 describes the whole contiguous window. Clear means paged: one PTE per 4 KiB page. |
| access, [15:14] | 0 read/write, 1 read-only, 2 write-only (nouveau's encoding). |
| target, [17:16] | 0 local VRAM (NV5 and later). 2 PCI system memory. 3 AGP (envytools; current nouveau calls it non-snooped PCI). Nouveau's old comment names 1 tiled VRAM; it is otherwise undocumented. |
| adjust, [31:20] | Low 12 bits of the start address. |
| PTE P, bit 0 | Page present. |
| PTE W, bit 1 | Writes allowed. |
| PTE frame, [31:12] | Physical page address: a VRAM offset for target 0, a bus address for targets 2 and 3. |

Class `030h` (NV1_NULL) is the null object where a binding accepts it.
NVIDIA's drivers enter handle 0 in every channel's RAMHT, pointing at a
class `30h` object, and their Direct3D driver unbinds with handle 0 (for
example `96h:018Ch = 0` after each batch), so an implementation must let
handle 0 resolve like any other handle.
Nouveau writes a linear object's PTE 0 twice, at +`08h` and +`0Ch`; its old
comment calls the copy a terminator; NVIDIA's drivers do the same. NVIDIA's
drivers set PTE bits 0 and 1 in every PTE they write, linear and paged, VRAM,
PCI and AGP. Their Windows 98 versions copy the CPU's x86 page-table entries,
so [11:2] carry x86 flag bits (user, accessed, dirty, cache-disable), and their
XP versions can put the start address's low bits there while the same bits
are in the flags' adjust; both rely on the hardware ignoring [11:2]. The open-source drivers set P in paged tables and write 0 for
unmapped pages, but leave P clear in linear objects: nouveau
writes the frame with only bit 1 for a writable object, and nvidiafb's VRAM
pushbuffer object holds `00003002h`, `00007FFFh` and the VRAM offset with bit 1
set.

Check the inclusive logical limit before adding the adjustment. Split transfers
at physical page boundaries.

```text
 logical offset ---> offset > limit? --- yes ---> fault
                            | no
                            v
              adjusted = offset + byte adjust
          L = 1: pte = PTE 0,                off = adjusted
          L = 0: pte = PTE[adjusted >> 12],  off = adjusted & FFFh
                            |
                            v
                     pte valid? --- no ---> fault
                            | yes
                            v
              address = pte page base + off
              target 0: local VRAM; target 2 or 3: bus address,
              through the GART if it falls inside the aperture
```

The GPU puts target 2 and 3 addresses on the bus. An AGP aperture address is
translated by the host bridge's GART, not by the GPU.

Worked example. A paged PCI read/write object has adjust `234h` and limit
`1FFFh`. Its flags are `2342103Dh`: adjust `234h` << 20, target 2 << 16, P,
class `3Dh`. Adjusted offsets run from `234h` to `2233h`, so the object needs
PTE 0 to PTE 2, 20 bytes in all. With PTEs `00123003h`, `00456003h` and
`00789001h`:

| Logical offset | Adjusted | PTE | Address |
| --- | --- | --- | --- |
| `0000h` | `0234h` | 0 | `123234h` |
| `0E00h` | `1034h` | 1 | `456034h` |
| `1FFFh` | `2233h` | 2 | `789233h`, read-only page |
| `2000h` | — | — | Fault: beyond the limit |

### Graphics object instances

A PGRAPH instance's +0 supplies CTX_SWITCH word 0, with the class in bits 7:0.
+4 and +8 supply words 1 and 2, including resolved DMA state. The instance
number supplies word 3 and +C word 4. Zero unused words for a simple object.
The [PGRAPH page](nvidia-nv15-pgraph.md) documents the words.

## Pushbuffer commands

While DMA GET differs from DMA PUT, PUSH1 selects DMA mode and both PUSH0 and
DMA_PUSH bit 0 are set, the pusher reads the DWORD at GET through the
pushbuffer DMA object and advances GET by 4. Both pointers are byte offsets in
that object, so they are DWORD-aligned. Words are little-endian. A word is
either a command or one of the data words that follow a method command.

```text
 incrementing method
 31   29 28         18 17  16 15   13 12           2 1    0
+-------+-------------+------+-------+--------------+------+
|  000  |    count    |  00  | subch |    method    |  00  |
+-------+-------------+------+-------+--------------+------+
 non-incrementing method (NV10 and later)
 31   29 28         18 17  16 15   13 12           2 1    0
+-------+-------------+------+-------+--------------+------+
|  010  |    count    |  00  | subch |    method    |  00  |
+-------+-------------+------+-------+--------------+------+
 old jump
 31   29 28                                     2 1    0
+-------+----------------------------------------+------+
|  001  |       target byte offset [28:2]        |  00  |
+-------+----------------------------------------+------+
```

| Form | Test | Action |
| --- | --- | --- |
| Incrementing method | (word AND `E0030003h`) = 0 | The next count words go to method, method + 4, method + 8, … on subchannel subch. |
| Non-incrementing method | (word AND `E0030003h`) = `40000000h` | The next count words all go to the same method. |
| Old jump | (word AND `E0000003h`) = `20000000h` | GET = word AND `1FFFFFFCh`. |
| Anything else | — | INVALID_CMD. |

- count is 0–2047. With count 0 the next word is again a command.
- The pusher keeps the method, subchannel, remaining count and NI flag in
  DMA_STATE. Each data word becomes one CACHE1 entry with that subchannel,
  method and flag. If CACHE1 is full, the pusher waits.
- A data word for a method below `0100h` other than `0000h` and `0050h` raises
  INVALID_MTHD: the pusher only passes PFIFO methods that the puller knows
  (envytools' DMA pusher and puller documentation). The TNT family's puller
  knows only `0000h`, so there `0050h` raises it too.
- Every word must lie within the object's limit. Jump targets are byte offsets
  in the same object.
- 71.84, 71.89, 72.14 and Linux 71.86 give a client's DMA object a limit 100h
  bytes past the one asked; 3.68, 5.32 and 6.50 keep the limit asked (nvclass
  `notify-small`, traced). 71.89 maps the extra bytes of a push buffer with
  one more PTE, a copy of the first, so a JUMP to the buffer's end runs it
  again from its start.
- Header formula: `(count << 18) | (subchannel << 13) | method`, plus
  `40000000h` for non-incrementing. Examples: `000C2300h` sends three words to
  subchannel 1 starting at method `0300h`; `40084400h` sends two words to
  subchannel 2, method `0400h`.
- NV1A and later add a jump with low bits `01b`, a call with low bits `10b`
  and a return, `00020000h`. On NV15 these words are invalid commands.

An error stops the pusher. It sets DMA_PUSH bit 12 (SUSPENDED), records the
error in DMA_STATE [31:29] and raises DMA_PUSHER (INTR bit 12). A page fault
in the pushbuffer can instead raise DMA_PTE (INTR bit 16); see
[Open hardware checks](#open-hardware-checks).

| ERROR | Name | Cause on NV15 |
| --- | --- | --- |
| 0 | NONE | — |
| 2 | INVALID_MTHD | Data word for an unknown PFIFO method below `0100h` |
| 4 | INVALID_CMD | Command word that matches no NV15 form |
| 6 | MEM_FAULT | Failed read: GET beyond the limit, an unusable DMA object or a missing page |

Codes 1 and 3 report call and return errors on NV1A and later; code 5 is for
later chips' indirect-buffer mode.

The RMs answer a MEM_FAULT past the limit in two ways (nvclass
`pf-past-limit`, traced on NV4-NV15). 3.68, 5.32 and 6.50 write DMA_GET 4
bytes on and restart the pusher, a word per fault until GET reaches PUT: a
JUMP far past the limit faulted millions of times under 5.32. 71.84, 71.89,
72.14 and Linux 71.86.15 stop the channel.

## The puller

The puller runs while PMC enables PFIFO and PULL0 bit 0 is set. It takes the
entry at CACHE1 GET. The channel is the one in PUSH1.

| Method | Puller action |
| --- | --- |
| `0000h` | Look up the channel and data in RAMHT and store the result in HASH. Engine 1: set the subchannel's ENGINE nibble and PULL1 to 1 and send method `0000h` with the instance to PGRAPH. Engine 0: trap with PULL0 DEVICE_SOFTWARE. Miss: trap with PULL0 HASH_FAILED. |
| `0050h` | REF = data. The entry retires. |
| `0180h`–`01FCh` | Look up the data in RAMHT and replace it with the instance, whatever the entry's engine; a miss traps with HASH_FAILED. Then dispatch as below, by the subchannel's ENGINE nibble. |
| `0100h`–`017Ch`, `0200h`–`1FFCh` | ENGINE nibble 1: send to PGRAPH. ENGINE nibble 0: trap with DEVICE_SOFTWARE. |

A trap sets INTR bit 0 (CACHE_ERROR) and the PULL0 status bit and stops the
puller until the driver restarts it. The entry stays at GET with its METHOD and
DATA intact. PGRAPH retires an entry when it accepts the method: GET advances by 4.
When PGRAPH cannot take the method, because it is busy, waits for a flip or
needs a context switch, the entry stays at GET and is offered again.

Envytools describes two waits, unverified on any chip: before writing REF the
puller waits until the engine it last used has finished this channel's work,
and when the engine changes between methods it waits for the previous engine.

### Software objects

A software object has engine 0 in its RAMHT context. Binding it traps with
DEVICE_SOFTWARE, and the hardware does not update the subchannel's ENGINE
nibble. The driver records the software class for that subchannel, clears the
nibble, advances GET and restarts the puller. Later methods on the subchannel
then trap with DEVICE_SOFTWARE as well. For methods `0180h`–`01FCh` the driver
reads the looked-up instance from HASH `3258h`. Nouveau uses this mechanism for
its software class, and envytools notes that drivers can use it to report
invalid use.

NVIDIA's drivers use it too. They bind their software object on subchannel 7
with context `80000000h | C << 24`: engine 0 and instance 0. Their CACHE_ERROR
handler (XP 71.89 by static analysis, the same register sequence in the
Windows 98 45.23 traces) runs a DEVICE_SOFTWARE trap only when PULL1 [3:0]
equals the trapped subchannel's ENGINE nibble. It writes PULL0 = 0, HASH = 0
and INTR = 1, clears the subchannel's ENGINE nibble after a software bind,
writes GET + 4, HASH = 0 again and PULL0 = 1. It resolves handles itself,
never reads HASH and leaves the pusher running.

The RMs' software classes answer by version. 3.68, 5.32 and 6.50 record an
armed notifier only for `0100h` and methods from `0200h`; 29.57 and the 71.x
RMs record every method but `0104h` and `0180h`. 6.50's `67h` answers
`0220h` and `0334h` with `0114h`. 71.86 takes `0220h` after a SET_DAC but
panics the kernel on one sent before any mode set
([nvidia-linux-drivers.md](nvidia-linux-drivers.md)). Where 29.57
(`class067*`, `class07A*`) takes the 71.84 client's words, Win98 3.68
answers SET_IMAGE (`0300h`) with `0800h`, and 3.68 and 5.32 answer SET_DAC's
second word (`0344h`) with `2000h` (2D matrix runs; their handlers are
unnamed in the decompiles).

A `7Ah` SET_CONTEXT_DMA_NOTIFIES (`0180h`) sent right after a kick, while
the buffer is the hardware's, is refused by the 71.x RMs: a GET_OFFSET
after it writes its record through the DMA bound before. The RMs before
them take it, and the record goes to the DMA it named. 29.57's
`class07ASetNotifyCtxDma` refuses only while a NOTIFY is pending, and
`class07aMethod_NV10` only while a buffer's State is set, which only class
`47h`'s stop sets. 6.50's two handlers are the same, and an XP 6.50 trace
shows `0180h` trapped with the second DMA's context and the record there;
3.68 and 5.32 leave no record in the DMA bound before either.

## Channels and switching

CHANNEL_MODE gives each channel's mode. PUSH1 names the channel that owns
CACHE1 and repeats its mode in bit 8.

- A PIO channel feeds CACHE1 directly when it owns it. A write from another
  PIO channel needs a switch: on NV1 and NV3, PFIFO switches when REASSIGN is
  set, CACHE1 is empty and RAMRO is empty, and diverts the write to RAMRO
  otherwise.
- A DMA channel becomes pending when software writes its DMA PUT. The switcher
  gives CACHE1 to pending channels while REASSIGN is set. CACHE1 must be empty
  first, because pre-NV40 chips cannot save its entries. By their names, the
  timeslice registers bound how long a channel keeps CACHE1.
- A switch saves the eight RAMFC words of the old channel, loads those of the
  new one, sets PUSH1 and makes the pusher reload its DMA object copy.
- PGRAPH keeps its own per-channel context. The first PGRAPH method from a
  different channel raises PGRAPH's context-switch interrupt; see the
  [PGRAPH page](nvidia-nv15-pgraph.md).

NVIDIA's drivers depend on the switcher. They keep up to four DMA channels
busy at once (30, 0, 1 and 2) with REASSIGN set. They load only their first
channel by hand (30 on Windows 98, 0 on XP): PUSH1 with the DMA bit clear,
then set, then the CACHE1 registers.
Every later channel starts with REASSIGN clear, a RAMFC record and its
CHANNEL_MODE bit, then REASSIGN set; the drivers never write PUSH1 to switch.
These channels use different pushbuffer objects and the drivers do not touch
DMA_CTL around switches, so a switch must make the pusher reload its DMA
object copy. Like nouveau, they never use channel 31 and park PUSH1 on it
(`1Fh`) when they unload a channel.

```text
 CACHE1 empty and REASSIGN = 1? --------------- no ----> keep the channel
            | yes
            v
 another channel pending: DMA PUT written,
 or a PIO write for another channel? ------------ no ----> keep the channel
            | yes
            v
 RAMFC[old] <- 3240h, 3244h, 3248h, 322Ch/32A0h, 3228h, 3224h, 3280h, 3254h
 3240h ... 3254h <- RAMFC[new]
 PUSH1 3204h = DMA mode << 8 | new channel
 pusher reloads its DMA object copy (DMA_CTL, DMA_LIMIT)
```

Nouveau stops a channel by hand. It clears CACHES, and if the channel owns
CACHE1 it clears DMA_PUSH bit 0, PUSH0 and PULL0 bit 0, saves the eight RAMFC
words and zeroes them in the registers. It then sets CACHE1 GET and PUT to 0,
parks PUSH1 on the highest channel number with the DMA bit clear and turns
PUSH0 and PULL0 back on. Nouveau never allocates the highest channel; its
comment says the hardware reserves it as an invalid-channel marker. Older
nouveau loads a channel the other way round: PUSH1 = `100h` | channel, the
RAMFC words into the registers, CACHE1 GET = PUT = 0, DMA_PUSH = 1 and DMA_CTL
bit 31 cleared.

```text
 driver                                    PFIFO
 ------                                    -----
 2500h = 0 ------------------------------> no automatic switch
 3220h bit 0 = 0, 3200h = 0,
   3250h bit 0 = 0 ----------------------> pusher, CACHE1 and puller stopped
 read 3240h ... 3254h into RAMFC[old] ---> state saved
 write RAMFC[new] into 3240h ... 3254h --> state loaded
 3204h = 100h | new, 3270h = 3210h = 0 --> new channel owns CACHE1
 3230h bit 31 = 0 -----------------------> DMA object reloaded, bit 31 set
 3220h = 1, 3200h = 1, 3250h = 1 --------> running
 2500h = 1 ------------------------------> automatic switching again
```

NVIDIA's resource managers from 29.57 on switch by hand when they free a
client whose channel still holds commands (`RmFreeClient`, `RmIdleClient`,
`nvHalFifoIdleChannel_NV04`/`_NV10`, then `nvHalFifoContextSwitch_NV04`/`_NV10`).
Traced on 71.89 (NV10) and the same on 29.57 (NV4), 71.84 and 72.14 (NV5)
and 71.86 for Linux (NV15): `2500h` = 0, PUSH0 = 0, DMA_PUSH = `100h`, PULL0
= 0; the old channel's RAMFC words saved; PUSH1 = `1Fh`; the new channel's
words loaded (DMA_PUT, DMA_GET, DMA_INSTANCE, ...); PUSH1 = channel, then
`100h` | channel; DMA_CTL read, written `21000h`, then polled for bit 31 with
the pusher still off. 29.57 polls with no bound. The 71.xx managers give up
after 200,000 reads and turn DMA_PUSH, PULL0 and PUSH0 back on. The copy
must therefore reload without the pusher.

## Interrupts

PFIFO raises its interrupt line, PMC_INTR bit 8, while INTR AND INTR_EN is
nonzero. The [bus page](nvidia-nv15-bus.md) shows how PMC turns that into
INTA. Write the handled bits back to INTR to acknowledge them; PMC bit 8 drops
once no enabled bit remains.

| Bit | Name | Raised when | Read | Recover |
| --- | --- | --- | --- | --- |
| 0 | CACHE_ERROR | The puller trapped: RAMHT miss or software engine | PULL0, HASH, PUSH1, GET, METHOD and DATA at `3800h + 2*GET`, DEBUG_0 | Handle or report the method, then skip or replace the entry |
| 4 | RUNOUT | A PIO write went to RAMRO | RUNOUT_STATUS, RUNOUT_GET, RUNOUT_PUT, RAMRO | Process entries from GET to PUT, then RUNOUT_GET = RUNOUT_PUT |
| 8 | RUNOUT_OVERFLOW | RAMRO was full and a write was lost | As RUNOUT | As RUNOUT; the lost write cannot be recovered |
| 12 | DMA_PUSHER | The pusher hit an error | DMA_GET, DMA_PUT, DMA_PUSH, DMA_STATE, shadows | Skip or repair the stream, then restart the pusher |
| 16 | DMA_PTE | A pushbuffer page-table entry failed | DMA_GET, DMA_INSTANCE, DMA_TLB_PTE | Fix the page table, then restart the pusher |

The cause list is complete for NV15. Bits 20 (SEMAPHORE) and 24
(ACQUIRE_TIMEOUT) appear from NV1A on.

## Programming sequences

### Create a channel from reset

Bring up one channel and add scheduling once that path works. Keep push
and pull off while programming tables. Skip the steps marked DMA for PIO.

```text
 driver                                 PFIFO                  PGRAPH
 ------                                 -----                  ------
 PCI memory decode and bus mastering
 PMC 0200h bits 8 and 12 -------------> enabled -------------> enabled
 W1C old causes ----------------------> 2100h ---------------> causes clear
 RAMHT, RAMFC, instances -------------> 2210h, 2214h, 2218h
 2504h bit: set DMA, clear PIO -------> channel mode
 PUSH1 3204h: 100h DMA, 0 PIO --------> channel 0 selected
 DMA: instance 322Ch, program 3224h,
   zero 3228h, 3240h, 3244h, 3248h ---> pusher reset
 CACHE1 PUT and GET = 0 --------------> ring empty
 400148h channel/subchannel 0,
   set 400144h[16], 400720h[0] ------------------------------> context ready
 PUSH0, PULL0, DMA_PUSH (DMA) bit 0 --> running
 object binding, then methods --------> puller --------------> methods run
```

Concrete values for DMA channel 0, following nvidiafb's NV10 setup with the
gaps filled from nouveau:

| Step | Write | Value | Purpose |
| --- | --- | --- | --- |
| 1 | PMC `0200h` bit 8 | 0, then 1 | Reset PFIFO |
| 2 | `2500h` | 0 | No automatic switches during setup |
| 3 | `3200h`, `3250h`, `3220h` | 0 | Stop CACHE1 push, pull and DMA fetch |
| 4 | `3000h`, `3050h` | 0 | CACHE0 idle |
| 5 | `2210h` | `03000100h` | RAMHT at `10000h`, 4 KiB, search 128 |
| 6 | `2214h` | `00000110h` | RAMFC at `11000h` |
| 7 | `2218h` | `00000112h` | RAMRO at `11200h`, 512 bytes |
| 8 | PRAMIN | objects, DMA objects, RAMHT slots | See [Bind an object](#bind-an-object) |
| 9 | `250Ch` | `0000FFFFh` | Channels 0–15 in size class "512" |
| 10 | `2100h` | `FFFFFFFFh` | Clear stale causes |
| 11 | `2140h` | `00011111h` | Enable all five causes; nvidiafb writes 0 and polls instead |
| 12 | `2504h` | `00000001h` | Channel 0 is DMA |
| 13 | `3204h` | `00000100h` | Channel 0 owns CACHE1 in DMA mode |
| 14 | `322Ch` | pushbuffer instance | Pushbuffer DMA object |
| 15 | `3224h` | `000F0078h` | Fetch parameters |
| 16 | `3228h`, `3240h`, `3244h`, `3248h` | 0 | Decoder idle, PUT = GET = 0, REF = 0 |
| 17 | `3210h`, `3270h`, `3230h`, `3280h` | 0 | CACHE1 empty, DMA object reloaded, no engines bound |
| 18 | `3258h` | 0 (nouveau) or `0000FFFFh` (nvidiafb, rivafb) | No valid lookup result |
| 19 | `3054h`, `3254h` | 1 | Last engine PGRAPH, as rivafb and nvidiafb write |
| 20 | `3220h`, `3200h`, `3250h` | 1 | Start fetch, push and pull |
| 21 | `2500h` | 1 | Allow automatic switches |

For PIO channel 0, rivafb writes `2500h`, `3200h`, `3250h`, `3204h`, `322Ch`,
`3000h` and `3050h` = 0, the three table registers as above, `250Ch` and
`3258h` = `0000FFFFh`, `2140h` = 0, `2100h` = `FFFFFFFFh`, then `3054h`,
`3200h`, `3250h`, `3254h` and `2500h` = 1. It writes neither `2504h` nor the
DMA registers. Set up PGRAPH before the first graphics method; see the
[PGRAPH page](nvidia-nv15-pgraph.md).

NVIDIA's drivers follow the same order with their own layout (see
[Instance memory](#instance-memory)) and these differences: `2040h` = `FFh`,
`2044h` = `0101FFFFh`, `204Ch` = `001FFFFFh`, `250Ch`, `3254h` and `3258h` = 0,
no write to `3054h`, PUSH1 parked on `1Fh` until the first channel, and
`2100h` = `FFFFFFFFh`, `2140h` = `00011111h` last. They then load their first
DMA channel as in the table above: channel 30 with PUSH1 = `1Eh` before
`11Eh` and DMA_FETCH `000F0078h` on Windows 98, channel 0 with PUSH1 = 0
before `100h` and DMA_FETCH `00086078h` on XP.

### Bind an object

```text
 driver                     PRAMIN               PFIFO                PGRAPH
 ------                     ------               -----                ------
 write the object words --> instance I
 hash channel and handle,
   find a clear V bit ----> RAMHT slot s
 handle, then context ----> slot s = H, ctx
 method 0000h, data H -------------------------> CACHE1 entry
                                                 RAMHT lookup, hit
                                                 ENGINE[subc] = 1 --> bind I
 later methods on subc ------------------------> to PGRAPH ---------> execute
```

The context word for a PGRAPH object on channel C with instance I is
`80000000h | C << 24 | 1 << 16 | I`. Example: channel 0, instance `1400h` gives
`80011400h`. A DMA object's context word has engine 0:
`80000000h | C << 24 | I`, so instance `1401h` on channel 0 gives `80001401h`.

### PIO

Write DWORD methods at `800000h + channel*10000h + subchannel*2000h + method`.
Read available FIFO bytes at method `0010h` in the channel window and
reserve four bytes per method write. Method 0 binds a handle. PIO needs no
pushbuffer. Use the drawing class's idle method where available, or a
completion notifier when memory must be visible to a reader.

The channel's bit in CHANNEL_MODE must be clear. Writing to the window of a
channel that does not own CACHE1 makes PFIFO switch channels, which needs
REASSIGN and an empty CACHE1.

```text
 CPU                                   PFIFO
 ---                                   -----
 read USER +10h (FREE) <-------------- credit in bytes
 credit / 4 = entries
 write USER +0000h = handle ---------> CACHE1 entry, the puller binds
 write USER +method = data ----------> CACHE1 entry, the puller sends it
 one entry used per write; at zero,
   read FREE again <------------------ credit returns as entries retire
```

### Submit by DMA

The pushbuffer is a ring inside one DMA object. Keep a software copy of PUT and
follow envytools' recipe:

```text
 CPU                                         PFIFO pusher
 ---                                         ------------
 room = bytes from PUT to the ring end
 room too small for the commands and a jump:
   write 20000000h (jump to 0) at PUT,
   then continue at offset 0
 read USER +44h until GET is outside the
   range about to be written <-------------- GET
 write the commands, ordering barrier
 USER +40h = new PUT ----------------------> fetch from GET up to PUT
```

GET only says how far the pusher has read. Completion needs REF or a PGRAPH
notifier.

### DMA packets and a worked control example

```text
 +--------+-------------+-------+------------+-------------+-----+
 | opcode | DWORD count |   0   | subchannel |   method    |  0  |
 | 31:29  |    28:18    | 17:16 |   15:13    |    12:2     | 1:0 |
 +--------+-------------+-------+------------+-------------+-----+
 header = (count << 18) | (subchannel << 13) | method
          | bit 30 if repeating the same method
 followed by exactly count DWORDs
 incrementing   method, method+4, method+8, ...
 repeated       method, method,   method,   ...
 old jump       20000000h | aligned byte offset (bits 28:2)
```

An incrementing header with count 1 and method 0 binds a handle. For a
controlled test, use channel 0, subchannel 0, RAMHT value `0100h` (base
`10000h`) and insert handle 1 at slot 1. Use instance `1400h` for a class `62h`
object, so the RAMHT context DWORD is `80011400h` and PRAMIN byte offset
`14000h` starts with `00000062h`. Use RAMFC register `0120h` and a separate
DMA instance `1401h`. For a pushbuffer in the physical RAM page at `9000h`,
its DWORDs are flags `00023002h`, limit `0000000Fh` and PTE `00009001h`. This
example uses `3224h=0` and no channel reassignment.

| PRAMIN | Value | Meaning |
| --- | --- | --- |
| `10008h` | `00000001h` | RAMHT slot 1: handle 1 |
| `1000Ch` | `80011400h` | Valid, channel 0, PGRAPH, instance `1400h` |
| `14000h` | `00000062h` | Class `62h` object, other words zero |
| `14010h` | `00023002h` | Class `02h`, P, linear, target PCI, adjust 0 |
| `14014h` | `0000000Fh` | Limit: 16 bytes |
| `14018h` | `00009001h` | PTE 0: page `9000h`, present, read-only |

The pushbuffer holds `00040000h` (one word to subchannel 0, method 0),
`00000001h` (the handle), `00040050h` (one word to the PFIFO REF method) and
`CAFEBABEh` (the completion marker). USER+`40h` is DMA PUT, +`44h` GET and
+`48h` REF. Publish with the CPU's required ordering barrier, then write PUT.
GET means input fetched and REF means the puller reached the marker. For
completed pixels, use the engine's synchronization or notifier.

```text
 CPU                               PFIFO                         PGRAPH
 ---                               -----                         ------
 write 16 bytes at 9000h, barrier
 USER+40h = 10h (PUT) -----------> pusher fetches 00h-0Ch
                                   method 0, handle 1
                                   RAMHT slot 1 -> 1400h ------> class 62h
                                   method 0050h: REF = CAFEBABEh
 poll USER+44h, USER+48h <-------- 10h, CAFEBABEh
```

### Wait on REF

REF is a 32-bit counter per channel. Number the batches, end each with a
`0050h` method carrying the batch number and compare with a signed difference
so that the counter can wrap.

```text
 CPU                                   PFIFO
 ---                                   -----
 n = n + 1
 append 00040050h, n; write PUT -----> fetch, queue, pull
                                       REF = n when 0050h is pulled
 poll USER +48h <--------------------- REF
 done when (int32)(REF - n) >= 0
```

### Handle each interrupt cause

```text
 PMC_INTR bit 8
        |
        v
 stat = 2100h & 2140h; save 2500h, then 2500h = 0
        |
        +-- bit 0 CACHE_ERROR ----> software method or report, then skip it
        +-- bit 12 DMA_PUSHER ----> skip or repair the stream, restart
        +-- bit 16 DMA_PTE -------> repair the page table, restart
        +-- bit 4, bit 8 RUNOUT --> drain RAMRO
        |
        v
 W1C the handled bits in 2100h; restore 2500h
```

Nouveau's CACHE_ERROR handler, in order:

| Step | Access | Purpose |
| --- | --- | --- |
| 1 | Read `3204h` [4:0], `3270h`, `3250h` | Channel, GET, cause |
| 2 | Read `3800h + 2*GET`, `3804h + 2*GET` | Trapped method and data |
| 3 | Run the method if PULL0 bit 8 is set and it belongs to a software object | Software method |
| 4 | `3220h` = 0 | Hold the pusher |
| 5 | `2100h` = 1 | Acknowledge |
| 6 | `3200h` bit 0 = 0, `3270h` = GET + 4, `3200h` bit 0 = 1 | Skip the entry |
| 7 | `3258h` = 0 | Drop the lookup result |
| 8 | `3220h` bit 0 = 1, `3250h` = 1 | Restart pusher and puller |

NVIDIA's resource managers run the RM's own classes this way, for example
`67h` (LUT, cursor and DAC) and `7Ah` (overlay). The method goes to the
class's handler (29.57 `classSoftwareMethod`), and `notifyMethodComplete`
then writes the notifier that `0104h` armed. `180h` takes a notifier DMA of
at least 90h bytes for `67h` (`class046SetNotifyCtxDma`) and 30h for `7Ah`
(`class07ASetNotifyCtxDma`). A smaller DMA, such as a 20h-byte one, is
refused with status 2000h, and no notifier follows. Which methods complete
an armed notifier differs by RM: 3.68, 5.32 and 6.50 (Win9x `nvcore`, W2K
`nv4_mini`, unnamed functions) complete it only for `0100h` and methods
from `0200h`, so `7Ah:0120h` STOP_OVERLAY and `67h`'s stops below `0200h`
write none and the notifier stays armed for the next such method; 29.57
(`notifyMethodComplete`) and Linux 71.86 (`_nv002903rm`) complete every
method but `0104h` and `0180h`. The 71.x RMs write that
notifier only through the context DMA's kernel mapping: Linux 71.86's
`_nv002906rm` asks the DMA engine's `_nv005266rm` for it and writes nothing
when that fails. A context DMA on a client's frame-buffer memory (class
`40h`) has no kernel mapping, so 71.84, 71.89 and 71.86 never complete a
`67h` or `7Ah` notifier there. 3.68, 5.32 and 6.50 do. XP 71.89 maps a
context DMA over a client's system memory only when its flags ask (bit 20,
NVOS03 MAPPING_KERNEL), as NVIDIA's X driver asks for its notifier DMAs
(71.86 `nvidia_drv`, flags `100002h`); Win98 71.84 and Linux 71.86 complete
these notifiers in system memory without it. The class programs keep them
in system memory, and on XP ask for the mapping. XP 6.50 refuses the bit
(status 5, on NV4 to NV15), so there they ask without it.

Nouveau's DMA_PUSHER handler reads DMA_GET, DMA_PUT, DMA_PUSH and DMA_STATE,
discards the rest of the stream with DMA_GET = DMA_PUT when they differ, then
writes DMA_STATE = 0, DMA_PUSH = 1 and acknowledges INTR bit 12. To resume
instead of discarding, repair the word at GET and keep DMA_STATE [28:0], so
that a partly processed method command continues, then clear [31:29] and write
DMA_PUSH = 1. Recover from DMA_PTE the same way after fixing the page table.
Resuming in place is untested on hardware.

NVIDIA's DMA_PUSHER handler (Windows 98 45.23 traces, XP 71.89 by static
analysis) writes an error marker (`DEADCAFEh`) into its own area of instance
memory, acknowledges INTR bit 12, writes DMA_STATE = 0 and logs DMA_STATE and
the three shadow registers. It leaves GET alone in the
traced run; one branch of the XP handler skips a word (DMA_GET + 4 when GET
differs from PUT), which assumes GET still points at the faulting word. It
then waits for DMA_PUSH bit 4 to clear and sets bit 0 by read-modify-write,
without writing bit 12. The client then destroys the channel, and bit 12 is
next cleared when the driver writes DMA_PUSH = 0 while reloading channels.

NVIDIA's runout handler (XP 71.89, the code shared by its pre-NV40 chips)
clears REASSIGN and PUSH0 and stops the pusher. If CACHE1 is not empty or the
pusher is busy, it sets PULL0 = 1 and retries later. Otherwise it writes
PULL0 = 0 and CACHE1 PUT = GET = 0 and walks the entries from RUNOUT_GET to
RUNOUT_PUT. It drops entries with bit 23 set, reason 0 or 5, or a channel
above 15 or missing from its channel mask. It replays the rest: it switches
CACHE1 to the entry's channel if needed, writes METHOD = subchannel << 13 |
word 0 [12:0] and DATA = word 1 at slot PUT / 4, and sets PUT = (PUT + 4) AND
`3FCh`. It advances RUNOUT_GET by 8 within the RAMRO size, acknowledges bit 4
once RUNOUT_STATUS reads empty, and restores the pusher and PUSH0. NVIDIA's
drivers use DMA channels only, so this path is not exercised in practice.

### Faults and retirement

| Event | Result |
| --- | --- |
| Fetch failure | DMA_PUSH suspended, STATE error, PFIFO interrupt |
| RAMHT lookup miss | CACHE error, PULL0 reports a missing handle |
| Software engine | CACHE error, METHOD and DATA remain at GET |
| PGRAPH context miss | PGRAPH context-switch interrupt, ACCESS clears, the entry stays queued. Restore the requested channel, acknowledge PGRAPH `400100h` and re-enable graph access. |
| Flip wait or busy | PGRAPH returns wait, the entry stays queued for retry |
| Success | CACHE1 GET advances |

STATE bits 31:29 give the error class. Code 4 is an invalid command. Code 6
is a memory fault: a bad descriptor, out-of-bounds read or missing PTE. Use
the interrupt cause to tell a DMA error from a PTE fault, fix the descriptor
or stream, and clear the suspended and error state before resuming. The
faulting offset stays at GET until the driver retries or skips it.

### Software trap recovery

A software-engine method traps with its METHOD and DATA at
`3800h + 2*CACHE_GET`. The driver can handle it in software and then replace
the trapped slot with method `0050h` and the current REF. If the pusher
refilled the freed slot, the restored GET equals PUT and the ring is full.
The replacement and the entries behind it must survive.

```text
 driver                             CACHE1 and puller          DMA pusher
 ------                             -----------------          ----------
 CACHE error interrupt <----------- software method at GET
 read METHOD, DATA at 3800h + 2*GET
 advance GET (3270h) -------------> slot freed
 handle the method in software      freed slot may refill <--- fetch
 stop the pusher --------------------------------------------> stopped
 rewind GET (3270h) --------------> GET at trapped slot
 write METHOD 0050h, DATA REF ----> entry not consumed
 W1C 2100h bit 0, resume puller --> 0050h retires
 resume the pusher ------------------------------------------> running
```

### Notifiers

Bind a writable DMA object at class method `0180h`, arm `0104h=0` for polling
or `1` for interrupt, then submit a subsequent method. A NOP at `0100h` can
trigger completion. The 16-byte record has time in bytes 0–7 and status in
bytes 14–15. Initialize status to the driver's pending sentinel and expect
zero for success. An interrupt request raises PGRAPH NOTIFY. Keep the DMA
record mapped and writable through retirement. The
[PGRAPH page](nvidia-nv15-pgraph.md) documents notifiers in full.

## Verify

The [firmware runner](../../tests/video/nv4_bios_smoke.py) boots the real
VBIOS with a small test program from the
[probe assembly](../../tests/video/nv4_bios_smoke.asm). Run it from the
repository root with `--nv15` and one probe:

```sh
python3 tests/video/nv4_bios_smoke.py --nv15 --fifo-ref \
    --emulator /path/to/86Box-headless --roms /path/to/roms \
    --vbios /path/to/asus-v7700-tvr.rom
```

| Probe | Checks |
| --- | --- |
| `--pio` | PIO admits commands on an idle channel and returns byte credits as they retire |
| `--fifo` | PCI DMA fetch, an old jump and a fault on a missing PTE |
| `--fifo-adjust` | Fetch through a DMA object adjustment |
| `--fifo-vram` | Fetch one method from a VRAM pushbuffer |
| `--fifo-dma-context` | DMA_CTL after a fetch and its invalidation on an instance change |
| `--fifo-empty-context` | DMA object load with an empty pushbuffer |
| `--fifo-noninc` | A non-incrementing command queues two words at one method |
| `--fifo-ref` | Method `0050h` sets REF |
| `--fifo-post` | A software trap after a posted USER DMA PUT |
| `--fifo-reset` | Clearing PMC bit 8 discards queued methods |
| `--ramfc` | USER PUT schedules an inactive channel through RAMFC |
| `--cache-error`, `--cache-method` | Software-object traps and their METHOD and DATA |
| `--cache-pull-engine` | PULL1 on traps, the replacement method and the GET rewind after a refill |
| `--pfifo-reset-ready` | Timing-field masks and DMA_CTL VALID after reset |

The worked control example above runs as a scratch probe; the
[validation page](nvidia-nv15-validation.md) records its result.

## Model choices

- Write masks: `2140h` `00011111h`, FETCH `3224h` `000FE0F8h`, RAMFC `2214h`
  `01FCh`, RAMRO `2218h` `000101FEh`. `3280h` keeps bit 0 of each nibble for
  graphics-engine binding. DELAY keeps bits 9:0, `2044h/2048h` bits 16:0 and
  24, and `204Ch` reads back the written 18-bit value. `2080h` bit 4 is set
  while a CACHE1 error is pending, bit 0 while a CACHE0 one is. After reset, `3230h` bit 31 reads set with
  the pusher stopped.
- Further masks: RAMHT `2210h` `030301F0h`, PUSH1 `0000011Fh`, DMA_PUSH
  `00001001h`, DMA_STATE `FFFCFFFDh`, DMA_INSTANCE `FFFFh`, HASH `1FFFFh`,
  PULL1 bit 0 only, METHOD slots `FFFDh`. Writes to `3240h`, `3244h` and USER
  DMA PUT drop bits 1:0, so PUT and GET align down to a DWORD. A PULL0 write
  changes bit 0 only; a HASH write clears the PULL0 status bits. FETCH keeps MAX_REQS bits 19:16 of
  the documented 20:16.
- Reset: power-up and clearing PMC bit 8 set all PFIFO state to 0 except
  `3230h`, which reads `80000000h`; `3214h` then reads `10h` and `3220h` reads
  `100h`. CACHE0 STATUS `3014h` reads `10h` too. `2050h`, `250Ch`, `2800h`,
  `3238h` and `32A0h`–`32ACh` read 0 and ignore writes; RUNOUT_STATUS, PUT and GET follow RAMRO (see
  the runout bullet below).
- Channel switching saves the active state to RAMFC. Reassignment needs
  `2500h[0]=1`, the pusher enabled, an empty CACHE1, no CACHE error and a
  drained active DMA stream. The next pending DMA channel is found by
  walking up from the current channel plus one, wrapping at 31. Switching
  away from a PIO channel saves only ENGINE and PULL1; a switch loads all eight
  words. DCOUNT is not saved.
- Timeslicing (NV10 and NV15, `fifo_timeslices`): a DMA channel's slice is
  DMA_TIMESLICE SELECT (bits 16:0) in 32 ns steps, counted from the switch that
  gave it CACHE1. NVIDIA's drivers and nouveau write `0101FFFFh`, a slice of
  about 4.2 ms; the unit is unverified and chosen here, TIMEOUT (bit 24) and
  `204Ch` have no effect, and there is no rounding. Once the slice has passed
  while another DMA channel is pending, the pusher stops fetching for the
  active channel; when the puller has drained CACHE1 the switch happens with
  the active stream not drained, and its GET in RAMFC is where fetching
  stopped. A channel alone keeps fetching however long it runs. NVIDIA's XP
  drivers need it on the GeForce2 GTS: Direct3D on channel 1 runs a frame
  ahead and waits on FLIP_WAIT every frame, so it never drains, and the
  resource manager's channel 30, which completes its watchdog's notifier, got
  no turn; ForceWare 71.89's watchdog then reset channel 1 every 8 to 9 s
  (`0xDEAD0008`) and NFS III's menus went black. NV4 and NV5 drivers write the
  same values (Detonator 3.68 and ForceWare 71.84 traces), but those chips keep
  the registers unstored and switch only on a drained channel: the TNT has no
  flip methods and no failure there is known.
- The packet decoder handles incrementing, non-incrementing and the old jump.
  The DMA TLB tag is not implemented. A pushbuffer requires PCI bus mastering,
  even in VRAM. On the PIO path, methods below `0100h` other than method 0 are
  ignored. The notifier record has zero in bytes 8–13.
- A data word for a method `0004h`–`00FCh` the puller does not know stops the
  pusher with INVALID_MTHD before CACHE1, as the envytools documentation has
  it; before, it went to PGRAPH. On INVALID_MTHD, INVALID_CMD and MEM_FAULT,
  GET stays on the faulting word ([Open hardware checks](#open-hardware-checks)).
  `NV4_TRACE` logs each pusher error
  ("NV4 PUSHER ERROR").
- A paged pushbuffer object's PTE with bit 0 clear raises DMA_PTE; a linear
  object's one PTE needs no present bit. Other fetch faults raise
  DMA_PUSHER. Both set error 6 and SUSPENDED. An object with P clear or
  target 1 faults. PGRAPH DMA (notifiers, M2MF, textures, image sources)
  requires PTE bit 0 in a paged object and not in a linear one, as the
  pusher does: with nouveau's NV04 notifier, a linear object with PTE
  `00040002h`, a NOTIFY otherwise wrote no record and held PGRAPH at the
  next method. NVIDIA's drivers always
  set PTE bit 0 and P; nouveau and xf86-video-nv leave bit 0 clear in their
  linear pushbuffer objects, and their channels run on the hardware
  (nouveau stopped at `PFIFO_INTR 00010000h` on the TNT while linear PTEs
  needed it).
- DMA_CTL VALID is set when PFIFO loads the DMA object
  (`nv4_fifo_load_dma_object`), which it does whenever VALID is clear in a
  DMA channel while PFIFO is enabled, with GET equal to PUT and with the
  pusher and CACHE1 off. Before, only a running pusher loaded it, and the
  resource managers' manual switch on a client free polled in vain: 29.57
  for good, 71.84 to 72.14 200,000 times. A DMA_INSTANCE write that
  changes the value and a channel switch clear it. While PFIFO is enabled, a
  PIO channel selected in PUSH1 reads VALID set.
- The pusher starts fetching 2 µs after a USER DMA PUT write. For an
  inactive channel the write goes to RAMFC+`00h` and sets the pending bit,
  which clears when the channel's GET reaches PUT. USER GET and REF of an
  inactive channel read RAMFC+`04h` and +`08h`. USER DMA PUT and other USER
  offsets read 0.
- PIO credit is ((GET − PUT − 1) mod 128) × 4 for the PIO channel that owns
  CACHE1, `1FCh` for another channel when a switch is allowed, and 0 while
  PUSH0 is off, a CACHE error is pending, the ring is full or the channel is in
  DMA mode. CHANNEL_SIZE has no effect.
- Runout follows NV3's rules and RAMRO format. A PIO write goes to RAMRO
  when its offset is reserved (`04h`–`FCh`, reason 5), PUSH0 is off or
  another channel cannot take CACHE1 (1), the owner has already run out (2),
  or CACHE1 is full (3). A pending CACHE error does not refuse a write. The
  entry raises RUNOUT; a full ring drops the write and raises
  RUNOUT_OVERFLOW. The owner stays refused (`3218h` bit 0) until RUNOUT_GET
  drains the ring or CACHE1 PUT is written. Reads and partial writes do not
  run out.
- After a trap, PULL0 reads `10h` for a missing handle or `100h` for a
  software engine, with bit 0 clear. PULL1 after a software trap reports the
  engine already bound to the subchannel and is unchanged after a missing
  handle. RAMHT engine values 2 and 3 stall the puller without an interrupt.
- PGRAPH runs each method to completion before the puller continues, so REF
  also means that earlier methods have finished.
- CACHE1 keeps a separate full flag, so a ring restored with GET equal to PUT
  after a trap replay stays full. PUT and GET are 7-bit slot numbers, and one
  slot stays free in normal use, leaving 127 writable entries. The
  [firmware tests](../../tests/video/nv4_bios_smoke.asm) exercise ring wrap,
  trap replay, REF and DMA copy.

## Open hardware checks

- Runout: RAMRO execution, DMA spill, and the RUNOUT and CACHE0 queues. The
  RAMRO entry format and reason codes on NV4 to NV15 (NVIDIA's handler
  decodes the NV1/NV3 format plus bit 23), whether a USER read of a method
  or a partial write runs out as on NV3, where RANOUT reads (`3214h` bit 0
  in envytools, `3218h` in `nv4ref.h`), and how CACHE0 entries are injected
  and arbitrated against CACHE1.
- Scheduling: timer progression, arbitration and NEXT_CHANNEL behavior. The
  meaning of DMA_SUSPEND_BUSY, DEVICE and the timeslice SELECT and TIMEOUT
  fields, and whether NV4 and NV5 count DMA_TIMESLICE at all: Detonator 3.68
  (Windows 98) and 3.75 (Windows 2000) write `0101FFFFh` at PFIFO start and
  0 before they drain a channel, as on NV10, but no source gives the unit or
  the NV4 switcher's rule, so the model drops the writes on those chips.
- The pusher's TLB tag (`3238h`): what it holds, and whether the pusher
  fetches a new PTE for each word or only when the tag misses. The drivers
  give no hint: NVIDIA's 29.57 for XP (`nvHalFifoFree_NV04` and `_NV10`)
  writes 0 to `323Ch` when it frees the active DMA channel, the Linux 71.86
  resource manager reads `323Ch` in a FIFO dump, and neither reads or
  writes `3238h`. envytools names no fields of either register and its NV4
  register test leaves both out. The model reads `3238h` as 0 and fetches
  the PTE for every word, keeping it at `323Ch`; NV3's pusher keeps a tag
  (`1230h`) and refetches on a page change.
- DMA_FETCH field; precise fault restart semantics.
  Where GET points after INVALID_CMD and INVALID_MTHD (envytools' pseudocode
  advances it before decoding; NVIDIA's XP skip branch assumes it stays on the
  faulting word after INVALID_CMD),
  whether clearing DMA_STATE or INTR bit 12 also clears DMA_PUSH bit 12, and
  whether a missing pushbuffer page raises DMA_PTE or DMA_PUSHER with
  MEM_FAULT.
- Reset values, write masks and side effects, starting from the register
  table. The [validation notes](nvidia-nv15-validation.md) record the captured
  timing and status transactions.
- CACHE1 depth, the width of PUT and GET (NVIDIA's runout replay masks PUT
  with `3FCh`), how a full ring is encoded, and how CHANNEL_SIZE changes the
  FREE credit.
- Whether a trap clears PULL0 bit 0, and what PULL1 reports after each trap.
  NVIDIA's drivers write PULL0 themselves around every trap, and need PULL1
  [3:0] to equal the trapped subchannel's ENGINE nibble on a software trap.
- Whether PTE bit 0 is tested for linear objects; nouveau and nvidiafb leave
  it clear, NVIDIA's drivers set it. Whether target 1 works and whether the
  access field [15:14] is enforced. What PFIFO and PGRAPH do with a DMA
  object whose bit 12 (P) is clear; NVIDIA's drivers never create one.
- Whether a DMA_INSTANCE write clears DMA_CTL VALID by itself (NVIDIA's
  drivers clear it themselves), and how long the reload takes. That it
  reloads with the pusher off follows from the resource managers' manual
  switch; see [Channels and switching](#channels-and-switching).
- Whether REF waits for PGRAPH to finish earlier methods.
- PIO writes to `0004h`–`00FCh`, including `0050h`; reads of DMA PUT and of
  method offsets in the USER window. NVIDIA's drivers submit by DMA only and
  read back only USER GET and REF.
- The RAMHT probe start for channels 16–31 in a 4 KiB table. NVIDIA's
  16 KiB table shows the overflowing channel bit dropped for SIZE 2.

## Sources

- [Envytools PFIFO registers](https://github.com/envytools/envytools/blob/master/rnndb/fifo/nv4_pfifo.xml): every register, field, enum and chip range in MMIO `2000h`–`3FFFh` and the USER area.
- [Envytools FIFO overview](https://envytools.readthedocs.io/en/latest/hw/fifo/intro.html): channels, subchannels, engines, method space and modes.
- [Envytools DMA pusher](https://github.com/envytools/envytools/blob/master/docs/hw/fifo/dma-pusher.rst): command formats, pusher errors, USER channel area and ring usage.
- [Envytools puller](https://envytools.readthedocs.io/en/latest/hw/fifo/puller.html): puller methods, RAMHT use, software engine, REF and handle translation.
- [Envytools NV1:NV4 PFIFO](https://envytools.readthedocs.io/en/latest/hw/fifo/nv1-pfifo.html): CACHE0's purpose, interrupt meanings and RAMRO sizes on NV1 and NV3.
- [Envytools PFIFO hardware test](https://github.com/envytools/envytools/blob/master/hwtest/pfifo.cc): PIO acceptance checks, runout reasons, RAMRO entries and FREE on NV1 and NV3.
- [NVIDIA nv4ref.h (Linux 2.6.15)](https://github.com/torvalds/linux/blob/v2.6.15/drivers/video/riva/nv4ref.h): RAMRO, RUNOUT_STATUS, RUNOUT_PUT and GET widths, and RANOUT in CACHE1 STATUS1 (`3218h`) on NV4.
- [Envytools GPU list](https://envytools.readthedocs.io/en/latest/hw/gpu.html): chip order for ranges such as "NV1A and later".
- [Envytools graph objects](https://envytools.readthedocs.io/en/latest/hw/graph/intro.html): names of DMA classes `02h`, `03h`, `3Dh` and null class `30h`.
- [Nouveau NV04 FIFO](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/fifo/nv04.c): initialization values, channel stop and save, interrupt recovery, RAMHT engine 0 for DMA objects.
- [Nouveau NV10 FIFO](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/fifo/nv10.c): NV10 RAMFC layout and 32 channels.
- [Nouveau NV04 FIFO registers](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/fifo/regsnv04.h): DMA_FETCH encodings and register names.
- [Nouveau RAMHT](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/core/ramht.c): hash, probing, insertion and removal.
- [Nouveau NV04 DMA objects](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/dma/usernv04.c): DMA object flags, target, access and PTE words.
- [Nouveau NV04 instance memory](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/instmem/nv04.c): PRAMIN layout of the VBIOS area, RAMHT, RAMFC and RAMRO.
- [Older nouveau objects](https://android-kvm.googlesource.com/linux/+/ff76015f3bdfbc482c723cb4f2559cef84d178ca/drivers/gpu/drm/nouveau/nouveau_object.c): DMA object field comment and RAMHT context layout for NV4–NV30.
- [Older nouveau NV04 FIFO](https://android-kvm.googlesource.com/linux/+/33726bf2140a0e7c9de3ccd7cba6d69962f0b773/drivers/gpu/drm/nouveau/nv04_fifo.c): context load and unload, reset writes and interrupt handler.
- [Older nouveau scatter-gather DMA](https://android-kvm.googlesource.com/linux/+/80d02085d99039b3b7f3a73c8896226b0cb1ba07/drivers/gpu/drm/nouveau/nouveau_sgdma.c): paged PCI DMA objects and PTE values.
- [Nouveau NV10 RAMFC layout, 2013](https://android.googlesource.com/kernel/common/+/e32795503de02da4e7e74a5e039cc268f6a0ecfb/drivers/gpu/drm/nouveau/core/engine/fifo/nv10.c): the RAMFC word order.
- [Linux nvidiafb state load](https://github.com/torvalds/linux/blob/master/drivers/video/fbdev/nvidia/nv_hw.c): NV10 DMA channel setup, RAMHT slots and the VRAM pushbuffer object.
- [Linux rivafb tables](https://github.com/torvalds/linux/blob/master/drivers/video/fbdev/riva/riva_tbl.h): NV10 PIO channel setup and RAMHT slots.
- [Bochs GeForce model](https://github.com/bochs-emu/Bochs/blob/master/bochs/iodev/display/geforce.cc): cross-check of command decoding and the RAMFC word order for its NV15 model.
- [Emulator FIFO](../../src/video/nvidia/vid_nv_pfifo.c), [DMA objects](../../src/video/nvidia/vid_nv_dma.c) and [RAMHT](../../src/video/nvidia/vid_nv_ramht.c): the behaviour in Model choices.
- NVIDIA's 3.68 and 5.32 Windows 98 resource managers (`nvcore.vxd`), by static analysis: CACHE0's method replay and the PGRAPH interrupt handler around it.
- NVIDIA's drivers, Detonator 45.23 (Windows 98 and XP) and ForceWare 71.84 (Windows 98), 71.89 (XP) and 71.86 (Linux): register and instance-memory writes recorded while they ran on the emulator, and static analysis of the XP 71.89 miniport's PFIFO interrupt code and the Linux 71.86 kernel module's runout handler. Used for the NVIDIA layout, RAMHT, DMA object and RAMFC contents, channel use and interrupt handling.
