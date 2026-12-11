/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorFiles, the running machine's screenshots and folders for
 *          the Qt Quick window: pictures of its monitors saved where the
 *          emulator saves its own, the picture the user chooses for the
 *          Library, and its folders opened on the desktop.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_FILES_HPP
#define QT_MACHINE_FILES_HPP

#include <QHash>
#include <QImage>

#include <functional>

#include "qt_machine_frames.hpp"
#include "qt_quick_machinefiles.hpp"
#include "qt_quick_machinelog.hpp"

class Machine;

class EmulatorFiles final : public MachineFiles {
    Q_OBJECT

public:
    /* The frames of a monitor by its index, or null for one that isn't
       there */
    using FramesOf = std::function<MonitorFrames *(int)>;

    EmulatorFiles(Machine *owner, MachineLog *log, FramesOf framesOf, QObject *parent = nullptr);

    void screenshot(bool raw, bool copy, int screen = 0) override;
    void copyPicture(const QString &file) override;
    void openScreenshotFolder() override;
    void openPrinterFolder() override;
    void openMachineFolder() override;
    void openLogFile() override;
    bool hasLogFile() const override;
    void useScreenAsPicture() override;
    void useAsPicture(const QString &file) override;
    void undoPicture() override;

    /* Takes the pictures a monitor's frames give as they are drawn */
    void watch(MonitorFrames *frames);

private:
    void save(const QImage &picture, int screen, bool copy);
    /* Notes what MachinePicture answered a choice, for undo, and says so */
    void chosen(const QByteArray &before, const QString &file);

    /* A screenshot asked of a screen's window: which screen, and whether
       it is copied */
    struct Asked {
        int  screen;
        bool copy;
    };

    Machine          *owner;
    MachineLog       *log;
    FramesOf          framesOf;
    int               lastTag = 0;
    QHash<int, Asked> asked;
    /* The chosen picture before the last choice, empty for none; null
       when there is nothing to undo */
    QByteArray chosenBefore;
};

#endif
