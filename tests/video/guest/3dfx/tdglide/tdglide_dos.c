/* SPDX-License-Identifier: GPL-2.0-or-later */
/* tdglide's DOS front end: an Open Watcom DOS/4GW program linked with the Glide 2.4 SDK's DOS import library, so it
   runs on whichever glide2x.ovl the board's driver kit puts beside it (Voodoo Graphics, Voodoo2, Banshee, Voodoo3).
   Files through the C library; every log line also goes to port E9h, the emulator's debug port, and the screen. */
#include <conio.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "tdglide.h"

struct tdg_file {
    FILE *f;
};

tdg_file *
plat_create(const char *path)
{
    tdg_file *t = (tdg_file *) malloc(sizeof(*t));

    if (!t)
        return 0;
    t->f = fopen(path, "wb");
    if (!t->f) {
        free(t);
        return 0;
    }
    return t;
}

int
plat_write(tdg_file *t, const void *data, u32 size)
{
    return fwrite(data, 1, size, t->f) == size && !fflush(t->f);
}

void
plat_close(tdg_file *t)
{
    fclose(t->f);
    free(t);
}

void
plat_debug(const char *text)
{
    const char *p;

    for (p = text; *p; p++)
        outp(0xe9, *p);
    fputs(text, stdout);
}

u32
plat_ms(void)
{
    return (u32) ((clock() * 1000UL) / CLOCKS_PER_SEC);
}

int
main(int argc, char **argv)
{
    return tdg_main(argc, argv);
}
