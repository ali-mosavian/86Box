/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          HardwarePlace as one line of text and back.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_place.hpp"

namespace {

/* Each kind's word before the colon; a section has none */
const struct {
    HardwarePlace::Kind kind;
    QLatin1String       word;
} words[] = {
    { HardwarePlace::Kind::List, QLatin1String("list") },
    { HardwarePlace::Kind::File, QLatin1String("file") },
};

}

QString
HardwarePlace::toString() const
{
    for (const auto &word : words) {
        if (word.kind == kind)
            return word.word + QLatin1Char(':') + value;
    }
    return (kind == Kind::Section) ? value : QString();
}

HardwarePlace
HardwarePlace::parse(const QString &text)
{
    if (text.isEmpty())
        return {};
    const qsizetype colon = text.indexOf(QLatin1Char(':'));
    for (const auto &word : words) {
        if ((colon > 0) && (QStringView(text).left(colon) == word.word))
            return { word.kind, text.mid(colon + 1) };
    }
    return section(text);
}
