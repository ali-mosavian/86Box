/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          FieldForm, a dialog made of data: a map of values, a function
 *          that draws its fields from them, and one that keeps them. The
 *          Hardware page's drive dialogs and list editors (joystick, port
 *          forwarding, TV stations, FM radio) are ones.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_fieldform.hpp"

#include "qt_hardware_parts.hpp"
#include "qt_hardware_table.hpp"

FieldForm::FieldForm(const QString &title, const QString &subtitle, const QVariantMap &values, Fields fields, Keep keep, QObject *parent)
    : Form(parent)
    , now(values)
    , fields(std::move(fields))
    , keep(std::move(keep))
{
    setTitle(title, subtitle);
    update();
}

void
FieldForm::setCheck(Check check)
{
    this->check = std::move(check);
    update();
}

void
FieldForm::setDefaults(const QVariantMap &defaults)
{
    this->defaults = defaults;
    setResettable(!defaults.isEmpty());
}

void
FieldForm::update()
{
    QList<QVariantMap> shown = fields(now);
    hardware::inMachineFolder(shown);
    show(shown);
    setProblem(check ? check(now) : QString());
}

void
FieldForm::setValue(const QString &key, const QVariant &value)
{
    now.insert(key, parts::like(value, now.value(key)));
    if (follow)
        follow(key, now);
    update();
}

void
FieldForm::act(const QString &key, const QString &action)
{
    if (press)
        press(key, action, now);
    update();
}

void
FieldForm::reset()
{
    for (auto it = defaults.cbegin(); it != defaults.cend(); ++it)
        now.insert(it.key(), it.value());
    update();
}

void
FieldForm::accept()
{
    if (!acceptable())
        return;
    const QString error = keep ? keep(now) : QString();
    /* Keep started work that finishes later */
    if (busy() && error.isEmpty())
        return;
    finish(error);
}

void
FieldForm::finish(const QString &error)
{
    if (busy())
        setBusy(false);
    if (!error.isEmpty()) {
        setProblem(error);
        emit failed(error);
        return;
    }
    emit finished(true);
}
