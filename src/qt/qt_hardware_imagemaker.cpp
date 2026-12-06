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
#include "qt_hardware_imagemaker.hpp"

#include <QThread>

extern "C" {
#include <86box/86box.h>
#include <86box/hdd.h>
}

ImageMaker::ImageMaker(QObject *parent)
    : QObject(parent)
{
}

ImageMaker::~ImageMaker()
{
    /* A disk is never left half made */
    if (worker)
        worker->wait();
}

void
ImageMaker::report(int percent, void *maker)
{
    auto *self = static_cast<ImageMaker *>(maker);
    if (self->lastPercent.exchange(percent) == percent)
        return;
    QMetaObject::invokeMethod(self, [self, percent] { emit self->progressed(percent); }, Qt::QueuedConnection);
}

bool
ImageMaker::make(const Plan &plan)
{
    if (worker)
        return false;

    lastPercent = -1;
    worker      = QThread::create([this, plan] {
        /* The emulator's file names are UTF-8 */
        const QByteArray path   = plan.path.toUtf8();
        const QByteArray parent = plan.parent.toUtf8();

        hdd_image_create_params_t params {};
        params.path          = path.constData();
        params.format        = plan.format;
        params.cylinders     = plan.cylinders;
        params.heads         = plan.heads;
        params.spt           = plan.sectors;
        params.sector_size   = plan.sectorSize;
        params.vhd_blocksize = plan.blockSize;
        params.vhd_parent    = parent.isEmpty() ? nullptr : parent.constData();
        params.exclusive     = plan.replace ? 0 : 1;
        params.progress_cb   = &ImageMaker::report;
        params.progress_priv = this;

        const int result = hdd_image_create(&params);
        QMetaObject::invokeMethod(
            this, [this, result] {
                worker->wait();
                delete worker;
                worker = nullptr;
                if (result == HDD_IMAGE_OK)
                    emit progressed(100);
                emit finished((result == HDD_IMAGE_OK) ? QString() : describe(result));
            },
            Qt::QueuedConnection);
    });
    worker->start();
    return true;
}

QString
ImageMaker::describe(int error)
{
    switch (error) {
        case HDD_IMAGE_OK:
            return {};
        case HDD_IMAGE_ERR_OPEN:
            return tr("The file could not be made there.");
        case HDD_IMAGE_ERR_IO:
            return tr("Writing the file failed. Is the disk full?");
        case HDD_IMAGE_ERR_TOO_LARGE:
            return tr("The disk is too large for this format.");
        case HDD_IMAGE_ERR_UNSUPPORTED:
            return tr("This format cannot hold such a disk.");
        case HDD_IMAGE_ERR_VHD:
        case HDD_IMAGE_ERR_VHD_TIMESTAMP:
            return tr("The VHD could not be made. Check its parent image.");
        case HDD_IMAGE_ERR_EXISTS:
            return tr("A file of that name is already there.");
        default:
            return tr("The disk image could not be made.");
    }
}
