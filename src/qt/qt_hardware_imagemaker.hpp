/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Makes a new hard disk image off the GUI thread and tells how
 *          far it is: raw, HDI, HDX or VHD (fixed, dynamic, or
 *          differencing on a parent), with its geometry. The hard disk
 *          form of the Hardware page makes its new disks with it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_IMAGEMAKER_HPP
#define QT_HARDWARE_IMAGEMAKER_HPP

#include <QObject>
#include <QString>

#include <atomic>
#include <cstdint>

class QThread;

class ImageMaker : public QObject {
    Q_OBJECT

public:
    /* What to make; format is one of hdd.h's IMG_FMT_* */
    struct Plan {
        QString  path;
        int      format    = 0;
        uint32_t cylinders = 0;
        uint32_t heads     = 0;
        uint32_t sectors   = 0;
        /* A VHD's block size in sectors, 0 for the usual */
        uint32_t blockSize = 0;
        /* A differencing VHD's parent */
        QString parent;
        /* 512, or 256 for some old disks (raw and HDI only) */
        uint32_t sectorSize = 512;
        /* Whether a file already there may be replaced */
        bool replace = false;
    };

    explicit ImageMaker(QObject *parent = nullptr);
    ~ImageMaker() override;

    /* Starts making it; false while another is under way */
    bool make(const Plan &plan);
    bool busy() const { return worker != nullptr; }

    /* A hdd.h HDD_IMAGE_ERR_* in words */
    static QString describe(int error);

signals:
    /* How far, 0 to 100 */
    void progressed(int percent);
    /* Done: error is empty when it was made */
    void finished(const QString &error);

private:
    static void report(int percent, void *maker);

    QThread         *worker = nullptr;
    std::atomic<int> lastPercent { -1 };
};

#endif
