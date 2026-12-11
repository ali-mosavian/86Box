/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorVeriteDebug: the Vérité's dynarec options and clocks as
 *          form fields, from tables of what each field is.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_veritedebug.hpp"

#include <QCoreApplication>
#include <QtMath>

extern "C" {
#include <86box/vid_rdv2x_debug.h>
}

namespace {

/* The dynarec's switches, by their bits */
const struct {
    const char *name;
    const char *text;
    unsigned    bit;
} switches[] = {
    { "interpret", QT_TRANSLATE_NOOP("VeriteDebug", "Force interpreter"),          RDV86_DEBUG_INTERPRET },
    { "chaining",  QT_TRANSLATE_NOOP("VeriteDebug", "Direct block chaining"),      RDV86_DEBUG_CHAIN     },
    { "loops",     QT_TRANSLATE_NOOP("VeriteDebug", "Compile self-loops"),         RDV86_DEBUG_LOOPS     },
    { "fold",      QT_TRANSLATE_NOOP("VeriteDebug", "Optimize intermediate code"), RDV86_DEBUG_FOLD      },
};

const char *const  blockLimit    = "blockLimit";
constexpr unsigned smallestBlock = 2;

/* The card's clocks; zero leaves each to the guest */
const struct {
    const char *name;
    const char *text;
    unsigned rdv86_debug_clocks::*khz;
} clockFields[] = {
    { "system", QT_TRANSLATE_NOOP("VeriteDebug", "RISC clock (SClk)"),         &rdv86_debug_clocks::system_khz },
    { "memory", QT_TRANSLATE_NOOP("VeriteDebug", "Memory clock (MClk)"),       &rdv86_debug_clocks::memory_khz },
    { "pixel",  QT_TRANSLATE_NOOP("VeriteDebug", "Native pixel clock (PClk)"), &rdv86_debug_clocks::pixel_khz  },
};

QString
translated(const char *text)
{
    return QCoreApplication::translate("VeriteDebug", text);
}

}

EmulatorVeriteDebug::EmulatorVeriteDebug(QObject *parent)
    : VeriteDebug(parent)
{
}

QVariantList
EmulatorVeriteDebug::dynarec() const
{
    const unsigned options = rdv86_debug_get_options();
    QVariantList   fields;
    for (const auto &each : switches)
        fields << QVariantMap {
            { QStringLiteral("name"),     QString::fromLatin1(each.name)       },
            { QStringLiteral("text"),     translated(each.text)                },
            { QStringLiteral("kind"),     QStringLiteral("check")              },
            { QStringLiteral("value"),    bool(options & each.bit)             },
            { QStringLiteral("standard"), bool(RDV86_DEBUG_DEFAULT & each.bit) },
        };
    fields << QVariantMap {
        { QStringLiteral("name"), QString::fromLatin1(blockLimit) },
        { QStringLiteral("text"), translated(QT_TRANSLATE_NOOP("VeriteDebug", "Maximum instructions per block")) },
        { QStringLiteral("kind"), QStringLiteral("number") },
        { QStringLiteral("value"), options >> RDV86_DEBUG_SHIFT },
        { QStringLiteral("standard"), unsigned(RDV86_DEBUG_MAX_BLOCK) },
        { QStringLiteral("from"), smallestBlock },
        { QStringLiteral("to"), unsigned(RDV86_DEBUG_MAX_BLOCK) },
        { QStringLiteral("decimals"), 0 },
    };
    return fields;
}

QVariantList
EmulatorVeriteDebug::clocks() const
{
    const rdv86_debug_clocks now = rdv86_debug_get_clocks();
    QVariantList             fields;
    for (const auto &each : clockFields)
        fields << QVariantMap {
            { QStringLiteral("name"), QString::fromLatin1(each.name) },
            { QStringLiteral("text"), translated(each.text) },
            { QStringLiteral("kind"), QStringLiteral("number") },
            { QStringLiteral("value"), now.*each.khz / 1000.0 },
            { QStringLiteral("standard"), 0.0 },
            { QStringLiteral("from"), 0.0 },
            { QStringLiteral("to"), RDV86_CLOCK_MAX_KHZ / 1000.0 },
            { QStringLiteral("decimals"), 1 },
            { QStringLiteral("unit"), translated(QT_TRANSLATE_NOOP("VeriteDebug", "MHz")) },
            { QStringLiteral("zeroText"), translated(QT_TRANSLATE_NOOP("VeriteDebug", "Guest PLL")) },
        };
    return fields;
}

bool
EmulatorVeriteDebug::multipassDepth() const
{
    return rdv86_debug_get_options() & RDV86_DEBUG_MULTIPASS_Z;
}

void
EmulatorVeriteDebug::setMultipassDepth(bool allowed)
{
    unsigned options = rdv86_debug_get_options() & ~unsigned(RDV86_DEBUG_MULTIPASS_Z);
    if (allowed)
        options |= RDV86_DEBUG_MULTIPASS_Z;
    rdv86_debug_set_options(options);
    emit optionsChanged();
}

void
EmulatorVeriteDebug::setDynarec(const QVariantMap &values)
{
    /* The blending switch isn't on this form */
    unsigned options = rdv86_debug_get_options() & RDV86_DEBUG_MULTIPASS_Z;
    options |= qBound(smallestBlock, values.value(QString::fromLatin1(blockLimit)).toUInt(), unsigned(RDV86_DEBUG_MAX_BLOCK)) << RDV86_DEBUG_SHIFT;
    for (const auto &each : switches)
        if (values.value(QString::fromLatin1(each.name)).toBool())
            options |= each.bit;
    rdv86_debug_set_options(options);
    emit optionsChanged();
}

void
EmulatorVeriteDebug::setClocks(const QVariantMap &values)
{
    rdv86_debug_clocks set = rdv86_debug_get_clocks();
    for (const auto &each : clockFields)
        set.*each.khz = unsigned(qRound(values.value(QString::fromLatin1(each.name)).toDouble() * 1000.0));
    rdv86_debug_set_clocks(set);
    emit optionsChanged();
}

void
EmulatorVeriteDebug::logStatistics()
{
    rdv86_debug_request_profile();
}
