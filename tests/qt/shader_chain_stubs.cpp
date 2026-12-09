/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Stands in for the emulator's parts the screen effects' OpenGL
 *          tests reach: empty machine settings, no blitting to hold, the
 *          GLSL preset parser's few file and string helpers, and the
 *          colour scheme Qt Quick's theme reads.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <strings.h>

extern "C" {
#include <86box/ini.h>

ini_t
config_get_ini(void)
{
    static ini_t settings = ini_new();
    return settings;
}

FILE *
rom_fopen(const char *path, const char *mode)
{
    return fopen(path, mode);
}

int
stricmp(const char *s1, const char *s2)
{
    return strcasecmp(s1, s2);
}

void
startblit()
{
}

void
endblit()
{
}

void
pclog(const char *, ...)
{
}

char *
path_get_filename(char *s)
{
    char *slash = strrchr(s, '/');
    return slash ? slash + 1 : s;
}

/* As the emulator's: in place, from the front too */
char *
trim(char *str)
{
    char *start = str;
    while (isspace((unsigned char) *start))
        start++;
    char *end = start + strlen(start);
    while ((end > start) && isspace((unsigned char) end[-1]))
        *--end = '\0';
    memmove(str, start, size_t(end - start) + 1);
    return str;
}

int color_scheme = 0;
}
