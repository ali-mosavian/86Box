/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Windows 95/98 front end for NV4 and later: the RM calls
 *          Detonator and ForceWare make through NvIoControl in
 *          nvarch32.dll (function number, parameter block; the RM writes
 *          its status into the block). The sequence copies the OpenGL
 *          driver's start-up: root, device, frame buffer memory, context
 *          DMAs over a VirtualAlloc push buffer, a DMA channel (class
 *          6Eh, else 6Ch) and objects allocated in it. The two-channel
 *          cases get a second channel in the same client.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <windows.h>
#include <ddraw.h>
#include "nvclass.h"

typedef ULONG(__stdcall *nvio_t)(ULONG fn, void *params);
typedef ULONG(__stdcall *base_get_t)(ULONG index, ULONG device);

enum {
    FN_FREE             = 0,
    FN_ROOT             = 1,
    FN_MEMORY           = 2,
    FN_CTXDMA           = 3,
    FN_OBJECT           = 5,
    FN_DEVICE           = 6,
    FN_CHANNEL_DMA      = 7,
    FN_MAP_MEMORY       = 0x1B,
    FN_CTXDMA_ON_MEMORY = 0x1D
};

/* Handles below the client; any unique values. */
#define H_DEVICE    0x4E0D0001u
#define H_FB        0x4E0D0010u /* and +1 */
#define H_PUSH      0x4E0D0003u
#define H_NOTIFY    0x4E0D0004u
#define H_VRAM      0x4E0D0005u
#define H_SYS       0x4E0D0006u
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

static nvio_t    nvio;
static u32       client, flat_ds;
static chan_slot chans[2], *cur = &chans[0];
static char      device_name[64];

static u32
data_selector(void)
{
    u16 ds;
    __asm__ volatile("movw %%ds, %0" : "=r"(ds));
    return ds;
}

/* The primary surface from DirectDraw: the desktop starts the frame buffer, so its address is the frame buffer's in
   this process. `bytes` gets the desktop's size. */
static volatile u8 *
primary_surface(u32 *bytes)
{
    typedef HRESULT(WINAPI * create_t)(GUID *, LPDIRECTDRAW *, IUnknown *);
    HMODULE             lib    = LoadLibraryA("ddraw.dll");
    create_t            create = lib ? (create_t) GetProcAddress(lib, "DirectDrawCreate") : 0;
    LPDIRECTDRAW        dd     = 0;
    LPDIRECTDRAWSURFACE s      = 0;
    DDSURFACEDESC       d;
    volatile u8        *p = 0;
    if (!create || create(NULL, &dd, NULL) != DD_OK)
        return 0;
    IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL);
    nvc_fill(&d, 0, sizeof(d));
    d.dwSize         = sizeof(d);
    d.dwFlags        = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (IDirectDraw_CreateSurface(dd, &d, &s, NULL) == DD_OK) {
        nvc_fill(&d, 0, sizeof(d));
        d.dwSize = sizeof(d);
        if (IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT, NULL) == DD_OK) {
            p      = (volatile u8 *) d.lpSurface;
            *bytes = (u32) d.lPitch * d.dwHeight;
            IDirectDrawSurface_Unlock(s, NULL);
        }
        IDirectDrawSurface_Release(s);
    }
    IDirectDraw_Release(dd);
    return p;
}

/* A 1 MB (and a page) off-screen surface in video memory, kept for the life of the process: DirectDraw's heap gives
   VRAM no one else uses. Its address, in the same mapping as the primary, gives its frame buffer offset. */
static volatile u8 *
offscreen_surface(void)
{
    typedef HRESULT(WINAPI * create_t)(GUID *, LPDIRECTDRAW *, IUnknown *);
    HMODULE             lib    = LoadLibraryA("ddraw.dll");
    create_t            create = lib ? (create_t) GetProcAddress(lib, "DirectDrawCreate") : 0;
    LPDIRECTDRAW        dd     = 0;
    LPDIRECTDRAWSURFACE s      = 0;
    DDSURFACEDESC       d;
    volatile u8        *p = 0;
    if (!create || create(NULL, &dd, NULL) != DD_OK)
        return 0;
    IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL);
    nvc_fill(&d, 0, sizeof(d));
    d.dwSize         = sizeof(d);
    d.dwFlags        = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    d.dwWidth        = 512;
    d.dwHeight       = 1032; /* 1 MB and a page at 16 bits a pixel */
    if (IDirectDraw_CreateSurface(dd, &d, &s, NULL) == DD_OK) {
        nvc_fill(&d, 0, sizeof(d));
        d.dwSize = sizeof(d);
        if (IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT, NULL) == DD_OK) {
            if ((u32) d.lPitch * d.dwHeight >= TEST_BYTES + 4096)
                p = (volatile u8 *) d.lpSurface;
            IDirectDrawSurface_Unlock(s, NULL);
        }
    }
    return p; /* the surface and DirectDraw stay: the memory is ours until the process ends */
}

static u32
call(u32 fn, u32 *block, unsigned status_word)
{
    block[status_word] = NVC_NO_CALL;
    nvio(fn, block);
    return block[status_word];
}

/* NVOS02 and NVOS03 lost their limit_hi word between 66.94 and 71.84, moving the status up one word. The block is
   the older, larger one with a sentinel in the older status slot: if the RM wrote there, it is the older layout. */
static u32
call_two_layouts(u32 fn, u32 *block, unsigned old_status)
{
    block[old_status - 1] = 0;
    block[old_status]     = NVC_NO_CALL;
    nvio(fn, block);
    return block[old_status] != NVC_NO_CALL ? block[old_status] : block[old_status - 1];
}

static u32
ctxdma(u32 handle, u32 flags, volatile void *base, u32 limit)
{
    u32 b[9] = { client, handle, 0x02, flags, (u32) (UINT_PTR) base, flat_ds, limit, 0, 0 };
    return call_two_layouts(FN_CTXDMA, b, 8);
}

static u32
rm_free(u32 parent, u32 handle)
{
    u32 b[4] = { client, parent, handle, 0 };
    return call(FN_FREE, b, 3);
}

static u32
open_channel(nvc *n, chan_slot *c)
{
    static const u32 classes[] = { 0x6E, 0x6C };
    unsigned         i;
    u32              status = NVC_NO_CALL;
    for (i = 0; i < 2; i++) {
        u32 b[10] = { client, H_DEVICE, c->handle, classes[i], 0, c->push_handle, 0, 0, flat_ds, 0 };
        status    = call(FN_CHANNEL_DMA, b, 9);
        nvc_log(n, "channel class %02Xh handle %08X: RM status %08X", classes[i], c->handle, status);
        if (!status) {
            c->cls  = classes[i];
            c->open = 1;
            nvc_push_init(&c->push, c->push.buf, c->push_bytes, (volatile u32 *) (UINT_PTR) b[7], n->timeout_ms);
            return 0;
        }
    }
    return status;
}

static u32
fe_alloc(nvc *n, u32 handle, u32 cls)
{
    u32 b[5] = { client, cur->handle, handle, cls, 0 };
    (void) n;
    return call(FN_OBJECT, b, 4);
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
            void *mem    = VirtualAlloc(NULL, PUSH1_BYTES, MEM_COMMIT, PAGE_READWRITE);
            u32   status = mem ? ctxdma(H_PUSH1, 0, mem, PUSH1_BYTES - 1) : NVC_NO_CALL;
            nvc_log(n, "channel 1 push buffer context DMA: RM status %08X", status);
            if (status)
                return -1;
            c->push.buf    = (volatile u32 *) mem;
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
    return ctxdma(handle, flags, mem, limit);
}

static const nvc_rm rm = { "win9x-nvarch32", fe_alloc, fe_free, fe_methods, fe_kick, fe_reopen,
                           fe_select, fe_close, fe_release, fe_ctxdma };

int
fe_main(int argc, char **argv)
{
    static nvc   n;
    HMODULE      lib;
    u32          b[10], status, fb_size, test_off, fb_handle = H_FB;
    void        *push_mem, *notify_mem, *sys_mem;
    volatile u8 *fb, *mapped = 0;

    argc = nvc_args(&n, argc, argv);
    if (!n.log)
        return 2;
    nvc_fmt(n.frontend, sizeof(n.frontend), "win9x");
    n.rm    = &rm;
    flat_ds = data_selector();

    lib  = LoadLibraryA("nvarch32.dll");
    nvio = lib ? (nvio_t) GetProcAddress(lib, "NvIoControl") : 0;
    if (!nvio) {
        nvc_log(&n, "nvarch32.dll NvIoControl not found");
        plat_close(n.log);
        return 2;
    }

    nvc_fill(b, 0, sizeof(b));
    status = call(FN_ROOT, b, 2);
    client = b[0];
    nvc_log(&n, "root: RM status %08X client %08X", status, client);
    if (status)
        goto out;

    b[0]   = client;
    b[1]   = H_DEVICE;
    b[2]   = 0x80;
    b[3]   = (u32) (UINT_PTR) device_name;
    status = call(FN_DEVICE, b, 4);
    nvc_log(&n, "device: RM status %08X", status);
    if (status)
        goto out;

    /* Frame buffer: memory class 40h returns the linear frame buffer and its limit (3.68 to 66.94, flags 0). 71.84
       returns the limit but no pointer, with flags 0 and with the 10000h its GL passes. The test area is then
       mapped with function 1Bh (MapMemory, the NVOS33 block of the XP escape 704Eh) and its context DMA made on
       the memory object with function 1Dh (the NVOS39 block of escape 7054h), as the XP driver of that time does.
       Where 1Bh is refused, the frame buffer address comes from DirectDraw's primary surface (NvDeviceBaseGet(3, 1)
       is logged too: on 71.84 it is not the frame buffer's start). */
    {
        static const u32 flags[] = { 0, 0x10000 };
        unsigned         i;
        fb      = 0;
        fb_size = 0;
        for (i = 0; i < 2 && !fb; i++) {
            u32 m[10] = { client, H_DEVICE, H_FB + i, 0x40, flags[i], 0, flat_ds, 0, 0, 0 };
            status    = call_two_layouts(FN_MEMORY, m, 9);
            nvc_log(&n, "frame buffer memory flags %X: RM status %08X pointer %08X limit %08X", flags[i], status, m[5],
                    m[7]);
            if (!status) {
                fb        = (volatile u8 *) (UINT_PTR) m[5];
                fb_size   = m[7] + 1;
                fb_handle = H_FB + i;
            }
        }
        if (!fb_size)
            goto out;
    }

    /* Test VRAM: 1 MB from the middle of VRAM, away from the desktop at the start and the driver's areas at the end. */
    test_off = (fb_size / 2) & ~0xFFFFu;
    if (!fb) {
        u32 b33[12] = { client, H_DEVICE, fb_handle, 0, test_off, 0, TEST_BYTES, 0, 0, 0, NVC_NO_CALL, 0 };
        nvio(FN_MAP_MEMORY, b33);
        nvc_log(&n, "map test VRAM (function 1Bh): RM status %08X pointer %08X", b33[10], b33[8]);
        if (!b33[10] && b33[8])
            mapped = (volatile u8 *) (UINT_PTR) b33[8];
    }
    if (!fb && !mapped) {
        base_get_t base_get = (base_get_t) GetProcAddress(lib, "NvDeviceBaseGet");
        u32        desktop  = 0;
        nvc_log(&n, "NvDeviceBaseGet(3, 1): %08X",
                base_get ? (u32) base_get(3, 1) : 0);
        volatile u8 *primary = primary_surface(&desktop);
        volatile u8 *own     = primary ? offscreen_surface() : 0;
        u32          off     = (u32) (own - primary);
        nvc_log(&n, "DirectDraw primary surface: %08X, %u bytes; off-screen surface: %08X", (u32) (UINT_PTR) primary,
                desktop, (u32) (UINT_PTR) own);
        /* The test area is DirectDraw's off-screen surface, which is VRAM. A writable address past the desktop in
           the primary's mapping need not be: under 71.84 on Win98 the primary plus FE0000h was VRAM for one build
           of this program and system memory for the next, where the RM made the context DMA a PCI one and PGRAPH
           refused it as a surface. Without the surface, the highest 64 KB step from the middle of VRAM down that is
           writable past the desktop stands in. */
        fb = primary;
        if (own > primary && off < fb_size) {
            test_off = (off + 0xFFFu) & ~0xFFFu;
        } else if (fb) {
            u32 low = (desktop + 0x1FFFFu) & ~0xFFFFu;
            while (test_off >= low && IsBadWritePtr((void *) (fb + test_off), TEST_BYTES))
                test_off -= 0x10000;
            if (test_off < low)
                fb = 0;
        }
        nvc_log(&n, "test VRAM at frame buffer offset %08X", test_off);
    }
    if (!fb && !mapped)
        goto out;
    n.vram.cpu  = mapped ? mapped : fb + test_off;
    n.vram.size = TEST_BYTES;
    n.vram.vram = 1;
    n.vram.cls  = 0x02;

    push_mem   = VirtualAlloc(NULL, PUSH_BYTES, MEM_COMMIT, PAGE_READWRITE);
    notify_mem = VirtualAlloc(NULL, 4096, MEM_COMMIT, PAGE_READWRITE);
    sys_mem    = VirtualAlloc(NULL, SYS_BYTES, MEM_COMMIT, PAGE_READWRITE);
    if (!push_mem || !notify_mem || !sys_mem) {
        nvc_log(&n, "VirtualAlloc failed");
        goto out;
    }
    chans[0].push.buf    = (volatile u32 *) push_mem;
    chans[0].push_bytes  = PUSH_BYTES;
    chans[0].push_handle = H_PUSH;

    status = ctxdma(H_PUSH, 0, push_mem, PUSH_BYTES - 1);
    nvc_log(&n, "push buffer context DMA: RM status %08X", status);
    if (status)
        goto out;
    status = ctxdma(H_NOTIFY, 2, notify_mem, 0x1F);
    nvc_log(&n, "notifier context DMA: RM status %08X", status);
    if (status)
        goto out;
    n.notify.cpu    = (volatile u8 *) notify_mem;
    n.notify.size   = 0x20;
    n.notify.handle = H_NOTIFY;
    n.notify.cls    = 0x02;
    if (!mapped) {
        status = ctxdma(H_VRAM, 0, n.vram.cpu, TEST_BYTES - 1);
    } else {
        u32 b39[12] = { client, H_VRAM, 0x02, 0, 0, fb_handle, test_off, 0, TEST_BYTES - 1, 0, NVC_NO_CALL, 0 };
        nvio(FN_CTXDMA_ON_MEMORY, b39);
        status = b39[10];
    }
    nvc_log(&n, "test VRAM context DMA at VRAM %08X: RM status %08X", test_off, status);
    if (status)
        goto out;
    n.vram.handle = H_VRAM;
    status        = ctxdma(H_SYS, 0, sys_mem, SYS_BYTES - 1);
    nvc_log(&n, "system memory context DMA: RM status %08X", status);
    if (!status) {
        n.sys.cpu    = (volatile u8 *) sys_mem;
        n.sys.size   = SYS_BYTES;
        n.sys.handle = H_SYS;
        n.sys.cls    = 0x02;
    }

    chans[0].handle = H_CHAN;
    if (open_channel(&n, &chans[0]))
        goto out;
    n.push = &chans[0].push;
    nvc_log(&n, "channel class %02Xh", chans[0].cls);
    nvc_run(&n, argc, argv);

out:
    if (client)
        nvc_log(&n, "free client: RM status %08X", rm_free(0, client));
    else if (released != NVC_NO_CALL)
        nvc_log(&n, "free client: RM status %08X (by the last case)", released);
    plat_close(n.log);
    return 0;
}
