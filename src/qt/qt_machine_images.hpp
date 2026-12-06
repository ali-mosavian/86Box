/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Makes blank images without widgets: floppy (plain, FDI, 86F),
 *          removable (plain, ZDI), magneto-optical (plain, MDI) and tape
 *          images, and runs the slow ones off the GUI thread with their
 *          progress. MachineDevices makes images with it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_IMAGES_HPP
#define QT_MACHINE_IMAGES_HPP

#include <QObject>
#include <QString>

#include <atomic>
#include <cstdint>
#include <functional>

extern "C" {
#include <86box/disksizes.h>
}

/* How far making an image is, set by the thread that makes it */
class ImageProgress {
public:
    void setMaximum(qint64 max) { maximum = max; }
    /* Says how far it is; false once the user cancelled */
    bool setValue(qint64 value)
    {
        done = value;
        if (changed)
            changed(value, maximum);
        return !cancelled;
    }

    std::atomic<qint64>                 maximum { 0 };
    std::atomic<qint64>                 done { 0 };
    std::atomic<bool>                   cancelled { false };
    std::function<void(qint64, qint64)> changed;
};

/* The image formats, each writing an empty medium of a size */
class ImageWriter {
public:
    enum class FileType {
        Img,
        Fdi,
        Sdi,
        Zdi,
        Mdi,
    };

    static bool create86f(const QString &filename, const disk_size_t &disk_size, uint8_t rpm_mode);
    static bool createSectorImage(const QString &filename, const disk_size_t &disk_size, FileType type);
    static bool createRDiskSectorImage(const QString &filename, uint32_t total_sectors, uint32_t sector_bytes,
                                       FileType type, ImageProgress &pbar);
    static bool createMoSectorImage(const QString &filename, int8_t disk_size, FileType type, ImageProgress &pbar);
    static bool createTapeSectorImage(const QString &filename, int8_t disk_size, ImageProgress &pbar);
};

/* Makes one image on a thread of its own. progress and finished come on
   the thread that started it; a cancelled or failed image is removed. */
class ImageJob : public QObject {
    Q_OBJECT

public:
    using Work = std::function<bool(ImageProgress &)>;

    explicit ImageJob(QObject *parent = nullptr);
    ~ImageJob() override;

    /* Starts making the file; false while another is being made */
    bool start(const QString &file, Work work);
    void cancel();
    bool busy() const { return running; }

signals:
    void progress(qint64 done, qint64 maximum);
    void finished(bool ok, const QString &file);

private:
    ImageProgress *current = nullptr;
    QThread       *thread  = nullptr;
    bool           running = false;
};

#endif
