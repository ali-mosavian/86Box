/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Writes ZIP archives with libarchive, for the archive and ROM set
 *          tests.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef TESTS_WRITE_ZIP_HPP
#define TESTS_WRITE_ZIP_HPP

#include <archive.h>
#include <archive_entry.h>

#include <string>
#include <vector>

namespace testzip {

struct Entry {
    std::string  name;
    unsigned int type;
    std::string  data; /* a file's data, a link's target */
};

/* Writes a ZIP archive with the entries; false when it could not */
inline bool
write(const std::string &file, const std::vector<Entry> &entries)
{
    struct archive *out = archive_write_new();
    archive_write_set_format_zip(out);
    bool written = archive_write_open_filename(out, file.c_str()) == ARCHIVE_OK;

    for (const auto &item : entries) {
        if (!written)
            break;
        struct archive_entry *entry = archive_entry_new();
        archive_entry_set_pathname(entry, item.name.c_str());
        archive_entry_set_filetype(entry, item.type);
        archive_entry_set_perm(entry, 0644);
        if (item.type == AE_IFLNK)
            archive_entry_set_symlink(entry, item.data.c_str());
        else if (item.type == AE_IFREG)
            archive_entry_set_size(entry, la_int64_t(item.data.size()));
        written = archive_write_header(out, entry) == ARCHIVE_OK;
        if (written && (item.type == AE_IFREG))
            written = archive_write_data(out, item.data.data(), item.data.size()) == la_ssize_t(item.data.size());
        archive_entry_free(entry);
    }

    written = (archive_write_close(out) == ARCHIVE_OK) && written;
    archive_write_free(out);
    return written;
}

}

#endif
