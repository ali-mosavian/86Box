/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          SteadyRate, the screen's refresh rate as the device strip shows
 *          it: MachineDevices gives it the frames shown in each second. A
 *          rate shows once two seconds in a row agree, so the jumps while
 *          the BIOS switches modes leave the last steady rate, as do the
 *          seconds without frames through a reset. A second's
 *          frames are one up or down from the true rate, as 70 and 71 for
 *          70.1 Hz, so readings that close agree and do not move it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_RATE_HPP
#define QT_MACHINE_RATE_HPP

class SteadyRate {
public:
    /* Takes a second's count of frames; true when the rate shown changed */
    bool take(int frames)
    {
        /* No frames, as through a reset, is no reading */
        if (frames <= 0) {
            last = -1;
            return false;
        }
        const bool steady = (last >= 0) && close(frames, last);
        last              = frames;
        if (!steady || ((shown > 0) && close(frames, shown)) || (frames == shown))
            return false;
        shown = frames;
        return true;
    }

    /* The rate to show, 0 for none yet */
    int rate() const { return shown; }

private:
    static bool close(int a, int b) { return (a - b <= 1) && (b - a <= 1); }

    int last  = -1;
    int shown = 0;
};

#endif
