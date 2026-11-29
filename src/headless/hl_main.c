/*
 * 86Box headless frontend: no window, no audio, driven over a unix socket.
 *
 * The emulator and the control socket share this one thread, run by the core's
 * run control loop (runctl.h). The CPU runs in 1 ms slices of emulated time
 * (pc_run); guest clocks derive from emulated cycles only, so the host pace
 * never reaches the guest.
 */
#include <getopt.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <86box/86box.h>
#include <86box/timer.h>
#include <86box/device.h>
#include <86box/plat_unused.h>
#include <86box/hdd.h>
#include <86box/keyboard.h>
#include <86box/mouse.h>
#include <86box/nvr.h>
#include <86box/plat.h>
#include <86box/runctl.h>
#include <86box/video.h>

#include "cpu.h"
#include "hl.h"

extern int exit_event;

volatile int cpu_thread_run = 1;
int          usb_activity;

uint64_t
plat_get_ns(void)
{
    return hl_now_ns();
}

static void
on_signal(UNUSED(int sig))
{
    hl_signal_quit();
}

static void
usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s --vm DIR --roms DIR --socket PATH [--unthrottled] [--paused]\n"
            "  --vm DIR        VM directory holding 86box.cfg, nvr/ and disk images\n"
            "  --roms DIR      ROM set directory\n"
            "  --socket PATH   unix socket for the JSON control protocol\n"
            "  --unthrottled   run as fast as the host allows (guest time stays emulated)\n"
            "  --paused        start paused until a resume command\n",
            prog);
}

/* Closes everything the way the windowed frontends do on quit, so images and NVR are written. */
static void
shutdown_emulator(void)
{
    hdd_image_sync_all();
    nvr_save();
    hl_video_close();
    is_quit = 1;
    pc_close(NULL);
}

int
main(int argc, char **argv)
{
    static const struct option longopts[] = {
        { "vm", required_argument, NULL, 'v' },
        { "roms", required_argument, NULL, 'r' },
        { "socket", required_argument, NULL, 's' },
        { "unthrottled", no_argument, NULL, 'u' },
        { "paused", no_argument, NULL, 'p' },
        { "help", no_argument, NULL, 'h' },
        { NULL, 0, NULL, 0 },
    };
    const char *vm_dir = NULL, *roms = NULL, *sock = NULL;
    char       *core_argv[16];
    int         core_argc = 0;
    int         opt;
    int         unthrottled = 0, paused = 0;

    while ((opt = getopt_long(argc, argv, "h", longopts, NULL)) != -1) {
        switch (opt) {
            case 'v': vm_dir = optarg; break;
            case 'r': roms = optarg; break;
            case 's': sock = optarg; break;
            case 'u': unthrottled = 1; break;
            case 'p': paused = 1; break;
            default:
                usage(argv[0]);
                return opt == 'h' ? 0 : 2;
        }
    }
    if (!vm_dir || !roms || !sock) {
        usage(argv[0]);
        return 2;
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGHUP, on_signal);

    core_argv[core_argc++] = argv[0];
    core_argv[core_argc++] = "-N";
    core_argv[core_argc++] = "-P";
    core_argv[core_argc++] = (char *) vm_dir;
    core_argv[core_argc++] = "-R";
    core_argv[core_argc++] = (char *) roms;
    core_argv[core_argc]   = NULL;

    if (pc_init(core_argc, core_argv) == 0)
        return 1;
    if (!pc_init_roms()) {
        fprintf(stderr, "no usable ROM images in %s\n", roms);
        return 6;
    }
    pc_init_modules();
    hl_video_init(1);
    /* No window to map the host pointer from: moves reach the guest as the
       counts the mouse command gives. */
    mouse_set_raw(1);
    hl_run_init(runctl_request_stop, 1);
    if (hl_ctl_open(sock))
        return 1;

    pc_reset_hard_init();
    is_quit = 0;
    if (unthrottled)
        runctl_set_mode(RUN_MODE_FAST);
    if (paused)
        runctl_pause(RUN_PAUSE_USER);
    runctl_thread_starting();
    runctl_thread_run_loop(hl_run_pass);

    hl_ctl_announce_exit(hl_exit_code());
    shutdown_emulator();
    hl_ctl_close();
    return hl_exit_code();
}
