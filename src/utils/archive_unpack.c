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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <archive.h>
#include <archive_entry.h>
#include <86box/plat.h>
#include <86box/archive_unpack.h>

#define BLOCK_SIZE 65536

typedef struct source_t {
    FILE *fp;
    char  block[BLOCK_SIZE];
} source_t;

static la_ssize_t
source_read(struct archive *a, void *priv, const void **buffer)
{
    source_t *source = (source_t *) priv;

    (void) a;
    *buffer = source->block;
    return (la_ssize_t) fread(source->block, 1, BLOCK_SIZE, source->fp);
}

static la_int64_t
source_seek(struct archive *a, void *priv, la_int64_t offset, int whence)
{
    const source_t *source = (const source_t *) priv;

    (void) a;
    if (fseeko64(source->fp, offset, whence))
        return ARCHIVE_FATAL;
    return ftello64(source->fp);
}

static la_int64_t
source_skip(struct archive *a, void *priv, la_int64_t request)
{
    const source_t *source = (const source_t *) priv;

    (void) a;
    if (fseeko64(source->fp, request, SEEK_CUR))
        return 0;
    return request;
}

/* Whether a name stays inside the folder it is unpacked in: not absolute,
   and with no ".." in it */
static int
safe_name(const char *name)
{
    if ((name[0] == '/') || (name[0] == '\\') || (name[0] && (name[1] == ':')))
        return 0;

    for (const char *part = name; *part;) {
        const size_t length = strcspn(part, "/\\");
        if ((length == 2) && !strncmp(part, "..", 2))
            return 0;
        part += length;
        part += (*part != '\0');
    }
    return 1;
}

static int
fail(char *error, size_t error_len, const char *what, const char *why)
{
    snprintf(error, error_len, "%s: %s", what, why ? why : "unknown error");
    return -1;
}

/* Writes the data of the entry just read */
static int
copy_data(struct archive *in, struct archive *out)
{
    const void *block;
    size_t      size;
    la_int64_t  offset;
    int         ret;

    while ((ret = archive_read_data_block(in, &block, &size, &offset)) == ARCHIVE_OK) {
        if (archive_write_data_block(out, block, size, offset) < ARCHIVE_OK)
            return ARCHIVE_FATAL;
    }
    return (ret == ARCHIVE_EOF) ? ARCHIVE_OK : ret;
}

/* Unpacks every entry; returns 0 or -1 with the reason in error */
static int
unpack_entries(struct archive *in, struct archive *out, const char *dest, uint64_t total,
               archive_unpack_progress_t progress, void *priv, char *error, size_t error_len)
{
    struct archive_entry *entry;
    char                 *path = NULL;
    int                   ret  = 0;
    int                   read;

    while ((read = archive_read_next_header(in, &entry)) != ARCHIVE_EOF) {
        if (read < ARCHIVE_WARN) {
            ret = fail(error, error_len, "Could not read the archive", archive_error_string(in));
            break;
        }

        /* Files and folders only: no links, and nothing outside dest */
        const unsigned int type = archive_entry_filetype(entry);
        const char        *name = archive_entry_pathname_utf8(entry);
        if (((type == AE_IFREG) || (type == AE_IFDIR)) && !archive_entry_hardlink(entry) && name && *name && safe_name(name)) {
            const size_t length = strlen(dest) + strlen(name) + 2;
            char        *full   = (char *) realloc(path, length);
            if (!full) {
                ret = fail(error, error_len, "Could not unpack the archive", "out of memory");
                break;
            }
            path = full;
            snprintf(path, length, "%s/%s", dest, name);
            archive_entry_set_pathname_utf8(entry, path);
            archive_entry_set_perm(entry, (type == AE_IFDIR) ? 0755 : 0644);

            if ((archive_write_header(out, entry) < ARCHIVE_WARN) || ((type == AE_IFREG) && (copy_data(in, out) < ARCHIVE_WARN))
                || (archive_write_finish_entry(out) < ARCHIVE_WARN)) {
                ret = fail(error, error_len, name, archive_error_string(out));
                break;
            }
        }

        if (progress && progress((uint64_t) archive_filter_bytes(in, -1), total, priv)) {
            ret = fail(error, error_len, "Unpacking stopped", "");
            break;
        }
    }

    if ((ret == 0) && progress)
        progress(total, total, priv);

    free(path);
    return ret;
}

int
archive_unpack(const char *archive, const char *dest, archive_unpack_progress_t progress, void *priv,
               char *error, size_t error_len)
{
    source_t *source = (source_t *) calloc(1, sizeof(source_t));
    if (!source)
        return fail(error, error_len, "Could not unpack the archive", "out of memory");

    source->fp = plat_fopen(archive, "rb");
    if (!source->fp) {
        free(source);
        return fail(error, error_len, "Could not open the archive", archive);
    }
    fseeko64(source->fp, 0, SEEK_END);
    const uint64_t total = (uint64_t) ftello64(source->fp);
    rewind(source->fp);

    struct archive *in = archive_read_new();
    archive_read_support_filter_all(in);
    archive_read_support_format_all(in);
    archive_read_set_read_callback(in, source_read);
    archive_read_set_seek_callback(in, source_seek);
    archive_read_set_skip_callback(in, source_skip);
    archive_read_set_callback_data(in, source);

    /* The names are made absolute under dest, so libarchive's own check for
       absolute names can't be used; safe_name() does that */
    struct archive *out = archive_write_disk_new();
    archive_write_disk_set_options(out, ARCHIVE_EXTRACT_TIME | ARCHIVE_EXTRACT_SECURE_NODOTDOT);

    int ret;
    if (archive_read_open1(in) != ARCHIVE_OK)
        ret = fail(error, error_len, "Could not read the archive", archive_error_string(in));
    else
        ret = unpack_entries(in, out, dest, total, progress, priv, error, error_len);

    archive_write_free(out);
    archive_read_free(in);
    fclose(source->fp);
    free(source);
    return ret;
}
