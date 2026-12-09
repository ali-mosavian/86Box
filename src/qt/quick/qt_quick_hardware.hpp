/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Hardware, every part of one machine in sections of typed
 *          rows, as the Hardware window shows them. The window only
 *          knows this interface: the app implements it over the
 *          emulator, the tests over fakes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_HARDWARE_HPP
#define QT_QUICK_HARDWARE_HPP

#include "qt_quick_fieldlist.hpp"
#include "qt_quick_form.hpp"

#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

/* A machine's hardware as one page of rows. Each row is a field as a Form
   holds them (see qt_quick_form.hpp), with these besides:

     section    the key of the section it is in
     tag        a short state beside the control, and tagKind: "" (grey),
                "live" (changes at once) or "wait" (after a restart)
     options    the part has options of its own: act(key, "options")
     removable  it can go: act(key, "remove")
     menu       more actions, as maps of key, text and danger
     lazy       its choices are many: ask choices() when the list opens
     drive      a drive: kind ("hdd", "cd", "floppy", "removable")
     waiting    it changes after a restart; help then says from what

   Row kinds a page has beyond a form's: "drive" (a drive with its
   Change… and More buttons), "port" (a port turned on or off, with what is
   plugged into it) and "device" (an added device with its options).

   While the machine is off every change is saved at once. While it runs,
   disks and a few parts change at once; the rest wait for a restart, which
   pending lists. */
class Hardware : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its hardware")

    /* The machine's name, for the way back */
    Q_PROPERTY(QString machineName READ machineName NOTIFY machineChanged)
    Q_PROPERTY(bool running READ running NOTIFY machineChanged)
    /* False for a new machine: nothing is saved, so nothing is made, until
       create() */
    Q_PROPERTY(bool made READ made NOTIFY machineChanged)
    /* The sections in order, as maps of key and label */
    Q_PROPERTY(QVariantList sections READ sections CONSTANT)
    Q_PROPERTY(FieldList *rows READ rows CONSTANT)
    /* What waits for a restart, one line per change */
    Q_PROPERTY(QStringList pending READ pending NOTIFY pendingChanged)
    /* What the last change saved, in words, until the next change: "board.
       2 parts changed to fit"; for a machine not yet made the whole line,
       "Board chosen. 3 parts filled in to fit" */
    Q_PROPERTY(QString lastSaved READ lastSaved NOTIFY savedChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY savedChanged)

public:
    explicit Hardware(QObject *parent = nullptr);

    virtual QString      machineName() const = 0;
    virtual bool         running() const     = 0;
    virtual bool         made() const        = 0;
    virtual QVariantList sections() const    = 0;
    FieldList           *rows() { return &list; }
    virtual QStringList  pending() const   = 0;
    virtual QString      lastSaved() const = 0;
    virtual bool         canUndo() const   = 0;

    /* An edit of a row */
    Q_INVOKABLE virtual void setValue(const QString &key, const QVariant &value) = 0;
    /* A lazy row's choices, as a form's choices; all adds the ones that do
       not fit this machine, with fits false */
    Q_INVOKABLE virtual QVariantList choices(const QString &key, bool all) = 0;
    /* A row's button or menu action: "options", "remove", "change",
       "add", or one the row names. Returns the form of the dialog it
       opens, or null when it is done at once. The form belongs to the
       hardware and goes when it finishes. */
    Q_INVOKABLE virtual Form *act(const QString &key, const QString &action) = 0;
    /* A disk image to add as a hard disk, dropped on Storage, picked in
       Add a drive or given by the Library: the dialog that adds it, filled
       in, as act() gives it; null while the machine runs, and failed
       says why */
    Q_INVOKABLE virtual Form *addFile(const QUrl &file) = 0;
    /* Takes back the last change */
    Q_INVOKABLE virtual void undo() = 0;
    /* Machine off: starts it. Running: restarts it with what waits. */
    Q_INVOKABLE virtual void start() = 0;
    /* A machine not yet made: saves it, which makes it, and closes */
    Q_INVOKABLE virtual void create() = 0;
    /* Running: drops every change that waits for a restart */
    Q_INVOKABLE virtual void discardPending() = 0;

signals:
    void machineChanged();
    void pendingChanged();
    void savedChanged();
    /* Something failed, in words for the user */
    void failed(const QString &message);
    /* The window can close, as after Start */
    void closeRequested();

protected:
    /* Shows the rows as they are now */
    void show(const QList<QVariantMap> &rows) { list.replace(rows); }

private:
    FieldList list;
};

#endif
