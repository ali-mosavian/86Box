/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The emulator's global configuration, loaded and saved by
 *          config.c itself, for the tests of the preferences table. It
 *          holds the settings the global configuration keeps and the few
 *          platform answers it asks for; the linker drops the rest of
 *          config.c.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "../../src/config.c"

#include <strings.h>

char   global_cfg_path[1024];
char   exe_path[2048];
char   usr_path[1024];
char   vmm_path[1024];
char   vmm_path_cfg[1024];
int    portable_mode;
int    lang_id;
int    color_scheme;
int    window_frame;
int    open_dir_usr_path;
int    do_auto_pause;
int    do_auto_dialog_pause;
int    confirm_reset = 1;
int    confirm_exit  = 1;
int    chd_precache_level;
int    vmm_disabled;
int    vmm_discord_presence;
int    vmm_update_check = 1;
int    vmm_regex_search;
int    vmm_window_remember;
int    vmm_delete_to_trash;
int    inhibit_multimedia_keys;
double mouse_sensitivity = 1.0;
char   video_input_ffmpeg[1024];
char   sound_output_device[512];
int    sound_backend_current;
int    window_close_action;
int    mouse_capture_mode;
int    system_keys;
int    sound_volume = 100;
int    show_usb_activity;
char   default_midi_out_device[64]    = "none";
int    default_scale                  = 1;
int    default_video_filter_method    = 1;
int    default_screen_shape           = 2;
int    default_video_fullscreen_scale = 1;
int    default_video_fullscreen_scale_maximized;
int    default_dpi_scale    = 1;
int    default_update_icons = 1;
char   default_shader_preset[1024];
char   default_vid_renderer[32];
int    default_video_vk_device = -1;
int    default_video_framerate = -1;
int    default_video_vsync;
int    default_fixed_size_x = 640;
int    default_fixed_size_y = 480;

struct accelKey acc_keys[NUM_ACCELS];
/* Bindings shaped as the emulator's, with keys of the tests' own, and last
   one the table names nowhere; the emulator's defaults are in
   accel_defaults.c */
struct accelKey def_acc_keys[NUM_ACCELS] = {
    { .name = "send_ctrl_alt_del",    .desc = "Send Control+Alt+Del",     .seq = "Ctrl+F12",        .where = ACCEL_MACHINE_WINDOW },
    { .name = "send_ctrl_alt_esc",    .desc = "Send Control+Alt+Escape",  .seq = "Ctrl+F10",        .where = ACCEL_MACHINE_WINDOW },
    { .name = "fullscreen",           .desc = "Toggle fullscreen",        .seq = "Ctrl+Alt+PgUp",   .where = ACCEL_MACHINE_WINDOW },
    { .name = "toggle_ui_fullscreen", .desc = "Toggle UI in fullscreen",  .seq = "Ctrl+Alt+PgDown", .where = ACCEL_MACHINE_WINDOW },
    { .name = "screenshot",           .desc = "Take screenshot",          .seq = "Ctrl+F11",        .where = ACCEL_MACHINE_WINDOW },
    { .name = "raw_screenshot",       .desc = "Take raw screenshot",      .seq = "",                .where = ACCEL_MACHINE_WINDOW },
    { .name = "copy_screenshot",      .desc = "Copy screenshot",          .seq = "",                .where = ACCEL_MACHINE_WINDOW },
    { .name = "copy_raw_screenshot",  .desc = "Copy raw screenshot",      .seq = "",                .where = ACCEL_MACHINE_WINDOW },
    { .name = "fast_forward",         .desc = "Fast forward",             .seq = "Ctrl+Shift+F",    .where = ACCEL_MACHINE_WINDOW },
    { .name = "release_mouse",        .desc = "Release mouse pointer",    .seq = "Ctrl+Shift+G",    .where = ACCEL_MACHINE_WINDOW },
    { .name = "hard_reset",           .desc = "Hard reset",               .seq = "Ctrl+Shift+F12",  .where = ACCEL_MACHINE_WINDOW },
    { .name = "pause",                .desc = "Toggle pause",             .seq = "Ctrl+Shift+P",    .where = ACCEL_MACHINE_WINDOW },
    { .name = "mute",                 .desc = "Toggle mute",              .seq = "Ctrl+Shift+M",    .where = ACCEL_MACHINE_WINDOW },
    { .name = "force_interpretation", .desc = "Force interpretation",     .seq = "Ctrl+Shift+I",    .where = ACCEL_MACHINE_WINDOW },
    { .name = "nmi",                  .desc = "Non-maskable interrupt",   .seq = "",                .where = ACCEL_MACHINE_WINDOW },
    { .name = "toggle_osd",           .desc = "Toggle on-screen display", .seq = "Ctrl+Shift+O",    .where = ACCEL_MACHINE_WINDOW },
    { .name = "next_disk",            .desc = "Next disk",                .seq = "Ctrl+PgDown",     .where = ACCEL_LIBRARY        },
    { .name = "paste_as_typing",      .desc = "Paste as typing",          .seq = "Ctrl+Shift+V",    .where = ACCEL_MACHINE_WINDOW },
    { .name = "command_palette",      .desc = "Command palette",          .seq = "Ctrl+K",          .where = ACCEL_LIBRARY        },
    { .name = "change_hardware",      .desc = "Change hardware",          .seq = "Ctrl+E",          .where = ACCEL_LIBRARY        },
    { .name = "new_binding",          .desc = "A new binding",            .seq = "Ctrl+Shift+N",    .where = ACCEL_MACHINE_WINDOW },
};

int
FindAccelerator(const char *name)
{
    for (int x = 0; x < NUM_ACCELS; x++)
        if (!strcmp(acc_keys[x].name, name))
            return x;
    return -1;
}

/* The languages: their position in this list is their number */
static const char *const language_codes[] = { "system", "de-DE", "en-GB", "en-US", "fr-FR" };

int
plat_language_code(char *code)
{
    for (int i = 0; i < (int) (sizeof(language_codes) / sizeof(language_codes[0])); i++)
        if (!strcmp(language_codes[i], code))
            return i;
    return 0;
}

void
plat_language_code_r(int id, char *out, int len)
{
    snprintf(out, len, "%s", ((id > 0) && (id < (int) (sizeof(language_codes) / sizeof(language_codes[0])))) ? language_codes[id] : "system");
}

void
plat_get_vmm_dir(char *out, const size_t len)
{
    snprintf(out, len, "/default/machines");
}

int
path_abs(char *path)
{
    return path[0] == '/';
}

void
path_append_filename(char *dest, const char *s1, const char *s2)
{
    const size_t length = strlen(s1);

    memmove(dest, s1, length);
    strcpy(dest + length, s2);
}

void
path_normalize(char *path)
{
    (void) path;
}

int
strnicmp(const char *a, const char *b, size_t len)
{
    return strncasecmp(a, b, len);
}

int
stricmp(const char *a, const char *b)
{
    return strcasecmp(a, b);
}

FILE *
plat_fopen(const char *path, const char *mode)
{
    return fopen(path, mode);
}

/* The configuration is no ROM: ini.c only looks there for paths it cannot
   open itself */
FILE *
rom_fopen(const char *fn, char *mode)
{
    (void) fn;
    (void) mode;
    return NULL;
}

/* Two sound backends, the first the default; each lists two devices */
static const char *const backend_names[]       = { "Automatic", "Other" };
static const char *const backend_internal[]    = { "auto", "other" };
static const char        backend_devices[][32] = { "Speakers\0Headphones\0", "Line out\0HDMI\0" };

int
sound_backend_get_count(void)
{
    return 2;
}

const char *
sound_backend_get_name(int backend)
{
    return backend_names[backend];
}

const char *
sound_backend_get_internal_name(int backend)
{
    return backend_internal[backend];
}

int
sound_backend_get_from_internal_name(const char *name)
{
    return strcmp(name, "other") ? 0 : 1;
}

int
sound_backend_get_default(void)
{
    return 0;
}

const char *
sound_backend_get_output_devices_of(int backend)
{
    return backend_devices[backend];
}

int sound_reopened;

int
sound_output_is_open(void)
{
    return 1;
}

void
sound_reopen_output(void)
{
    sound_reopened++;
}

/* A machine's settings that follow the app's, as the follow tests set them */
int vid_resize;
int scale = 1;
int fixed_size_x;
int fixed_size_y;
int force_43;
int force_device_aspect;
int vid_api;
int video_filter_method    = 1;
int video_fullscreen_scale = 1;
int video_fullscreen_scale_maximized;
int dpi_scale    = 1;
int update_icons = 1;
int usb_activity = 1;
int video_vk_device;
int video_framerate = -1;
int video_vsync;
int midi_output_device_current;

/* Two renderers and two MIDI outputs, the first of each the default */
static const char *const renderer_names[] = { "default", "qt_vulkan" };
static const char *const midi_out_names[] = { "none", "rtmidi" };

static int
name_index(const char *const names[2], const char *name)
{
    return (name && !strcmp(name, names[1])) ? 1 : 0;
}

int
plat_vidapi(const char *name)
{
    return name_index(renderer_names, name);
}

char *
plat_vidapi_name(int api)
{
    return (char *) renderer_names[api & 1];
}

int
midi_out_device_get_from_internal_name(char *s)
{
    return name_index(midi_out_names, s);
}

const char *
midi_out_device_get_internal_name(int card)
{
    return midi_out_names[card & 1];
}

/* A new, empty machine settings file */
void
harness_new_machine_config(void)
{
    if (config)
        ini_close(config);
    config = ini_new();
}

/* What saving writes of the settings that follow the app's */
void
harness_store_app_settings(void)
{
    store_app_settings();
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
