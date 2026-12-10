/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Linux front end for NVIDIA's legacy driver (71.86.15,
 *          96.43.23): the RM ioctls of /dev/nvidiactl and /dev/nvidia0
 *          that libGL and libGLcore make. Static i386 binary with raw
 *          system calls and no C library, so the one binary runs on every
 *          guest kernel. Run as root with nvidia.ko loaded. The
 *          two-channel cases get a second channel in the same client.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvclass.h"

typedef unsigned long size_t;

/* ---- system calls ---- */

static long
sys3(long nr, long a, long b, long c)
{
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}

static long
sys6(long nr, long a, long b, long c, long d, long e, long f)
{
    long r;
    /* EBP holds the sixth argument; EBP and EBX are saved around the call. */
    long args[6] = { a, b, c, d, e, f };
    __asm__ volatile("push %%ebp\n\t"
                     "push %%ebx\n\t"
                     "mov 20(%%ebx), %%ebp\n\t"
                     "mov 16(%%ebx), %%edi\n\t"
                     "mov 12(%%ebx), %%esi\n\t"
                     "mov 8(%%ebx), %%edx\n\t"
                     "mov 4(%%ebx), %%ecx\n\t"
                     "mov 0(%%ebx), %%ebx\n\t"
                     "int $0x80\n\t"
                     "pop %%ebx\n\t"
                     "pop %%ebp"
                     : "=a"(r)
                     : "a"(nr), "b"(args)
                     : "ecx", "edx", "esi", "edi", "memory");
    return r;
}

enum { SYS_EXIT         = 1,
       SYS_WRITE        = 4,
       SYS_OPEN         = 5,
       SYS_CLOSE        = 6,
       SYS_IOCTL        = 54,
       SYS_GETTIMEOFDAY = 78,
       SYS_FSYNC        = 118,
       SYS_SCHED_YIELD  = 158,
       SYS_MMAP2        = 192 };

#define O_WRONLY      1
#define O_RDWR        2
#define O_CREAT       0100
#define O_TRUNC       01000
#define PROT_NONE     0
#define PROT_RW       3
#define MAP_SHARED    1
#define MAP_PRIVATE   2
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20

static long
sys_open(const char *path, long flags, long mode)
{
    return sys3(SYS_OPEN, (long) path, flags, mode);
}
static long
sys_ioctl(long fd, u32 cmd, void *arg)
{
    return sys3(SYS_IOCTL, fd, (long) cmd, (long) arg);
}

static volatile void *
sys_mmap(long fd, u32 offset, u32 length)
{
    long r = sys6(SYS_MMAP2, 0, (long) ((length + 4095) & ~4095u), PROT_RW, MAP_SHARED, fd, (long) (offset >> 12));
    return (r < 0 && r > -4096) ? 0 : (volatile void *) r;
}

/* Replaces one page at `at` with an anonymous inaccessible mapping: reserved, with no page behind it. */
static int
sys_reserve_page(volatile void *at)
{
    long r = sys6(SYS_MMAP2, (long) at, 4096, PROT_NONE, MAP_PRIVATE | MAP_FIXED | MAP_ANONYMOUS, -1, 0);
    return r == (long) at ? 0 : -1;
}

/* ---- platform ---- */

struct nvc_file {
    long fd;
    int  used;
};

static nvc_file files[4];

nvc_file *
plat_create(const char *name)
{
    unsigned i;
    for (i = 0; i < 4; i++)
        if (!files[i].used) {
            long fd = sys_open(name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd < 0)
                return 0;
            files[i].fd   = fd;
            files[i].used = 1;
            return &files[i];
        }
    return 0;
}

void
plat_write(nvc_file *f, const void *data, u32 size)
{
    if (f)
        sys3(SYS_WRITE, f->fd, (long) data, (long) size);
}

void
plat_sync(nvc_file *f)
{
    if (f)
        sys3(SYS_FSYNC, f->fd, 0, 0);
}

void
plat_close(nvc_file *f)
{
    if (!f)
        return;
    sys3(SYS_FSYNC, f->fd, 0, 0);
    sys3(SYS_CLOSE, f->fd, 0, 0);
    f->used = 0;
}

void
plat_console(const char *text)
{
    u32 len = 0;
    while (text[len])
        len++;
    sys3(SYS_WRITE, 1, (long) text, (long) len);
}

u32
plat_ms(void)
{
    struct {
        long sec, usec;
    } tv;
    sys3(SYS_GETTIMEOFDAY, (long) &tv, 0, 0);
    return (u32) tv.sec * 1000u + (u32) tv.usec / 1000u;
}

void
plat_pause(void)
{
    sys3(SYS_SCHED_YIELD, 0, 0, 0);
}

void *
memset(void *d, int c, size_t n)
{
    nvc_fill(d, c, (u32) n);
    return d;
}

void *
memcpy(void *d, const void *s, size_t n)
{
    nvc_copy(d, s, (u32) n);
    return d;
}

/* ---- RM ---- */

#define IOWR(nr, size) (0xC0000000u | (u32) (size) << 16 | 0x4600u | (nr))

enum { NR_ALLOC_ROOT   = 0x22,
       NR_ALLOC_DEVICE = 0x23,
       NR_CTXDMA_PTR   = 0x24,
       NR_CHANNEL_DMA  = 0x26,
       NR_MEMORY       = 0x27,
       NR_FREE         = 0x29,
       NR_ALLOC        = 0x2B,
       NR_SUBDEVICE    = 0x2D,
       NR_MAP          = 0x4E,
       NR_CTXDMA       = 0x54,
       NR_BIND         = 0x59,
       NR_CARD_INFO    = 0xC8 };

#define H_DEVICE    0x4E0D0001u
#define H_SUB       0x4E0D0007u
#define H_FB        0x4E0D0002u
#define H_PUSH      0x4E0D0003u
#define H_NOTIFY    0x4E0D0004u
#define H_VRAM      0x4E0D0005u
#define H_SYS       0x4E0D0006u
#define H_MEM       0x4E0D0010u /* H_MEM to H_MEM + 3 the front end's memory, the cases' context DMAs' after it */
#define H_CHAN      0x4E0D0100u
#define H_PUSH1     0x4E0D0008u /* channel 1's push buffer, on memory H_MEM + 3 */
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

static long      ctl = -1, dev = -1;
static int       v96; /* 96.43 interface */
static u32       client, reg_address;
static chan_slot chans[2], *cur = &chans[0];

static u32
rm(long fd, u32 nr, u32 *block, u32 size, unsigned status_word)
{
    block[status_word] = NVC_NO_CALL;
    if (sys_ioctl(fd, IOWR(nr, size), block) < 0)
        return NVC_NO_CALL;
    return block[status_word];
}

static u32
rm_free(u32 parent, u32 handle)
{
    u32 b[4] = { client, parent, handle, 0 };
    return rm(ctl, NR_FREE, b, 0x10, 3);
}

/* System memory (class 3Eh) mapped into this process; `cpu` gets the mapping. */
static u32
sysmem(u32 handle, u32 bytes, volatile u8 **cpu)
{
    u32 b[12], status;
    nvc_fill(b, 0, sizeof(b));
    b[0]   = client;
    b[1]   = H_DEVICE;
    b[2]   = handle;
    b[3]   = 0x3E;
    b[4]   = 0x1010;
    b[8]   = bytes - 1;
    status = rm(dev, NR_MEMORY, b, 0x30, 10);
    if (!status) {
        *cpu = (volatile u8 *) sys_mmap(dev, b[6], bytes);
        if (!*cpu)
            status = NVC_NO_CALL;
    }
    return status;
}

/* NVOS39: a context DMA on a memory handle. */
static u32
ctxdma(u32 handle, u32 flags, u32 memory, u32 offset, u32 limit)
{
    u32 b[12] = { client, handle, 0x02, flags, 0, memory, offset, 0, limit, 0, 0, 0 };
    return rm(ctl, NR_CTXDMA, b, 0x30, 10);
}

static u32
open_channel(nvc *n, chan_slot *c)
{
    static const u32 classes[] = { 0x206E, 0x6E, 0x6C };
    unsigned         i;
    u32              status = NVC_NO_CALL;
    for (i = 0; i < 3; i++) {
        volatile u32 *control = 0;
        if (!v96) {
            u32 b[12] = { client, H_DEVICE, c->handle, classes[i], 0, c->push_handle, 0, 0, 0, 0, 0, 0 };
            status    = rm(dev, NR_CHANNEL_DMA, b, 0x30, 10);
            if (!status)
                control = (volatile u32 *) sys_mmap(dev, reg_address + b[8], 0x10000);
        } else {
            u32 params[6] = { 0, c->push_handle, 0, 0, 0, 0 };
            u32 b[8]      = { client, H_DEVICE, c->handle, classes[i], (u32) params, 0, 0, 0 };
            status        = rm(ctl, NR_ALLOC, b, 0x20, 6);
            if (!status) {
                u32 m[12]   = { client, H_DEVICE, c->handle, 0, 0, 0, 0x1000, 0, 0, 0, 0, 0 };
                u32 bind[4] = { client, c->handle, c->push_handle, 0 };
                status      = rm(ctl, NR_MAP, m, 0x30, 10);
                if (!status)
                    control = (volatile u32 *) sys_mmap(dev, m[8], 0x1000);
                if (!status)
                    status = rm(ctl, NR_BIND, bind, 0x10, 3);
            }
        }
        nvc_log(n, "channel class %Xh handle %08X: RM status %08X control %08X", classes[i], c->handle, status,
                (u32) control);
        if (!status && control) {
            c->cls  = classes[i];
            c->open = 1;
            nvc_push_init(&c->push, c->push.buf, c->push_bytes, control, n->timeout_ms);
            return 0;
        }
        if (!status)
            rm_free(H_DEVICE, c->handle);
    }
    return status ? status : NVC_NO_CALL;
}

static u32
fe_alloc(nvc *n, u32 handle, u32 cls)
{
    u32 b[8] = { client, cur->handle, handle, cls, 0, 0, 0, 0 };
    (void) n;
    return rm(ctl, NR_ALLOC, b, 0x20, 6);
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
            u32          status = sysmem(H_MEM + 3, PUSH1_BYTES, &cpu);
            if (!status)
                status = ctxdma(H_PUSH1, 0, H_MEM + 3, 0, PUSH1_BYTES - 1);
            nvc_log(n, "channel 1 push buffer context DMA: RM status %08X", status);
            if (status)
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

/* NV_ESC_RM_ALLOC_CONTEXT_DMA (24h, NVOS03 as on Windows: client, handle, class, flags, pointer, limit, status at
   word 8) over a pointer in this process. 71.86's RM takes only pages the module itself allocated: it looks up each
   page of the range in this process's page tables (nv_get_user_phys_address) and then in the module's allocations
   (nv_find_nv_mapping, nv_find_dma_mapping), and refuses the object at the first page not present or not its own,
   with status FFFFFFFFh (its internal -1, passed through). So the pages are class 3Eh memory mapped here, and the
   reserved page is an anonymous mapping without access over one of them. 96.43 has no such call here. */
static u32
fe_ctxdma(nvc *n, u32 handle, u32 flags, u32 pages, u32 hole, u32 limit, volatile u8 **cpu)
{
    static u32   mem_handle = H_MEM + 4;
    volatile u8 *mem;
    u32          status, i;
    if (v96)
        return NVC_NO_CALL;
    status = sysmem(mem_handle, pages * 4096, &mem);
    nvc_log(n, "  memory %08X of %u pages: RM status %08X", mem_handle, pages, status);
    mem_handle++;
    if (status)
        return status;
    for (i = 0; i < pages; i++)
        if (i != hole)
            mem[i * 4096] = 0;
    if (hole < pages && sys_reserve_page(mem + hole * 4096)) {
        nvc_log(n, "  could not reserve page %u", hole);
        return NVC_NO_CALL;
    }
    {
        u32  b[10] = { client, handle, 0x02, flags, (u32) mem, 0, limit, 0, NVC_NO_CALL, 0 };
        long r     = sys_ioctl(ctl, IOWR(NR_CTXDMA_PTR, 0x28), b);
        nvc_log(n, "  NV_ESC_RM_ALLOC_CONTEXT_DMA: ioctl %d, status word %08X", (int) r, b[8]);
        status = r < 0 ? NVC_NO_CALL : b[8];
    }
    if (!status)
        *cpu = mem;
    return status;
}

static const nvc_rm rm_ops = { "linux-nvidiactl", fe_alloc, fe_free, fe_methods, fe_kick, fe_reopen,
                               fe_select, fe_close, fe_release, fe_ctxdma };

static int
run(int argc, char **argv)
{
    static nvc   n;
    static u32   card[8 * 40 / 4];
    u32          b[12], status, fb_address = 0, fb_size = 0, test_off;
    volatile u8 *cpu, *fb;

    argc = nvc_args(&n, argc, argv);
    if (!n.log)
        return 2;
    nvc_fmt(n.frontend, sizeof(n.frontend), "linux");
    n.rm = &rm_ops;

    ctl = sys_open("/dev/nvidiactl", O_RDWR, 0);
    if (ctl < 0) {
        nvc_log(&n, "open /dev/nvidiactl failed (%d)", (int) ctl);
        goto done;
    }
    /* CARD_INFO: 8 x 40-byte u32 records on 71.86, 8 x 28-byte packed ones on 96.43 (the size picks the layout). */
    nvc_fill(card, 0, sizeof(card));
    card[0] = 0xFFFFFFFFu;
    if (sys_ioctl(ctl, IOWR(NR_CARD_INFO, 8 * 40), card) >= 0) {
        reg_address = card[6];
        fb_address  = card[8];
        fb_size     = card[9];
        n.pci_id    = card[3] | card[4] << 16;
    } else {
        nvc_fill(card, 0, sizeof(card));
        card[0] = 0xFFFFFFFFu;
        if (sys_ioctl(ctl, IOWR(NR_CARD_INFO, 8 * 28), card) < 0) {
            nvc_log(&n, "CARD_INFO failed");
            goto done;
        }
        v96         = 1;
        reg_address = card[3];
        fb_address  = card[5];
        fb_size     = card[6];
        n.pci_id    = (card[1] & 0xFFFF) | (card[1] >> 16) << 16;
    }
    nvc_log(&n, "card: %s interface, registers %08X, frame buffer %08X size %08X", v96 ? "96.43" : "71.86",
            reg_address, fb_address, fb_size);

    /* The first open of /dev/nvidia0 brings the adapter up (X does it otherwise), before the device allocation. */
    dev = sys_open("/dev/nvidia0", O_RDWR, 0);
    if (dev < 0) {
        nvc_log(&n, "open /dev/nvidia0 failed (%d)", (int) dev);
        goto done;
    }
    nvc_fill(b, 0, sizeof(b));
    status = rm(ctl, NR_ALLOC_ROOT, b, 0x0C, 2);
    client = b[0];
    nvc_log(&n, "root: RM status %08X client %08X", status, client);
    if (status)
        goto done;
    nvc_fill(b, 0, sizeof(b));
    b[0]   = client;
    b[1]   = H_DEVICE;
    b[2]   = 0x80;
    status = rm(ctl, NR_ALLOC_DEVICE, b, 0x20, 6);
    nvc_log(&n, "device: RM status %08X", status);
    if (status)
        goto out;
    if (v96) {
        u32 s[5] = { client, H_DEVICE, H_SUB, 0x2080, 0 };
        nvc_log(&n, "subdevice: RM status %08X", rm(ctl, NR_SUBDEVICE, s, 0x14, 4));
    }

    nvc_fill(b, 0, sizeof(b));
    b[0]   = client;
    b[1]   = H_DEVICE;
    b[2]   = H_FB;
    b[3]   = 0x40;
    b[4]   = 0x10000;
    status = rm(dev, NR_MEMORY, b, 0x30, 10);
    nvc_log(&n, "frame buffer memory: RM status %08X limit %08X", status, b[8]);
    if (status)
        goto out;

    /* Test VRAM: 1 MB from the middle of VRAM (the RM's limit; CARD_INFO's size is the BAR's). */
    test_off = ((b[8] + 1) / 2) & ~0xFFFFu;
    fb       = (volatile u8 *) sys_mmap(dev, fb_address + test_off, TEST_BYTES);
    if (!fb) {
        nvc_log(&n, "mmap of the frame buffer failed");
        goto out;
    }
    n.vram.cpu  = fb;
    n.vram.size = TEST_BYTES;
    n.vram.vram = 1;
    n.vram.cls  = 0x02;

    status = sysmem(H_MEM, PUSH_BYTES, &cpu);
    nvc_log(&n, "push buffer memory: RM status %08X", status);
    if (status)
        goto out;
    chans[0].push.buf    = (volatile u32 *) cpu;
    chans[0].push_bytes  = PUSH_BYTES;
    chans[0].push_handle = H_PUSH;
    status               = ctxdma(H_PUSH, 0, H_MEM, 0, PUSH_BYTES - 1);
    nvc_log(&n, "push buffer context DMA: RM status %08X", status);
    if (status)
        goto out;
    status = sysmem(H_MEM + 1, 4096, &cpu);
    if (!status)
        status = ctxdma(H_NOTIFY, 0x100002, H_MEM + 1, 0, 0x1F);
    nvc_log(&n, "notifier context DMA: RM status %08X", status);
    if (status)
        goto out;
    n.notify.cpu    = cpu;
    n.notify.size   = 0x20;
    n.notify.handle = H_NOTIFY;
    n.notify.cls    = 0x02;
    status          = ctxdma(H_VRAM, 0, H_FB, test_off, TEST_BYTES - 1);
    nvc_log(&n, "test VRAM context DMA at VRAM %08X: RM status %08X", test_off, status);
    if (status)
        goto out;
    n.vram.handle = H_VRAM;
    if (!sysmem(H_MEM + 2, SYS_BYTES, &cpu) && !ctxdma(H_SYS, 0, H_MEM + 2, 0, SYS_BYTES - 1)) {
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

/* Entry: argc and argv on the initial stack. */
void __attribute__((used))
start_c(long *sp)
{
    int    argc = (int) sp[0];
    char **argv = (char **) (sp + 1);
    sys3(SYS_EXIT, run(argc > 0 ? argc - 1 : 0, argv + 1), 0, 0);
}

__asm__(".globl _start\n"
        "_start:\n"
        "  xor %ebp, %ebp\n"
        "  mov %esp, %eax\n"
        "  and $-16, %esp\n"
        "  sub $12, %esp\n"
        "  push %eax\n"
        "  call start_c\n"
        "  hlt\n");
