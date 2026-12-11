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
 *          dump, what the processor shows, and the command line. See
 *          qt_tools_debugger.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_tools_debugger.hpp"

#include <QCoreApplication>
#include <QIODevice>
#include <QRegularExpression>

#include <algorithm>

extern "C" {
#include <86box/86box.h>
#include <86box/plat.h>
#include <86box/debugger.h>
#include <86box/mem.h>
#include <86box/io.h>

int startblit_timeout(int timeout_ms);
}

namespace debugger {

namespace {

    QString
    tr(const char *text, int n = -1)
    {
        return QCoreApplication::translate("DebuggerConsole", text, nullptr, n);
    }

    /* Holds count only once they nest */
    int holdDepth = 0;

    constexpr uint64_t addressSpace = 0x100000000ULL;
    constexpr uint32_t page         = 4096;

    /* Does the pattern match at this position? Every byte of the run must be
       readable, so a match never spans a mapped gap. */
    bool
    matchAt(const char *data, const char *cls, int pos, const QByteArray &pattern)
    {
        for (int i = 0; i < pattern.size(); i++) {
            if (!readable(uint8_t(cls[pos + i])) || (data[pos + i] != pattern[i]))
                return false;
        }
        return true;
    }

    /* Collects the mapped runs of pages */
    class Runs {
    public:
        void page(uint64_t at, bool mapped)
        {
            if (mapped && !open) {
                start = uint32_t(at);
                open  = true;
            } else if (!mapped && open) {
                runs.append({ start, uint32_t(at - start) });
                open = false;
            }
        }
        QVector<Range> end()
        {
            page(addressSpace, false);
            return runs;
        }

    private:
        QVector<Range> runs;
        uint32_t       start = 0;
        bool           open  = false;
    };

}

bool
hold()
{
    if (holdDepth > 0) {
        holdDepth++;
        return true;
    }
    if (!startblit_timeout(250))
        return false;
    /* A hard reset is freeing the memory this would read */
    if (debugger_resetting()) {
        endblit();
        return false;
    }
    holdDepth = 1;
    return true;
}

void
release()
{
    if (--holdDepth == 0)
        endblit();
}

bool
readable(uint8_t cls)
{
    return (cls == DEBUGGER_MEM_RAM) || (cls == DEBUGGER_MEM_ROM) || (cls == DEBUGGER_MEM_VIDEO);
}

/* RAM, and video memory (debugger_mem_write()) */
bool
writable(uint8_t cls)
{
    return (cls == DEBUGGER_MEM_RAM) || (cls == DEBUGGER_MEM_VIDEO);
}

QString
hexDigits(const QString &text)
{
    QString t = text.trimmed();
    if (t.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive))
        t = t.mid(2);
    else if (t.endsWith(QLatin1Char('h'), Qt::CaseInsensitive))
        t.chop(1);
    return t;
}

bool
parseHex(const QString &text, uint32_t *value)
{
    const QString t = hexDigits(text);
    if (t.isEmpty() || (t.size() > 8))
        return false;
    bool ok = false;
    *value  = t.toUInt(&ok, 16);
    return ok;
}

bool
parseAddress(const QString &text, int space, uint32_t *address, QString *error)
{
    const QString t   = text.trimmed().toLower();
    const int     sep = t.indexOf(QLatin1Char(':'));
    bool          ret = false;
    uint32_t      val = 0;

    if (t.isEmpty()) {
        *error = tr("Enter an address.");
        return false;
    }
    if (!hold()) {
        *error = tr("The emulator is busy; try again.");
        return false;
    }

    if (sep >= 0) {
        const QByteArray segName = t.left(sep).trimmed().toLatin1();
        const QByteArray offName = t.mid(sep + 1).trimmed().toLatin1();
        uint32_t         base    = 0;
        uint32_t         off     = 0;
        uint32_t         sel;

        if (debugger_register(segName.constData(), &sel, &base) && (segName.size() == 2) && (segName[1] == 's'))
            ret = true;
        else if (parseHex(QString::fromLatin1(segName), &sel) && (sel <= 0xffff)) {
            ret = debugger_selector_base(uint16_t(sel), &base);
            if (!ret)
                *error = tr("The selector cannot be looked up.");
        } else
            *error = tr("Unknown segment \"%1\".").arg(QString::fromLatin1(segName));

        if (ret && !debugger_register(offName.constData(), &off, nullptr) && !parseHex(QString::fromLatin1(offName), &off)) {
            *error = tr("Unknown offset \"%1\".").arg(QString::fromLatin1(offName));
            ret    = false;
        }

        /* seg:off is linear; the physical space wants where that is now */
        val = base + off;
        if (ret && (space == DEBUGGER_SPACE_PHYSICAL) && !debugger_translate(val, &val)) {
            *error = tr("The linear address is not mapped to physical memory.");
            ret    = false;
        }
    } else {
        const QByteArray name = t.toLatin1();
        ret                   = debugger_register(name.constData(), &val, nullptr) || parseHex(t, &val);
        if (!ret)
            *error = tr("\"%1\" is not an address or a register.").arg(text.trimmed());
    }
    release();

    if (ret)
        *address = val;
    return ret;
}

QByteArray
searchPattern(const QString &type, const QString &input, QString *error)
{
    const QString text = input.trimmed();

    if (type == QStringLiteral("ascii"))
        return text.toLatin1();

    if (type == QStringLiteral("hex")) {
        QString t = text;
        t.remove(QLatin1Char(' '));
        t.remove(QLatin1Char(','));
        if (t.isEmpty() || (t.size() & 1)) {
            *error = tr("Enter hex bytes in pairs, e.g. \"8B 44 24 08\".");
            return {};
        }
        for (const QChar c : t) {
            const char ch = c.toUpper().toLatin1();
            if (!(((ch >= '0') && (ch <= '9')) || ((ch >= 'A') && (ch <= 'F')))) {
                *error = tr("\"%1\" is not made of hex bytes.").arg(text);
                return {};
            }
        }
        return QByteArray::fromHex(t.toLatin1());
    }

    /* A byte, word or dword value, stored little-endian like the hex pane */
    const int      width = (type == QStringLiteral("b")) ? 1 : (type == QStringLiteral("w")) ? 2
                                                                                             : 4;
    const uint32_t max   = (width == 1) ? 0xff : (width == 2) ? 0xffff
                                                              : UINT32_MAX;
    uint32_t       value;
    if (!parseHex(text, &value)) {
        *error = tr("Enter a hex value from 0 to %1.").arg(QString::asprintf("%X", max));
        return {};
    }
    if (value > max) {
        *error = tr("The value is too large for %1 bytes.").arg(width);
        return {};
    }
    QByteArray bytes(width, Qt::Uninitialized);
    for (int i = 0; i < width; i++)
        bytes[i] = char((value >> (i * 8)) & 0xff);
    return bytes;
}

QString
statusText()
{
    QString text;

    switch (debugger_get_state()) {
        case DEBUGGER_BREAK:
            switch (debugger_stop_reason()) {
                case DEBUGGER_STOP_BREAKPOINT:
                    text = tr("Stopped at a breakpoint.");
                    break;
                case DEBUGGER_STOP_STEP:
                    text = tr("Stopped after stepping.");
                    break;
                default:
                    text = tr("Stopped.");
                    break;
            }
            break;
        case DEBUGGER_STEP:
            text = tr("Stepping…");
            break;
        default:
            text = tr("Running.");
            break;
    }

    if (dopause)
        text += QStringLiteral(" ") + tr("The emulator is paused; resume it to run or step.");
    return text + QStringLiteral(" ") + tr("The dynamic recompiler is off while this window is open.");
}

bool
readCpu(QString *text)
{
    QByteArray buf(4096, '\0');

    if (!hold())
        return false;
    debugger_cpu_format(buf.data(), buf.size());
    release();

    *text = QString::fromLatin1(buf.constData());
    return true;
}

QVector<Range>
mappedRanges(int space)
{
    Runs runs;
    if (!hold())
        return {};
    if (space == DEBUGGER_SPACE_PHYSICAL) {
        /* A page is mapped when its read or write mapping is there:
           scanning the tables is far cheaper than reading each page */
        for (uint32_t g = 0; g < MEM_MAPPINGS_NO; g++)
            runs.page(uint64_t(g) * page, (read_mapping[g] != nullptr) || (write_mapping[g] != nullptr));
    } else {
        /* A linear page is mapped when its walk succeeds and lands on a
           mapped physical page */
        for (uint64_t at = 0; at < addressSpace; at += page) {
            uint8_t data = 0;
            uint8_t cls  = DEBUGGER_MEM_UNMAPPED;
            debugger_mem_read(space, uint32_t(at), 1, &data, &cls);
            runs.page(at, cls != DEBUGGER_MEM_UNMAPPED);
        }
    }
    release();
    return runs.end();
}

/* A chunk at a time, letting the emulator run in between, with an edge of
   bytes already read kept so a match across two chunks is still seen */
Found
find(int space, const QVector<Range> &ranges, const QByteArray &pattern, bool forward, uint32_t cursor, uint32_t from,
     uint32_t to, const Progress &progress)
{
    const int plen = pattern.size();
    if (!plen)
        return { Found::Missing, 0 };

    /* The runs to scan: the mapped ones, clipped to the wanted span */
    QVector<Range> scan;
    for (const Range &r : ranges) {
        const uint64_t start = std::max<uint64_t>(r.start, from);
        const uint64_t last  = std::min<uint64_t>(uint64_t(r.start) + r.length - 1, to);
        if (last >= start)
            scan.append({ uint32_t(start), uint32_t(last - start + 1) });
    }
    if (scan.isEmpty())
        return { (from == 0) && (to == 0xffffffffU) ? Found::NothingMapped : Found::NothingInRange, 0 };
    if (plen > 0x10000)
        return { Found::TooLong, 0 };

    uint64_t total = 0;
    for (const Range &r : scan)
        total += r.length;
    const int nr = int(scan.size());

    /* Where the scan starts: forward at the first byte after the cursor
       (which usually sits on the match just found), backward before it;
       past either end, wrap round */
    int      startIdx = -1;
    uint32_t startPos = 0;
    if (forward) {
        const uint32_t after = cursor + 1;
        for (int i = 0; i < nr; i++) {
            const Range &r = scan[i];
            if (uint64_t(after) < uint64_t(r.start)) {
                startIdx = i;
                startPos = r.start;
                break;
            }
            if (uint64_t(r.start) + r.length > uint64_t(after)) {
                startIdx = i;
                startPos = after;
                break;
            }
        }
        if (startIdx < 0) {
            startIdx = 0;
            startPos = scan[0].start;
        }
    } else {
        const uint32_t limit = cursor - 1; /* matches end before the cursor */
        for (int i = nr - 1; i >= 0; i--) {
            const Range &r = scan[i];
            if ((uint64_t(limit) >= uint64_t(r.start)) && (uint64_t(limit) < (uint64_t(r.start) + r.length))) {
                startIdx = i;
                startPos = limit;
                break;
            }
        }
        if (startIdx < 0) {
            startIdx = nr - 1;
            startPos = uint32_t(uint64_t(scan[nr - 1].start) + scan[nr - 1].length - 1);
        }
    }

    QVector<uint8_t> rdata(0x10000), rcls(0x10000);
    QByteArray       buf, clsBuf;
    uint32_t         bufBase = 0; /* the address of buf[0] */
    const int        keep    = plen - 1;
    uint64_t         done    = 0;

    /* Read n bytes at pos, or say why not */
    auto read = [&](uint64_t pos, uint32_t n) -> Found::Result {
        if (!hold())
            return Found::Busy;
        debugger_mem_read(space, uint32_t(pos), n, rdata.data(), rcls.data());
        release();
        done += n;
        if (progress && !progress(done, total))
            return Found::Cancelled;
        return Found::Hit;
    };

    /* Through the runs once, in the scan's direction: from the cursor to
       the end, then from the beginning, and last back to the cursor in its
       own run. That run is cut at the cursor, the first time to the scan's
       side of it and the last time to the other, so no match counts twice. */
    for (int k = 0; k <= nr; k++) {
        const int    idx   = forward ? ((startIdx + k) % nr) : ((startIdx - k + nr) % nr);
        const Range &range = scan[idx];
        uint64_t     lo    = range.start;
        uint64_t     hi    = uint64_t(range.start) + range.length;

        if (k == 0) {
            if (forward)
                lo = std::max<uint64_t>(lo, startPos);
            else
                hi = std::min<uint64_t>(hi, uint64_t(startPos) + 1);
        } else if (k == nr) {
            if (forward)
                hi = std::min<uint64_t>(hi, uint64_t(startPos) + plen - 1);
            else
                lo = uint64_t(std::max<int64_t>(int64_t(lo), int64_t(startPos) + 2 - plen));
        }
        if (hi <= lo)
            continue;

        buf.clear();
        clsBuf.clear();
        bufBase = uint32_t(lo);

        if (forward) {
            for (uint64_t pos = lo; pos < hi;) {
                const uint32_t n = uint32_t(std::min<uint64_t>(hi - pos, 0x10000ULL));
                if (const Found::Result failed = read(pos, n); failed != Found::Hit)
                    return { failed, 0 };
                buf.append(reinterpret_cast<const char *>(rdata.constData()), n);
                clsBuf.append(reinterpret_cast<const char *>(rcls.constData()), n);

                for (int p = 0; (p + plen) <= buf.size(); p++) {
                    if (matchAt(buf.constData(), clsBuf.constData(), p, pattern))
                        return { Found::Hit, bufBase + uint32_t(p) };
                }
                if (buf.size() > keep) {
                    const int drop = buf.size() - keep;
                    buf.remove(0, drop);
                    clsBuf.remove(0, drop);
                    bufBase += uint32_t(drop);
                }
                pos += n;
            }
        } else {
            for (uint64_t top = hi; top > lo;) {
                const uint32_t n = uint32_t(std::min<uint64_t>(top - lo, 0x10000ULL));
                top -= n;
                if (const Found::Result failed = read(top, n); failed != Found::Hit)
                    return { failed, 0 };
                buf.prepend(reinterpret_cast<const char *>(rdata.constData()), n);
                clsBuf.prepend(reinterpret_cast<const char *>(rcls.constData()), n);
                bufBase = uint32_t(top);

                for (int p = buf.size() - plen; p >= 0; p--) {
                    if (matchAt(buf.constData(), clsBuf.constData(), p, pattern))
                        return { Found::Hit, bufBase + uint32_t(p) };
                }
                if (buf.size() > keep) {
                    buf.truncate(keep);
                    clsBuf.truncate(keep);
                }
            }
        }
    }
    return { Found::Missing, 0 };
}

QString
foundText(const Found &found, bool fullSpace)
{
    switch (found.result) {
        case Found::Hit:
            return tr("Found at %1.").arg(QString::asprintf("%08X", found.at));
        case Found::NothingMapped:
        case Found::NothingInRange:
            return fullSpace ? tr("There is no mapped memory to search.") : tr("There is no mapped memory in the requested range.");
        case Found::TooLong:
            return tr("The search is limited to %1 bytes.").arg(0x10000);
        case Found::Busy:
            return tr("The emulator is busy; try again.");
        case Found::Cancelled:
            return tr("The search was cancelled. The selection did not move.");
        case Found::Missing:
            break;
    }
    return tr("Not found. The selection did not move.");
}

Dumped
dump(int space, uint32_t start, uint64_t length, uint8_t fill, QIODevice *file, const Progress &progress)
{
    constexpr uint32_t chunk = 0x10000;
    QVector<uint8_t>   data(chunk);
    QVector<uint8_t>   cls(chunk);
    Dumped             dumped { 0, 0, false };

    length = std::min<uint64_t>(length, addressSpace - start);
    while (dumped.written < length) {
        const uint32_t n = uint32_t(std::min<uint64_t>(chunk, length - dumped.written));
        if (!hold()) {
            /* A reset is under way; it ends, or the dump is cancelled */
            if (progress && !progress(dumped.written, length))
                break;
            continue;
        }
        debugger_mem_read(space, start + uint32_t(dumped.written), n, data.data(), cls.data());
        release();

        for (uint32_t i = 0; i < n; i++) {
            if (!readable(cls[i])) {
                data[i] = fill;
                dumped.unreadable++;
            }
        }
        if (file->write(reinterpret_cast<const char *>(data.constData()), n) != n) {
            dumped.failed = true;
            break;
        }
        dumped.written += n;
        if (progress && !progress(dumped.written, length))
            break;
    }
    return dumped;
}

#ifdef USE_DISASM
bool
readDisassembly(bool follow, uint32_t address, int count, Disassembly *out)
{
    if (!hold())
        return false;
    debugger_cpu_info(&out->info);
    {
        Disassembler dis;
        uint32_t     ip = follow ? out->info.ip : (address - dis.csBase());
        if (!follow && dis.wraps() && (ip > 0xffff)) {
            /* Out of CS's reach where IP wraps at 64 KB: decode in the
               segment the address starts */
            dis.setBase(address & ~0x0f);
            ip = address & 0x0f;
        }
        out->segmentBase = dis.csBase();
        for (int i = 0; i < count; i++) {
            /* The instruction at CS:IP may already be in the prefetch queue */
            const DisasmInsn d = dis.decode(ip, (dis.csBase() == out->info.cs_base) && (ip == out->info.ip));
            out->breakpoints.append(debugger_breakpoint_present(d.lin));
            out->lines.append(d);
            /* Past something unreadable, go on at the next byte */
            ip = dis.next(ip, d.len);
        }
    }
    release();
    return true;
}
#endif

}

using namespace debugger;

DebuggerConsole::DebuggerConsole(DebuggerView *view, QObject *parent)
    : QObject(parent)
    , view(view)
{
    debugger_attach(1);
    lastStops = debugger_stop_count();
}

DebuggerConsole::~DebuggerConsole()
{
    debugger_attach(0);
}

QString
DebuggerConsole::spaceName(int space)
{
    return space == DEBUGGER_SPACE_PHYSICAL ? tr("Physical") : tr("Linear");
}

QString
DebuggerConsole::recall(bool older, const QString &current)
{
    if (historyIndex == history.size())
        draft = current;
    historyIndex = qBound(0, historyIndex + (older ? -1 : 1), int(history.size()));
    return historyIndex == history.size() ? draft : history.at(historyIndex);
}

void
DebuggerConsole::poll(bool live)
{
    const int      state = debugger_get_state();
    const uint32_t stops = debugger_stop_count();

    if ((state != lastState) || (stops != lastStops)) {
        const bool stopped = stops != lastStops;
        lastState          = state;
        lastStops          = stops;
        view->statusChanged();
        if (stopped) {
            view->refresh();
            print(tr("Stopped: %1").arg(statusText()));
            if (debugger_stop_reason() == DEBUGGER_STOP_BREAKPOINT)
                view->stoppedAtBreakpoint();
        }
        return;
    }
    if ((state != DEBUGGER_BREAK) && live && (++liveTicks >= 5)) {
        liveTicks = 0;
        view->refresh();
    }
}

void
DebuggerConsole::usage(const QString &text)
{
    print(tr("Usage: %1").arg(text));
}

/* An address in a space; . is the selection, in the view's own space */
bool
DebuggerConsole::address(const QString &text, int space, uint32_t *value)
{
    if (text == QStringLiteral(".")) {
        if (space != view->space()) {
            print(tr("The selection is physical; use a linear address or switch to linear space."));
            return false;
        }
        *value = view->selection();
        return true;
    }
    QString error;
    if (parseAddress(text, space, value, &error))
        return true;
    print(error);
    return false;
}

/* The view is never told anything while the emulator is held */
bool
DebuggerConsole::acquire()
{
    if (hold())
        return true;
    print(tr("The emulator is busy; try again."));
    return false;
}

void
DebuggerConsole::execute(const QString &input)
{
    const QString line = input.trimmed();
    if (line.isEmpty())
        return;
    if (history.isEmpty() || history.last() != line)
        history.append(line);
    if (history.size() > 200)
        history.removeFirst();
    historyIndex = history.size();
    draft.clear();

    print(QStringLiteral("[%1:%2] > %3").arg(spaceName(view->space()), QString::asprintf("%08X", view->selection()), line));
    const QStringList args = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    const QString     cmd  = args.first().toLower();
    const int         n    = args.size() - 1;

    if (cmd == QStringLiteral("help") && n == 1 && args[1].toLower() == QStringLiteral("registers")) {
        print(tr("r name [hex-value]: read or edit a register supported by the current processor.\n"
                 "EAX ECX EDX EBX ESP EBP ESI EDI; AX CX DX BX SP BP SI DI; AL CL DL BL AH CH DH BH\n"
                 "IP EIP FLAGS EFLAGS; CS SS DS ES FS GS; MSW CR0 CR2 CR3 CR4; DR0..DR7\n"
                 "GDTR.base GDTR.limit IDTR.base IDTR.limit LDTR TR\n"
                 "CS/SS/DS/ES/FS/GS/LDTR/TR: .base .limit .access .flags (hidden descriptor cache)\n"
                 "Selectors load descriptors without executing guest instructions; cache fields are literal edits.\n"
                 "Writes require pause at a complete instruction boundary. NEC 8080-mode register edits are unavailable."));
    } else if (cmd == QStringLiteral("help") && !n) {
        print(tr("Numbers are hexadecimal; step counts are decimal. Addresses accept registers and seg:off.\n"
                 ". means the hex selection; omitted memory addresses use it.\n"
                 "help | clear | refresh | regs\n"
                 "run | pause | step [count]\n"
                 "space physical|linear | goto address | db [address [length]] (max 1000 hex bytes)\n"
                 "write address byte [byte …] | dump (opens selection export)\n"
                 "dbio [address [length]] | writeio address byte [byte …] (device side effects; requires pause)\n"
                 "u address (linear disassembly) | follow on|off\n"
                 "bp address | bc address|all | bl (linear breakpoints)\n"
                 "r [register [value]] (read/set; values are hex); help registers lists names\n"
                 "peek port [b|w|d] | poke port value [b|w|d]\n"
                 "Register/memory writes and I/O require pause. I/O invokes device handlers, including read side effects."));
    } else if (cmd == QStringLiteral("clear") && !n) {
        emit cleared();
    } else if (cmd == QStringLiteral("refresh") && !n) {
        view->refresh();
    } else if ((cmd == QStringLiteral("regs") || cmd == QStringLiteral("r")) && !n) {
        QString text;
        if (readCpu(&text)) {
            view->showCpu(text);
            print(text);
        } else
            print(tr("The emulator is busy; try again."));
    } else if (cmd == QStringLiteral("r") && (n == 1 || n == 2)) {
        editRegister(args);
    } else if ((cmd == QStringLiteral("run") || cmd == QStringLiteral("pause")) && !n) {
        if (cmd == QStringLiteral("run"))
            debugger_continue();
        else
            debugger_pause();
        view->statusChanged();
        print(statusText());
    } else if (cmd == QStringLiteral("step") && n <= 1) {
        bool      ok    = true;
        const int count = n ? args[1].toInt(&ok, 10) : 1;
        if (!ok || count < 1 || count > maxSteps) {
            usage(QStringLiteral("step [1..1000000] (decimal)"));
            return;
        }
        view->setStepCount(count);
        debugger_step(count);
        view->statusChanged();
    } else if (cmd == QStringLiteral("space") && n == 1) {
        const QString space = args[1].toLower();
        if (space != QStringLiteral("physical") && space != QStringLiteral("linear")) {
            usage(QStringLiteral("space physical|linear"));
            return;
        }
        view->setSpace(space == QStringLiteral("physical") ? DEBUGGER_SPACE_PHYSICAL : DEBUGGER_SPACE_LINEAR);
    } else if (cmd == QStringLiteral("goto") && n == 1) {
        uint32_t addr;
        if (address(args[1], view->space(), &addr))
            view->goTo(addr);
    } else if ((cmd == QStringLiteral("db") || cmd == QStringLiteral("dbio")) && n <= 2) {
        readMemory(cmd, args);
    } else if ((cmd == QStringLiteral("write") || cmd == QStringLiteral("writeio")) && n >= 2) {
        writeMemory(cmd, args);
    } else if (cmd == QStringLiteral("dump") && !n) {
        view->dump(view->selectionStart(), view->selectionLength());
    } else if (cmd == QStringLiteral("u") && n == 1) {
#ifdef USE_DISASM
        uint32_t addr;
        if (address(args[1], DEBUGGER_SPACE_LINEAR, &addr))
            view->disassemble(addr);
#else
        print(tr("Disassembly is not available in this build."));
#endif
    } else if (cmd == QStringLiteral("follow") && n == 1 && (args[1].toLower() == QStringLiteral("on") || args[1].toLower() == QStringLiteral("off"))) {
        view->setFollow(args[1].toLower() == QStringLiteral("on"));
    } else if ((cmd == QStringLiteral("bp") || cmd == QStringLiteral("bc")) && n == 1) {
        breakpoint(cmd, args[1]);
    } else if (cmd == QStringLiteral("bl") && !n) {
        uint32_t  list[DEBUGGER_MAX_BREAKPOINTS];
        const int count = debugger_breakpoints(list, DEBUGGER_MAX_BREAKPOINTS);
        print(tr("%n breakpoint(s), linear addresses:", "", count));
        for (int i = 0; i < count; i++)
            print(QString::asprintf("%08X", list[i]));
    } else if ((cmd == QStringLiteral("peek") && (n == 1 || n == 2)) || (cmd == QStringLiteral("poke") && (n == 2 || n == 3))) {
        accessPort(cmd == QStringLiteral("poke"), args);
    } else {
        print(tr("Unknown command or invalid arguments. Type help for syntax."));
    }
}

void
DebuggerConsole::editRegister(const QStringList &args)
{
    const int n     = args.size() - 1;
    uint32_t  value = 0;
    if (n == 2 && !parseHex(args[2], &value)) {
        usage(QStringLiteral("r register hexadecimal-value"));
        return;
    }
    if (!acquire())
        return;
    const QByteArray name   = args[1].toLower().toLatin1();
    const int        result = n == 2 ? debugger_register_write(name.constData(), value) : debugger_register(name.constData(), &value, nullptr);
    if (result > 0 && n == 2)
        debugger_register(name.constData(), &value, nullptr);
    release();
    if (result > 0) {
        print(QStringLiteral("%1 = %2").arg(args[1].toUpper(), QString::asprintf("%08X", value)));
        if (n == 2)
            view->refresh();
    } else
        print(tr("Register unavailable, value invalid, or processor not paused at a complete instruction boundary."));
}

void
DebuggerConsole::readMemory(const QString &cmd, const QStringList &args)
{
    const int  n    = args.size() - 1;
    const bool io   = cmd == QStringLiteral("dbio");
    uint32_t   addr = view->selection(), len = 0x80;
    if (n && !address(args[1], view->space(), &addr))
        return;
    if ((n == 2 && !parseHex(args[2], &len)) || !len || len > 0x1000 || uint64_t(addr) + len > addressSpace) {
        usage(QStringLiteral("db [address [length]] (1..1000 hex bytes; no address wrap)"));
        return;
    }
    QVector<uint8_t> data(len), cls(len);
    if (!acquire())
        return;
    if (io) {
        if (!debugger_stopped()) {
            release();
            print(tr("Pause the processor before side-effecting memory access."));
            return;
        }
        for (uint32_t i = 0; i < len; i++) {
            uint32_t   physical = addr + i;
            const bool mapped   = view->space() == DEBUGGER_SPACE_PHYSICAL || debugger_translate(physical, &physical);
            cls[i]              = mapped ? DEBUGGER_MEM_RAM : DEBUGGER_MEM_INACCESSIBLE;
            data[i]             = mapped ? uint8_t(mem_view_read(MEM_VIEW_CPU, physical, 1)) : 0;
        }
    } else
        debugger_mem_read(view->space(), addr, len, data.data(), cls.data());
    release();

    for (uint32_t offset = 0; offset < len; offset += 16) {
        QString row = QString::asprintf("%08X  ", addr + offset), ascii;
        for (uint32_t i = offset; i < offset + 16; i++) {
            if (i >= len) {
                row += QStringLiteral("   ");
                continue;
            }
            row += readable(cls[i])               ? QString::asprintf("%02X ", data[i])
                : cls[i] == DEBUGGER_MEM_UNMAPPED ? QStringLiteral("-- ")
                                                  : QStringLiteral("?? ");
            ascii += readable(cls[i]) && data[i] >= 32 && data[i] < 127 ? QChar(data[i]) : QLatin1Char('.');
        }
        print(row + QStringLiteral(" ") + ascii);
    }
    view->goTo(addr);
    if (io)
        view->refresh();
}

void
DebuggerConsole::writeMemory(const QString &cmd, const QStringList &args)
{
    const bool io = cmd == QStringLiteral("writeio");
    uint32_t   addr;
    if (!address(args[1], view->space(), &addr))
        return;
    QVector<uint8_t> bytes;
    for (int i = 2; i < args.size(); i++) {
        uint32_t byte;
        if (!parseHex(args[i], &byte) || byte > 0xff) {
            usage(QStringLiteral("write address byte [byte …] (bytes 00..FF)"));
            return;
        }
        bytes.append(uint8_t(byte));
    }
    if (bytes.size() > 4096 || uint64_t(addr) + bytes.size() > addressSpace) {
        print(tr("Write exceeds 4096 bytes or wraps the address space."));
        return;
    }
    if (!acquire())
        return;
    int        written = 0;
    const bool stopped = debugger_stopped();
    if (stopped) {
        for (int i = 0; i < bytes.size(); i++) {
            if (io) {
                uint32_t physical = addr + i;
                if (view->space() == DEBUGGER_SPACE_PHYSICAL || debugger_translate(physical, &physical)) {
                    mem_view_write(MEM_VIEW_CPU, physical, bytes[i], 1);
                    written++;
                }
            } else
                written += !!debugger_mem_write(view->space(), addr + i, bytes[i]);
        }
    }
    release();
    if (!stopped) {
        print(tr("Pause the processor before writing memory."));
        return;
    }
    print(io ? tr("Issued %1 of %2 byte writes; devices may ignore writes. Untranslated addresses are skipped.").arg(written).arg(bytes.size())
             : tr("Wrote %1 of %2 bytes; read-only or inaccessible bytes are skipped.").arg(written).arg(bytes.size()));
    view->refresh();
}

void
DebuggerConsole::breakpoint(const QString &cmd, const QString &where)
{
    if (cmd == QStringLiteral("bc") && where.toLower() == QStringLiteral("all")) {
        debugger_breakpoints_clear();
    } else {
        uint32_t addr;
        if (!address(where, DEBUGGER_SPACE_LINEAR, &addr))
            return;
        const bool wanted = cmd == QStringLiteral("bp");
        if (!!debugger_breakpoint_present(addr) != wanted && debugger_breakpoint_toggle(addr) < 0) {
            print(tr("Too many breakpoints."));
            return;
        }
        print(tr("Breakpoint %1 at %2.").arg(wanted ? tr("set") : tr("cleared"), QString::asprintf("%08X", addr)));
    }
    view->refreshDisassembly();
}

void
DebuggerConsole::accessPort(bool write, const QStringList &args)
{
    const int      n          = args.size() - 1;
    const int      widthIndex = write ? 3 : 2;
    const QString  width      = n == widthIndex ? args[widthIndex].toLower() : QStringLiteral("b");
    const uint32_t max        = width == QStringLiteral("b") ? 0xff : width == QStringLiteral("w") ? 0xffff
                                                                                                   : UINT32_MAX;
    uint32_t       port, value = 0;
    if (!parseHex(args[1], &port) || port > 0xffff || (width != QStringLiteral("b") && width != QStringLiteral("w") && width != QStringLiteral("d")) || (write && (!parseHex(args[2], &value) || value > max))) {
        usage(write ? QStringLiteral("poke port value [b|w|d]") : QStringLiteral("peek port [b|w|d]"));
        return;
    }
    if (!acquire())
        return;
    if (!debugger_stopped()) {
        release();
        print(tr("Pause the processor before accessing I/O ports."));
        return;
    }
    if (write) {
        if (width == QStringLiteral("b"))
            outb(uint16_t(port), uint8_t(value));
        else if (width == QStringLiteral("w"))
            outw(uint16_t(port), uint16_t(value));
        else
            outl(uint16_t(port), value);
    } else {
        if (width == QStringLiteral("b"))
            value = inb(uint16_t(port));
        else if (width == QStringLiteral("w"))
            value = inw(uint16_t(port));
        else
            value = inl(uint16_t(port));
    }
    release();
    print(QStringLiteral("I/O %1 %2 %3 (%4)").arg(QString::asprintf("%04X", port), write ? QStringLiteral("<-") : QStringLiteral("->"), QString::asprintf("%08X", value), width));
    view->refresh();
}
