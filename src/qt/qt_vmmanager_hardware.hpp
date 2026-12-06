/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The parts of a machine's configuration, as the Qt Quick UI
 *          names them.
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

/* The board's name, and whether its ROM is there */
struct Board {
    QString name;
    bool    available = false;
};

Board              board(const Source &source);
MachineParts::Part part(const Source &source, Kind kind);
/* Every part, as maps of name, value and detail */
QVariantList hardware(const Source &source);
/* The values of some parts in one line */
QString summary(const Source &source, std::initializer_list<Kind> kinds = { Kind::Processor, Kind::Memory, Kind::Graphics });

}

#endif
