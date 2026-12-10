/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Windows 2000/XP front end: the RM escapes NVIDIA's OpenGL
 *          driver makes through nv4_disp.dll (ExtEscape codes
 *          7022h-702Bh, each passing one NVOS parameter block in and out
 *          at its exact size). 6.50 packs the 64-bit fields at 4 bytes
 *          and 29.57 and later at 8; the device call tells them apart.
 *          72.14 returns no frame buffer pointer from memory class 40h:
 *          VRAM is then mapped with escape 704Eh, and memory the legacy
 *          context DMA call refuses comes from class 70h memory and
 *          escape 7054h, as its OpenGL driver does. The two-channel cases
 *          get a second channel in the same client.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <windows.h>
#include "nvclass.h"

enum {
    ESC_ROOT    = 0x7022,
    ESC_DEVICE  = 0x7023,
    ESC_CTXDMA  = 0x7024,
    ESC_CHANNEL = 0x7026,
    ESC_MEMORY  = 0x7027,
    ESC_FREE    = 0x7029,
    ESC_ALLOC   = 0x702B,
    ESC_MAP     = 0x704E,
    ESC_CTXDMA2 = 0x7054
};

#define H_DEVICE    0x4E0D0001u
#define H_FB        0x4E0D0002u
#define H_PUSH      0x4E0D0003u
#define H_NOTIFY    0x4E0D0004u
#define H_VRAM      0x4E0D0005u
#define H_SYS       0x4E0D0006u
#define H_MEM       0x4E0D0010u /* class 70h memory behind a context DMA, one per buffer */
#define H_CHAN      0x4E0D0100u
#define H_PUSH1     0x4E0D0008u /* channel 1's push buffer */
#define H_CHAN1     0x4E0D0200u

#define PUSH_BYTES  (256u * 1024)
#define PUSH1_BYTES (1024u * 1024) /* room to keep a large kick in flight (the two-channel FIFO case) */
#define SYS_BYTES   (256u * 1024)
#define TEST_BYTES  (1024u * 1024)

/* A DMA channel: its handle (the next one after a free), class and push buffer. */
typedef struct chan_slot {
    u32      handle, cls, push_handle, push_bytes;
    int      open;
    nvc_push push;
} chan_slot;

static HDC       hdc;
static int       packed; /* 6.50 layouts */
static u32       client;
static chan_slot chans[2], *cur = &chans[0];

/* One escape: returns the RM status, NVC_NO_CALL when the driver refused the escape itself. */
static u32
esc(u32 code, u32 *block, u32 size, unsigned status_word)
{
    block[status_word] = NVC_NO_CALL;
    if (ExtEscape(hdc, (int) code, (int) size, (LPCSTR) block, (int) size, (LPSTR) block) <= 0)
        return NVC_NO_CALL;
    return block[status_word];
}

static u32
rm_free(u32 parent, u32 handle)
{
    u32 b[4] = { client, parent, handle, 0 };
    return esc(ESC_FREE, b, 0x10, 3);
}

/* NVOS03 has the same offsets in both layouts; 6.50's block is 24h bytes long, the later ones 28h. */
static u32
ctxdma_legacy(u32 handle, u32 flags, volatile void *base, u32 limit)
{
    u32 b[10] = { client, handle, 0x02, flags, (u32) (UINT_PTR) base, 0, limit, 0, 0, 0 };
    return esc(ESC_CTXDMA, b, packed ? 0x24 : 0x28, 8);
}

/* 71.89 and later: a context DMA over a memory handle at an offset. */
static u32
ctxdma_on_memory(u32 handle, u32 flags, u32 memory, u32 offset, u32 limit)
{
    u32 b[12] = { client, handle, 0x02, flags, 0, memory, offset, 0, limit, 0, 0, 0 };
    return esc(ESC_CTXDMA2, b, 0x30, 10);
}

/* NVOS02: memory of class `cls` under the device. Returns the status; pointer and limit through `ptr`/`limit`. */
static u32
memory(u32 handle, u32 cls, u32 flags, u32 *ptr, u32 *limit)
{
    u32 b[12], status;
    nvc_fill(b, 0, sizeof(b));
    b[0] = client;
    b[1] = H_DEVICE;
    b[2] = handle;
    b[3] = cls;
    b[4] = flags;
    if (packed) {
        b[7]   = *limit;
        status = esc(ESC_MEMORY, b, 0x28, 9);
        *ptr   = b[5];
        *limit = b[7];
    } else {
        b[8]   = *limit;
        status = esc(ESC_MEMORY, b, 0x30, 10);
        *ptr   = b[6];
        *limit = b[8];
    }
    return status;
}

/* 72.14: maps part of a memory object into this process. */
static u32
map(u32 handle, u32 offset, u32 length, u32 *ptr)
{
    u32 b[12], status;
    nvc_fill(b, 0, sizeof(b));
    b[0]   = client;
    b[1]   = H_DEVICE;
    b[2]   = handle;
    b[4]   = offset;
    b[6]   = length;
    status = esc(ESC_MAP, b, 0x30, 10);
    *ptr   = b[8];
    return status;
}

/* A context DMA over `bytes` of fresh system memory: VirtualAlloc and the legacy call, else class 70h memory. */
static u32
sysmem_ctxdma(nvc *n, u32 handle, u32 flags, u32 bytes, u32 limit, volatile u8 **cpu)
{
    static u32 mem_handle = H_MEM;
    void      *va         = VirtualAlloc(NULL, bytes, MEM_COMMIT, PAGE_READWRITE);
    u32        status     = va ? ctxdma_legacy(handle, flags, va, limit) : NVC_NO_CALL;
    u32        ptr, lim;
    nvc_log(n, "context DMA %08X over VirtualAlloc memory: RM status %08X", handle, status);
    if (!status) {
        *cpu = (volatile u8 *) va;
        return 0;
    }
    lim    = bytes - 1;
    status = memory(mem_handle, 0x70, 0x10000 | 0x1010, &ptr, &lim);
    nvc_log(n, "memory class 70h %08X: RM status %08X", mem_handle, status);
    if (status)
        return status;
    status = map(mem_handle, 0, bytes, &ptr);
    nvc_log(n, "map %08X: RM status %08X pointer %08X", mem_handle, status, ptr);
    if (status)
        return status;
    status = ctxdma_on_memory(handle, flags, mem_handle, 0, limit);
    nvc_log(n, "context DMA %08X on memory %08X: RM status %08X", handle, mem_handle, status);
    mem_handle++;
    if (!status)
        *cpu = (volatile u8 *) (UINT_PTR) ptr;
    return status;
}

static u32
open_channel(nvc *n, chan_slot *c)
{
    static const u32 classes[] = { 0x6E, 0x206E, 0x6C };
    unsigned         i;
    u32              status = NVC_NO_CALL;
    for (i = 0; i < 3; i++) {
        u32 b[12] = { client, H_DEVICE, c->handle, classes[i], 0, c->push_handle, 0, 0, 0, 0, 0, 0 };
        u32 control;
        status  = esc(ESC_CHANNEL, b, packed ? 0x28 : 0x30, packed ? 9 : 10);
        control = packed ? b[7] : b[8];
        nvc_log(n, "channel class %Xh handle %08X: RM status %08X control %08X", classes[i], c->handle, status,
                control);
        if (!status) {
            c->cls  = classes[i];
            c->open = 1;
            nvc_push_init(&c->push, c->push.buf, c->push_bytes, (volatile u32 *) (UINT_PTR) control, n->timeout_ms);
            return 0;
        }
    }
    return status;
}

/* 29.57 and later take classes 80h-87h as devices (NV01_DEVICE_0-7): the display driver's NV04_ALLOC escape changes
   the class to FFh and writes its device reference through pAllocParms before the RM sees the call (nv4_disp 71.89
   38DC3h-38DDBh, 72.14 38DE3h-38DFBh). So pAllocParms must point at 8 writable bytes for them: a NULL one stops
   Windows in the display driver (stop 1000008Eh, C0000005h). 6.50 passes them to its RM as they are. */
static u32
fe_alloc(nvc *n, u32 handle, u32 cls)
{
    static u32 device_ref[2];
    u32        b[8] = { client, cur->handle, handle, cls, 0, 0, 0, 0 };
    (void) n;
    if (!packed && cls >= 0x80 && cls <= 0x87)
        b[4] = (u32) (UINT_PTR) device_ref;
    return esc(ESC_ALLOC, b, packed ? 0x1C : 0x20, 6);
}

static u32
fe_free(nvc *n, u32 handle)
{
    (void) n;
    return rm_free(cur->handle, handle);
}

static void
fe_methods(nvc *n, unsigned subc, u32 mthd, const u32 *data, unsigned count)
{
    (void) n;
    nvc_push_methods(&cur->push, subc, mthd, data, count);
}

static int
fe_kick(nvc *n)
{
    (void) n;
    return nvc_push_kick(&cur->push);
}

/* Freeing the stuck channel makes the RM drop what it still holds of it, so a fresh channel runs. On XP the free
   can take the guest down; the boot then ends inside this case and the next one resumes after it. */
static int
fe_reopen(nvc *n)
{
    u32 status;
    nvc_log(n, "  freeing channel %08X", cur->handle);
    status = rm_free(H_DEVICE, cur->handle);
    nvc_log(n, "  free channel: RM status %08X; opening %08X", status, cur->handle + 1);
    cur->handle++;
    cur->open = 0;
    return open_channel(n, cur) ? -1 : 0;
}

/* Channel 1 gets its push buffer and context DMA on first use, in the same client: the RM binds the client's
   other context DMAs to it when it opens. */
static int
fe_select(nvc *n, unsigned chan)
{
    chan_slot *c = &chans[chan & 1];
    if (!c->open) {
        if (!c->push.buf) {
            volatile u8 *cpu;
            if (sysmem_ctxdma(n, H_PUSH1, 0, PUSH1_BYTES, PUSH1_BYTES - 1, &cpu))
                return -1;
            c->push.buf    = (volatile u32 *) cpu;
            c->push_bytes  = PUSH1_BYTES;
            c->push_handle = H_PUSH1;
            c->handle      = H_CHAN1;
        }
        if (open_channel(n, c))
            return -1;
    }
    cur     = c;
    n->push = &c->push;
    return 0;
}

static u32
fe_close(nvc *n, unsigned chan)
{
    chan_slot *c = &chans[chan & 1];
    u32        status;
    (void) n;
    if (!c->open)
        return NVC_NO_CALL;
    status  = rm_free(H_DEVICE, c->handle);
    c->open = 0;
    c->handle++;
    return status;
}

/* The case that frees the client: the exit path then only logs its status, as the last line. */
static u32 released = NVC_NO_CALL;

static u32
fe_release(nvc *n)
{
    (void) n;
    released = rm_free(0, client);
    client   = 0;
    return released;
}

/* A context DMA over fresh pages, one of which may be reserved only. */
static u32
fe_ctxdma(nvc *n, u32 handle, u32 flags, u32 pages, u32 hole, u32 limit, volatile u8 **cpu)
{
    volatile u8 *mem = plat_pages(pages, hole);
    (void) n;
    if (!mem)
        return NVC_NO_CALL;
    *cpu = mem;
    return ctxdma_legacy(handle, flags, mem, limit);
}

static const nvc_rm rm = { "xp-escape", fe_alloc, fe_free, fe_methods, fe_kick,
                           fe_reopen, fe_select, fe_close, fe_release, fe_ctxdma };

int
fe_main(int argc, char **argv)
{
    static nvc   n;
    u32          b[8], status, fb_ptr = 0, fb_limit = 0, test_off;
    volatile u8 *cpu;

    argc = nvc_args(&n, argc, argv);
    if (!n.log)
        return 2;
    nvc_fmt(n.frontend, sizeof(n.frontend), "xp");
    n.rm = &rm;
    hdc  = GetDC(NULL);

    nvc_fill(b, 0, sizeof(b));
    status = esc(ESC_ROOT, b, 0x0C, 2);
    client = b[0];
    nvc_log(&n, "root: RM status %08X client %08X", status, client);
    if (status)
        goto done;

    /* NVOS06: 20h bytes with the name pointer at +10h, or 6.50's 14h bytes. */
    nvc_fill(b, 0, sizeof(b));
    b[0]   = client;
    b[1]   = H_DEVICE;
    b[2]   = 0x80;
    status = esc(ESC_DEVICE, b, 0x20, 6);
    if (status == NVC_NO_CALL) {
        packed = 1;
        nvc_fill(b, 0, sizeof(b));
        b[0]   = client;
        b[1]   = H_DEVICE;
        b[2]   = 0x80;
        status = esc(ESC_DEVICE, b, 0x14, 4);
    }
    nvc_log(&n, "device (%s layout): RM status %08X", packed ? "6.50" : "29.57 and later", status);
    if (status)
        goto out;

    status = memory(H_FB, 0x40, 0, &fb_ptr, &fb_limit);
    if (status) {
        fb_limit = 0;
        status   = memory(H_FB, 0x40, 0x10000, &fb_ptr, &fb_limit);
    }
    nvc_log(&n, "frame buffer memory: RM status %08X pointer %08X limit %08X", status, fb_ptr, fb_limit);
    if (status)
        goto out;

    /* Test VRAM: 1 MB from the middle of VRAM. */
    test_off = ((fb_limit + 1) / 2) & ~0xFFFFu;
    if (fb_ptr) {
        n.vram.cpu = (volatile u8 *) (UINT_PTR) fb_ptr + test_off;
    } else {
        u32 ptr;
        status = map(H_FB, test_off, TEST_BYTES, &ptr);
        nvc_log(&n, "map test VRAM: RM status %08X pointer %08X", status, ptr);
        if (status)
            goto out;
        n.vram.cpu = (volatile u8 *) (UINT_PTR) ptr;
    }
    n.vram.size = TEST_BYTES;
    n.vram.vram = 1;
    n.vram.cls  = 0x02;

    status = sysmem_ctxdma(&n, H_PUSH, 0, PUSH_BYTES, PUSH_BYTES - 1, &cpu);
    if (status)
        goto out;
    chans[0].push.buf    = (volatile u32 *) cpu;
    chans[0].push_bytes  = PUSH_BYTES;
    chans[0].push_handle = H_PUSH;
    status               = sysmem_ctxdma(&n, H_NOTIFY, 2, 4096, 0x1F, &cpu);
    if (status)
        goto out;
    n.notify.cpu    = cpu;
    n.notify.size   = 0x20;
    n.notify.handle = H_NOTIFY;
    n.notify.cls    = 0x02;

    status = fb_ptr ? ctxdma_legacy(H_VRAM, 0, n.vram.cpu, TEST_BYTES - 1) : NVC_NO_CALL;
    if (status)
        status = ctxdma_on_memory(H_VRAM, 0, H_FB, test_off, TEST_BYTES - 1);
    nvc_log(&n, "test VRAM context DMA at VRAM %08X: RM status %08X", test_off, status);
    if (status)
        goto out;
    n.vram.handle = H_VRAM;

    /* Flags bit 20 (NVOS03 MAPPING_KERNEL) asks the RM for a kernel mapping, which the 71.x RMs write a software
       method's notifier through (67h, 7Ah); NVIDIA's X driver creates its notifier DMAs with 100002h (71.86
       nvidia_drv sub_78820). Without it 71.89 completes no such notifier here. 6.50 refuses the bit (status 5), so
       there the DMA goes without it. */
    status = sysmem_ctxdma(&n, H_SYS, 0x100000, SYS_BYTES, SYS_BYTES - 1, &cpu);
    if (status)
        status = sysmem_ctxdma(&n, H_SYS, 0, SYS_BYTES, SYS_BYTES - 1, &cpu);
    if (!status) {
        n.sys.cpu    = cpu;
        n.sys.size   = SYS_BYTES;
        n.sys.handle = H_SYS;
        n.sys.cls    = 0x02;
    }

    chans[0].handle = H_CHAN;
    if (open_channel(&n, &chans[0]))
        goto out;
    n.push = &chans[0].push;
    nvc_run(&n, argc, argv);

out:
    if (client)
        nvc_log(&n, "free client: RM status %08X", rm_free(0, client));
    else if (released != NVC_NO_CALL)
        nvc_log(&n, "free client: RM status %08X (by the last case)", released);
done:
    plat_close(n.log);
    return 0;
}
