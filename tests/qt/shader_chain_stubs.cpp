/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Stands in for the emulator's parts the GLSL preset parser
 *          reaches, in the tests of ShaderChain: empty machine settings,
 *          no blitting to hold, and its few file and string helpers.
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

char *
trim(char *str)
{
    while (isspace((unsigned char) *str))
        str++;
    char *end = str + strlen(str);
    while ((end > str) && isspace((unsigned char) end[-1]))
        *--end = '\0';
    return str;
}
}
