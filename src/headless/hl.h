/*
 * Control socket, shared by the headless and the windowed (Qt) frontend.
 *
 * The CPU thread runs the emulator and the control socket, so commands never
 * race the CPU.
 */
#ifndef HL_H
#define HL_H

#include <stddef.h>
#include <stdint.h>

#define HL_EXIT_PORT  0x0501 /* guest writes a status byte here to end the run */
#define HL_PROF_PORT  0x0502 /* guest writes 1 to restart the profile's counts, 0 to stop counting */
#define HL_DEBUG_PORT 0x00E9 /* Bochs debug port, collected for debug_out */

#ifdef __cplusplus
extern "C" {
#endif

/* hl_run.c */
uint64_t hl_now_ns(void);
uint64_t hl_emu_ns(void);
void     hl_request_quit(int code);
void     hl_signal_quit(void); /* async-signal-safe */
int      hl_quit_requested(void);
int      hl_exit_code(void);
int      hl_paused(void);
void     hl_set_paused(int paused);
int      hl_unthrottled(void);
/* quit runs once on the CPU thread after a quit request; onesec: call pc_onesec every emulated second */
void hl_run_init(void (*quit)(void), int onesec);
/* The run loop's per-pass callback: advances emulated time and serves the socket. */
void hl_run_pass(void);

/* hl_ports.c: debug and exit ports, registered after every hard reset. */
void   hl_ports_register(void);
size_t hl_debug_take(char **buf);
size_t hl_debug_pending(void);

/* hl_video.c */
/* own_blit: install the blit callback; otherwise the frontend calls hl_video_capture from its own */
void  hl_video_init(int own_blit);
void  hl_video_capture(int x, int y, int w, int h, int monitor_index);
void  hl_video_close(void);
int   hl_screenshot(const char *path, int *w, int *h);
char *hl_screen_text(int *is_text, int *mode, int *cols, int *rows, int *cx, int *cy);

/* hl_input.c: input events, fed to the guest in order, each delay_ms of
   emulated time after the event before it. */
typedef enum hl_input_kind_t {
    HL_INPUT_KEY,
} hl_input_kind_t;

typedef struct hl_input_t {
    hl_input_kind_t kind;
    uint32_t        delay_ms;
    uint16_t        scan; /* key: XT scancode, 0x100 for the E0 prefix */
    uint8_t         down; /* key: 1 press, 0 release */
} hl_input_t;

int  hl_input_push(const hl_input_t *ev);
int  hl_input_idle(void);
void hl_input_step(void);

/* hl_keys.c: -1 on an unknown key or character, or a full queue */
int hl_keys_text(const char *text, uint32_t delay_ms);
int hl_keys_named(const char *spec, uint32_t delay_ms);

/* hl_prof.c */
void     hl_prof_start(uint32_t interval_us);
void     hl_prof_reset(void);
int      hl_prof_active(void);
void     hl_prof_window(int open);
int      hl_prof_stop(const char *path, uint64_t *samples, uint32_t *distinct, uint32_t *interval);
uint8_t *hl_mem_read(uint32_t linear, uint32_t len);

/* hl_ctl.c; the windowed build serves hl_ctl_path when set (86box.c, --socket) */
extern char hl_ctl_path[1024];
int  hl_ctl_open(const char *path);
void hl_ctl_close(void);
void hl_ctl_poll(int timeout_ms);
void hl_ctl_announce_exit(int code);

#ifdef __cplusplus
}
#endif

#endif
