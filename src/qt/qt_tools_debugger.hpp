/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The debugger's logic, without a window: its hold on the
 *          emulator, the address and search syntax, the memory search and
 *          dump, what the processor shows, and the command line. Everything
 *          is read through the debugger core (debugger.c), which never calls
 *          a device's handlers. The debugger window drives it through
 *          DebuggerView.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_TOOLS_DEBUGGER_HPP
#define QT_TOOLS_DEBUGGER_HPP

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstdint>
#include <functional>

#ifdef USE_DISASM
#    include "qt_disasm.hpp"
#endif

class QIODevice;

namespace debugger {

/* Holds the emulator for a read or a write: waits a quarter of a second at
   most, and holds nothing while a hard reset frees what it would read.
   Nested holds only count, so a refresh waits once for all its parts. */
bool hold();
void release();

/* What the viewer may read and write of a byte the core classed */
bool readable(uint8_t cls);
bool writable(uint8_t cls);

/* A hex number, with an optional 0x prefix or h suffix */
QString hexDigits(const QString &text);
bool    parseHex(const QString &text, uint32_t *value);
/* An address: hex, a register, or segment:offset with either part a
   register or hex (segment:offset is linear, translated for the physical
   space). Takes the hold. */
bool parseAddress(const QString &text, int space, uint32_t *address, QString *error);

/* The bytes to look for: "hex" pairs, "ascii" text, or a "b", "w" or "d"
   value in the guest's little-endian order */
QByteArray searchPattern(const QString &type, const QString &text, QString *error);
/* The longest pattern a search takes */
constexpr int maxPattern = 4096;

/* The debugger's state, as one line */
QString statusText();
/* The processor's registers, as text; false while the emulator is busy */
bool readCpu(QString *text);

/* A run of mapped addresses */
struct Range {
    uint32_t start;
    uint32_t length;
};
/* The mapped runs of a space, a page at a time; empty while busy */
QVector<Range> mappedRanges(int space);

/* Called between the chunks of a long job with how far it is out of the
   whole; returns false to cancel */
using Progress = std::function<bool(uint64_t done, uint64_t total)>;

/* Searches the ranges for the pattern. Forward scans the bytes after the
   cursor onward, backward the runs whose last byte lies before it; both
   wrap. From and to bound the scan, both ends included. A match never
   spans a byte that cannot be read. */
struct Found {
    enum Result { Hit,
                  Missing,
                  NothingMapped,
                  NothingInRange,
                  TooLong,
                  Busy,
                  Cancelled } result;
    uint32_t at;
};
Found find(int space, const QVector<Range> &ranges, const QByteArray &pattern, bool forward, uint32_t cursor,
           uint32_t from = 0, uint32_t to = 0xffffffffU, const Progress &progress = {});
/* What a search's result says, for the window's message line */
QString foundText(const Found &found, bool fullSpace);

/* Writes length bytes from start to the file, the fill byte in place of
   those that cannot be read; waits out a reset, chunk by chunk */
struct Dumped {
    uint64_t written;
    uint64_t unreadable;
    bool     failed; /* the file could not be written */
};
Dumped dump(int space, uint32_t start, uint64_t length, uint8_t fill, QIODevice *file, const Progress &progress = {});

#ifdef USE_DISASM
/* The instructions from CS:IP, or from a linear address, with the
   processor as it is and the breakpoints among them */
struct Disassembly {
    debugger_cpu_info_t info {};
    QVector<DisasmInsn> lines;
    QVector<bool>       breakpoints;
    uint32_t            segmentBase = 0;
};
/* Takes the hold; false while the emulator is busy */
bool readDisassembly(bool follow, uint32_t address, int count, Disassembly *out);
#endif

}

/* The window the commands drive: its address space and selection, and
   what it shows */
class DebuggerView {
public:
    virtual ~DebuggerView() = default;

    virtual int      space() const           = 0;
    virtual void     setSpace(int space)     = 0;
    virtual uint32_t selection() const       = 0;
    virtual uint32_t selectionStart() const  = 0;
    virtual uint64_t selectionLength() const = 0;
    virtual void     goTo(uint32_t address)  = 0;
    /* Read everything again, the mapped runs too: memory or I/O changed */
    virtual void refresh()                    = 0;
    virtual void showCpu(const QString &text) = 0;
    virtual void setStepCount(int count)      = 0;
    /* The debugger stopped, ran or stepped */
    virtual void statusChanged() = 0;
    /* It stopped at a breakpoint: come to the front */
    virtual void stoppedAtBreakpoint() = 0;
    /* Disassemble from a linear address, no longer following CS:IP */
    virtual void disassemble(uint32_t address) = 0;
    virtual void setFollow(bool follow)        = 0;
    /* The breakpoints changed */
    virtual void refreshDisassembly() = 0;
    /* Ask where to dump this range */
    virtual void dump(uint32_t start, uint64_t length) = 0;
};

/* The debugger's command line, for as long as its window is open: the
   debugger is attached meanwhile, which turns the recompiler off. The
   commands share the window's address space and selection. */
class DebuggerConsole : public QObject {
    Q_OBJECT

public:
    static constexpr int maxSteps = 1000000;

    explicit DebuggerConsole(DebuggerView *view, QObject *parent = nullptr);
    ~DebuggerConsole() override;

    /* Runs one line, printing it and what it gives */
    void execute(const QString &line);
    /* The line before (older) or after the shown one in the history; past
       the newest, the draft that was being typed */
    QString recall(bool older, const QString &current);
    /* Called a few times a second: tells the view when the debugger stops
       or runs, and reads everything again every half second while it runs
       live */
    void poll(bool live);

    static QString spaceName(int space);

signals:
    void printed(const QString &text);
    void cleared();

private:
    void print(const QString &text) { emit printed(text); }
    void usage(const QString &text);
    bool address(const QString &text, int space, uint32_t *value);
    bool acquire();

    void readMemory(const QString &cmd, const QStringList &args);
    void writeMemory(const QString &cmd, const QStringList &args);
    void editRegister(const QStringList &args);
    void breakpoint(const QString &cmd, const QString &where);
    void accessPort(bool write, const QStringList &args);

    DebuggerView *view;
    QStringList   history;
    QString       draft;
    int           historyIndex = 0;
    int           lastState    = -1;
    uint32_t      lastStops    = 0;
    int           liveTicks    = 0;
};

#endif
