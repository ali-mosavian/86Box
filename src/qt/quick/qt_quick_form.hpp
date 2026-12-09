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
#ifndef QT_QUICK_FORM_HPP
#define QT_QUICK_FORM_HPP

#include "qt_quick_fieldlist.hpp"

#include <QObject>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

/* A dialog of fields. The dialog draws each field by its kind and gives
   every edit back through setValue(); the form checks it, works out what
   follows from it and updates its fields. A field is a map of:

     key        names it to setValue() and act()
     kind       how it is drawn:
                  choice     a pick list, or a segmented switch when it
                             has two or three short choices
                  segmented  always a segmented switch
                  check      a tick box, with its state in words
                  number     digits only, with min, max and step
                  numbers    several numbers in a row: value and labels
                             are lists
                  size       a number with a unit to pick from units
                  text, hex, mac
                             a plain field; hex ends in "h", mac is three
                             or six pairs of hex digits
                  file       a field and Choose…, which opens with the
                             file kinds of filters; mode "open" (the
                             default), "save" or "folder"; folder is where
                             a relative path is, and where Choose… opens
                             without a path (a list's file cells too)
                  tiles      choices drawn as a grid of cards with icons
                  list       a table of rows: columns name each cell's
                             key, label, kind and choices; value holds the
                             rows as maps; selected is the row picked; a
                             check cell holding "partial" is half ticked; a
                             column's placeholders (by, texts) give a text
                             cell's placeholder by another cell of its row
                  item       a thing to add: label, help, and an Add
                             button, or added with its count
                  button     an action: text is the button's; with
                             choose (a file field's filters, mode and
                             label) it asks for a file first, and the
                             file is its value
                  heading    a section heading over the fields after it
                  note       a line of help; warn makes it a warning
                  fold       a heading that hides the fields whose fold
                             is its key until it is opened
     label, help  what it is, and a line under it or beside it
     value      what it holds now
     text       the value in words, where it is not the value itself
     choices    for choice, segmented and tiles: maps of value, text and
                optionally detail (dim, mono), group (a heading in the
                list), iconName, and fits (false: listed only after
                "Show all", and not to be picked)
     enabled    false greys it out; it shows but takes no edits
     fold       the key of the fold it sits in, if any
     min, max, step, unit, units, placeholder, mono, filters, mode,
     actions    further details by kind; actions are buttons beside the
                field, as maps of key and text, given to act()
     warn       a note or a field that warns
     drop       on the Hardware page, a row a dragged disk image lands
                on, to add it as a hard disk; dropText then says so in
                place of a button, with %1 for the file's name
*/
class Form : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives each dialog its form")

    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString subtitle READ subtitle NOTIFY changed)
    Q_PROPERTY(FieldList *fields READ fields CONSTANT)
    /* The main button's text, such as "Done" or "Create the disk" */
    Q_PROPERTY(QString acceptText READ acceptText NOTIFY changed)
    /* Whether the main button can be pressed, and if not, why not */
    Q_PROPERTY(bool acceptable READ acceptable NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
    /* Whether it offers Cancel, and Defaults, which puts every field back */
    Q_PROPERTY(bool cancellable READ cancellable NOTIFY changed)
    Q_PROPERTY(bool resettable READ resettable NOTIFY changed)
    /* Whether a search field filters its items, as Add a device does */
    Q_PROPERTY(bool searchable READ searchable NOTIFY changed)
    /* A long piece of work it does after accept(), which cannot be
       stopped: while busy the dialog shows only busyTitle, busyText and
       progress (0 to 1, or -1 when not known) */
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString busyTitle READ busyTitle NOTIFY busyChanged)
    Q_PROPERTY(QString busyText READ busyText NOTIFY busyChanged)
    Q_PROPERTY(qreal progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString progressText READ progressText NOTIFY progressChanged)

public:
    explicit Form(QObject *parent = nullptr);

    QString    title() const { return titleText; }
    QString    subtitle() const { return subtitleText; }
    FieldList *fields() { return &list; }
    QString    acceptText() const { return acceptLabel; }
    bool       acceptable() const { return problemText.isEmpty(); }
    QString    problem() const { return problemText; }
    bool       cancellable() const { return canCancel; }
    bool       resettable() const { return canReset; }
    bool       searchable() const { return canSearch; }
    bool       busy() const { return working; }
    QString    busyTitle() const { return busyTitleText; }
    QString    busyText() const { return busyLine; }
    qreal      progress() const { return done; }
    QString    progressText() const { return doneText; }

    /* An edit of a field */
    Q_INVOKABLE virtual void setValue(const QString &key, const QVariant &value) = 0;
    /* A button: one of a field's actions, or a button field */
    Q_INVOKABLE virtual void act(const QString &key, const QString &action);
    /* Defaults: every field back as it comes, staying in the dialog */
    Q_INVOKABLE virtual void reset();
    /* The main button. The form emits finished(true) once it is done,
       at once or after its work. */
    Q_INVOKABLE virtual void accept() = 0;
    /* Cancel, or the dialog closed: nothing is kept */
    Q_INVOKABLE virtual void cancel();

signals:
    void changed();
    void busyChanged();
    void progressChanged();
    /* The dialog can close; accepted says whether what it holds was kept */
    void finished(bool accepted);
    /* Something failed, in words for the user; the dialog stays */
    void failed(const QString &message);

protected:
    void setTitle(const QString &title, const QString &subtitle = {});
    void setAcceptText(const QString &text);
    /* Empty when the main button can be pressed */
    void setProblem(const QString &problem);
    void setCancellable(bool cancellable);
    void setResettable(bool resettable);
    void setSearchable(bool searchable);
    void setBusy(bool busy, const QString &title = {}, const QString &text = {});
    void setProgress(qreal progress, const QString &text = {});
    /* Shows the fields as they are now */
    void show(const QList<QVariantMap> &fields) { list.replace(fields); }

private:
    FieldList list;
    QString   titleText;
    QString   subtitleText;
    QString   acceptLabel;
    QString   problemText;
    bool      canCancel = true;
    bool      canReset  = false;
    bool      canSearch = false;
    bool      working   = false;
    QString   busyTitleText;
    QString   busyLine;
    qreal     done = -1;
    QString   doneText;
};

#endif
