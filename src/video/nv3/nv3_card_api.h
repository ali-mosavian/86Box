/* NV3 core adapter for the 86Box bus and VGA implementation. GPL-2.0-or-later. */
#ifndef NV3_CARD_API_H
#define NV3_CARD_API_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct nv3_card_t nv3_card_t;
typedef struct nv3_host_t {
    void *priv;
    void (*interrupt)(void *, int);
    uint64_t (*time_ns)(void *);
    uint8_t (*port_read)(void *, uint16_t);
    void (*port_write)(void *, uint16_t, uint8_t);
    uint32_t (*config_read)(void *, uint8_t, unsigned);
    void (*config_write)(void *, uint8_t, unsigned, uint32_t);
    uint8_t (*system_read)(void *, uint32_t);
    void    (*system_read_block)(void *, uint32_t, uint8_t *, uint32_t);
    void (*system_write)(void *, uint32_t, uint8_t);
    uint8_t (*rom_read)(void *, uint32_t);
    void (*display_changed)(void *);
    void (*schedule)(void *, uint64_t);
} nv3_host_t;
typedef struct nv3_display_t {
    uint32_t start_high, offset_high, read_bank, write_bank, pixel_clock;
    uint8_t  depth, rgb565, dac8;
    uint8_t  extra, hextra, cursor_enabled;
    int      cursor_y;
} nv3_display_t;
nv3_card_t *nv3_card_create(const nv3_host_t *, int, uint8_t *, uint32_t, int);
void        nv3_card_destroy(nv3_card_t *);
uint32_t    nv3_card_read(nv3_card_t *, int, uint32_t, unsigned);
void        nv3_card_write(nv3_card_t *, int, uint32_t, uint32_t, unsigned);
uint8_t     nv3_card_port_read(nv3_card_t *, uint16_t, uint8_t, unsigned);
int         nv3_card_port_write(nv3_card_t *, uint16_t, uint8_t, uint8_t);
void        nv3_card_display(nv3_card_t *, nv3_display_t *, uint32_t);
void        nv3_card_set_scanout_bandwidth(nv3_card_t *, uint32_t);
/* PGRAPH does its work at once, without taking guest time, as the tests run it. */
void        nv3_card_untimed(nv3_card_t *);

/* The 86Box timer compares whole TSC ticks and uses a signed 32-bit delay. */
static inline uint32_t
nv3_timer_whole_ticks(double ticks)
{
    if (ticks >= INT32_MAX)
        return INT32_MAX;
    const uint32_t whole = (uint32_t) ticks;
    return whole + (!whole || whole < ticks);
}
void        nv3_card_cursor(nv3_card_t *, uint8_t *, int, unsigned);
void        nv3_card_vblank(nv3_card_t *, uint32_t, uint32_t);
void        nv3_card_synchronize_scanout(nv3_card_t *, uint32_t, uint32_t);
void        nv3_card_timer(nv3_card_t *);
void        nv3_card_synchronize(nv3_card_t *);
uint32_t    nv3_card_ramin_read(nv3_card_t *, uint32_t);
#ifdef __cplusplus
}
#endif
#endif
