/*
 * Mouse injection. A mouse request becomes input events (hl_input.c), each
 * one report's worth: moves go in steps of at most `step` counts on each
 * axis, small enough that the guest's pointer acceleration leaves them as
 * they are, and every wheel notch and button change is an event of its own.
 * A mouse event waits at least one sample period of the mouse after the
 * event before it, so the mouse reports each separately and a press is
 * never lost to its release in the same report.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <strings.h>

#include <86box/86box.h>
#include <86box/mouse.h>

#include "hl.h"

#define HOME_COUNTS 4096 /* farther than any screen is wide or tall */
#define MAX_STEP    127  /* the largest move every mouse protocol reports at once */

typedef struct named_t {
    const char *name;
    uint8_t     bit;
} named_t;

static const named_t named[] = {
    { "left",   0x01 },
    { "right",  0x02 },
    { "middle", 0x04 },
    { "x1",     0x08 },
    { "x2",     0x10 },
};

static uint8_t held; /* the buttons held after the last queued event */

int
hl_mouse_button(const char *name)
{
    for (size_t i = 0; i < sizeof(named) / sizeof(named[0]); i++)
        if (!strcasecmp(named[i].name, name))
            return named[i].bit;
    return 0;
}

static int
push(int dx, int dy, int dz, int dw, uint32_t delay_ms)
{
    const hl_input_t ev = {
        .kind     = HL_INPUT_MOUSE,
        .delay_ms = delay_ms,
        .buttons  = held,
        .dx       = (int16_t) dx,
        .dy       = (int16_t) dy,
        .dz       = (int8_t) dz,
        .dw       = (int8_t) dw,
    };

    return hl_input_push(&ev);
}

/* The longer axis in equal steps of at most step counts, the other spread
   evenly over them. */
static int
move(int dx, int dy, int step, uint32_t delay_ms)
{
    const int n = ((abs(dx) > abs(dy) ? abs(dx) : abs(dy)) + step - 1) / step;
    int       x = 0;
    int       y = 0;

    for (int i = 1; i <= n; i++) {
        const int nx = (int) ((int64_t) dx * i / n);
        const int ny = (int) ((int64_t) dy * i / n);

        if (push(nx - x, ny - y, 0, 0, delay_ms))
            return -1;
        x = nx;
        y = ny;
    }
    return 0;
}

static int
buttons(uint8_t now, uint32_t delay_ms)
{
    if (now == held)
        return 0;
    held = now;
    return push(0, 0, 0, 0, delay_ms);
}

static int
wheel(int notches, int second, uint32_t delay_ms)
{
    const int dir = notches < 0 ? -1 : 1;

    for (int i = 0; i < abs(notches); i++)
        if (push(0, 0, second ? 0 : dir, second ? dir : 0, delay_ms))
            return -1;
    return 0;
}

/* Queues the request in the order of hl_mouse_req_t's fields; on a full
   queue none of it. */
int
hl_mouse_queue(const hl_mouse_req_t *req)
{
    const unsigned mark = hl_input_mark();
    const uint8_t  was  = held;
    const int      step = req->step < 1 ? 1 : (req->step > MAX_STEP ? MAX_STEP : req->step);
    const uint32_t d    = req->delay_ms;
    int            ret  = 0;

    if (req->home)
        ret = move(-HOME_COUNTS, -HOME_COUNTS, MAX_STEP, d);
    if (!ret)
        ret = buttons(held | req->down, d);
    if (!ret)
        ret = move(req->dx, req->dy, step, d);
    if (!ret)
        ret = buttons(held & ~req->up, d);
    for (int i = 0; !ret && i < req->clicks; i++) {
        ret = buttons(held | req->click[i], d);
        if (!ret)
            ret = buttons(held & ~req->click[i], d);
    }
    if (!ret)
        ret = wheel(req->wheel, 0, d);
    if (!ret)
        ret = wheel(req->hwheel, 1, d);
    if (ret) {
        hl_input_unwind(mark);
        held = was;
    }
    return ret;
}

/* The shortest gap between two mouse events that keeps them in separate
   reports: more than the mouse's sample period. A mouse the main loop
   polls once per block takes one event per frame anyway. */
uint64_t
hl_mouse_gap_ns(void)
{
    const double rate = mouse_get_sample_rate();

    return rate > 0.0 ? (uint64_t) (1e9 / rate) + 1 : 0;
}

void
hl_mouse_deliver(const hl_input_t *ev)
{
    /* Mouse devices drop input unless the host has captured the pointer;
       mouse_automation lets ours through. */
    mouse_automation = 1;
    /* With a tablet configured as well, this is the mouse's input. */
    if (mouse_both_enabled())
        mouse_input_mode = 0;
    mouse_scale(ev->dx, ev->dy);
    mouse_set_z(ev->dz * MOUSE_WHEEL_DELTA);
    mouse_set_w(-ev->dw * MOUSE_WHEEL_DELTA);
    mouse_set_buttons_ex(ev->buttons);
}
