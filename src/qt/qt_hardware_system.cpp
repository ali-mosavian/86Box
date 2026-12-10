/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The System and Input sections of the Hardware page: board,
 *          processor, maths coprocessor, memory, clock, timing and
 *          accuracy; keyboard, mouse, tablet and joysticks.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_table.hpp"
#include "qt_hardware_usual.hpp"

#include "qt_hardware_fieldform.hpp"
#include "qt_hardware_words.hpp"

#include <QCollator>
#include <QCoreApplication>
#include <QDate>
#include <QRegularExpression>

#include <algorithm>
#include <cstring>
#include <vector>

extern "C" {
#include "cpu_table.h"

#include <86box/86box.h>
#include <86box/device.h>
#include <86box/machine.h>
#include <86box/nvr.h>
#include <86box/keyboard.h>
#include <86box/mouse.h>
#include <86box/gameport.h>
#include <86box/video.h>
#include <86box/weitek.h>
}

namespace hardware {

namespace {

    using parts::Apply;
    using parts::Choice;
    using parts::Choices;
    using parts::Draft;
    using parts::Part;

    QString
    tr(const char *text, int n = -1)
    {
        return QCoreApplication::translate("Hardware", text, nullptr, n);
    }

    /* The emulator's own names, as the old dialogs translated them */
    QString
    trName(const char *text)
    {
        return QCoreApplication::translate("", text);
    }

    /* ---- Board ---- */

    /* machine_available looks for ROM files: once per machine is enough */
    bool
    available(int m)
    {
        static std::vector<int8_t> known;
        if (known.empty())
            known.assign(size_t(machine_count()), -1);
        if ((m < 0) || (size_t(m) >= known.size()))
            return false;
        if (known[m] < 0)
            known[m] = machine_available(m) ? 1 : 0;
        return known[m] == 1;
    }

    int
    machineOf(const Draft &draft)
    {
        const int m = number(draft, QStringLiteral("machine"));
        return ((m >= 0) && (m < machine_count())) ? m : machine;
    }

    /* "Socket 7" from "[1995] Socket 7" */
    QString
    typeName(int m)
    {
        QString name = trName(machine_types[machine_get_type(m)].name);
        name.remove(QRegularExpression(QStringLiteral("^\\[\\d+\\]\\s*")));
        return name;
    }

    QString
    boardHelp(int m)
    {
        QStringList kinds;
        /* Named as device_get_bus_name() names them, then put in words */
        const struct {
            uintptr_t   bus;
            const char *name;
        } buses[] = {
            { MACHINE_BUS_ISA,  "ISA"   },
            { MACHINE_BUS_CBUS, "C-BUS" },
            { MACHINE_BUS_MCA,  "MCA"   },
            { MACHINE_BUS_EISA, "EISA"  },
            { MACHINE_BUS_VLB,  "VLB"   },
            { MACHINE_BUS_PCI,  "PCI"   },
            { MACHINE_BUS_AGP,  "AGP"   },
        };
        for (const auto &bus : buses) {
            if (machine_has_bus(m, bus.bus))
                kinds << busWords(QString::fromLatin1(bus.name));
        }
        if (kinds.isEmpty())
            return tr("%1. No slots for cards.").arg(typeName(m));
        if (kinds.size() == 1)
            return tr("%1, with %2 slots.").arg(typeName(m), kinds.first());
        const QString last = kinds.takeLast();
        return tr("%1, with %2 and %3 slots.").arg(typeName(m), kinds.join(QStringLiteral(", ")), last);
    }

    Choices
    boardChoices()
    {
        static const QCollator collator = [] {
            QCollator c(QLocale::English);
            c.setNumericMode(true);
            c.setCaseSensitivity(Qt::CaseInsensitive);
            return c;
        }();

        std::vector<int> ids;
        for (int m = 0; m < machine_count(); m++) {
            if (available(m))
                ids.push_back(m);
        }
        /* By type in the order of machine_types, then by name */
        std::stable_sort(ids.begin(), ids.end(), [](int a, int b) {
            if (machine_get_type(a) != machine_get_type(b))
                return machine_get_type(a) < machine_get_type(b);
            return collator.compare(QString::fromUtf8(machines[a].name), QString::fromUtf8(machines[b].name)) < 0;
        });

        Choices choices;
        for (const int m : ids)
            choices.append({ m, QString::fromUtf8(machines[m].name), {}, trName(machine_types[machine_get_type(m)].name) });
        return choices;
    }

    /* ---- Processor ---- */

    /* The processor part holds the family and the speed in one number */
    constexpr int speedsPerFamily = 256;

    int
    familyOf(const Draft &draft)
    {
        const int cpu = number(draft, QStringLiteral("cpu"));
        return (cpu < 0) ? 0 : (cpu / speedsPerFamily);
    }

    int
    speedOf(const Draft &draft)
    {
        const int cpu = number(draft, QStringLiteral("cpu"));
        return (cpu < 0) ? 0 : (cpu % speedsPerFamily);
    }

    const cpu_family_t *
    family(int index)
    {
        return &cpu_families[index];
    }

    const CPU &
    processor(const Draft &draft)
    {
        return family(familyOf(draft))->cpus[speedOf(draft)];
    }

    int
    familyIndex(const cpu_family_t *f)
    {
        for (int i = 0; cpu_families[i].package != 0; i++) {
            if (&cpu_families[i] == f)
                return i;
        }
        return 0;
    }

    QString
    familyName(const cpu_family_t *f)
    {
        return QStringLiteral("%1 %2").arg(QString::fromUtf8(f->manufacturer), QString::fromUtf8(f->name));
    }

    /* "Intel Pentium III 600 MHz", "Cyrix 6x86 100 MHz (PR120+)" */
    QString
    processorName(const cpu_family_t *f, int speed)
    {
        QString       name  = QString::fromUtf8(f->cpus[speed].name);
        const QString first = name.section(QLatin1Char(' '), 0, 0);
        if (QRegularExpression(QStringLiteral("^[0-9.]+(/[0-9]+)?$")).match(first).hasMatch())
            name.insert(first.size(), tr(" MHz"));
        return QStringLiteral("%1 %2").arg(familyName(f), name);
    }

    std::vector<int>
    eligibleFamilies(int m)
    {
        std::vector<int> found;
        for (int i = 0; cpu_families[i].package != 0; i++) {
            if (cpu_family_is_eligible(&cpu_families[i], m))
                found.push_back(i);
        }
        return found;
    }

    std::vector<int>
    eligibleSpeeds(int f, int m)
    {
        std::vector<int> found;
        for (int i = 0; cpu_families[f].cpus[i].cpu_type != 0; i++) {
            if (cpu_is_eligible(&cpu_families[f], i, m))
                found.push_back(i);
        }
        return found;
    }

    /* As the old page: the family stays if the board takes it, else the
       first it takes; the speed stays with its family, else the first */
    QVariant
    fitProcessor(const Draft &draft, const QVariant &wish)
    {
        const int              m          = machineOf(draft);
        const int              wishFamily = wish.toInt() / speedsPerFamily;
        const int              wishSpeed  = wish.toInt() % speedsPerFamily;
        const std::vector<int> families   = eligibleFamilies(m);
        if (families.empty())
            return wish;

        const bool keepFamily = std::find(families.begin(), families.end(), wishFamily) != families.end();
        const int  f          = keepFamily ? wishFamily : families.front();
        const int  preferred  = keepFamily ? wishSpeed : 0;

        const std::vector<int> speeds = eligibleSpeeds(f, m);
        int                    speed  = speeds.empty() ? 0 : speeds.front();
        if (std::find(speeds.begin(), speeds.end(), preferred) != speeds.end())
            speed = preferred;
        return f * speedsPerFamily + speed;
    }

    /* The board's usual processor: the fastest in its own socket */
    QVariant
    usualProcessor(const Draft &draft)
    {
        const int                     m = machineOf(draft);
        std::vector<usual::Processor> taken;
        for (const int f : eligibleFamilies(m)) {
            for (const int speed : eligibleSpeeds(f, m))
                taken.push_back({ f * speedsPerFamily + speed, family(f)->cpus[speed].rspeed, (family(f)->package & machines[m].cpu.package) != 0 });
        }
        const int value = usual::processor(taken);
        return (value < 0) ? draft.value(QStringLiteral("cpu")) : QVariant(value);
    }

    Choices
    processorChoices(const Draft &draft)
    {
        const int m = machineOf(draft);
        Choices   choices;
        for (const int f : eligibleFamilies(m)) {
            for (const int speed : eligibleSpeeds(f, m))
                choices.append({ f * speedsPerFamily + speed, processorName(family(f), speed), {}, familyName(family(f)) });
        }
        return choices;
    }

    QString
    processorHelp(const Draft &draft)
    {
        const int   m = machineOf(draft);
        QStringList names;
        uint32_t    slowest = UINT32_MAX;
        uint32_t    fastest = 0;
        for (const int f : eligibleFamilies(m)) {
            const QString name = QString::fromUtf8(family(f)->name);
            if (!names.contains(name))
                names << name;
            for (const int speed : eligibleSpeeds(f, m)) {
                slowest = std::min<uint32_t>(slowest, family(f)->cpus[speed].rspeed);
                fastest = std::max<uint32_t>(fastest, family(f)->cpus[speed].rspeed);
            }
        }
        if (names.isEmpty())
            return {};
        const QString mhz = (slowest == fastest) ? QString::number(qRound(fastest / 1000000.0))
                                                 : tr("%1 to %2").arg(qRound(slowest / 1000000.0)).arg(qRound(fastest / 1000000.0));
        if (names.size() == 1)
            return tr("This board takes the %1, %2 MHz.").arg(names.first(), mhz);
        if (names.size() <= 3) {
            const QString last = names.takeLast();
            return tr("This board takes the %1 and %2, %3 MHz.").arg(names.join(QStringLiteral(", ")), last, mhz);
        }
        return tr("This board takes %1 kinds of processor, %2 MHz.").arg(names.size()).arg(mhz);
    }

    /* ---- Maths coprocessor ---- */

    Choices
    fpuChoices(const Draft &draft)
    {
        const int           m        = machineOf(draft);
        const cpu_family_t *f        = family(familyOf(draft));
        const int           speed    = speedOf(draft);
        const bool          noSocket = machine_has_flags(m, MACHINE_NO_FPU_SOCKET);

        Choices choices;
        int     i = 0;
        for (const char *name = fpu_get_name_from_index(f, speed, i); name; name = fpu_get_name_from_index(f, speed, ++i)) {
            const int type = fpu_get_type_from_index(f, speed, i);
            if (noSocket && (type != FPU_NONE) && (type != FPU_INTERNAL))
                continue;
            choices.append({ type, trName(name) });
        }
        return choices;
    }

    QString
    fpuHelp(const Draft &draft)
    {
        const Choices choices = fpuChoices(draft);
        if ((choices.size() == 1) && (choices.first().value.toInt() == FPU_INTERNAL))
            return tr("Built into this processor.");
        if (choices.size() > 1)
            return tr("Can be added to this processor or left out.");
        if (machine_has_flags(machineOf(draft), MACHINE_NO_FPU_SOCKET))
            return tr("This board has no socket for one.");
        return tr("This processor takes none.");
    }

    bool
    noFpu(const Draft &draft)
    {
        return number(draft, QStringLiteral("fpu")) == FPU_NONE;
    }

    /* ---- Memory ---- */

    QString
    memoryText(int kb)
    {
        if ((kb >= 1048576) && !(kb % 1048576))
            return tr("%1 GB").arg(kb / 1048576);
        if ((kb >= 1024) && !(kb % 1024))
            return tr("%1 MB").arg(kb / 1024);
        return tr("%1 KB").arg(kb);
    }

    /* As the old spin box: within the board's range, on its steps */
    int
    fitMemory(int m, int kb)
    {
        const int granularity = machine_get_ram_granularity(m);
        const int minimum     = machine_get_min_ram(m);
        const int maximum     = machine_get_max_ram(m);
        const int ram         = qBound(minimum, kb, maximum);
        if (granularity == 0)
            return ram;
        return minimum + ((ram - minimum) / granularity) * granularity;
    }

    /* Every step when there are few; else the usual sizes among them */
    Choices
    memoryChoices(const Draft &draft)
    {
        constexpr int most        = 48;
        const int     m           = machineOf(draft);
        const int     granularity = machine_get_ram_granularity(m);
        const int     minimum     = machine_get_min_ram(m);
        const int     maximum     = machine_get_max_ram(m);

        std::vector<int> sizes;
        if ((granularity > 0) && ((maximum - minimum) / granularity < most)) {
            for (int kb = minimum; kb <= maximum; kb += granularity)
                sizes.push_back(kb);
        } else {
            sizes = { minimum, maximum, number(draft, QStringLiteral("memory")) };
            for (int64_t size = 1; size <= maximum; size <<= 1) {
                for (const int64_t kb : { size, size * 3 }) {
                    if ((kb >= minimum) && (kb <= maximum) && (fitMemory(m, int(kb)) == kb))
                        sizes.push_back(int(kb));
                }
            }
            std::sort(sizes.begin(), sizes.end());
            sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
        }

        Choices choices;
        for (const int kb : sizes) {
            if (kb > 0)
                choices.append({ kb, memoryText(kb) });
        }
        return choices;
    }

    /* The board's usual memory: the middle of its range, as it lists sizes */
    QVariant
    usualMemory(const Draft &draft)
    {
        const int m = machineOf(draft);
        /* The sizes it lists, without the one the draft holds now */
        Draft at = draft;
        at.insert(QStringLiteral("memory"), machine_get_min_ram(m));
        std::vector<int> sizes;
        for (const Choice &choice : memoryChoices(at))
            sizes.push_back(choice.value.toInt());
        return usual::memory(sizes, machine_get_min_ram(m), machine_get_max_ram(m));
    }

    QString
    memoryHelp(const Draft &draft)
    {
        const int m       = machineOf(draft);
        const int minimum = machine_get_min_ram(m);
        const int maximum = machine_get_max_ram(m);
        if (minimum == maximum)
            return tr("Always %1 on this board.").arg(memoryText(maximum));
        return tr("%1 to %2 on this board.").arg(memoryText(minimum), memoryText(maximum));
    }

    /* ---- Clock ---- */

    int
    hostYear()
    {
        return QDate::currentDate().year();
    }

    QString
    dateMode()
    {
        if (time_keep_date)
            return QStringLiteral("keep");
        if (time_fixed_year != 0)
            return QStringLiteral("fixed");
        if (time_offset_years != 0)
            return QStringLiteral("offset");
        return QStringLiteral("host");
    }

    bool
    synced(const Draft &draft)
    {
        return number(draft, QStringLiteral("clock.time")) != TIME_SYNC_DISABLED;
    }

    /* A fixed year (1980 to 2099) and a shift in years (some tens either
       way) never meet, so one value serves both: it turns into the other
       when the mode changes, and the guest's year stays */
    QVariant
    fitYear(const Draft &draft, const QVariant &wish)
    {
        const QString mode  = draft.value(QStringLiteral("clock.date")).toString();
        const int     value = wish.toInt();
        const bool    year  = value >= 1000;
        if (mode == QLatin1String("fixed"))
            return year ? value : hostYear() + value;
        if (mode == QLatin1String("offset"))
            return year ? value - hostYear() : value;
        return 0;
    }

    int
    guestYear(const Draft &draft)
    {
        const QString mode  = draft.value(QStringLiteral("clock.date")).toString();
        const int     value = number(draft, QStringLiteral("clock.year"));
        if (mode == QLatin1String("fixed"))
            return value;
        if (mode == QLatin1String("offset"))
            return hostYear() + value;
        return hostYear();
    }

    /* ---- Timing ---- */

    uint32_t
    cpuType(const Draft &draft)
    {
        return processor(draft).cpu_type;
    }

    /* A row with a grey tag, shown only where it applies */
    QVariantMap
    tagged(const QString &tag)
    {
        return {
            { QStringLiteral("tag"), tag }
        };
    }

    bool
    waitStatesApply(const Draft &draft)
    {
        const uint32_t type = cpuType(draft);
        return (type >= CPU_286) && (type < CPU_386DX) && (machines[machineOf(draft)].init != machine_at_tandy_vis_init);
    }

    bool
    interpreterApplies(const Draft &draft)
    {
        const uint32_t      type = cpuType(draft);
        const cpu_family_t *f    = family(familyOf(draft));
        return !((type < CPU_286) || (type == CPU_IBM486SLC) || (type == CPU_IBM486BL) || !strcmp(f->manufacturer, "Cyrix") || !strcmp(f->manufacturer, "ST") || (type > CPU_486DLC));
    }

    bool
    weitekApplies(const Draft &draft)
    {
        const int           m = machineOf(draft);
        const cpu_family_t *f = family(familyOf(draft));
        return (!machine_has_flags(m, MACHINE_NO_FPU_SOCKET) && weitek_cpu_family_ok(f)) || weitek_4167_supported(f, m);
    }

#ifdef USE_DYNAREC
    uint8_t
    dynarecFlags(const Draft &draft)
    {
        return processor(draft).cpu_flags;
    }

    bool
    dynarecForced(const Draft &draft)
    {
        const uint8_t flags = dynarecFlags(draft);
        return !(flags & CPU_SUPPORTS_DYNAREC) || ((flags & CPU_REQUIRES_DYNAREC) && !cpu_override);
    }
#endif

    /* A check part over an int setting */
    Part
    check(const QString &key, const QString &label, const QString &help, int *setting)
    {
        Part part(key, QStringLiteral("system"), QStringLiteral("check"), label);
        part.fold      = QStringLiteral("system.timing");
        part.help      = [help](const Draft &) { return help; };
        part.read      = [setting] { return *setting != 0; };
        part.write     = [setting](const QVariant &v) { *setting = v.toBool() ? 1 : 0; };
        part.byDefault = false;
        return part;
    }

    /* ---- Input ---- */

    const char *
    videoName(const Draft &draft, const QString &key)
    {
        const int   card = number(draft, key);
        const char *name = (card >= 0) ? video_get_internal_name(card) : nullptr;
        return name ? name : "";
    }

    /* A CGA light pen needs a CGA or Plantronics card */
    bool
    lightPenUsable(const Draft &draft)
    {
        for (const char *key : { "video.0", "video.1" }) {
            const char *name = videoName(draft, QString::fromLatin1(key));
            if (!strcmp(name, "cga") || !strcmp(name, "plantronics"))
                return true;
        }
        return false;
    }

    QString
    mouseName(int mouse, int m)
    {
        if ((mouse == MOUSE_TYPE_INTERNAL) && machine_has_bus(m, MACHINE_PC98))
            return tr("NEC PC-9872 mouse");
        return deviceName(mouse_get_device(mouse), mouse_get_internal_name(mouse));
    }

    /* A device list part of the Input section: its choices are the
       listed entries, which the old page left out otherwise */
    Part
    inputDevice(const QString &key, const QString &label, const DeviceList &list, std::function<bool(const Draft &, int)> listed, int *setting)
    {
        Part part(key, QStringLiteral("input"), QStringLiteral("choice"), label);
        part.read    = [setting] { return *setting; };
        part.write   = [setting](const QVariant &v) { *setting = v.toInt(); };
        part.choices = [list, listed](const Draft &draft) {
            return deviceChoices(list, [&draft, &listed](int i) { return listed(draft, i); }, {}, false);
        };
        return part;
    }

    /* The entries the old page listed for a board */
    bool
    keyboardListed(const Draft &draft, int i)
    {
        const int  m        = machineOf(draft);
        const bool internal = machine_has_flags(m, MACHINE_KEYBOARD);
        if ((i == KEYBOARD_TYPE_INTERNAL) != internal)
            return false;
        if (!device_is_valid(keyboard_get_device(i), m))
            return false;
        /* The PC5086 takes no PS/2 keyboard */
        return !(strstr(keyboard_get_internal_name(i), "ps") && (machines[m].init == machine_xt_pc5086_init));
    }

    bool
    mouseListed(const Draft &draft, int i)
    {
        const int m = machineOf(draft);
        if ((i == MOUSE_TYPE_INTERNAL) && !machine_has_flags(m, MACHINE_MOUSE))
            return false;
        return device_is_valid(mouse_get_device(i), m) != 0;
    }

    bool
    tabletListed(const Draft &draft, int i)
    {
        const int m = machineOf(draft);
        if ((i == TABLET_TYPE_INTERNAL) && !machine_get_tablet_device(m))
            return false;
        if (!device_is_valid(tablet_get_device(i), m))
            return false;
        return lightPenUsable(draft) || strcmp(tablet_get_internal_name(i), "cga_lightpen");
    }

    /* ---- Joysticks ---- */

    /* A stick's mapping as a part value */
    QVariantMap
    stickValue(const joystick_state_t &state)
    {
        QVariantList axes;
        QVariantList buttons;
        QVariantList povs;
        for (int i = 0; i < MAX_JOY_AXES; i++)
            axes << state.axis_mapping[i];
        for (int i = 0; i < MAX_JOY_BUTTONS; i++)
            buttons << state.button_mapping[i];
        for (int i = 0; i < MAX_JOY_POVS; i++)
            povs << state.pov_mapping[i][0] << state.pov_mapping[i][1];
        return {
            { QStringLiteral("device"),  state.plat_joystick_nr },
            { QStringLiteral("axes"),    axes                   },
            { QStringLiteral("buttons"), buttons                },
            { QStringLiteral("povs"),    povs                   },
        };
    }

    void
    writeStick(joystick_state_t &state, const QVariantMap &value)
    {
        state.plat_joystick_nr     = value.value(QStringLiteral("device")).toInt();
        const QVariantList axes    = value.value(QStringLiteral("axes")).toList();
        const QVariantList buttons = value.value(QStringLiteral("buttons")).toList();
        const QVariantList povs    = value.value(QStringLiteral("povs")).toList();
        for (int i = 0; (i < MAX_JOY_AXES) && (i < axes.size()); i++)
            state.axis_mapping[i] = axes.at(i).toInt();
        for (int i = 0; (i < MAX_JOY_BUTTONS) && (i < buttons.size()); i++)
            state.button_mapping[i] = buttons.at(i).toInt();
        for (int i = 0; (i < MAX_JOY_POVS * 2) && (i < povs.size()); i++)
            state.pov_mapping[i / 2][i & 1] = povs.at(i).toInt();
    }

    QString
    stickName(int device)
    {
        if ((device <= 0) || (device > joysticks_present))
            return tr("Not set up");
        return QString::fromLocal8Bit(plat_joystick_state[device - 1].name);
    }

    /* The host's axes, then each POV's X and Y */
    Choices
    axisChoices(const plat_joystick_state_t &host)
    {
        Choices choices;
        for (int d = 0; d < host.nr_axes; d++)
            choices.append({ int(choices.size()), QString::fromLocal8Bit(host.axis[d].name) });
        for (int d = 0; d < host.nr_povs; d++) {
            choices.append({ int(choices.size()), tr("%1 (X axis)").arg(QString::fromLocal8Bit(host.pov[d].name)) });
            choices.append({ int(choices.size()), tr("%1 (Y axis)").arg(QString::fromLocal8Bit(host.pov[d].name)) });
        }
        return choices;
    }

    /* Each POV's X and Y, then the host's axes */
    Choices
    povChoices(const plat_joystick_state_t &host)
    {
        Choices choices;
        for (int d = 0; d < host.nr_povs; d++) {
            choices.append({ int(choices.size()), tr("%1 (X axis)").arg(QString::fromLocal8Bit(host.pov[d].name)) });
            choices.append({ int(choices.size()), tr("%1 (Y axis)").arg(QString::fromLocal8Bit(host.pov[d].name)) });
        }
        for (int d = 0; d < host.nr_axes; d++)
            choices.append({ int(choices.size()), QString::fromLocal8Bit(host.axis[d].name) });
        return choices;
    }

    QVariantList
    maps(const Choices &choices)
    {
        QVariantList list;
        for (const Choice &choice : choices)
            list << choice.map();
        return list;
    }

    /* A stick's mapping as the picks of the old dialog, for a host device:
       the form's values "axis.N", "button.N" and "pov.N" */
    void
    selectionsFor(QVariantMap &values, const QVariantMap &mapping)
    {
        const int device = values.value(QStringLiteral("device")).toInt();
        if ((device <= 0) || (device > joysticks_present))
            return;
        const plat_joystick_state_t &host    = plat_joystick_state[device - 1];
        const QVariantList           axes    = mapping.value(QStringLiteral("axes")).toList();
        const QVariantList           buttons = mapping.value(QStringLiteral("buttons")).toList();
        const QVariantList           povs    = mapping.value(QStringLiteral("povs")).toList();

        for (int c = 0; c < axes.size(); c++) {
            const int map = axes.at(c).toInt();
            int       sel = map;
            if (map & POV_X)
                sel = host.nr_axes + (map & 3) * 2;
            else if (map & POV_Y)
                sel = host.nr_axes + (map & 3) * 2 + 1;
            values.insert(QStringLiteral("axis.%1").arg(c), sel);
        }
        for (int c = 0; c < buttons.size(); c++)
            values.insert(QStringLiteral("button.%1").arg(c), buttons.at(c).toInt());
        for (int c = 0; c < povs.size(); c++) {
            const int map = povs.at(c).toInt();
            int       sel = map + host.nr_povs * 2;
            if (map & POV_X)
                sel = (map & 3) * 2;
            else if (map & POV_Y)
                sel = (map & 3) * 2 + 1;
            values.insert(QStringLiteral("pov.%1").arg(c), sel);
        }
    }

    /* The picks back as a mapping, as the old dialog wrote them */
    QVariantMap
    mappingFrom(const QVariantMap &values, int type, QVariantMap mapping)
    {
        const int device = values.value(QStringLiteral("device")).toInt();
        mapping.insert(QStringLiteral("device"), device);
        if ((device <= 0) || (device > joysticks_present))
            return mapping;

        const plat_joystick_state_t &host    = plat_joystick_state[device - 1];
        QVariantList                 axes    = mapping.value(QStringLiteral("axes")).toList();
        QVariantList                 buttons = mapping.value(QStringLiteral("buttons")).toList();
        QVariantList                 povs    = mapping.value(QStringLiteral("povs")).toList();

        for (int c = 0; (c < joystick_get_axis_count(type)) && (c < axes.size()); c++) {
            int sel = values.value(QStringLiteral("axis.%1").arg(c)).toInt();
            if (sel >= host.nr_axes) {
                sel -= host.nr_axes;
                sel = ((sel & 1) ? POV_Y : POV_X) | (sel >> 1);
            }
            axes[c] = sel;
        }
        for (int c = 0; (c < joystick_get_button_count(type)) && (c < buttons.size()); c++)
            buttons[c] = values.value(QStringLiteral("button.%1").arg(c)).toInt();
        for (int c = 0; (c < joystick_get_pov_count(type) * 2) && (c < povs.size()); c++) {
            int sel = values.value(QStringLiteral("pov.%1").arg(c)).toInt();
            if (sel < host.nr_povs * 2)
                sel = ((sel & 1) ? POV_Y : POV_X) | (sel >> 1);
            else
                sel -= host.nr_povs * 2;
            povs[c] = sel;
        }
        mapping.insert(QStringLiteral("axes"), axes);
        mapping.insert(QStringLiteral("buttons"), buttons);
        mapping.insert(QStringLiteral("povs"), povs);
        return mapping;
    }

    QVariantMap
    pick(const QString &key, const QString &label, const Choices &choices, const QVariant &value)
    {
        return {
            { QStringLiteral("key"),     key                      },
            { QStringLiteral("kind"),    QStringLiteral("choice") },
            { QStringLiteral("label"),   label                    },
            { QStringLiteral("value"),   value                    },
            { QStringLiteral("choices"), maps(choices)            },
        };
    }

    QVariantMap
    heading(const QString &key, const QString &label)
    {
        return {
            { QStringLiteral("key"),   key                       },
            { QStringLiteral("kind"),  QStringLiteral("heading") },
            { QStringLiteral("label"), label                     }
        };
    }

    /* Set up… of a stick: the host device it follows and, for a device,
       which of its axes, buttons and POVs give each of the stick's */
    Form *
    stickForm(Host &host, int stick)
    {
        const QString     key     = QStringLiteral("joystick.%1").arg(stick);
        const int         type    = number(host.draft(), QStringLiteral("joystick"));
        const QVariantMap mapping = host.draft().value(key).toMap();

        QVariantMap values {
            { QStringLiteral("device"), mapping.value(QStringLiteral("device")) }
        };
        selectionsFor(values, mapping);

        auto fields = [type](const QVariantMap &values) {
            Choices devices {
                { 0, tr("None") }
            };
            for (int c = 0; c < joysticks_present; c++)
                devices.append({ c + 1, QString::fromLocal8Bit(plat_joystick_state[c].name) });

            QList<QVariantMap> list { pick(QStringLiteral("device"), tr("Device"), devices, values.value(QStringLiteral("device"))) };
            const int          device = values.value(QStringLiteral("device")).toInt();
            if ((device <= 0) || (device > joysticks_present)) {
                list.append({
                    { QStringLiteral("key"),   QStringLiteral("none")                                                 },
                    { QStringLiteral("kind"),  QStringLiteral("note")                                                 },
                    { QStringLiteral("label"), tr("Pick a game controller of this computer for the stick to follow.") }
                });
                return list;
            }

            const plat_joystick_state_t &state = plat_joystick_state[device - 1];
            if (joystick_get_axis_count(type) > 0)
                list.append(heading(QStringLiteral("axes"), tr("Axes")));
            for (int c = 0; c < joystick_get_axis_count(type); c++) {
                const QString axis = QStringLiteral("axis.%1").arg(c);
                list.append(pick(axis, trName(joystick_get_axis_name(type, c)), axisChoices(state), values.value(axis)));
            }
            if (joystick_get_button_count(type) > 0)
                list.append(heading(QStringLiteral("buttons"), tr("Buttons")));
            Choices buttons;
            for (int d = 0; d < state.nr_buttons; d++)
                buttons.append({ d, QString::fromLocal8Bit(state.button[d].name) });
            for (int c = 0; c < joystick_get_button_count(type); c++) {
                const QString button = QStringLiteral("button.%1").arg(c);
                list.append(pick(button, trName(joystick_get_button_name(type, c)), buttons, values.value(button)));
            }
            if (joystick_get_pov_count(type) > 0)
                list.append(heading(QStringLiteral("povs"), tr("Point of view")));
            for (int c = 0; c < joystick_get_pov_count(type) * 2; c++) {
                const QString pov  = QStringLiteral("pov.%1").arg(c);
                const QString name = trName(joystick_get_pov_name(type, c / 2));
                list.append(pick(pov, (c & 1) ? tr("%1 (Y axis)").arg(name) : tr("%1 (X axis)").arg(name), povChoices(state), values.value(pov)));
            }
            return list;
        };

        auto keep = [&host, key, type, mapping](const QVariantMap &values) {
            host.set(key, mappingFrom(values, type, mapping));
            return QString();
        };

        auto *form = new FieldForm(tr("Stick %1").arg(stick + 1), trName(joystick_get_name(type)), values, fields, keep, host.owner());
        /* Another device: its picks start from the mapping as it is */
        form->setFollow([mapping](const QString &changed, QVariantMap &values) {
            if (changed == QLatin1String("device"))
                selectionsFor(values, mapping);
        });
        return form;
    }

}

void
addSystem(Table &table, Host &host)
{
    table.section(QStringLiteral("system"), tr("System"));
    const QString system = QStringLiteral("system");

    /* The board, from the many there are; it stays as picked */
    Part board(QStringLiteral("machine"), system, QStringLiteral("choice"), tr("Board"));
    board.lazy    = true;
    board.read    = [] { return machine; };
    board.write   = [](const QVariant &v) { machine = v.toInt(); };
    board.choices = [](const Draft &) { return boardChoices(); };
    board.fit     = [](const Draft &, const QVariant &wish) { return wish; };
    board.text    = [](const Draft &, const QVariant &v) {
        const int m = v.toInt();
        return ((m >= 0) && (m < machine_count())) ? QString::fromUtf8(machines[m].name) : QString();
    };
    board.help = [](const Draft &draft) { return boardHelp(machineOf(draft)); };
    table.parts.add(board);
    table.devices.insert(board.key, [](const Draft &draft) { return DeviceRef { machine_get_device(machineOf(draft)), 0 }; });

    /* Kind and speed in one list */
    Part cpu(QStringLiteral("cpu"), system, QStringLiteral("choice"), tr("Processor"));
    cpu.read  = [] { return familyIndex(cpu_f) * speedsPerFamily + ::cpu; };
    cpu.write = [](const QVariant &v) {
        cpu_f = const_cast<cpu_family_t *>(family(v.toInt() / speedsPerFamily));
        ::cpu = v.toInt() % speedsPerFamily;
    };
    cpu.choices  = processorChoices;
    cpu.fit      = fitProcessor;
    cpu.editable = [](const Draft &draft) { return processorChoices(draft).size() > 1; };
    cpu.text     = [](const Draft &, const QVariant &v) { return processorName(family(v.toInt() / speedsPerFamily), v.toInt() % speedsPerFamily); };
    cpu.help       = processorHelp;
    cpu.usualAfter = board.key;
    cpu.usual      = usualProcessor;
    table.parts.add(cpu);

    /* The family and the speed apart, for other sections */
    Part cpuFamily(QStringLiteral("cpu.family"), system, QStringLiteral("number"));
    cpuFamily.shown = [](const Draft &) { return false; };
    cpuFamily.fit   = [](const Draft &draft, const QVariant &) { return familyOf(draft); };
    table.parts.add(cpuFamily);
    Part cpuSpeed(QStringLiteral("cpu.speed"), system, QStringLiteral("number"));
    cpuSpeed.shown = [](const Draft &) { return false; };
    cpuSpeed.fit   = [](const Draft &draft, const QVariant &) { return speedOf(draft); };
    table.parts.add(cpuSpeed);

    Part fpu(QStringLiteral("fpu"), system, QStringLiteral("choice"), tr("Maths coprocessor"));
    fpu.read     = [] { return fpu_type; };
    fpu.write    = [](const QVariant &v) { fpu_type = v.toInt(); };
    fpu.choices  = fpuChoices;
    fpu.editable = [](const Draft &draft) { return fpuChoices(draft).size() > 1; };
    fpu.help     = fpuHelp;
    table.parts.add(fpu);

    Part memory(QStringLiteral("memory"), system, QStringLiteral("choice"), tr("Memory"));
    memory.read     = [] { return int(mem_size); };
    memory.write    = [](const QVariant &v) { mem_size = uint32_t(v.toInt()); };
    memory.choices  = memoryChoices;
    memory.fit      = [](const Draft &draft, const QVariant &wish) { return fitMemory(machineOf(draft), wish.toInt()); };
    memory.text     = [](const Draft &, const QVariant &v) { return memoryText(v.toInt()); };
    memory.editable = [](const Draft &draft) { return machine_get_min_ram(machineOf(draft)) != machine_get_max_ram(machineOf(draft)); };
    memory.help       = memoryHelp;
    memory.usualAfter = board.key;
    memory.usual      = usualMemory;
    table.parts.add(memory);

    Part time(QStringLiteral("clock.time"), system, QStringLiteral("choice"), tr("Clock: time"));
    time.read    = [] { return time_sync; };
    time.write   = [](const QVariant &v) { time_sync = v.toInt(); };
    time.choices = [](const Draft &) {
        return Choices {
            { TIME_SYNC_ENABLED,                 tr("This computer's local time") },
            { TIME_SYNC_ENABLED | TIME_SYNC_UTC, tr("This computer's UTC time")   },
            { TIME_SYNC_DISABLED,                tr("Its own clock")              },
        };
    };
    time.help = [](const Draft &) { return tr("Set at every start. The machine can also keep its own time."); };
    table.parts.add(time);

    /* The date's mode; the year beside it is a fixed year or a shift */
    Part date(QStringLiteral("clock.date"), system, QStringLiteral("choice"), tr("Clock: date"));
    date.inlined = QStringLiteral("clock.year");
    date.read    = [] { return dateMode(); };
    date.write   = [](const QVariant &v) {
        const QString mode = v.toString();
        time_keep_date     = (mode == QLatin1String("keep")) ? 1 : 0;
        if (mode != QLatin1String("offset"))
            time_offset_years = 0;
        if (mode != QLatin1String("fixed"))
            time_fixed_year = 0;
    };
    date.choices = [](const Draft &) {
        return Choices {
            { QStringLiteral("host"),   tr("Today")                      },
            { QStringLiteral("offset"), tr("Today, in another year")     },
            { QStringLiteral("fixed"),  tr("Today, in a fixed year")     },
            { QStringLiteral("keep"),   tr("The date the machine keeps") },
        };
    };
    date.editable = synced;
    date.help     = [](const Draft &draft) {
        if (draft.value(QStringLiteral("clock.date")).toString() == QLatin1String("keep"))
            return tr("Set once; the machine keeps its own date after that.");
        return tr("Now %1. Useful for software that fails after 2000.").arg(guestYear(draft));
    };
    table.parts.add(date);

    Part year(QStringLiteral("clock.year"), system, QStringLiteral("number"));
    year.read = [] {
        const QString mode = dateMode();
        if (mode == QLatin1String("fixed"))
            return time_fixed_year;
        return (mode == QLatin1String("offset")) ? time_offset_years : 0;
    };
    year.write = [&host](const QVariant &v) {
        const QString mode = host.draft().value(QStringLiteral("clock.date")).toString();
        if (mode == QLatin1String("fixed")) {
            time_fixed_year   = v.toInt();
            time_offset_years = 0;
        } else if (mode == QLatin1String("offset")) {
            time_offset_years = v.toInt();
            time_fixed_year   = 0;
        }
    };
    year.fit      = fitYear;
    year.editable = synced;
    /* Drawn only for the modes that have a year, within 1980 to 2099 */
    year.extras = [](const Draft &draft) {
        const QString mode = draft.value(QStringLiteral("clock.date")).toString();
        if (mode == QLatin1String("offset"))
            return QVariantMap {
                { QStringLiteral("unit"), tr("years")       },
                { QStringLiteral("min"),  1980 - hostYear() },
                { QStringLiteral("max"),  2099 - hostYear() }
            };
        if (mode == QLatin1String("fixed"))
            return QVariantMap {
                { QStringLiteral("min"), 1980 },
                { QStringLiteral("max"), 2099 }
            };
        return QVariantMap {
            { QStringLiteral("kind"), QString() }
        };
    };
    table.parts.add(year);

    /* Timing and accuracy */
    Part timing(QStringLiteral("system.timing"), system, QStringLiteral("fold"), tr("Timing and accuracy"));
    timing.help = [](const Draft &) { return tr("For software that depends on exact hardware behaviour"); };
    table.parts.add(timing);

#ifdef USE_DYNAREC
    Part dynarec      = check(QStringLiteral("cpu.dynarec"), tr("Fast CPU mode"),
                              tr("Translates the machine's code in blocks instead of one instruction at a time. Much faster; the fastest processors need it."),
                              &cpu_use_dynarec);
    dynarec.byDefault = QVariant();
    dynarec.fit       = [](const Draft &draft, const QVariant &wish) {
        const uint8_t flags = dynarecFlags(draft);
        if (!(flags & CPU_SUPPORTS_DYNAREC))
            return QVariant(false);
        if ((flags & CPU_REQUIRES_DYNAREC) && !cpu_override)
            return QVariant(true);
        return QVariant(wish.toBool());
    };
    dynarec.editable = [](const Draft &draft) { return !dynarecForced(draft); };
    table.parts.add(dynarec);
#endif

    Part interpreter   = check(QStringLiteral("cpu.interpreter"), tr("Run a 286 or 386 on the 486 interpreter"),
                               tr("Faster, less exact. Only matters while fast CPU mode is off."), &cpu_override_interpreter);
    interpreter.shown  = interpreterApplies;
    interpreter.extras = [](const Draft &) { return tagged(tr("286 and 386 only")); };
    table.parts.add(interpreter);

    Part legacy   = check(QStringLiteral("cpu.legacy808x"), tr("Use the older 8088 and 8086 cores"),
                          tr("Faster and less exact than the cycle-exact ones. For the 8088, 8086, V20 and V30."), &cpu_legacy_808x);
    legacy.shown  = [](const Draft &draft) { return cpuType(draft) < CPU_286; };
    legacy.extras = [](const Draft &) { return tagged(tr("8088 family only")); };
    table.parts.add(legacy);

    Part waits(QStringLiteral("cpu.waitstates"), system, QStringLiteral("choice"), tr("Wait states"));
    waits.fold      = QStringLiteral("system.timing");
    waits.byDefault = 0;
    waits.read      = [] { return cpu_waitstates; };
    waits.write     = [](const QVariant &v) { cpu_waitstates = v.toInt(); };
    waits.choices   = [](const Draft &) {
        Choices choices {
              { 0, tr("Automatic") }
        };
        for (int i = 0; i < 8; i++)
            choices.append({ i + 1, tr("%n wait state(s)", i) });
        return choices;
    };
    waits.fit = [](const Draft &draft, const QVariant &wish) {
        return QVariant(waitStatesApply(draft) ? qBound(0, wish.toInt(), 8) : 0);
    };
    waits.shown  = waitStatesApply;
    waits.help   = [](const Draft &) { return tr("Extra pauses on the bus, as slow memory needed."); };
    waits.extras = [](const Draft &) { return tagged(tr("286 and 386 only")); };
    table.parts.add(waits);

    Part pit(QStringLiteral("pit"), system, QStringLiteral("segmented"), tr("Timer chip"));
    pit.fold      = QStringLiteral("system.timing");
    pit.byDefault = -1;
    pit.read      = [] { return pit_mode; };
    pit.write     = [](const QVariant &v) { pit_mode = v.toInt(); };
    pit.choices   = [](const Draft &) {
        return Choices {
              { -1, tr("Automatic") },
              { 0,  tr("Accurate")  },
              { 1,  tr("Fast")      }
        };
    };
    pit.help = [](const Draft &) { return tr("Accurate steps the timer on every tick and is slower. Fast can upset software that times itself."); };
    table.parts.add(pit);

    Part weitek   = check(QStringLiteral("weitek"), tr("Weitek maths coprocessor"),
                          tr("A WTL 3167 or 4167 at C0000000h, for 386 and 486 software written for it."), &weitek_fpu);
    weitek.shown  = weitekApplies;
    weitek.extras = [](const Draft &) { return tagged(tr("386 and 486 only")); };
    table.parts.add(weitek);

    Part accuracy(QStringLiteral("system.accuracy"), system, QStringLiteral("heading"), tr("Accuracy"));
    accuracy.fold = QStringLiteral("system.timing");
    table.parts.add(accuracy);

    Part warning(QStringLiteral("system.accuracy.note"), system, QStringLiteral("note"),
                 tr("These can make the machine much slower. Only software that depends on very exact behaviour needs them."));
    warning.fold   = QStringLiteral("system.timing");
    warning.extras = [](const Draft &) { return QVariantMap {
                                             { QStringLiteral("warn"), true }
 }; };
    table.parts.add(warning);

    Part softfloat      = check(QStringLiteral("fpu.softfloat"), tr("Exact 80-bit maths"),
                                tr("Rounding and exceptions exactly as the coprocessor does them, instead of a faster 64-bit stand-in."), &fpu_softfloat);
    softfloat.byDefault = QVariant();
    softfloat.fit       = [](const Draft &draft, const QVariant &wish) {
        if (noFpu(draft))
            return QVariant(false);
        if (machine_has_flags(machineOf(draft), MACHINE_SOFTFLOAT_ONLY))
            return QVariant(true);
        return QVariant(wish.toBool());
    };
    softfloat.editable = [](const Draft &draft) { return !noFpu(draft) && !machine_has_flags(machineOf(draft), MACHINE_SOFTFLOAT_ONLY); };
    table.parts.add(softfloat);

#ifdef USE_DYNAREC
    Part pointers     = check(QStringLiteral("cpu.accuratefpu"), tr("Keep the coprocessor's pointers"),
                              tr("Its last instruction and data addresses stay right in fast CPU mode. Some error handlers and test programs read them."),
                              &cpu_dyn_accurate_fpu_env);
    pointers.editable = [](const Draft &draft) {
        return draft.value(QStringLiteral("cpu.dynarec")).toBool() && (dynarecFlags(draft) & CPU_SUPPORTS_DYNAREC);
    };
    table.parts.add(pointers);
#endif

    table.parts.add(check(QStringLiteral("cpu.debugregs"), tr("Debug registers"),
                          tr("Breakpoints set in DR0 to DR7 fire on a 486 and later. For debuggers."), &cpu_debug_regs_486));
}

void
addInput(Table &table, Host &host)
{
    table.section(QStringLiteral("input"), tr("Input"));

    const DeviceList keyboards { keyboard_get_internal_name, keyboard_get_device };
    Part             keyboard        = inputDevice(QStringLiteral("keyboard"), tr("Keyboard"), keyboards, keyboardListed, &keyboard_type);
    const auto       keyboardChoices = keyboard.choices;
    keyboard.editable                = [keyboardChoices](const Draft &draft) {
        return !machine_has_flags(machineOf(draft), MACHINE_KEYBOARD) && (keyboardChoices(draft).size() > 1);
    };
    table.parts.add(keyboard);
    table.devices.insert(keyboard.key, [](const Draft &draft) { return DeviceRef { keyboard_get_device(number(draft, QStringLiteral("keyboard"))), 0 }; });

    const DeviceList mice { mouse_get_internal_name, mouse_get_device };
    Part             mouse = inputDevice(QStringLiteral("mouse"), tr("Mouse"), mice, mouseListed, &mouse_type);
    /* The internal mouse of a PC-98 has a name of its own */
    const auto miceChoices = mouse.choices;
    mouse.choices          = [miceChoices](const Draft &draft) {
        Choices choices = miceChoices(draft);
        for (Choice &choice : choices)
            choice.text = mouseName(choice.value.toInt(), machineOf(draft));
        return choices;
    };
    table.parts.add(mouse);
    table.devices.insert(mouse.key, [](const Draft &draft) { return DeviceRef { mouse_get_device(number(draft, QStringLiteral("mouse"))), 0 }; });

    const DeviceList tablets { tablet_get_internal_name, tablet_get_device };
    Part             tablet = inputDevice(QStringLiteral("tablet"), tr("Tablet"), tablets, tabletListed, &tablet_type);
    table.parts.add(tablet);
    table.devices.insert(tablet.key, [](const Draft &draft) { return DeviceRef { tablet_get_device(number(draft, QStringLiteral("tablet"))), 0 }; });

    Part joystick(QStringLiteral("joystick"), QStringLiteral("input"), QStringLiteral("choice"), tr("Joystick"));
    joystick.read    = [] { return joystick_type[0]; };
    joystick.write   = [](const QVariant &v) { joystick_type[0] = v.toInt(); };
    joystick.choices = [](const Draft &) {
        Choices choices;
        for (int i = 0; joystick_get_name(i); i++)
            choices.append({ i, trName(joystick_get_name(i)) });
        return choices;
    };
    table.parts.add(joystick);

    for (int stick = 0; stick < MAX_JOYSTICKS; stick++) {
        Part part(QStringLiteral("joystick.%1").arg(stick), QStringLiteral("input"), QStringLiteral("device"), tr("Stick %1").arg(stick + 1));
        part.read  = [stick] { return stickValue(joystick_state[0][stick]); };
        part.write = [stick](const QVariant &v) { writeStick(joystick_state[0][stick], v.toMap()); };
        part.shown = [stick](const Draft &draft) {
            return stick < joystick_get_max_joysticks(number(draft, QStringLiteral("joystick")));
        };
        part.text   = [](const Draft &, const QVariant &v) { return stickName(v.toMap().value(QStringLiteral("device")).toInt()); };
        part.help   = [key = part.key](const Draft &draft) { return stickName(draft.value(key).toMap().value(QStringLiteral("device")).toInt()); };
        part.extras = [](const Draft &) {
            return QVariantMap {
                { QStringLiteral("actions"), QVariantList { QVariantMap { { QStringLiteral("key"), QStringLiteral("setup") }, { QStringLiteral("text"), tr("Set up…") } } } }
            };
        };
        table.parts.add(part);
        table.actions.insert(part.key, [&host, stick](const QString &) { return stickForm(host, stick); });
    }
}

}
