/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The 86Box services an NVIDIA device needs, for tests that run
 *          a whole device; vid_nv_device_stubs.h describes them.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include <86box/device.h>
#include <86box/i2c.h>
#include <86box/io.h>
#include <86box/mem.h>
#include <86box/pci.h>
#include <86box/plat.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_ddc.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include "../../src/cpu/cpu.h"
#include "vid_nv_device_stubs.h"

#define NV_TEST_TIMERS 16

uint8_t  nv_test_system[NV_TEST_SYSTEM_SIZE];
uint32_t nv_test_bus_reads[NV_TEST_BUS_READS][2];
unsigned nv_test_bus_read_count;
int      nv_test_irq;
unsigned nv_test_recalcs;
unsigned nv_test_lut_lookups;
int      nv_test_core_bpp;
int      nv_test_video_bus = -1;

uint64_t    tsc;
uint64_t    TIMER_USEC = 1000ull << 32;
double      cpuclock   = 1000000000.0;
double      pci_timing;
double      agp_timing;
int         monitor_index_global;
cpu_state_t cpu_state; /* only its cycles: what the card's bus accesses charged */
uint32_t   *video_15to32;
uint32_t   *video_16to32;

static pc_timer_t *timers[NV_TEST_TIMERS];
static unsigned    timer_count;
static monitor_t   monitor;

void
nv_test_reset(void)
{
    tsc         = 0;
    pci_timing  = 30.0;
    agp_timing  = 15.0;
    timer_count = 0;
    memset(nv_test_system, 0, sizeof(nv_test_system));
    nv_test_bus_read_count = 0;
    nv_test_irq            = 0;
    nv_test_recalcs        = 0;
    nv_test_lut_lookups    = 0;
    nv_test_core_bpp       = 0;
    nv_test_video_bus      = -1;
    cycles                 = 0;
    memset(&monitor, 0, sizeof(monitor));
}

int
nv_test_bus_clocks(void)
{
    return -cycles;
}

/* Logging */

void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

void
always_log(const char *fmt, ...)
{
    (void) fmt;
}

void
fatal(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    exit(EXIT_FAILURE);
}

uint32_t
plat_get_ticks(void)
{
    return 0;
}

/* Timers */

void
timer_add(pc_timer_t *timer, void (*callback)(void *priv), void *priv, int start_timer)
{
    timer->callback = callback;
    timer->priv     = priv;
    timer->flags    = 0;
    if (timer_count < NV_TEST_TIMERS)
        timers[timer_count++] = timer;
    if (start_timer)
        timer_enable(timer);
}

void
timer_enable(pc_timer_t *timer)
{
    timer->flags |= TIMER_ENABLED;
}

void
timer_disable(pc_timer_t *timer)
{
    timer->flags &= ~TIMER_ENABLED;
}

static pc_timer_t *
next_timer(void)
{
    pc_timer_t *next = NULL;

    for (unsigned i = 0; i < timer_count; i++)
        if ((timers[i]->flags & TIMER_ENABLED) && (!next || timers[i]->ts_integer < next->ts_integer))
            next = timers[i];
    return next;
}

void
nv_test_run_to(uint64_t ns)
{
    pc_timer_t *timer;

    for (unsigned fired = 0; (timer = next_timer()) && timer->ts_integer <= ns && fired < 100000; fired++) {
        if (timer->ts_integer > tsc)
            tsc = timer->ts_integer;
        timer_disable(timer);
        timer->callback(timer->priv);
    }
    tsc = ns;
}

uint64_t
nv_test_wakeup(void)
{
    const pc_timer_t *timer = next_timer();

    if (!timer)
        return 0;
    return timer->ts_integer > tsc ? timer->ts_integer - tsc : 1;
}

/* System memory, and the interrupt line */

uint8_t
mem_readb_phys(uint32_t addr)
{
    return addr < NV_TEST_SYSTEM_SIZE ? nv_test_system[addr] : 0xff;
}

uint32_t
mem_readl_phys(uint32_t addr)
{
    uint32_t value = 0;

    for (unsigned i = 0; i < 4; i++)
        value |= (uint32_t) mem_readb_phys(addr + i) << (8 * i);
    return value;
}

uint32_t
mem_read_phys_block(void *dest, uint32_t addr, uint32_t len)
{
    uint8_t *bytes = dest;

    if (nv_test_bus_read_count < NV_TEST_BUS_READS) {
        nv_test_bus_reads[nv_test_bus_read_count][0] = addr;
        nv_test_bus_reads[nv_test_bus_read_count][1] = len;
    }
    nv_test_bus_read_count++;
    for (uint32_t i = 0; i < len; i++)
        bytes[i] = mem_readb_phys(addr + i);
    return len;
}

void
mem_writeb_phys(uint32_t addr, uint8_t val)
{
    if (addr < NV_TEST_SYSTEM_SIZE)
        nv_test_system[addr] = val;
}

uint32_t
mem_write_phys_block(const void *src, uint32_t addr, uint32_t len)
{
    const uint8_t *bytes = src;

    for (uint32_t i = 0; i < len; i++)
        mem_writeb_phys(addr + i, bytes[i]);
    return len;
}

const uint8_t *
agpgart_bus_ptr(uint32_t addr, uint32_t len)
{
    (void) addr;
    (void) len;
    return NULL;
}

void
pci_irq(uint8_t slot, uint8_t pci_int, int level, int set, uint8_t *irq_state)
{
    (void) slot;
    (void) pci_int;
    (void) level;
    if (irq_state)
        *irq_state = (uint8_t) set;
    nv_test_irq = set;
}

void
pci_add_card(uint8_t add_type, uint8_t (*read)(int func, int addr, int len, void *priv),
             void (*write)(int func, int addr, int len, uint8_t val, void *priv), void *priv, uint8_t *slot)
{
    (void) add_type;
    (void) read;
    (void) write;
    (void) priv;
    *slot = 0;
}

/* Mappings and ports */

void
mem_mapping_add(mem_mapping_t *map, uint32_t base, uint32_t size, uint8_t (*read_b)(uint32_t addr, void *priv),
                uint16_t (*read_w)(uint32_t addr, void *priv), uint32_t (*read_l)(uint32_t addr, void *priv),
                void (*write_b)(uint32_t addr, uint8_t val, void *priv),
                void (*write_w)(uint32_t addr, uint16_t val, void *priv),
                void (*write_l)(uint32_t addr, uint32_t val, void *priv), uint8_t *exec, uint32_t flags, void *priv)
{
    memset(map, 0, sizeof(*map));
    map->base    = base;
    map->size    = size;
    map->read_b  = read_b;
    map->read_w  = read_w;
    map->read_l  = read_l;
    map->write_b = write_b;
    map->write_w = write_w;
    map->write_l = write_l;
    map->exec    = exec;
    map->flags   = flags;
    map->priv    = priv;
}

void
mem_mapping_set_handler(mem_mapping_t *map, uint8_t (*read_b)(uint32_t addr, void *priv),
                        uint16_t (*read_w)(uint32_t addr, void *priv), uint32_t (*read_l)(uint32_t addr, void *priv),
                        void (*write_b)(uint32_t addr, uint8_t val, void *priv),
                        void (*write_w)(uint32_t addr, uint16_t val, void *priv),
                        void (*write_l)(uint32_t addr, uint32_t val, void *priv))
{
    map->read_b  = read_b;
    map->read_w  = read_w;
    map->read_l  = read_l;
    map->write_b = write_b;
    map->write_w = write_w;
    map->write_l = write_l;
}

void
mem_mapping_set_addr(mem_mapping_t *map, uint32_t base, uint32_t size)
{
    map->base   = base;
    map->size   = size;
    map->enable = 1;
}

void
mem_mapping_enable(mem_mapping_t *map)
{
    map->enable = 1;
}

void
mem_mapping_disable(mem_mapping_t *map)
{
    map->enable = 0;
}

void
io_sethandler(uint16_t base, uint16_t size, uint8_t (*inb)(uint16_t port, void *priv),
              uint16_t (*inw)(uint16_t port, void *priv), uint32_t (*inl)(uint16_t port, void *priv),
              void (*outb)(uint16_t port, uint8_t val, void *priv), void (*outw)(uint16_t port, uint16_t val, void *priv),
              void (*outl)(uint16_t port, uint32_t val, void *priv), void *priv)
{
    (void) base;
    (void) size;
    (void) inb;
    (void) inw;
    (void) inl;
    (void) outb;
    (void) outw;
    (void) outl;
    (void) priv;
}

void
io_removehandler(uint16_t base, uint16_t size, uint8_t (*inb)(uint16_t port, void *priv),
                 uint16_t (*inw)(uint16_t port, void *priv), uint32_t (*inl)(uint16_t port, void *priv),
                 void (*outb)(uint16_t port, uint8_t val, void *priv),
                 void (*outw)(uint16_t port, uint16_t val, void *priv),
                 void (*outl)(uint16_t port, uint32_t val, void *priv), void *priv)
{
    io_sethandler(base, size, inb, inw, inl, outb, outw, outl, priv);
}

/* The video BIOS: a blank image of the size asked for. */
int
rom_init(rom_t *rom, const char *fn, uint32_t address, int size, int mask, int file_offset, uint32_t flags)
{
    (void) fn;
    (void) file_offset;
    (void) flags;
    rom->rom  = malloc(size);
    rom->sz   = size;
    rom->mask = mask;
    if (!rom->rom)
        return -1;
    memset(rom->rom, 0xff, size);
    (void) address;
    return 0;
}

/* A board's configuration: its options at their defaults. */
int
device_get_config_int(const char *name)
{
    (void) name;
    return 1;
}

int
rom_present(const char *fn)
{
    (void) fn;
    return 1;
}

#ifdef NV_TEST_DDC_MONITOR
/* The real I2C bus, GPIO lines and EDID monitor are linked in; what they need of 86Box: */

int  monitor_edid;
char monitor_edid_path[1024];

void
pclog_ex(const char *fmt, va_list ap)
{
    (void) fmt;
    (void) ap;
}

char *
plat_get_string(int id)
{
    (void) id;
    return "";
}

size_t
ddc_load_edid(char *path, uint8_t *buf, size_t size)
{
    (void) path;
    (void) buf;
    (void) size;
    return 0;
}

int
ui_msgbox_header(int flags, char *header, char *message)
{
    (void) flags;
    (void) header;
    (void) message;
    return 0;
}
#else
/* No DDC monitor */

void *
i2c_gpio_init(char *bus_name)
{
    (void) bus_name;
    return &monitor;
}

void
i2c_gpio_close(void *dev_handle)
{
    (void) dev_handle;
}

void
i2c_gpio_set(void *dev_handle, uint8_t scl, uint8_t sda)
{
    (void) dev_handle;
    (void) scl;
    (void) sda;
}

uint8_t
i2c_gpio_get_scl(void *dev_handle)
{
    (void) dev_handle;
    return 1;
}

uint8_t
i2c_gpio_get_sda(void *dev_handle)
{
    (void) dev_handle;
    return 1;
}

void *
i2c_gpio_get_bus(void *dev_handle)
{
    return dev_handle;
}

void *
ddc_init(void *i2c)
{
    return i2c;
}

void
ddc_close(void *priv)
{
    (void) priv;
}
#endif

void
video_inform_monitor(int type, const video_timings_t *ptr, int monitor_index)
{
    (void) type;
    (void) monitor_index;
    nv_test_video_bus = ptr ? ptr->type : -1;
}

/* The SVGA core: video memory, the VGA registers the device does not own, and timings from them. */

static uint32_t
conv_16to32(svga_t *svga, uint16_t color, uint8_t bpp) /* as vid_svga.c's */
{
    (void) svga;
    return bpp == 15 ? video_15to32[color] : video_16to32[color];
}

int
svga_init(const device_t *info, svga_t *svga, void *priv, int memsize, void (*recalctimings_ex)(struct svga_t *svga),
          uint8_t (*video_in)(uint16_t addr, void *priv), void (*video_out)(uint16_t addr, uint8_t val, void *priv),
          void (*hwcursor_draw)(struct svga_t *svga, int displine),
          void (*overlay_draw)(struct svga_t *svga, int displine))
{
    (void) info;
    (void) video_in;
    (void) video_out;
    memset(svga, 0, sizeof(*svga));
    svga->priv              = priv;
    svga->vram              = calloc(1, memsize);
    svga->changedvram       = calloc(1, memsize >> 12);
    svga->vram_max          = memsize;
    svga->vram_mask         = memsize - 1;
    svga->vram_display_mask = memsize - 1;
    svga->monitor           = &monitor;
    svga->recalctimings_ex  = recalctimings_ex;
    svga->hwcursor_draw     = hwcursor_draw;
    svga->overlay_draw      = overlay_draw;
    svga->conv_16to32       = conv_16to32;
    svga->miscout           = 1;
    svga->chain4            = 1;
    svga->bpp               = 8;
    /* the A0000h window, as svga_init maps it for a PCI card, onto the stubs below */
    svga->read  = svga_read;
    svga->write = svga_write;
    mem_mapping_add(&svga->mapping, 0xa0000, 0x20000, svga_read, NULL, NULL, svga_write, NULL, NULL, NULL, 0, svga);
    return 0;
}

void
svga_close(svga_t *svga)
{
    free(svga->vram);
    free(svga->changedvram);
}

void
nv_test_recompute(svga_t *svga)
{
    svga->memaddr_latch = ((uint32_t) svga->crtc[0x0c] << 8) | svga->crtc[0x0d];
    svga->rowoffset     = svga->crtc[0x13];
    svga->hdisp_time    = 0;
    svga->htotal        = svga->crtc[0] + 5; /* as svga_recalctimings, before the card's extensions */
    /* the width as svga_recalctimings leaves it: character clocks of 8 pixels in a graphics mode, 9 in a text mode
       (8 with SR01 bit 0), twice that with the half dot clock (SR01 bit 3), or, with the screen off (SR01 bit 5) or
       the CRTC stopped (CR17 bit 7 clear), character clocks */
    svga->scrblank       = svga->seqregs[1] & 0x20;
    svga->hdisp          = svga->crtc[1] + 1;
    svga->dots_per_clock = 1;
    if (!svga->scrblank && (svga->crtc[0x17] & 0x80)) {
        const int text       = !(svga->gdcreg[6] & 1) && !(svga->attrregs[0x10] & 1);
        svga->dots_per_clock = (text && !(svga->seqregs[1] & 1) ? 9 : 8) << ((svga->seqregs[1] & 8) ? 1 : 0);
        svga->hdisp *= svga->dots_per_clock;
    }
    svga->vtotal = svga->dispend = svga->vsyncstart = svga->vblankstart = 0;
    svga->interlace                                                     = 0; /* as svga_recalctimings, which leaves it to the card */
    /* the horizontal blank and the line compare, as svga_recalctimings computes them */
    svga->hblankstart     = svga->crtc[2];
    svga->hblank_end_val  = (svga->crtc[3] & 0x1f) | ((svga->crtc[5] & 0x80) ? 0x20 : 0x00);
    svga->hblank_end_mask = 0x3f;
    svga->split           = (svga->crtc[0x18] | ((svga->crtc[7] & 0x10) << 4) | ((svga->crtc[9] & 0x40) << 3)) + 1;
    svga->clock           = cpuclock * (double) (1ull << 32) / ((svga->miscout & 4) ? 28322000.0 : 25175000.0);
    nv_test_core_bpp      = svga->bpp; /* svga_recalctimings picks the renderer before the card's extensions */
    if (svga->recalctimings_ex)
        svga->recalctimings_ex(svga);
}

void
svga_recalctimings(svga_t *svga)
{
    nv_test_recalcs++;
    nv_test_recompute(svga);
}

void
svga_set_ramdac_type(svga_t *svga, int type)
{
    svga->ramdac_type = type;
}

uint32_t
svga_lookup_lut_ram(svga_t *svga, uint32_t val) /* as vid_svga_render.c's */
{
    nv_test_lut_lookups++;
    if (!svga->lut_map)
        return val;
    return makecol32(getcolr(svga->pallook[getcolr(val)]), getcolg(svga->pallook[getcolg(val)]),
                     getcolb(svga->pallook[getcolb(val)]));
}

uint8_t
svga_in(uint16_t addr, void *priv)
{
    svga_t *svga = priv;

    switch (addr) {
        case 0x3c4:
            return svga->seqaddr;
        case 0x3c5:
            return svga->seqregs[svga->seqaddr];
        case 0x3cc:
            return svga->miscout;
        case 0x3c1: /* as svga_in */
            return svga->attrregs[svga->attraddr];
        case 0x3da:
            svga->attrff = 0;
            return 0;
        default:
            return 0xff;
    }
}

void
svga_out(uint16_t addr, uint8_t val, void *priv)
{
    svga_t *svga = priv;

    switch (addr) {
        case 0x3c2:
            svga->miscout = val;
            break;
        case 0x3c4:
            svga->seqaddr = val;
            break;
        case 0x3c5:
            svga->seqregs[svga->seqaddr] = val;
            if (svga->seqaddr == 4) /* as svga_out */
                svga->chain4 = val & 8;
            break;
        case 0x3ce:
            svga->gdcaddr = val & 0x0f;
            break;
        case 0x3cf:
            svga->gdcreg[svga->gdcaddr & 0x0f] = val;
            break;
        case 0x3c0: /* the attribute controller's index and data, as svga_out */
        case 0x3c1:
            if (!svga->attrff) {
                svga->attraddr            = val & 0x1f;
                svga->attr_palette_enable = val & 0x20;
            } else
                svga->attrregs[svga->attraddr & 0x1f] = val;
            svga->attrff ^= 1;
            break;
        case 0x3c8: /* the DAC's, as svga_out, of 8-bit components */
            svga->dac_addr = val;
            svga->dac_pos  = 0;
            break;
        case 0x3c9:
            if (svga->dac_pos == 0)
                svga->dac_r = val;
            else if (svga->dac_pos == 1)
                svga->dac_g = val;
            else
                svga->pallook[svga->dac_addr++ & 0xff] = makecol32(svga->dac_r, svga->dac_g, val);
            svga->dac_pos = (svga->dac_pos + 1) % 3;
            break;
        default:
            break;
    }
}

/* The VGA window A0000h-BFFFFh as plain bytes, FFh until written: no planes or modes. */
static uint8_t vga_window[0x20000];
static uint8_t vga_window_written[0x20000];

uint8_t
svga_read(uint32_t addr, void *priv)
{
    (void) priv;
    addr &= 0x1ffff;
    return vga_window_written[addr] ? vga_window[addr] : 0xff;
}

void
svga_write(uint32_t addr, uint8_t val, void *priv)
{
    (void) priv;
    addr &= 0x1ffff;
    vga_window[addr]         = val;
    vga_window_written[addr] = 1;
}

/* As vid_svga_render.c's 8 bpp renderer draws a line: from x_add, which a pel pan (scrollcache) puts left of the
   screen, hdisp + scrollcache pixels, a dword for each four read through the remap where there is one, each byte its
   palette index here. */
void
svga_render_8bpp_highres(svga_t *svga)
{
    if (!svga->monitor->target_buffer || svga->displine + svga->y_add < 0)
        return;
    uint32_t *p         = &svga->monitor->target_buffer->line[svga->displine + svga->y_add][svga->x_add];
    svga->lastline_draw = svga->displine;
    for (int x = 0; x <= svga->hdisp + svga->scrollcache; x += 4) {
        const uint32_t addr = svga->remap_required ? svga->remap_func(svga, svga->memaddr) : svga->memaddr;
        const uint32_t dat  = *(const uint32_t *) &svga->vram[addr & svga->vram_display_mask];
        for (int i = 0; i < 4; i++)
            *p++ = (dat >> (8 * i)) & 0xff;
        svga->memaddr += 4;
    }
}

void
svga_render_15bpp_highres(svga_t *svga)
{
    (void) svga;
}

void
svga_render_16bpp_highres(svga_t *svga)
{
    (void) svga;
}

void
svga_render_32bpp_highres(svga_t *svga)
{
    (void) svga;
}

/* Input recording: no files. */

void *
gzopen64(const char *path, const char *mode)
{
    (void) path;
    (void) mode;
    return NULL;
}

int
gzclose(void *file)
{
    (void) file;
    return 0;
}

int
gzread(void *file, void *buf, unsigned len)
{
    (void) file;
    (void) buf;
    (void) len;
    return 0;
}

int
gzwrite(void *file, const void *buf, unsigned len)
{
    (void) file;
    (void) buf;
    (void) len;
    return 0;
}
