/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          HardwarePage, the Hardware page over the emulator of this
 *          process: the parts table run through the parts engine. While
 *          the machine is off each change is saved at once; while it
 *          runs, disks and a few parts change at once and the rest wait
 *          for a restart, which a RunningMachine does.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_page.hpp"

#include "qt_hardware_deviceform.hpp"
#include "qt_hardware_driveforms.hpp"

#include <QTimer>

#include <algorithm>
#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/runctl.h>
#include <86box/usb.h>
#include <86box/video.h>
}

namespace {

/* "Graphics card" as in "Saved: graphics card"; names such as "MIDI out"
   keep their capitals */
QString
inSentence(const QString &label)
{
    if ((label.size() > 1) && label.at(1).isUpper())
        return label;
    return label.isEmpty() ? label : label.at(0).toLower() + label.mid(1);
}

}

EmulatorRestart::EmulatorRestart(std::function<void()> restarted)
    : restarted(std::move(restarted))
{
}

void
EmulatorRestart::restart(const std::function<void()> &apply)
{
    runctl_pause_wait(RUN_PAUSE_SYNC);
    apply();
    config_changed = 2;
    pc_reset_hard();
    video_copy = (video_grayscale || invert_display) ? video_transform_copy : memcpy;
    config_save();
    reset_screen_size();
    device_force_redraw();
    for (int i = 0; i < MONITORS_NUM; i++) {
        if (monitors[i].target_buffer)
            video_force_resize_set_monitor(1, i);
    }
    runctl_resume(RUN_PAUSE_SYNC);
    if (restarted)
        restarted();
}

HardwarePage::HardwarePage(RunningMachine *machine, QObject *parent, bool made)
    : Hardware(parent)
    , machine(machine)
    , isMade(made)
{
    hardware::build(table, *this);
    table.parts.load();
    refresh();
}

HardwarePage::~HardwarePage()
{
    /* The USB lists set it from the draft; nothing pends once the page goes */
    usb_card_pending = -1;
}

QString
HardwarePage::machineName() const
{
    return QString::fromUtf8(vm_name);
}

QStringList
HardwarePage::pending() const
{
    QStringList lines;
    for (const QString &key : table.parts.differing(parts::Apply::Restart))
        lines.append(table.parts.change(key));

    QStringList sections;
    for (const Option &option : waitingOptions) {
        if (!sections.contains(option.section))
            sections.append(option.section);
    }
    for (const QString &section : std::as_const(sections))
        lines.append(tr("Options of %1").arg(section));
    return lines;
}

void
HardwarePage::refresh()
{
    QList<QVariantMap>     rows = table.parts.rows(running());
    QList<hardware::Claim> claims;
    for (QVariantMap &row : rows) {
        const QString key    = row.value(QStringLiteral("key")).toString();
        const auto    device = table.devices.constFind(key);
        if (device == table.devices.constEnd())
            continue;
        const hardware::DeviceRef ref = (*device)(draft());
        row.insert(QStringLiteral("options"), (ref.device != nullptr) && device_has_config(ref.device));
        claims += hardware::claimsOf(*this, key, ref);
    }
    hardware::inMachineFolder(rows);
    fitted.apply(rows);

    /* Two parts that ask for the same IRQ, DMA channel or address */
    QHash<QString, QString> sectionLabels;
    for (const QVariant &section : table.sections)
        sectionLabels.insert(section.toMap().value(QStringLiteral("key")).toString(), section.toMap().value(QStringLiteral("label")).toString());
    hardware::noteClashes(rows, hardware::clashesOf(claims), sectionLabels);
    show(rows);
}

void
HardwarePage::fail(const QString &message)
{
    emit failed(message);
}

HardwarePage::Change &
HardwarePage::changing(const QString &what)
{
    /* Changes to a running machine are not undone: they wait or are done */
    static Change ignored;
    if (running())
        return ignored = Change {};

    if (!open) {
        undoStack.append(Change { table.parts.snapshot(), {}, what, fitted });
        open = true;
        QTimer::singleShot(0, this, [this] { open = false; });
    }
    return undoStack.last();
}

void
HardwarePage::setValue(const QString &key, const QVariant &value)
{
    if (!table.parts.part(key))
        return;
    const QString     label  = table.parts.label(key);
    Change           &change = changing(isMade ? inSentence(label) : tr("%1 chosen").arg(label));
    const parts::Draft before = draft();
    table.parts.set(key, value);
    /* A machine not yet made takes the usual parts of what was chosen */
    if (!isMade)
        table.parts.fillUsual(key);

    /* The parts it moved to fit are marked; a machine not yet made has its
       board's usual ones */
    const parts::FitMarks::Marking marking = isMade ? parts::FitMarks::Marking { tr("Changed to fit"), QStringLiteral("wait"), true }
                                                    : parts::FitMarks::Marking { tr("Usual for this board"), QStringLiteral("live"), false };
    if (const QStringList moved = running() ? QStringList() : fitted.note(table.parts, before, key, marking); !moved.isEmpty())
        change.what = isMade ? tr("%1. %n part(s) changed to fit", "", int(moved.size())).arg(inSentence(label))
                             : tr("%1 chosen. %n part(s) filled in to fit", "", int(moved.size())).arg(label);
    commit();
}

void
HardwarePage::set(const QString &key, const QVariant &value)
{
    setValue(key, value);
}

void
HardwarePage::commit()
{
    if (running()) {
        /* What changes at once is done; the rest waits for the restart */
        const QStringList live = table.parts.differing(parts::Apply::Live);
        table.parts.writeLive(live);
        if (!live.isEmpty())
            save();
        emit pendingChanged();
        refresh();
        return;
    }

    const QStringList keys = table.parts.differing();
    table.parts.write(keys);

    Change &change = undoStack.last();
    if (keys.isEmpty() && change.options.isEmpty() && (change.before.values == draft())) {
        undoStack.removeLast();
        open = false;
    } else {
        save();
        saved = change.what;
    }
    emit savedChanged();
    refresh();
}

void
HardwarePage::save()
{
    if (!isMade)
        return;
    config_save();
    emit configurationSaved();
}

void
HardwarePage::writeOption(const Option &option)
{
    const QByteArray section = option.section.toUtf8();
    const QByteArray key     = option.key.toUtf8();
    switch (option.type) {
        case hardware::OptionType::Int:
            config_set_int(section.constData(), key.constData(), option.value.toInt());
            break;
        case hardware::OptionType::Hex16:
            config_set_hex16(section.constData(), key.constData(), option.value.toInt());
            break;
        case hardware::OptionType::Hex20:
            config_set_hex20(section.constData(), key.constData(), option.value.toInt());
            break;
        case hardware::OptionType::Mac:
            config_set_mac(section.constData(), key.constData(), option.value.toInt());
            break;
        case hardware::OptionType::String:
            config_set_string(section.constData(), key.constData(), option.value.toString().toUtf8().constData());
            break;
    }
}

void
HardwarePage::setOption(const QString &section, const QString &key, hardware::OptionType type, const QVariant &value)
{
    const Option option { section, key, type, value };
    if (running()) {
        waitingOptions.erase(std::remove_if(waitingOptions.begin(), waitingOptions.end(),
                                            [&option](const Option &o) { return (o.section == option.section) && (o.key == option.key); }),
                             waitingOptions.end());
        waitingOptions.append(option);
        emit pendingChanged();
        refresh();
        return;
    }

    Change    &change   = changing(tr("options of %1").arg(section));
    const bool recorded = std::any_of(change.options.cbegin(), change.options.cend(), [&option](const OptionBefore &o) {
        return (o.section == option.section) && (o.key == option.key);
    });
    if (!recorded) {
        const QByteArray s   = section.toUtf8();
        const QByteArray k   = key.toUtf8();
        const char      *now = config_get_string(s.constData(), k.constData(), nullptr);
        change.options.append({ section, key, now ? QString::fromUtf8(now) : QString(), now != nullptr });
    }
    writeOption(option);
    /* Options such as a board's can change what the rest allows */
    table.parts.fitAll();
    commit();
}

void
HardwarePage::setLiveOption(const QString &section, const QString &key, hardware::OptionType type, const QVariant &value)
{
    if (!running()) {
        setOption(section, key, type, value);
        return;
    }
    waitingOptions.erase(std::remove_if(waitingOptions.begin(), waitingOptions.end(),
                                        [&section, &key](const Option &o) { return (o.section == section) && (o.key == key); }),
                         waitingOptions.end());
    writeOption({ section, key, type, value });
    save();
    emit pendingChanged();
    refresh();
}

QVariant
HardwarePage::pendingOption(const QString &section, const QString &key) const
{
    for (const Option &option : waitingOptions) {
        if ((option.section == section) && (option.key == key))
            return option.value;
    }
    return {};
}

QVariantList
HardwarePage::choices(const QString &key, bool all)
{
    return table.parts.choices(key, all);
}

Form *
HardwarePage::keep(Form *form)
{
    if (form) {
        form->setParent(this);
        connect(form, &Form::finished, form, &QObject::deleteLater);
    }
    return form;
}

Form *
HardwarePage::act(const QString &key, const QString &action)
{
    if (action == QLatin1String("options")) {
        const auto device = table.devices.constFind(key);
        if (device == table.devices.constEnd())
            return nullptr;
        const hardware::DeviceRef ref = (*device)(draft());
        if (!ref.device || !device_has_config(ref.device))
            return nullptr;
        return keep(new DeviceForm(*this, ref, table.parts.label(key), this));
    }

    const auto found = table.actions.constFind(key);
    return (found == table.actions.constEnd()) ? nullptr : keep((*found)(action));
}

Form *
HardwarePage::addFile(const QUrl &file)
{
    /* A hard disk is in use until the machine is off */
    if (running()) {
        fail(tr("Turn the machine off to add a drive."));
        return nullptr;
    }
    return keep(hardware::addHardDiskForm(*this, file.toLocalFile()));
}

void
HardwarePage::undo()
{
    if (undoStack.isEmpty() || running())
        return;

    const Change change = undoStack.takeLast();
    open                = false;
    table.parts.restore(change.before);
    for (const OptionBefore &option : change.options) {
        const QByteArray section = option.section.toUtf8();
        const QByteArray key     = option.key.toUtf8();
        if (option.existed)
            config_set_string(section.constData(), key.constData(), option.value.toUtf8().constData());
        else
            config_delete_var(section.constData(), key.constData());
    }
    table.parts.write(table.parts.differing());
    fitted = change.marks;
    save();
    saved.clear();
    emit savedChanged();
    refresh();
}

void
HardwarePage::start()
{
    if (!running()) {
        wantsStart = true;
        emit closeRequested();
        return;
    }

    const QStringList   keys    = table.parts.differing(parts::Apply::Restart);
    const QList<Option> options = waitingOptions;
    machine->restart([this, keys, options] {
        table.parts.write(keys);
        for (const Option &option : options)
            writeOption(option);
    });
    waitingOptions.clear();
    emit pendingChanged();
    refresh();
}

void
HardwarePage::create()
{
    isMade = true;
    save();
    emit machineChanged();
    emit closeRequested();
}

void
HardwarePage::discardPending()
{
    table.parts.forget(table.parts.differing(parts::Apply::Restart));
    waitingOptions.clear();
    emit pendingChanged();
    refresh();
}
