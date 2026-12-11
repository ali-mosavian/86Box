/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          StaticDevices, a Devices whose rows are given as a list, for
 *          the device gallery and the tests.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_staticdevices.hpp"

StaticDevices::StaticDevices(QObject *parent)
    : Devices(parent)
{
}

void
StaticDevices::setList(const QVariantList &rows)
{
    rowList = rows;
    setRows(rows);
    emit listChanged();
}

void
StaticDevices::setForms(const QVariantMap &forms)
{
    formMap = forms;
    emit formsChanged();
}

void
StaticDevices::invoke(int row, const QString &entry, const QVariantMap &args)
{
    emit invoked(row, entry, args);
}

bool
StaticDevices::insert(int row, const QUrl &file)
{
    if (!accepts(row, file))
        return false;

    emit inserted(row, pathOf(file));
    return true;
}

QVariantMap
StaticDevices::imageForm(int, const QString &entry)
{
    return formMap.value(entry).toMap();
}

void
StaticDevices::makeImage(int row, const QString &entry, const QVariantMap &values)
{
    emit makeAsked(row, entry, values);
}

void
StaticDevices::cancelMaking()
{
    emit cancelAsked();
}

void
StaticDevices::change(int row, const QVariantMap &values)
{
    updateRow(row, values);
}

void
StaticDevices::showStatus(const QString &text)
{
    setStatusText(text);
}

void
StaticDevices::showMaking(bool making, qreal progress, const QString &text)
{
    setMaking(making, progress, text);
}

void
StaticDevices::tell(const QString &text)
{
    emit problem(text);
}

void
StaticDevices::showStart(int row, const QString &filled)
{
    setStart(row, filled);
}
