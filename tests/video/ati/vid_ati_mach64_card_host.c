/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The 86Box services the Mach64 card calls, for the card test:
 *          each does nothing, or answers from the board being made, and
 *          the ROM and NVR files it asks for are kept for the test to read.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/video/ati/vid_ati_mach64.h"
#include <86box/vid_ati_eeprom.h>
#include <86box/vid_ddc.h>
#include <86box/dma.h>
#include <86box/agpgart.h>
#include "vid_ati_mach64_card_host.h"

card_host_t card_host;

double      cpuclock      = 300000000.0;
int         cpu_pci_speed = 33333333;
cpu_state_t cpu_state;
uint64_t    timer_freq;
uint64_t    tsc;
uint64_t    TIMER_USEC = 1ULL << 32;
int         monitor_index_global;
monitor_t   monitors[MONITORS_NUM];
uint32_t   *video_15to32;
uint32_t   *video_16to32;
int         xga_active;

/* Something to point at, for the handles the services hand out. */
static uint8_t handle;

const device_t ics2595_device         = { .name = "ICS2595 clock (test)" };
const device_t ati68860_ramdac_device = { .name = "ATI 68860 RAMDAC (test)" };

void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

/* The bus trace's sink (vid_ati_trace.c); the card never turns it on. */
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
    abort();
}

/* The board's config: each entry as the user left it, its default. */
static const device_config_t *
config_of(const device_t *dev, const char *name)
{
    if (!dev || !dev->config)
        return NULL;
    for (const device_config_t *c = dev->config; c->type != CONFIG_END; c++)
        if (!strcmp(c->name, name))
            return c;
    return NULL;
}

static const device_config_bios_t *
bios_of(const device_t *dev, const char *internal_name)
{
    if (!dev || !dev->config)
        return NULL;
    for (const device_config_t *c = dev->config; c->type != CONFIG_END; c++)
        if (c->type == CONFIG_BIOS)
            for (const device_config_bios_t *b = c->bios; b->internal_name; b++)
                if (!strcmp(b->internal_name, internal_name))
                    return b;
    return NULL;
}

int
device_get_config_int(const char *name)
{
    const device_config_t *c = config_of(card_host.board, name);

    if (card_host.render_threads && !strcmp(name, "render_threads"))
        return card_host.render_threads;
    if (card_host.memory && !strcmp(name, "memory"))
        return card_host.memory;
    return c ? c->default_int : 0;
}

int
device_get_config_hex16(const char *name)
{
    return device_get_config_int(name);
}

const char *
device_get_config_bios(const char *name)
{
    const device_config_t *c = config_of(card_host.board, name);

    if (card_host.bios && !strcmp(name, "bios_ver"))
        return card_host.bios;
    return c ? c->default_string : NULL;
}

const char *
device_get_bios_file(const device_t *dev, const char *internal_name, unsigned int file_no)
{
    const device_config_bios_t *b = internal_name ? bios_of(dev, internal_name) : NULL;

    return b ? b->files[file_no] : NULL;
}

uint32_t
device_get_bios_local(const device_t *dev, const char *internal_name)
{
    const device_config_bios_t *b = internal_name ? bios_of(dev, internal_name) : NULL;

    return b ? b->local : 0;
}

uint64_t
device_get_bios_flags(const device_t *dev, const char *internal_name)
{
    const device_config_bios_t *b = internal_name ? bios_of(dev, internal_name) : NULL;

    return b ? b->flags : 0;
}

/* As video.c's: the memory within a BIOS's limits. */
void
video_clamp_vram(const uint64_t bios_flags, int *vram)
{
    const int min_ram = (int) (bios_flags & 0xff);
    const int max_ram = (int) ((bios_flags >> 8) & 0xff);

    if ((bios_flags & BIOS_LIMIT_MIN_MEMORY) && (*vram < min_ram))
        *vram = min_ram;
    if ((bios_flags & BIOS_LIMIT_MAX_MEMORY) && (*vram > max_ram))
        *vram = max_ram;
}

void *
device_add(UNUSED(const device_t *dev))
{
    return &handle;
}

void
video_inform_monitor(UNUSED(int type), UNUSED(const video_timings_t *ptr), UNUSED(int monitor_index))
{
}

void
video_force_resize_set_monitor(UNUSED(uint8_t res), UNUSED(int monitor_index))
{
}

int
rom_init(rom_t *rom, const char *fn, UNUSED(uint32_t address), int size, UNUSED(int mask), UNUSED(int file_offset),
         UNUSED(uint32_t flags))
{
    snprintf(card_host.rom, sizeof(card_host.rom), "%s", fn ? fn : "(none)");
    card_host.rom_size = size;
    rom->rom           = NULL;
    return 1;
}

int
rom_present(UNUSED(const char *fn))
{
    return 1;
}

uint8_t
rom_read(UNUSED(uint32_t addr), UNUSED(void *priv))
{
    return 0xff;
}

void
ati_eeprom_load(UNUSED(ati_eeprom_t *eeprom), char *fn, UNUSED(int type))
{
    snprintf(card_host.nvr, sizeof(card_host.nvr), "%s", fn);
}

void
ati_eeprom_load_default(ati_eeprom_t *eeprom, char *fn, int type, UNUSED(const uint16_t *image), UNUSED(int words))
{
    ati_eeprom_load(eeprom, fn, type);
}

int
ati_eeprom_read(UNUSED(ati_eeprom_t *eeprom))
{
    return 0;
}

void
ati_eeprom_write(UNUSED(ati_eeprom_t *eeprom), UNUSED(int ena), UNUSED(int clk), UNUSED(int dat))
{
}

int
svga_init(UNUSED(const device_t *info), svga_t *svga, void *priv, int memsize,
          void (*recalctimings_ex)(struct svga_t *svga),
          UNUSED(uint8_t (*video_in)(uint16_t addr, void *priv)),
          UNUSED(void (*video_out)(uint16_t addr, uint8_t val, void *priv)),
          void (*hwcursor_draw)(struct svga_t *svga, int displine),
          void (*overlay_draw)(struct svga_t *svga, int displine))
{
    svga->priv                = priv;
    svga->recalctimings_ex    = recalctimings_ex;
    svga->hwcursor_draw       = hwcursor_draw;
    svga->overlay_draw        = overlay_draw;
    svga->vram                = calloc(1, memsize);
    svga->vram_max            = memsize;
    svga->vram_mask           = memsize - 1;
    svga->decode_mask         = 0x7fffff;
    svga->changedvram         = calloc(memsize >> 12, 1);
    svga->monitor             = &monitors[0];
    card_host.svga_dac_cursor = !hwcursor_draw;
    return 0;
}

void
svga_close(svga_t *svga)
{
    free(svga->vram);
    free(svga->changedvram);
}

void
svga_recalctimings(UNUSED(svga_t *svga))
{
    card_host.recalcs++;
}

/* As svga's: CR11 bit 4 clear holds the retrace interrupt clear, bit 5
   set disables it. */
void
svga_vert_int_crtc_write(svga_t *svga)
{
    if (!svga->vert_int_update)
        return;
    if (!(svga->crtc[0x11] & 0x10))
        svga->vert_int = 0;
    svga->vert_int_update(svga);
}

int
svga_vert_int_active(const svga_t *svga)
{
    return svga->vert_int && !(svga->crtc[0x11] & 0x20);
}

void
svga_set_ramdac_type(UNUSED(svga_t *svga), UNUSED(int type))
{
}

uint8_t
svga_in(UNUSED(uint16_t addr), UNUSED(void *priv))
{
    return card_host.svga_in;
}

void
svga_out(uint16_t addr, uint8_t val, UNUSED(void *priv))
{
    card_host.svga_out_addr = addr;
    card_host.svga_out_val  = val;
}

/* The VGA core's memory handlers: the window shows video memory from its start, whatever the mode. */
static uint32_t
window_read(uint32_t addr, const void *priv, unsigned int bytes)
{
    const svga_t *svga = (const svga_t *) priv;
    uint32_t      val  = 0;

    memcpy(&val, svga->vram + (addr & svga->vram_mask), bytes);
    return val;
}

static void
window_write(uint32_t addr, uint32_t val, void *priv, unsigned int bytes)
{
    svga_t *svga = (svga_t *) priv;

    memcpy(svga->vram + (addr & svga->vram_mask), &val, bytes);
}

uint8_t
svga_read(uint32_t addr, void *priv)
{
    return (uint8_t) window_read(addr & 0xffff, priv, 1);
}

uint16_t
svga_readw(uint32_t addr, void *priv)
{
    return (uint16_t) window_read(addr & 0xffff, priv, 2);
}

uint32_t
svga_readl(uint32_t addr, void *priv)
{
    return window_read(addr & 0xffff, priv, 4);
}

void
svga_write(uint32_t addr, uint8_t val, void *priv)
{
    window_write(addr & 0xffff, val, priv, 1);
}

void
svga_writew(uint32_t addr, uint16_t val, void *priv)
{
    window_write(addr & 0xffff, val, priv, 2);
}

void
svga_writel(uint32_t addr, uint32_t val, void *priv)
{
    window_write(addr & 0xffff, val, priv, 4);
}

uint8_t
svga_read_linear(uint32_t addr, void *priv)
{
    return (uint8_t) window_read(addr, priv, 1);
}

uint16_t
svga_readw_linear(uint32_t addr, void *priv)
{
    return (uint16_t) window_read(addr, priv, 2);
}

uint32_t
svga_readl_linear(uint32_t addr, void *priv)
{
    return window_read(addr, priv, 4);
}

void
svga_write_linear(uint32_t addr, uint8_t val, void *priv)
{
    window_write(addr, val, priv, 1);
}

void
svga_writeb_linear(uint32_t addr, uint8_t val, void *priv)
{
    window_write(addr, val, priv, 1);
}

void
svga_writew_linear(uint32_t addr, uint16_t val, void *priv)
{
    window_write(addr, val, priv, 2);
}

void
svga_writel_linear(uint32_t addr, uint32_t val, void *priv)
{
    window_write(addr, val, priv, 4);
}

uint32_t
svga_decode_addr(UNUSED(svga_t *svga), uint32_t addr, UNUSED(int write))
{
    return addr;
}

uint8_t *
svga_debug_ptr_common(UNUSED(uint32_t addr), UNUSED(uint8_t linear), UNUSED(int write), UNUSED(svga_t *svga))
{
    return NULL;
}

void
svga_render_blank(UNUSED(svga_t *svga))
{
}

void
svga_render_8bpp_lowres(UNUSED(svga_t *svga))
{
}

void
svga_render_8bpp_highres(UNUSED(svga_t *svga))
{
}

void
svga_render_8bpp_clone_highres(UNUSED(svga_t *svga))
{
}

void
svga_render_15bpp_highres(UNUSED(svga_t *svga))
{
}

void
svga_render_16bpp_highres(UNUSED(svga_t *svga))
{
}

void
svga_render_24bpp_highres(UNUSED(svga_t *svga))
{
}

void
svga_render_32bpp_highres(UNUSED(svga_t *svga))
{
}

void
ati68860_hwcursor_draw(UNUSED(svga_t *svga), UNUSED(int displine))
{
}

uint8_t
ati68860_ramdac_in(UNUSED(uint16_t addr), UNUSED(int is_8514), UNUSED(void *priv), UNUSED(svga_t *svga))
{
    return 0xff;
}

void
ati68860_ramdac_out(UNUSED(uint16_t addr), UNUSED(uint8_t val), UNUSED(int is_8514), UNUSED(void *priv), UNUSED(svga_t *svga))
{
}

void
ati68860_ramdac_set_render(UNUSED(void *priv), UNUSED(svga_t *svga))
{
}

void
ati68860_set_ramdac_type(UNUSED(void *priv), UNUSED(int type))
{
}

double
ics2595_getclock(UNUSED(void *priv))
{
    return 25175000.0;
}

double
ics2595_getclock_entry(UNUSED(void *priv), UNUSED(int n))
{
    return 25175000.0;
}

void
ics2595_setclock(UNUSED(void *priv), UNUSED(double clock))
{
}

void
ics2595_write(UNUSED(void *priv), UNUSED(int strobe), UNUSED(int dat))
{
}

void
io_sethandler(uint16_t base, UNUSED(uint16_t size), uint8_t (*inb)(uint16_t port, void *priv),
              UNUSED(uint16_t (*inw)(uint16_t port, void *priv)), UNUSED(uint32_t (*inl)(uint16_t port, void *priv)),
              void (*outb)(uint16_t port, uint8_t val, void *priv), UNUSED(void (*outw)(uint16_t port, uint16_t val, void *priv)),
              UNUSED(void (*outl)(uint16_t port, uint32_t val, void *priv)), void *priv)
{
    if (base == 0x03c0)
        card_host.vga_ports = 1;
    /* GENENA (46E8h) and GENVS (102h): the others are the card's own ranges. */
    if (((base == 0x46e8) || (base == 0x0102)) && (card_host.io_count < 8)) {
        card_host.io_in[card_host.io_count]      = inb;
        card_host.io_out[card_host.io_count]     = outb;
        card_host.io_priv[card_host.io_count]    = priv;
        card_host.io_ports[card_host.io_count++] = base;
    }
}

void
io_removehandler(uint16_t base, uint16_t size, UNUSED(uint8_t (*inb)(uint16_t port, void *priv)),
                 UNUSED(uint16_t (*inw)(uint16_t port, void *priv)), UNUSED(uint32_t (*inl)(uint16_t port, void *priv)),
                 UNUSED(void (*outb)(uint16_t port, uint8_t val, void *priv)),
                 UNUSED(void (*outw)(uint16_t port, uint16_t val, void *priv)),
                 UNUSED(void (*outl)(uint16_t port, uint32_t val, void *priv)), UNUSED(void *priv))
{
    if ((base <= 0x03c0) && ((base + size) > 0x03c0))
        card_host.vga_ports = 0;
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
mem_mapping_add(mem_mapping_t *map, uint32_t base, uint32_t size, uint8_t (*read_b)(uint32_t addr, void *priv),
                uint16_t (*read_w)(uint32_t addr, void *priv), uint32_t (*read_l)(uint32_t addr, void *priv),
                void (*write_b)(uint32_t addr, uint8_t val, void *priv),
                void (*write_w)(uint32_t addr, uint16_t val, void *priv),
                void (*write_l)(uint32_t addr, uint32_t val, void *priv), UNUSED(uint8_t *exec),
                UNUSED(uint32_t flags), void *priv)
{
    map->base   = base;
    map->size   = size;
    map->enable = (size != 0);
    map->priv   = priv;
    mem_mapping_set_handler(map, read_b, read_w, read_l, write_b, write_w, write_l);
}

void
mem_mapping_set_addr(mem_mapping_t *map, uint32_t base, uint32_t size)
{
    map->base   = base;
    map->size   = size;
    map->enable = 1;
}

void
mem_mapping_disable(mem_mapping_t *map)
{
    map->enable = 0;
}

void
mem_mapping_set_base_ignore(UNUSED(mem_mapping_t *map), UNUSED(uint32_t base_ignore))
{
}

void
mem_mapping_set_p(mem_mapping_t *map, void *priv)
{
    map->priv = priv;
}

void
mem_debug_add(UNUSED(uint8_t (*read_b)(uint32_t addr, void *priv)), UNUSED(void (*write_b)(uint32_t addr, uint8_t val, void *priv)),
              UNUSED(mem_debug_ptr_t debug_ptr))
{
}

void
pci_add_card(UNUSED(uint8_t add_type), UNUSED(uint8_t (*read)(int func, int addr, int len, void *priv)),
             UNUSED(void (*write)(int func, int addr, int len, uint8_t val, void *priv)), UNUSED(void *priv), uint8_t *slot)
{
    *slot = 0;
}

void
pci_irq(UNUSED(uint8_t slot), UNUSED(uint8_t pci_int), UNUSED(int level), int set, UNUSED(uint8_t *irq_state))
{
    card_host.inta = set;
}

void
picint_common(UNUSED(uint16_t num), UNUSED(int level), UNUSED(int set), UNUSED(uint8_t *irq_state))
{
}

uint8_t *ram;

const uint8_t *
agpgart_bus_ptr(uint32_t addr, uint32_t len)
{
    const uint64_t at = (uint64_t) addr + card_host.agp_shift;

    if (!card_host.agp_plain || ((at + len) > sizeof(card_host.system_memory)))
        return NULL;
    return card_host.system_memory + at;
}

void
dma_bm_read(uint32_t PhysAddress, uint8_t *DataRead, uint32_t TotalSize, UNUSED(int TransferSize))
{
    if ((uint64_t) PhysAddress + TotalSize <= sizeof(card_host.system_memory))
        memcpy(DataRead, card_host.system_memory + PhysAddress, TotalSize);
}

void
dma_bm_write(uint32_t PhysAddress, const uint8_t *DataWrite, uint32_t TotalSize, UNUSED(int TransferSize))
{
    if ((uint64_t) PhysAddress + TotalSize <= sizeof(card_host.system_memory))
        memcpy(card_host.system_memory + PhysAddress, DataWrite, TotalSize);
}

void *
i2c_gpio_init(char *bus_name)
{
    return strncmp(bus_name, "ddc", 3) ? (void *) &handle : (void *) &card_host.ddc_bus;
}

void
i2c_gpio_close(UNUSED(void *dev_handle))
{
}

void *
i2c_gpio_get_bus(UNUSED(void *dev_handle))
{
    return &handle;
}

uint8_t
i2c_gpio_get_scl(UNUSED(void *dev_handle))
{
    return 1;
}

uint8_t
i2c_gpio_get_sda(UNUSED(void *dev_handle))
{
    return 1;
}

void
i2c_gpio_set(void *dev_handle, UNUSED(uint8_t scl), UNUSED(uint8_t sda))
{
    if (dev_handle == &card_host.ddc_bus)
        card_host.ddc_sets++;
}

uint8_t
i2c_start(UNUSED(void *bus_handle), UNUSED(uint8_t addr), UNUSED(uint8_t read))
{
    return 0;
}

uint8_t
i2c_read(UNUSED(void *bus_handle), UNUSED(uint8_t addr))
{
    return 0xff;
}

uint8_t
i2c_write(UNUSED(void *bus_handle), UNUSED(uint8_t addr), UNUSED(uint8_t data))
{
    return 0;
}

void
i2c_stop(UNUSED(void *bus_handle), UNUSED(uint8_t addr))
{
}

void *
ddc_init(UNUSED(void *i2c))
{
    return &handle;
}

void
ddc_close(UNUSED(void *priv))
{
}

uint8_t
log2i(uint32_t i)
{
    uint8_t r = 0;
    while (i >>= 1)
        r++;
    return r;
}

uint64_t
plat_timer_read(void)
{
    return 0;
}

/* The card's threads never run, unless the test has threads of its own (src/thread.cpp). */
#ifndef CARD_HOST_THREADS
thread_t *
thread_create_named(UNUSED(void (*thread_func)(void *param)), UNUSED(void *param), UNUSED(const char *name))
{
    return (thread_t *) &handle;
}

int
thread_wait(UNUSED(thread_t *arg))
{
    return 0;
}

event_t *
thread_create_event(void)
{
    return (event_t *) &handle;
}

void
thread_set_event(UNUSED(event_t *arg))
{
}

void
thread_reset_event(UNUSED(event_t *arg))
{
}

int
thread_wait_event(UNUSED(event_t *arg), UNUSED(int timeout))
{
    return 0;
}

void
thread_destroy_event(UNUSED(event_t *arg))
{
}

mutex_t *
thread_create_mutex(void)
{
    return (mutex_t *) &handle;
}

int
thread_wait_mutex(UNUSED(mutex_t *arg))
{
    return 1;
}

int
thread_release_mutex(UNUSED(mutex_t *mutex))
{
    return 1;
}

void
thread_close_mutex(UNUSED(mutex_t *arg))
{
}
#endif
