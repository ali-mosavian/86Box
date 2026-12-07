/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The lag meter, a developer switch: with BEIGEBOX_LAG_METER set,
 *          it times the frames of one monitor from the emulator to the
 *          window's swap and, where the system tells, to the screen; and
 *          each key or mouse button press until the guest's screen answers
 *          it by changing all over, as the guest program LAGTEST.COM
 *          (tools/lagtest) does. The emulator, the window and the system's
 *          present hook feed it from their own threads; the running
 *          machine (qt_machine_lagmeter) prints its reports. See
 *          doc/lag-meter.md.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_LAGMETER_HPP
#define QT_QUICK_LAGMETER_HPP

#include <QObject>
#include <QString>
#include <QtGlobal>

#include <array>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

class FrameSource;
class QImage;
class QQuickWindow;

class LagMeter {
public:
    /* The meter while the switch is on, or nullptr */
    static LagMeter *active();
    /* Whether the switch, set to "press", also has a key pressed now and
       then */
    static bool pressesKeys();
    /* Now, in microseconds of the clock the system's present times use */
    static qint64 now();

    /* What a frame shows at its middle and four points around it: a guest
       screen that changes all over changes at each */
    using Samples = std::array<quint32, 5>;
    static Samples samples(const QImage &frame);

    /* The monitor whose frames it times */
    void watch(const FrameSource *source);
    bool watches(const FrameSource *source) const;
    /* The window showing them: its swaps and, where the system tells, when
       its frames reach the screen */
    void watchWindow(QQuickWindow *window);

    /* A key or mouse button press reached the guest: the first frame since
       that changed at every sample answers it, past frames drawn halfway */
    void pressed(qint64 at);
    /* The emulator published a frame */
    void published(quint64 frame, qint64 at, const Samples &shows);
    /* The window took it to draw */
    void taken(quint64 frame, qint64 at);
    /* The window swapped what it drew last */
    void swapped(qint64 at);
    /* A frame reached the screen at, or never with 0 */
    void presented(quint64 frame, qint64 at);
    /* The frame the window took last */
    quint64 lastTaken() const;
    /* An event waited this long for the window's thread, as input does */
    void waited(qint64 time);

    /* What it measured since the last report, on one line; then it starts
       over */
    QString report(qint64 at);

    /* A press the guest has not answered within this long is given up */
    static constexpr qint64 answerWithin = 1000000;

private:
    struct Series {
        std::vector<qint64> times;
        void                add(qint64 time) { times.push_back(time); }
        QString             text(const char *name);
    };
    struct Frame {
        quint64 number    = 0;
        qint64  published = 0;
        qint64  press     = 0;
        bool    swapped   = false;
        bool    shown     = false;
    };

    Frame *find(quint64 number);
    void   giveUpOn(qint64 at);
    /* Hooks the system's present times for the window, where it has them */
    static void watchPresents(QQuickWindow *window);

    mutable std::mutex    lock;
    const FrameSource    *source        = nullptr;
    QQuickWindow         *watchedWindow = nullptr;
    std::array<Frame, 64> frames {};
    /* What the newest frame shows, and what one showed as the press came */
    Samples lastShows {};
    Samples pressShows {};
    bool    hasShows   = false;
    qint64  press      = 0;
    quint64 takenLast  = 0;
    int     made       = 0;
    int     drawn      = 0;
    /* Each swap, also of a frame drawn already */
    int     swaps      = 0;
    int     presses    = 0;
    int     answered   = 0;
    int     unanswered = 0;
    int     neverShown = 0;
    Series  toDraw, toSwap, toScreen, inputWait, pressToFrame, pressToSwap, pressToScreen;
};

/* Times for the meter how long events wait for the thread it lives on, the
   window's: from a thread of its own it sends it an event every few
   milliseconds, as input comes at any moment */
class EventWaitProbe final : public QObject {
public:
    explicit EventWaitProbe(LagMeter *meter, QObject *parent = nullptr);
    ~EventWaitProbe() override;

protected:
    void customEvent(QEvent *event) override;

private:
    LagMeter               *meter;
    std::mutex              lock;
    std::condition_variable wake;
    bool                    stopping = false;
    std::thread             sender;
};

#endif
