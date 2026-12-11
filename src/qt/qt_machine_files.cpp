/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorFiles: screenshots as the window shows them or as the
 *          machine drew them, saved or copied, the picture chosen for the
 *          Library, and the machine's folders.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_files.hpp"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QUrl>

#include "qt_machinepicture.hpp"
#include "qt_quick_machine.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/plat.h>
}

namespace {

/* Where screenshots go, made if need be */
QString
screenshotFolder()
{
    const QString folder = QDir(QString::fromUtf8(usr_path)).filePath(QStringLiteral(SCREENSHOT_PATH));
    QDir().mkpath(folder);
    return folder;
}

void
openFolder(const QString &folder)
{
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

}

EmulatorFiles::EmulatorFiles(Machine *machine, MachineLog *machineLog, FramesOf frames, QObject *parent)
    : MachineFiles(parent)
    , owner(machine)
    , log(machineLog)
    , framesOf(std::move(frames))
{
}

void
EmulatorFiles::watch(MonitorFrames *frames)
{
    connect(frames, &FrameSource::pictureTaken, this, [this](const QImage &picture, int tag) {
        if (asked.contains(tag)) {
            const Asked wanted = asked.take(tag);
            save(picture, wanted.screen, wanted.copy);
        }
    });
}

void
EmulatorFiles::save(const QImage &picture, int index, bool copy)
{
    if (picture.isNull())
        return;
    if (copy) {
        QGuiApplication::clipboard()->setImage(picture);
        emit screenshotTaken(QString(), index);
        return;
    }
    /* Named as the emulator names its own */
    char name[256] = {};
    plat_tempfile(name, nullptr, const_cast<char *>(".png"));
    const QString file = QDir(screenshotFolder()).filePath(QStringLiteral("Monitor_%1_%2").arg(index + 1).arg(QString::fromUtf8(name)));
    if (picture.save(file, "png"))
        emit screenshotTaken(file, index);
    else
        log->markProblem(tr("The screenshot could not be saved as %1").arg(file), MachineLog::Error);
}

void
EmulatorFiles::screenshot(bool raw, bool copy, int index)
{
    MonitorFrames *source = framesOf(index);
    if (!source)
        return;
    /* The raw picture is the machine's own pixels, as they came */
    if (raw) {
        save(source->frame(), index, copy);
        return;
    }
    const int tag = ++lastTag;
    asked.insert(tag, Asked { index, copy });
    source->askForPicture(tag);
}

void
EmulatorFiles::copyPicture(const QString &file)
{
    const QImage picture(file);
    if (!picture.isNull()) {
        QGuiApplication::clipboard()->setImage(picture);
        emit owner->notice(tr("Screenshot copied"), QString(), QStringLiteral("copy"));
    }
}

void
EmulatorFiles::openScreenshotFolder()
{
    openFolder(screenshotFolder());
}

void
EmulatorFiles::openPrinterFolder()
{
    openFolder(QDir(QString::fromUtf8(usr_path)).filePath(QStringLiteral("printer")));
}

void
EmulatorFiles::openMachineFolder()
{
    openFolder(QString::fromUtf8(usr_path));
}

void
EmulatorFiles::openLogFile()
{
    if (hasLogFile())
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromUtf8(log_path)));
}

bool
EmulatorFiles::hasLogFile() const
{
    return log_path[0] && QFileInfo::exists(QString::fromUtf8(log_path));
}

void
EmulatorFiles::useScreenAsPicture()
{
    if (MonitorFrames *source = framesOf(0))
        chosen(MachinePicture::choose(QString::fromUtf8(usr_path), source->frame()), QString());
}

void
EmulatorFiles::useAsPicture(const QString &file)
{
    chosen(MachinePicture::chooseFile(QString::fromUtf8(usr_path), file), file);
}

void
EmulatorFiles::chosen(const QByteArray &before, const QString &file)
{
    if (before.isNull()) {
        log->markProblem(tr("The machine's picture could not be saved in %1").arg(QString::fromUtf8(usr_path)), MachineLog::Error);
        return;
    }
    chosenBefore = before;
    emit pictureChosen(file);
}

void
EmulatorFiles::undoPicture()
{
    if (!chosenBefore.isNull() && MachinePicture::restore(QString::fromUtf8(usr_path), chosenBefore))
        chosenBefore = QByteArray();
}
