/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          IndicatorLights, the device strip's look at the emulator's
 *          indicators: it reads each watched light, takes the activity of
 *          those that latch it, and says which changed since the last
 *          look and which had their medium or protection change.
 *          MachineDevices reads it while the strip is shown.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_LIGHTS_HPP
#define QT_MACHINE_LIGHTS_HPP

#include <QList>

#include <cstdint>
#include <functional>

class IndicatorLights {
public:
    /* Reads one indicator; take clears the activity it latched */
    using Read = std::function<uint32_t(int kind, int index, bool take)>;

    explicit IndicatorLights(Read read);

    /* Watches one indicator and reads it at once; answers its number */
    int  watch(int kind, int index, bool latched);
    void clear();

    uint32_t flags(int light) const { return lights.value(light).flags; }

    /* Hides the activity of one kind of light, as USB activity is while
       the user has it off. It is still taken, so showing it again shows
       no old activity. */
    void hideActivity(int kind, bool hidden);
    /* Hides every light's activity, as while the user has the status
       icons not updating; media and protection still show */
    void hideAllActivity(bool hidden);

    /* Reads every watched light. Answers those that changed; those whose
       medium went in or out, or whose protection changed, go in medium */
    QList<int> poll(QList<int> *medium = nullptr);

private:
    struct Light {
        int      kind    = 0;
        int      index   = 0;
        bool     latched = false;
        uint32_t flags   = 0;
    };

    /* Reads one light, without the activity of a hidden kind */
    uint32_t readShown(const Light &light) const;

    Read         read;
    QList<Light> lights;
    QList<int>   hiddenKinds;
    bool         allHidden = false;
};

/* Shows activity as the machine has it, as the old status bar icons did:
   every light's while its icons follow activity, and USB's while that is
   on. The machine takes both from Preferences unless it keeps its own. */
void showActivityAsSet(IndicatorLights &lights);

#endif
