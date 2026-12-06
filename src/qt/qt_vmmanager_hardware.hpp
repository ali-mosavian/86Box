/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A machine's parts, named as the Library shows them, and the
 *          parts whose ROMs are missing, read from its configuration
 *          through the emulator's tables. VMManagerLibrary, VMManagerSetups
 *          and the checks use it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_HARDWARE_HPP
#define QT_VMMANAGER_HARDWARE_HPP

#include "qt_vmmanager_parts.hpp"
#include "qt_vmmanager_system.hpp"

#include <QVariantList>

#include <initializer_list>

namespace MachineHardware {

/* A configuration and its description in words, which the parts are read
   from */
struct Source {
    VMManagerSystem::config_hash_t   config;
    VMManagerSystem::display_table_t display;

    /* A listed machine's */
    static Source of(const VMManagerSystem *system);
    /* A configuration file's, such as a ready-made setup's */
    static Source read(const QString &configFile);
};

/* The parts the UI names, in the order it shows them */
enum class Kind {
    Board,
    Processor,
    Memory,
    Graphics,
    Sound,
    Network,
    Input,
};

MachineParts::Part part(const Source &source, Kind kind);
/* The parts whose ROMs the emulator does not find, by name: the board and
   the cards it would otherwise swap or leave out */
QStringList missingRoms(const Source &source);
/* Every part, as maps of name, value and detail: every kind, then those the
   machine has of the rest, such as controllers, ports and ISA cards */
QVariantList hardware(const Source &source);
/* Every part's value by a key for code: "board", "processor", "memory",
   "graphics", "sound", "network", "input" */
QVariantMap parts(const Source &source);
/* How much memory the machine has, in bytes */
qint64 memoryBytes(const Source &source);
/* The values of some parts in one line */
QString summary(const Source &source, std::initializer_list<Kind> kinds = { Kind::Processor, Kind::Memory, Kind::Graphics });

}

#endif
