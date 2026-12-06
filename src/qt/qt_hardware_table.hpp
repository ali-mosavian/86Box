/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The emulator's parts as one table for the Hardware page: what
 *          each section file adds, what its parts and dialogs need from
 *          the page (Host), and helpers they share. The page fills it
 *          once and runs it through the parts engine.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_TABLE_HPP
#define QT_HARDWARE_TABLE_HPP

#include "qt_hardware_parts.hpp"

#include <QHash>
#include <QObject>
#include <QVariantList>

#include <functional>

extern "C" {
#include <86box/device.h>
}

class Form;

namespace hardware {

/* Draft keys every section can rely on (values are the emulator's own):

     machine             int, index into machines[]
     cpu.family          int, index into cpu_families[]
     cpu.speed           int, index into the family's cpus[]
     fpu                 int, the FPU type
     memory              int, in KB
     video.0, video.1    int, video card indexes (primary, secondary)
     sound.0 .. sound.3  int, sound card indexes
     net.0.card ..       int, network card indexes; net.N.type the
                         connection (NET_TYPE_*)
     mouse, keyboard     int, their indexes
     hdc.0 .. hdc.3      int, hard disk controller indexes
     scsi.0 .. scsi.3    int, SCSI card indexes
     usb.card, usb.msd   int, USB card and USB storage indexes
     hdd.N, cd.N, fdd.N, mo.N, rdisk.N
                         QVariantMap, a drive's settings
*/

/* A device and the instance its options are kept under */
struct DeviceRef {
    const device_t *device   = nullptr;
    int             instance = 0;
    /* While the machine runs, how the device takes changed options at once
       (as a PC Card put in again); without it they wait for the restart */
    std::function<void()> retake = {};
};

/* How a device option is written to the configuration */
enum class OptionType { Int,
                        Hex16,
                        Hex20,
                        Mac,
                        String };

/* What the parts and their dialogs need from the page */
class Host {
public:
    virtual ~Host() = default;

    virtual bool                running() const = 0;
    virtual const parts::Draft &draft() const   = 0;
    /* An edit as from the page: fitted, then saved at once while off or
       kept for the restart while running, and undoable */
    virtual void set(const QString &key, const QVariant &value) = 0;
    /* A device option, likewise */
    virtual void setOption(const QString &section, const QString &key, OptionType type, const QVariant &value) = 0;
    /* A device option kept for the restart; invalid when none is */
    virtual QVariant pendingOption(const QString &section, const QString &key) const = 0;
    /* A device option written at once while the machine runs, for a
       device that takes it so; as setOption while it is off */
    virtual void setLiveOption(const QString &section, const QString &key, OptionType type, const QVariant &value) = 0;
    /* The emulator changed outside the draft (a disc went in): the rows
       are made again */
    virtual void refresh() = 0;
    /* Something failed, in words for the user */
    virtual void fail(const QString &message) = 0;
    /* The parent of the forms the parts open */
    virtual QObject *owner() = 0;
};

/* A row's button or menu entry: the form of the dialog it opens, or null
   when it is done at once */
using Action = std::function<Form *(const QString &action)>;

struct Table {
    parts::Engine parts;
    /* The sections in page order, as maps of key and label */
    QVariantList sections;
    /* Buttons and menus of rows, by part key */
    QHash<QString, Action> actions;
    /* The device behind a part, for its options button */
    QHash<QString, std::function<DeviceRef(const parts::Draft &)>> devices;

    void section(const QString &key, const QString &label);
};

/* Each section's parts, in page order. Each lives in its own file. */
void addSystem(Table &table, Host &host);
void addDisplay(Table &table, Host &host);
void addSound(Table &table, Host &host);
void addNetwork(Table &table, Host &host);
/* The connections of the network cards in PC Card sockets, at the end of
   Network; the sockets themselves are in Other devices */
void addPcCardNetworks(Table &table, Host &host);
void addInput(Table &table, Host &host);
void addStorage(Table &table, Host &host);
void addPorts(Table &table, Host &host);
void addOther(Table &table, Host &host);

/* Every section */
void build(Table &table, Host &host);

/* A setting the old dialog changed without a reset. While the machine
   runs it changes with the CPU parked and what follows from it is done at
   once, as the old dialog did; while it is off the value is all. Not for
   a restart's writes, which park the CPU themselves. */
void liveChange(Host &host, const std::function<void()> &change, const std::function<void()> &effect = {});

/* A device's name as the old dialogs showed it: "None" and "Internal
   device" for those entries */
QString deviceName(const device_t *device, const char *internalName = nullptr);
/* Gives file fields, and lists whose cells may hold files, the machine's
   folder: a relative path is there, and Choose… opens there without one */
void inMachineFolder(QList<QVariantMap> &fields);
/* The bus a card sits on in words, as a group of a list ("16-bit ISA",
   "PCI", ...) */
QString busName(const device_t *device);

/* One of the emulator's device lists, walked until the internal name is
   empty or null */
struct DeviceList {
    std::function<const char *(int)>     internalName;
    std::function<const device_t *(int)> device;
};

/* A list's entries as choices of their index. listed leaves an entry out
   altogether; fits marks those offered only after "Show all". Grouped by
   bus when grouped is set. */
parts::Choices deviceChoices(const DeviceList &list, const std::function<bool(int)> &listed, const std::function<bool(int)> &fits, bool grouped = true);

/* A value of the draft as an int, -1 when missing */
int number(const parts::Draft &draft, const QString &key);

/* A row's button or link: what it does and its text */
QVariantMap button(const QString &key, const QString &text);
/* A row's button that opens a dialog, as the part's extras */
QVariantMap actionsOf(const QString &key, const QString &text);
/* Choices as the maps a list field's choice column takes */
QVariantList choiceMaps(const parts::Choices &choices);
/* A column of a list field: key, heading, kind of cell, width */
QVariantMap column(const QString &key, const QString &label, const QString &kind, int width, const QVariant &byDefault = {});
/* A list field of a form: its rows, columns, Add button and what it says
   when empty */
QVariantMap listField(const QString &key, const QVariantList &rows, const QVariantList &columns, const QString &addText, const QString &empty);
}

#endif
