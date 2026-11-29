/*
 * Input from the control socket. Events wait in one queue and reach the guest
 * in order, each its own delay of *emulated* time after the event before it,
 * so a fast sender cannot overflow the keyboard controller. A mouse event
 * also waits until the mouse has reported the one before it (hl_mouse.c).
 */
#include <stdint.h>

#include <86box/86box.h>
#include <86box/keyboard.h>

#include "hl.h"

#define QUEUE_LEN 8192

static hl_input_t queue[QUEUE_LEN];
static unsigned   head;
static unsigned   tail;
static uint64_t   last_ns;

/* Returns -1 when the queue is full. */
int
hl_input_push(const hl_input_t *ev)
{
    const unsigned nt = (tail + 1) % QUEUE_LEN;

    if (nt == head)
        return -1;
    queue[tail] = *ev;
    tail        = nt;
    return 0;
}

unsigned
hl_input_mark(void)
{
    return tail;
}

void
hl_input_unwind(unsigned mark)
{
    tail = mark;
}

int
hl_input_idle(void)
{
    return head == tail;
}

static void
deliver(const hl_input_t *ev)
{
    switch (ev->kind) {
        case HL_INPUT_KEY:
            keyboard_input(ev->down, ev->scan);
            break;
        case HL_INPUT_MOUSE:
            hl_mouse_deliver(ev);
            break;
    }
}

static uint64_t
gap_ns(const hl_input_t *ev)
{
    const uint64_t ns = (uint64_t) ev->delay_ms * 1000000ull;

    if (ev->kind == HL_INPUT_MOUSE && hl_mouse_gap_ns() > ns)
        return hl_mouse_gap_ns();
    return ns;
}

/* Called once per emulated frame. */
void
hl_input_step(void)
{
    if (head == tail || hl_emu_ns() < last_ns + gap_ns(&queue[head]))
        return;
    deliver(&queue[head]);
    head    = (head + 1) % QUEUE_LEN;
    last_ns = hl_emu_ns();
}
