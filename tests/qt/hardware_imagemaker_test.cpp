/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of ImageMaker: each format is made off the GUI thread
 *          with the asked geometry, tells its progress, and says in words
 *          why it could not be made. The real image code writes the
 *          files; only platform services are stubbed.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qstring_print.hpp"
#include "qt_hardware_imagemaker.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include <gtest/gtest.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
#define HAVE_STDARG_H
#include <86box/86box.h>
#include <86box/hdd.h>
#include <86box/path.h>
#include <86box/plat.h>
}

namespace {

class ImageMaking : public ::testing::Test {
protected:
    /* Makes an image and waits for it; returns the error, empty when made */
    QString make(const ImageMaker::Plan &plan)
    {
        ImageMaker       maker;
        QSignalSpy       finished(&maker, &ImageMaker::finished);
        QSignalSpy       progressed(&maker, &ImageMaker::progressed);
        const Qt::HANDLE gui = QThread::currentThreadId();
        EXPECT_TRUE(maker.make(plan));
        EXPECT_TRUE(maker.busy());
        EXPECT_FALSE(maker.make(plan));
        EXPECT_TRUE(finished.wait(30000));
        EXPECT_EQ(QThread::currentThreadId(), gui);
        EXPECT_FALSE(maker.busy());
        const QString error = finished.isEmpty() ? QStringLiteral("not finished") : finished.first().first().toString();
        if (error.isEmpty()) {
            EXPECT_FALSE(progressed.isEmpty());
            EXPECT_EQ(progressed.last().first().toInt(), 100);
        }
        return error;
    }

    ImageMaker::Plan plan(const QString &name, int format)
    {
        ImageMaker::Plan p;
        p.path      = folder.filePath(name);
        p.format    = format;
        p.cylinders = 20;
        p.heads     = 4;
        p.sectors   = 17;
        return p;
    }

    hdd_image_info_t probe(const QString &name)
    {
        hdd_image_info_t info {};
        EXPECT_EQ(hdd_image_probe(folder.filePath(name).toLocal8Bit().constData(), &info), HDD_IMAGE_OK) << qPrintable(name);
        return info;
    }

    QTemporaryDir folder;
};

}

TEST_F(ImageMaking, MakesARawImageOfTheGeometry)
{
    ASSERT_EQ(make(plan("disk.img", IMG_FMT_RAW)), QString());
    EXPECT_EQ(QFile(folder.filePath("disk.img")).size(), 20 * 4 * 17 * 512);
}

TEST_F(ImageMaking, MakesHdiAndHdxWithTheirHeaders)
{
    ASSERT_EQ(make(plan("disk.hdi", IMG_FMT_HDI)), QString());
    ASSERT_EQ(make(plan("disk.hdx", IMG_FMT_HDX)), QString());

    for (const char *name : { "disk.hdi", "disk.hdx" }) {
        const hdd_image_info_t info = probe(name);
        EXPECT_EQ(info.cylinders, 20u) << name;
        EXPECT_EQ(info.heads, 4u) << name;
        EXPECT_EQ(info.spt, 17u) << name;
    }
    EXPECT_EQ(probe("disk.hdi").type, HDD_IMAGE_HDI);
    EXPECT_EQ(probe("disk.hdx").type, HDD_IMAGE_HDX);
}

TEST_F(ImageMaking, MakesEveryKindOfVhd)
{
    ASSERT_EQ(make(plan("fixed.vhd", IMG_FMT_VHD_FIXED)), QString());
    ImageMaker::Plan dynamic = plan("dynamic.vhd", IMG_FMT_VHD_DYNAMIC);
    dynamic.blockSize        = HDD_VHD_BLOCK_SMALL;
    ASSERT_EQ(make(dynamic), QString());
    ImageMaker::Plan diff = plan("diff.vhd", IMG_FMT_VHD_DIFF);
    diff.parent           = folder.filePath("dynamic.vhd");
    ASSERT_EQ(make(diff), QString());

    for (const char *name : { "fixed.vhd", "dynamic.vhd", "diff.vhd" })
        EXPECT_EQ(probe(name).type, HDD_IMAGE_VHD) << name;
    EXPECT_EQ(probe("fixed.vhd").vhd_blocksize, 0u);
    EXPECT_EQ(probe("dynamic.vhd").vhd_blocksize, uint32_t(HDD_VHD_BLOCK_SMALL));
    EXPECT_GE(probe("diff.vhd").size_bytes, uint64_t(20 * 4 * 17 * 512));
}

TEST_F(ImageMaking, SaysWhyItCouldNotMakeIt)
{
    ASSERT_EQ(make(plan("disk.img", IMG_FMT_RAW)), QString());
    EXPECT_EQ(make(plan("disk.img", IMG_FMT_RAW)), QStringLiteral("A file of that name is already there."));

    ImageMaker::Plan orphan = plan("orphan.vhd", IMG_FMT_VHD_DIFF);
    EXPECT_FALSE(make(orphan).isEmpty());

    ImageMaker::Plan huge = plan("huge.vhd", IMG_FMT_VHD_DYNAMIC);
    huge.cylinders        = 1000000;
    huge.heads            = 255;
    huge.sectors          = 255;
    EXPECT_EQ(make(huge), QStringLiteral("The disk is too large for this format."));
}

extern "C" {
hard_disk_t hdd[HDD_SLOTS];

FILE *
plat_fopen(const char *path, const char *mode)
{
    return std::fopen(path, mode);
}

char *
path_get_extension(char *path)
{
    char *dot = std::strrchr(path, '.');
    return dot ? dot + 1 : path + std::strlen(path);
}

void
path_normalize(char *)
{
}
int
plat_is_block_device(const char *)
{
    return 0;
}
int64_t
plat_get_block_device_size(const char *)
{
    return -1;
}
plat_device_vol_locked_t *
plat_lock_volumes(FILE *)
{
    return nullptr;
}
void
plat_unlock_volumes(plat_device_vol_locked_t *)
{
}
void
pclog(const char *, ...)
{
}
void
pclog_toggle_suppr(void)
{
}

void
fatal(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::abort();
}
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QCoreApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
