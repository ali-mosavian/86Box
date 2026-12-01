/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The NV3 test rig on the NV3 card core (nv3_card_api.h): the
 *          host around it routes the VGA ports and PCI configuration
 *          space as the NV3 adapter does.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/video/nv3/nv3_card_api.h"
#include "vid_nv3_rig.h"

struct nv3_rig_t {
    nv3_card_t *card;
    uint8_t    *vram;
    uint32_t    vram_size;
    int         zx;
    uint8_t     system[NV3_RIG_SYSTEM_SIZE];
    uint8_t     pci[256];
    uint32_t    bar[2];
    uint64_t    now;
    uint64_t    deadline; /* of the wakeup the card asked for; 0: none */
    int         irq;
    unsigned    displays;
    uint8_t     misc;
    uint8_t     seq_index, seq[256];
    uint8_t     crtc_index, crtc[256];
    uint32_t    reads[NV3_RIG_BUS_READS][2];
    unsigned    read_count;
};

/* PCI configuration space, as the adapter gives it. */
static uint8_t
config_byte(const nv3_rig_t *rig, uint8_t reg)
{
    switch (reg) {
        case 0x00:
            return 0xd2;
        case 0x01:
            return 0x12;
        case 0x02:
            return rig->zx ? 0x19 : 0x18;
        case 0x08:
            return rig->zx ? 0x20 : 0x10;
        case 0x0b:
            return 3;
        case 0x13:
            return rig->bar[0] >> 24;
        case 0x14:
            return 8;
        case 0x17:
            return rig->bar[1] >> 24;
        case 0x3d:
            return 1;
        default:
            return rig->pci[reg];
    }
}

static void
config_write_byte(nv3_rig_t *rig, uint8_t reg, uint8_t value)
{
    switch (reg) {
        case 0x04:
            rig->pci[reg] = value & 0x27;
            break;
        case 0x13:
            rig->bar[0] = (uint32_t) value << 24;
            break;
        case 0x17:
            rig->bar[1] = (uint32_t) value << 24;
            break;
        case 0x30:
        case 0x31:
        case 0x32:
        case 0x33:
        case 0x3c:
            rig->pci[reg] = value;
            break;
        default:
            break;
    }
}

uint32_t
nv3_rig_config_read(nv3_rig_t *rig, uint8_t reg, unsigned size)
{
    uint32_t value = 0;

    for (unsigned i = 0; i < size; i++)
        value |= (uint32_t) config_byte(rig, (uint8_t) (reg + i)) << (8 * i);
    return value;
}

/* The VGA ports: SR06, CR19 and up, and with real mode access on 3D0h-3D3h reach the card, the rest stay in the
   host's VGA. */
uint8_t
nv3_rig_in(nv3_rig_t *rig, uint16_t port)
{
    switch (port) {
        case 0x3c4:
            return rig->seq_index;
        case 0x3c5:
            if (rig->seq_index == 6)
                return nv3_card_port_read(rig->card, port, rig->crtc_index, 0);
            return rig->seq[rig->seq_index];
        case 0x3cc:
            return rig->misc;
        case 0x3d4:
            return rig->crtc_index;
        case 0x3d5:
            if (rig->crtc_index >= 0x19)
                return nv3_card_port_read(rig->card, port, rig->crtc_index, 0);
            return rig->crtc[rig->crtc_index];
        default:
            if (port >= 0x3d0 && port <= 0x3d3)
                return nv3_card_port_read(rig->card, port, rig->crtc_index, 0);
            return 0xff;
    }
}

void
nv3_rig_out(nv3_rig_t *rig, uint16_t port, uint8_t value)
{
    switch (port) {
        case 0x3c2:
            rig->misc = value;
            return;
        case 0x3c4:
            rig->seq_index = value;
            return;
        case 0x3c5:
            if (rig->seq_index != 6 || !nv3_card_port_write(rig->card, port, rig->crtc_index, value))
                rig->seq[rig->seq_index] = value;
            return;
        case 0x3d4:
            rig->crtc_index = value;
            return;
        case 0x3d5:
            if (rig->crtc_index < 0x19 || !nv3_card_port_write(rig->card, port, rig->crtc_index, value))
                rig->crtc[rig->crtc_index] = value;
            return;
        default:
            if (port >= 0x3d0 && port <= 0x3d3)
                nv3_card_port_write(rig->card, port, rig->crtc_index, value);
            return;
    }
}

static void
host_interrupt(void *priv, int asserted)
{
    ((nv3_rig_t *) priv)->irq = asserted;
}

static uint64_t
host_time(void *priv)
{
    return ((nv3_rig_t *) priv)->now;
}

static uint8_t
host_port_read(void *priv, uint16_t port)
{
    return nv3_rig_in(priv, port);
}

static void
host_port_write(void *priv, uint16_t port, uint8_t value)
{
    nv3_rig_out(priv, port, value);
}

static uint32_t
host_config_read(void *priv, uint8_t reg, unsigned size)
{
    return nv3_rig_config_read(priv, reg, size);
}

static void
host_config_write(void *priv, uint8_t reg, unsigned size, uint32_t value)
{
    for (unsigned i = 0; i < size; i++)
        config_write_byte(priv, (uint8_t) (reg + i), (uint8_t) (value >> (8 * i)));
}

static uint8_t
host_system_read(void *priv, uint32_t address)
{
    const nv3_rig_t *rig = priv;

    return address < NV3_RIG_SYSTEM_SIZE ? rig->system[address] : 0xff;
}

static void
host_system_read_block(void *priv, uint32_t address, uint8_t *dest, uint32_t size)
{
    nv3_rig_t *rig = priv;

    if (rig->read_count < NV3_RIG_BUS_READS) {
        rig->reads[rig->read_count][0] = address;
        rig->reads[rig->read_count][1] = size;
        rig->read_count++;
    }
    for (uint32_t i = 0; i < size; i++)
        dest[i] = host_system_read(priv, address + i);
}

static void
host_system_write(void *priv, uint32_t address, uint8_t value)
{
    nv3_rig_t *rig = priv;

    if (address < NV3_RIG_SYSTEM_SIZE)
        rig->system[address] = value;
}

static uint8_t
host_rom_read(void *priv, uint32_t offset)
{
    (void) priv;
    (void) offset;
    return 0xff;
}

static void
host_display_changed(void *priv)
{
    ((nv3_rig_t *) priv)->displays++;
}

static void
host_schedule(void *priv, uint64_t ns)
{
    nv3_rig_t *rig = priv;

    rig->deadline = ns ? rig->now + ns : 0;
}

nv3_rig_t *
nv3_rig_create(int zx, uint32_t vram_size, int timed)
{
    nv3_rig_t *rig = calloc(1, sizeof(*rig));

    if (!rig)
        return NULL;
    rig->vram = calloc(1, vram_size);
    if (!rig->vram) {
        free(rig);
        return NULL;
    }
    const nv3_host_t host = {
        .priv              = rig,
        .interrupt         = host_interrupt,
        .time_ns           = host_time,
        .port_read         = host_port_read,
        .port_write        = host_port_write,
        .config_read       = host_config_read,
        .config_write      = host_config_write,
        .system_read       = host_system_read,
        .system_read_block = host_system_read_block,
        .system_write      = host_system_write,
        .rom_read          = host_rom_read,
        .display_changed   = host_display_changed,
        .schedule          = host_schedule
    };
    rig->vram_size = vram_size;
    rig->zx        = zx;
    rig->misc      = 1;
    rig->pci[0x04] = 3;
    rig->pci[0x30] = 1;
    rig->pci[0x32] = 0x0c;
    rig->card      = nv3_card_create(&host, zx, rig->vram, vram_size, 0);
    if (!timed)
        nv3_card_untimed(rig->card);
    return rig;
}

void
nv3_rig_destroy(nv3_rig_t *rig)
{
    nv3_card_destroy(rig->card);
    free(rig->vram);
    free(rig);
}

uint32_t
nv3_rig_read(nv3_rig_t *rig, uint32_t offset, unsigned size)
{
    return nv3_card_read(rig->card, 0, offset, size);
}

void
nv3_rig_write(nv3_rig_t *rig, uint32_t offset, uint32_t value, unsigned size)
{
    nv3_card_write(rig->card, 0, offset, value, size);
}

uint32_t
nv3_rig_bar1_read(nv3_rig_t *rig, uint32_t offset, unsigned size)
{
    return nv3_card_read(rig->card, 1, offset, size);
}

void
nv3_rig_bar1_write(nv3_rig_t *rig, uint32_t offset, uint32_t value, unsigned size)
{
    nv3_card_write(rig->card, 1, offset, value, size);
}

uint64_t
nv3_rig_now(const nv3_rig_t *rig)
{
    return rig->now;
}

void
nv3_rig_run_to(nv3_rig_t *rig, uint64_t ns)
{
    rig->now = ns;
    while (rig->deadline && rig->deadline <= rig->now) {
        rig->deadline = 0;
        nv3_card_timer(rig->card);
    }
}

uint64_t
nv3_rig_wakeup(const nv3_rig_t *rig)
{
    return rig->deadline ? rig->deadline - rig->now : 0;
}

void
nv3_rig_vblank(nv3_rig_t *rig, uint32_t scanout_offset, uint32_t scanout_size)
{
    nv3_card_vblank(rig->card, scanout_offset, scanout_size);
}

void
nv3_rig_display(nv3_rig_t *rig, nv3_rig_display_t *display)
{
    nv3_display_t state;

    nv3_card_display(rig->card, &state, (rig->misc & 4) ? 28322000 : 25175000);
    memset(display, 0, sizeof(*display));
    display->start_high  = state.start_high;
    display->offset_high = state.offset_high;
    display->pixel_clock = state.pixel_clock;
    display->depth       = state.depth;
    display->rgb565      = state.rgb565;
    display->dac8        = state.dac8;
    display->cursor      = state.cursor_enabled;
    display->htotal      = (state.hextra & 1) << 8;
    display->hdisp       = (state.hextra & 2) << 7;
    display->vtotal      = (state.extra & 1) << 10;
    display->dispend     = (state.extra & 2) << 9;
    display->vsyncstart  = (state.extra & 4) << 8;
    display->vblankstart = (state.extra & 8) << 7;
}

unsigned
nv3_rig_display_changes(const nv3_rig_t *rig)
{
    return rig->displays;
}

void
nv3_rig_scanout_bandwidth(nv3_rig_t *rig, uint32_t bytes_per_second)
{
    nv3_card_set_scanout_bandwidth(rig->card, bytes_per_second);
}

void
nv3_rig_cursor_line(nv3_rig_t *rig, int y, uint32_t *line, unsigned width)
{
    nv3_card_cursor(rig->card, (uint8_t *) line, y, width);
}

int
nv3_rig_irq(const nv3_rig_t *rig)
{
    return rig->irq;
}

uint8_t *
nv3_rig_vram(nv3_rig_t *rig)
{
    nv3_card_synchronize(rig->card);
    return rig->vram;
}

uint8_t *
nv3_rig_system(nv3_rig_t *rig)
{
    return rig->system;
}

unsigned
nv3_rig_bus_reads(const nv3_rig_t *rig, uint32_t reads[][2], unsigned max)
{
    const unsigned count = rig->read_count < max ? rig->read_count : max;

    memcpy(reads, rig->reads, count * sizeof(reads[0]));
    return rig->read_count;
}
