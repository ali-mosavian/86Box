/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The lag meter; see qt_quick_lagmeter.hpp. Screen times come
 *          through the window's ScreenPresents.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_lagmeter.hpp"
#include "qt_quick_screenpresents.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QImage>
#include <QQuickWindow>

#include <algorithm>
#include <chrono>

#ifdef Q_OS_MACOS
#    include <time.h>
#endif

LagMeter *
LagMeter::active()
{
    static LagMeter *meter = [] {
        const QByteArray asked = qgetenv("BEIGEBOX_LAG_METER");
        return (asked.isEmpty() || (asked == "0")) ? nullptr : new LagMeter;
    }();
    return meter;
}

bool
LagMeter::pressesKeys()
{
    return qgetenv("BEIGEBOX_LAG_METER") == "press";
}

qint64
LagMeter::now()
{
#ifdef Q_OS_MACOS
    /* Core Animation's clock, which leaves out sleep */
    return qint64(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000);
#else
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

LagMeter::Samples
LagMeter::samples(const QImage &frame)
{
    const int w = frame.width();
    const int h = frame.height();
    if ((w < 4) || (h < 4))
        return {};
    return { frame.pixel(w / 2, h / 2), frame.pixel(w / 4, h / 4), frame.pixel(3 * w / 4, h / 4), frame.pixel(w / 4, 3 * h / 4),
             frame.pixel(3 * w / 4, 3 * h / 4) };
}

void
LagMeter::watch(const FrameSource *frames)
{
    std::lock_guard<std::mutex> locked(lock);
    source = frames;
}

bool
LagMeter::watches(const FrameSource *frames) const
{
    std::lock_guard<std::mutex> locked(lock);
    return frames && (frames == source);
}

void
LagMeter::watchWindow(QQuickWindow *window)
{
    {
        std::lock_guard<std::mutex> locked(lock);
        if (window == watchedWindow)
            return;
        watchedWindow = window;
    }
    QObject::connect(window, &QQuickWindow::frameSwapped, window, [this] { swapped(now()); }, Qt::DirectConnection);
    /* Each frame the window draws shows the one it took last */
    ScreenPresents::of(window)->setWatcher([this] {
        const quint64 frame = lastTaken();
        return ScreenPresents::Shown([this, frame](qint64 at) { presented(frame, at); });
    });
}

void
LagMeter::pressed(qint64 at)
{
    std::lock_guard<std::mutex> locked(lock);
    ++presses;
    giveUpOn(at);
    if (!press && hasShows) {
        press      = at;
        pressShows = lastShows;
    }
}

void
LagMeter::published(quint64 frame, qint64 at, const Samples &shows)
{
    std::lock_guard<std::mutex> locked(lock);
    ++made;
    Frame &kept = frames[frame % frames.size()];
    kept        = Frame { frame, at };
    lastShows   = shows;
    hasShows    = true;

    giveUpOn(at);
    bool changed = press;
    for (size_t point = 0; point < shows.size(); ++point)
        changed = changed && (shows[point] != pressShows[point]);
    if (changed) {
        kept.press = press;
        pressToFrame.add(at - press);
        ++answered;
        press = 0;
    }
}

void
LagMeter::taken(quint64 frame, qint64 at)
{
    std::lock_guard<std::mutex> locked(lock);
    takenLast = frame;
    if (const Frame *kept = find(frame)) {
        ++drawn;
        toDraw.add(at - kept->published);
    }
}

void
LagMeter::swapped(qint64 at)
{
    std::lock_guard<std::mutex> locked(lock);
    ++swaps;
    Frame *frame = find(takenLast);
    if (!frame || frame->swapped)
        return;
    frame->swapped = true;
    toSwap.add(at - frame->published);
    if (frame->press)
        pressToSwap.add(at - frame->press);
}

void
LagMeter::presented(quint64 number, qint64 at)
{
    std::lock_guard<std::mutex> locked(lock);
    Frame                      *frame = find(number);
    if (!frame || frame->shown)
        return;
    if (at <= 0) {
        ++neverShown;
        return;
    }
    frame->shown = true;
    toScreen.add(at - frame->published);
    if (frame->press)
        pressToScreen.add(at - frame->press);
}

quint64
LagMeter::lastTaken() const
{
    std::lock_guard<std::mutex> locked(lock);
    return takenLast;
}

void
LagMeter::waited(qint64 time)
{
    std::lock_guard<std::mutex> locked(lock);
    inputWait.add(time);
}

namespace {

/* How often the probe sends: often enough to catch the window's thread
   busy for a frame, and little work */
constexpr std::chrono::milliseconds probeEvery(5);

/* An event that knows when it was sent */
class SentEvent final : public QEvent {
public:
    static QEvent::Type kind()
    {
        static const auto registered = QEvent::Type(QEvent::registerEventType());
        return registered;
    }

    SentEvent()
        : QEvent(kind())
        , at(LagMeter::now())
    {
    }

    const qint64 at;
};

}

EventWaitProbe::EventWaitProbe(LagMeter *meter, QObject *parent)
    : QObject(parent)
    , meter(meter)
{
    sender = std::thread([this] {
        std::unique_lock<std::mutex> locked(lock);
        while (!stopping) {
            QCoreApplication::postEvent(this, new SentEvent);
            wake.wait_for(locked, probeEvery, [this] { return stopping; });
        }
    });
}

EventWaitProbe::~EventWaitProbe()
{
    {
        std::lock_guard<std::mutex> locked(lock);
        stopping = true;
    }
    wake.notify_all();
    sender.join();
    /* Events still on their way go with this object */
}

void
EventWaitProbe::customEvent(QEvent *event)
{
    if (event->type() == SentEvent::kind())
        meter->waited(LagMeter::now() - static_cast<SentEvent *>(event)->at);
}

QString
LagMeter::report(qint64 at)
{
    std::lock_guard<std::mutex> locked(lock);
    giveUpOn(at);
    QString line = QStringLiteral("frames made %1 drawn %2 swaps %3").arg(made).arg(drawn).arg(swaps);
    if (neverShown)
        line += QStringLiteral(" never shown %1").arg(neverShown);
    line += QStringLiteral(" | ") + toDraw.text("to draw") + QStringLiteral(" | ") + toSwap.text("to swap") + QStringLiteral(" | ") + toScreen.text("to screen");
    line += QStringLiteral(" | ") + inputWait.text("input wait");
    line += QStringLiteral(" | presses %1 answered %2").arg(presses).arg(answered);
    if (unanswered)
        line += QStringLiteral(" unanswered %1").arg(unanswered);
    line += QStringLiteral(" | ") + pressToFrame.text("press to frame") + QStringLiteral(" | ") + pressToSwap.text("press to swap")
        + QStringLiteral(" | ") + pressToScreen.text("press to screen");
    made = drawn = swaps = presses = answered = unanswered = neverShown = 0;
    return line;
}

QString
LagMeter::Series::text(const char *name)
{
    if (times.empty())
        return QString::fromLatin1(name) + QStringLiteral(" -");
    std::sort(times.begin(), times.end());
    qint64 sum = 0;
    for (qint64 time : times)
        sum += time;
    const auto    at = [this](double share) { return times[std::min(times.size() - 1, size_t(share * double(times.size())))] / 1000.0; };
    const QString t  = QString::asprintf("%s ms avg %.1f p50 %.1f p95 %.1f max %.1f", name, double(sum) / 1000.0 / double(times.size()),
                                         at(0.5), at(0.95), double(times.back()) / 1000.0);
    times.clear();
    return t;
}

LagMeter::Frame *
LagMeter::find(quint64 number)
{
    Frame &frame = frames[number % frames.size()];
    return (number && (frame.number == number)) ? &frame : nullptr;
}

void
LagMeter::giveUpOn(qint64 at)
{
    if (press && ((at - press) > answerWithin)) {
        ++unanswered;
        press = 0;
    }
}
