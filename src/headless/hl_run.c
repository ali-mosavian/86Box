/*
 * Emulated time, pause and quit for the control socket, shared by the
 * headless and the windowed frontend. Everything here runs on the CPU thread
 * except hl_signal_quit.
 */
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include <86box/86box.h>
#include <86box/runctl.h>

#include "cpu.h"
#include "hl.h"

static volatile sig_atomic_t quit_flag;
static volatile int          exit_code;
static int                   quit_done;
static uint64_t              emu_ns;
static unsigned              frame;
static void (*quit_fn)(void);
static int counts_seconds;

uint64_t
hl_now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000000000ull + (uint64_t) ts.tv_nsec;
}

uint64_t
hl_emu_ns(void)
{
    return emu_ns;
}

/* Safe from inside the CPU loop: the run ends at the end of this pass. */
void
hl_request_quit(int code)
{
    if (!quit_flag) {
        exit_code = code;
        quit_flag = 1;
    }
    cycles -= 99999999;
}

void
hl_signal_quit(void)
{
    quit_flag = 1;
}

int
hl_quit_requested(void)
{
    return quit_flag;
}

int
hl_exit_code(void)
{
    return exit_code;
}

int
hl_paused(void)
{
    return runctl_paused();
}

/* Resume clears every reason the user's Resume may: a guest's ACPI sleep wakes. */
void
hl_set_paused(int p)
{
    if (p)
        runctl_pause(RUN_PAUSE_USER);
    else
        runctl_resume((run_pause_t) RUN_PAUSE_USER_CLEARABLE);
}

int
hl_unthrottled(void)
{
    return runctl_mode() == RUN_MODE_FAST;
}

void
hl_run_init(void (*quit)(void), int onesec)
{
    quit_fn        = quit;
    counts_seconds = onesec;
}

void
hl_run_pass(void)
{
    const uint64_t  step_us = force_10ms ? 10000 : 1000;
    static uint64_t done_us;
    run_status_t    st;

    runctl_status(&st);
    for (; done_us < st.emu_us; done_us += step_us) {
        emu_ns += step_us * 1000;
        hl_input_step();
        if ((++frame % (force_10ms ? 100 : 1000)) == 0 && counts_seconds)
            pc_onesec();
    }

    if (!hl_unthrottled() || st.state != RUN_RUNNING || (frame % 4) == 0)
        hl_ctl_poll(0);

    if (quit_flag && !quit_done) {
        quit_done = 1;
        quit_fn();
    }
}
