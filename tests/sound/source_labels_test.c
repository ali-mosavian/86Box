/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests the names the sound sources show in every UI: a device's
 *          name, numbered only where the machine has more than one of it,
 *          and the part, where the device has more than one source.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "../../src/sound/snd_source.c"

static unsigned checks, failures;

#define CHECK_LABEL(n, want)                                                                \
    do {                                                                                    \
        const char *got = sound_source_get_label(n);                                        \
        checks++;                                                                           \
        if (strcmp(got, want) != 0) {                                                       \
            fprintf(stderr, "%s:%d: source %d is \"%s\", not \"%s\"\n", __FILE__, __LINE__, \
                    n, got, want);                                                          \
            failures++;                                                                     \
        }                                                                                   \
    } while (0)

/* The device adding a source, as device_add() would say */
static const device_t *current;
static int             instance;

extern const device_t speaker_device;
static const device_t sb16    = { .name = "Sound Blaster 16", .internal_name = "sb16" };
static const device_t es1370  = { .name = "Ensoniq AudioPCI", .internal_name = "es1370" };

const device_t *
device_get_current(void)
{
    return current;
}
int
device_get_instance(void)
{
    return instance;
}
void
device_get_name(const device_t *dev, int bus, char *name)
{
    (void) bus;
    strcpy(name, dev->name);
}
const char *
device_get_internal_name(const device_t *dev)
{
    return dev->internal_name;
}

/* What the rest of the emulator gives the sources, none of it needed here */
uint64_t  tsc;
uint64_t  TIMER_USEC = 1;
int       timer_cb_active;
uint128_t timer_cb_ts;
int       sound_sample_rate = 48000;
void (*filter_pc_speaker)(int channel, double *buffer, void *priv);
void *filter_pc_speaker_p;
void
timer_add(pc_timer_t *timer, void (*callback)(void *priv), void *priv, int start_timer)
{
    (void) timer, (void) callback, (void) priv, (void) start_timer;
}
void
timer_enable(pc_timer_t *timer)
{
    (void) timer;
}
void
timer_disable(pc_timer_t *timer)
{
    (void) timer;
}
run_mode_t
runctl_mode(void)
{
    return (run_mode_t) 0;
}
void *
sound_backend_init_source(int sample_rate, int buffer_size)
{
    (void) sample_rate, (void) buffer_size;
    return NULL;
}
void
sound_backend_close_source(void *src)
{
    (void) src;
}
void
sound_backend_give_buffer(void *src, const void *buf, int size, int gain)
{
    (void) src, (void) buf, (void) size, (void) gain;
}
int
sound_stream_extra_count(void)
{
    return 0;
}
const char *
sound_stream_extra_label(int n)
{
    (void) n;
    return "";
}
int
sound_stream_extra_get_gain(int n)
{
    (void) n;
    return 0;
}
void
sound_stream_extra_set_gain(int n, int gain)
{
    (void) n, (void) gain;
}
void
sound_stream_extra_save_gains(void)
{
}
void *
config_get_ini(void)
{
    return NULL;
}
ini_section_t
ini_find_section(ini_t ini, const char *name)
{
    (void) ini, (void) name;
    return NULL;
}
ini_section_t
ini_find_or_create_section(ini_t ini, const char *name)
{
    (void) ini, (void) name;
    return NULL;
}
int
ini_section_get_int(ini_section_t section, const char *name, int def)
{
    (void) section, (void) name;
    return def;
}
void
ini_section_set_int(ini_section_t section, const char *name, int val)
{
    (void) section, (void) name, (void) val;
}
void
ini_section_delete_var(ini_section_t section, const char *name)
{
    (void) section, (void) name;
}

static void *
add(const device_t *dev, int inst, uint8_t stream, const char *what)
{
    current   = dev;
    instance  = inst;
    void *src = sound_source_add_stream(stream, NULL, NULL);
    if (what != NULL)
        sound_source_set_label(src, what);
    current = NULL;
    return src;
}

/* One speaker and one card, as most machines have: no numbers, and the
   card's parts by their plain names. Sound cards count from instance 1. */
static void
one_of_each(void)
{
    add(&speaker_device, 0, I_NORMAL, NULL);
    add(&sb16, 1, I_NORMAL, "Digital audio");
    add(&sb16, 1, I_MUSIC, NULL);
    add(&sb16, 1, I_NORMAL, "Line in");

    CHECK_LABEL(0, "PC speaker");
    CHECK_LABEL(1, "Sound Blaster 16 \xe2\x80\x93 Digital audio");
    CHECK_LABEL(2, "Sound Blaster 16 \xe2\x80\x93 FM");
    CHECK_LABEL(3, "Sound Blaster 16 \xe2\x80\x93 Line in");
    sound_source_remove_all();
}

/* Two of the same card are numbered from 1 */
static void
two_cards(void)
{
    add(&sb16, 1, I_NORMAL, "Digital audio");
    add(&sb16, 1, I_MUSIC, NULL);
    add(&sb16, 2, I_NORMAL, "Digital audio");
    add(&sb16, 2, I_MUSIC, NULL);

    CHECK_LABEL(0, "Sound Blaster 16 #1 \xe2\x80\x93 Digital audio");
    CHECK_LABEL(1, "Sound Blaster 16 #1 \xe2\x80\x93 FM");
    CHECK_LABEL(2, "Sound Blaster 16 #2 \xe2\x80\x93 Digital audio");
    CHECK_LABEL(3, "Sound Blaster 16 #2 \xe2\x80\x93 FM");
    sound_source_remove_all();
}

/* Two parts of one card with the same name are numbered in their order */
static void
two_like_parts(void)
{
    add(&es1370, 1, I_NORMAL, "Digital audio");
    add(&es1370, 1, I_NORMAL, "Digital audio");

    CHECK_LABEL(0, "Ensoniq AudioPCI \xe2\x80\x93 Digital audio 1");
    CHECK_LABEL(1, "Ensoniq AudioPCI \xe2\x80\x93 Digital audio 2");
    sound_source_remove_all();
}

int
main(void)
{
    one_of_each();
    two_cards();
    two_like_parts();
    printf("%u checks, %u failed\n", checks, failures);
    return failures ? 1 : 0;
}
