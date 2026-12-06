/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of archive_unpack, on archives write_zip.hpp makes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "write_zip.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

extern "C" {
#include <86box/archive_unpack.h>
}

namespace fs = std::filesystem;

namespace {

using testzip::Entry;

void
writeZip(const fs::path &file, const std::vector<Entry> &entries)
{
    ASSERT_TRUE(testzip::write(file.string(), entries));
}

std::string
contents(const fs::path &file)
{
    std::ifstream     in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

/* A new empty folder for one test, with the archive's and the unpacked
   files in folders of their own */
class ArchiveUnpack : public ::testing::Test {
protected:
    void SetUp() override
    {
        const auto *test = ::testing::UnitTest::GetInstance()->current_test_info();
        root             = fs::temp_directory_path() / (std::string("archive_unpack_") + test->name());
        fs::remove_all(root);
        fs::create_directories(root / "out");
        zip  = root / "set.zip";
        dest = root / "out";
    }

    void TearDown() override { fs::remove_all(root); }

    int unpack(archive_unpack_progress_t progress = nullptr, void *priv = nullptr)
    {
        return archive_unpack(zip.string().c_str(), dest.string().c_str(), progress, priv, error, sizeof(error));
    }

    fs::path root;
    fs::path zip;
    fs::path dest;
    char     error[512] = {};
};

}

TEST_F(ArchiveUnpack, PutsFilesAndFoldersInTheFolder)
{
    writeZip(zip, {
                      { "set/",               AE_IFDIR, ""     },
                      { "set/machines/",      AE_IFDIR, ""     },
                      { "set/machines/a.bin", AE_IFREG, "abc"  },
                      { "set/video/b.bin",    AE_IFREG, "defg" },
                      { "set/empty/",         AE_IFDIR, ""     },
    });

    ASSERT_EQ(unpack(), 0) << error;
    EXPECT_EQ(contents(dest / "set" / "machines" / "a.bin"), "abc");
    EXPECT_EQ(contents(dest / "set" / "video" / "b.bin"), "defg");
    EXPECT_TRUE(fs::is_directory(dest / "set" / "empty"));
}

TEST_F(ArchiveUnpack, LeavesOutWhatWouldLandOutsideAndLinks)
{
    writeZip(zip, {
                      { "../outside.txt",     AE_IFREG, "no"          },
                      { "set/../../up.txt",   AE_IFREG, "no"          },
                      { "set/link",           AE_IFLNK, "/etc/passwd" },
                      { "set/machines/a.bin", AE_IFREG, "abc"         },
    });

    ASSERT_EQ(unpack(), 0) << error;
    EXPECT_FALSE(fs::exists(root / "outside.txt"));
    EXPECT_FALSE(fs::exists(fs::path(root).parent_path() / "up.txt"));
    EXPECT_FALSE(fs::exists(fs::symlink_status(dest / "set" / "link")));
    EXPECT_EQ(contents(dest / "set" / "machines" / "a.bin"), "abc");
}

TEST_F(ArchiveUnpack, SaysHowFarItGotAndStopsWhenAsked)
{
    writeZip(zip, {
                      { "a.bin", AE_IFREG, std::string(100000, 'a') },
                      { "b.bin", AE_IFREG, std::string(100000, 'b') },
    });

    struct Seen {
        uint64_t done  = 0;
        uint64_t total = 0;
        int      calls = 0;
        int      stop  = 0;
    } seen;
    const auto note = [](uint64_t done, uint64_t total, void *priv) {
        auto *seen  = static_cast<Seen *>(priv);
        seen->done  = done;
        seen->total = total;
        return int(++seen->calls == seen->stop);
    };

    ASSERT_EQ(unpack(note, &seen), 0) << error;
    EXPECT_EQ(seen.calls, 3);
    EXPECT_EQ(seen.total, fs::file_size(zip));
    EXPECT_EQ(seen.done, seen.total);

    fs::remove_all(dest);
    fs::create_directories(dest);
    seen = { 0, 0, 0, 1 };
    EXPECT_EQ(unpack(note, &seen), -1);
    EXPECT_TRUE(fs::exists(dest / "a.bin"));
    EXPECT_FALSE(fs::exists(dest / "b.bin"));
}

TEST_F(ArchiveUnpack, SaysWhyWhenTheArchiveIsNoArchive)
{
    std::ofstream(zip) << "not an archive";

    EXPECT_EQ(unpack(), -1);
    EXPECT_STRNE(error, "");
}
