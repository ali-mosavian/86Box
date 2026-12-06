/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorMouse, the running machine's mouse for the Qt Quick
 *          window, over the emulator's mouse and tablet settings and the
 *          window's capture.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_MOUSE_HPP
#define QT_MACHINE_MOUSE_HPP

#include "qt_machine_input.hpp"
#include "qt_quick_machinemouse.hpp"

class EmulatorMouse final : public MachineMouse {
    Q_OBJECT

public:
    EmulatorMouse(EmulatorInput *input, QObject *parent = nullptr);

    bool       captured() const override;
    bool       canCapture() const override;
    QString    releaseHint() const override;
    Mode       mode() const override;
    void       setMode(Mode mode) override;
    bool       canMouse() const override;
    bool       canTablet() const override;
    TabletTool tabletTool() const override;
    void       setTabletTool(TabletTool tool) override;
    bool       hasTabletTool() const override;
    bool       everyFrame() const override;
    void       setEveryFrame(bool on) override;
    void       release() override;

    /* The machine was built again: without a mouse the tablet takes over,
       and the other way round */
    void hardwareUpdated();

private:
    EmulatorInput *input;
};

#endif
