/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The platform's files and folders, for tests of code that uses
 *          them: files open by the name given, and the platform's own
 *          folders are none.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <cstdint>
#include <cstdio>
#include <cstring>

extern "C" {
FILE *
plat_fopen(const char *path, const char *mode)
{
    return fopen(path, mode);
}

void
plat_get_global_config_dir(char *outbuf, size_t len)
{
    if (len)
        outbuf[0] = '\0';
}

void
plat_get_global_data_dir(char *outbuf, size_t len)
{
    if (len)
        outbuf[0] = '\0';
}

void
plat_get_temp_dir(char *outbuf, uint8_t len)
{
    if (len)
        outbuf[0] = '\0';
}
}
