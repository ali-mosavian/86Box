/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Form, a dialog the Qt Quick UI draws from a list of typed
 *          fields: a device's options, a drive's Change… dialog, Add a
 *          drive or a device, and the lists behind Hardware's buttons.
 *          The app implements one per dialog; the tests use fakes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_form.hpp"

#include <QQmlEngine>

Form::Form(QObject *parent)
    : QObject(parent)
    , acceptLabel(tr("Done"))
{
    /* The app keeps its forms, though QML gets them from calls */
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
}

void
Form::act(const QString &, const QString &)
{
}

void
Form::reset()
{
}

void
Form::cancel()
{
    emit finished(false);
}

void
Form::setTitle(const QString &title, const QString &subtitle)
{
    titleText    = title;
    subtitleText = subtitle;
    emit changed();
}

void
Form::setAcceptText(const QString &text)
{
    acceptLabel = text;
    emit changed();
}

void
Form::setProblem(const QString &problem)
{
    if (problemText == problem)
        return;
    problemText = problem;
    emit changed();
}

void
Form::setCancellable(bool cancellable)
{
    canCancel = cancellable;
    emit changed();
}

void
Form::setResettable(bool resettable)
{
    canReset = resettable;
    emit changed();
}

void
Form::setSearchable(bool searchable)
{
    canSearch = searchable;
    emit changed();
}

void
Form::setBusy(bool busy, const QString &title, const QString &text)
{
    working       = busy;
    busyTitleText = title;
    busyLine      = text;
    done          = -1;
    doneText.clear();
    emit busyChanged();
    emit progressChanged();
}

void
Form::setProgress(qreal progress, const QString &text)
{
    done     = progress;
    doneText = text;
    emit progressChanged();
}
