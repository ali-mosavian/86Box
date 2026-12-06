/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Unpacks an archive into a folder with libarchive, refusing names
 *          that would land outside it and leaving out links. The Qt UI
 *          unpacks the downloaded ROM set with it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef EMU_ARCHIVE_UNPACK_H
#define EMU_ARCHIVE_UNPACK_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Says how far unpacking got: done of total bytes of the archive file read,
   after each entry and once more with done at total when finished. A nonzero
   return stops it. */
typedef int (*archive_unpack_progress_t)(uint64_t done, uint64_t total, void *priv);

/* Unpacks the files and folders of an archive into dest, a folder that must
   exist. Names that would land outside dest are refused, and links and
   special files are left out. Paths are in UTF-8. Returns 0, or -1 with the
   reason in error. */
extern int archive_unpack(const char *archive, const char *dest, archive_unpack_progress_t progress, void *priv,
                          char *error, size_t error_len);

#ifdef __cplusplus
}
#endif

#endif
