/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Devices, the running machine's drives, ports, lights and
 *          readouts as the device strip shows them: one row per strip
 *          item, each with its menu as data. The app implements it on the
 *          emulator, the gallery and tests on fixed rows.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_DEVICES_HPP
#define QT_QUICK_DEVICES_HPP

#include <QAbstractItemModel>
#include <QObject>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "qt_quick_sound.hpp"

class DeviceRows;

/* The running machine's devices. The strip only knows this interface. It
   keeps the rows; an implementation sets them and acts on what the user
   picks. Rows are maps keyed by the roles' names:

     id        stable name for code, such as "floppy:0"
     kind      what it is, such as "floppy", "cd", "network"
     place     where it goes in the strip, a Places value
     label     the strip's short name: "A:", "IDE", "Card 1:", "Num"
     title     its name in lists and headers: "A: Floppy", "Network 1"
     image     what is in it, shown after the label: "DISK2.IMG"
     detail    a longer line for the device list: "win98.vhd · 8 GB"
     iconName  an icon of Beigebox.Ui
     light     a Lights value; mark a Marks value; lit for key lights
     status    the light's word: "Reading", "Empty", "Connected"
     tip       a sentence for the tooltip and screen readers
     menu      its menu entries, below
     opens     what a click does, an Openings value
     accepts   name patterns of the images it takes, such as "*.img"
     dumps     those of them it reads only as a plain dump of a disk's
               sectors, such as "*.bin" on a floppy drive, or as an
               archive made into a disk; a file dropped on no drive in
               particular goes first to a drive whose own image it is
     diskSet   a drive's set of disks, such as six setup floppies, or
               empty: { name, at, hasNext, disks [{ text, file, state }] },
               state "done", "in" (in the drive), "next" or ""

   A menu entry is a map:
     id        what invoke() is called with
     kind      action (the default), check, radio, submenu, separator,
               section, header, history or choice
     text, subtext, detail, iconName, hint, mono, danger
     enabled   false greys it; checked for check and radio
     entries   a submenu's entries
     items     a history's images, { text, file }, newest first; picking
               one invokes the entry with { file }
     choices, current
               a choice's words and the current one; picking one invokes
               the entry with { index }
     ask       what to ask before invoking: "open" or "save" a file (args
               { file }, with filters), a "folder" ({ file }), an "image"
               to make (imageForm and makeImage), or "confirm" (confirm
               is the question)

   The strip also invokes, on a drive: diskSet with { files } to make a
   set of several dropped images and put the first in, nextDisk, setDisk
   with { disk } and addImages with { files }.

   imageForm gives the new image dialog as data: { title, text, action,
   fields }, each field { id, kind (name, pick, segmented, number, check,
   text), label, value, options [{ text, value }], help, suffix, min, max,
   enabledWhen { field, value } }. */
class Devices : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its devices")

    /* One row per strip item, in the strip's order, with the roles below */
    Q_PROPERTY(QAbstractItemModel *rows READ rows CONSTANT)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    /* Set while the strip is shown: lights are only followed then */
    Q_PROPERTY(bool watching READ watching WRITE setWatching NOTIFY watchingChanged)
    /* A line the machine sends, such as a POST code; empty for none */
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    /* The machine's sound: mute, mixer and MIDI */
    Q_PROPERTY(Sound *sound READ sound WRITE setSound NOTIFY soundChanged)
    /* An image being made, how far it is from 0 to 1 or -1, and in words */
    Q_PROPERTY(bool making READ making NOTIFY makingChanged)
    Q_PROPERTY(qreal makingProgress READ makingProgress NOTIFY makingChanged)
    Q_PROPERTY(QString makingText READ makingText NOTIFY makingChanged)
    /* With nothing to start from, the row of the drive offered for an
       install disc; -1 when there is something, or nowhere to put one */
    Q_PROPERTY(int startRow READ startRow NOTIFY startChanged)
    /* The drive the machine restarted by itself to start from, such as
       "CD:", until that drive is emptied; empty for none */
    Q_PROPERTY(QString restartedFrom READ restartedFrom NOTIFY startChanged)

public:
    enum Role {
        Id = Qt::UserRole + 1,
        Kind,
        Place,
        Label,
        Title,
        Image,
        Detail,
        IconName,
        Light,
        Mark,
        Lit,
        Status,
        Tip,
        Menu,
        Opens,
        Accepts,
        Dumps,
        DiskSet,
    };
    Q_ENUM(Role)

    /* The strip's groups, left to right */
    enum Places {
        Drive,
        Disk,
        Port,
        Board,
        Network,
        Audio,
        Keyboard,
        Cpu,
        Screen,
    };
    Q_ENUM(Places)

    enum Lights {
        NoLight,
        Empty,
        Idle,
        Reading,
        Writing,
        Active,
    };
    Q_ENUM(Lights)

    /* An icon beside the light that says more */
    enum Marks {
        NoMark,
        WriteProtected,
        Playing,
        Paused,
        Recording,
        Unplugged,
        Muted,
        Asleep,
        Forced,
        /* Its sound is off for now, as during fast forward: the icon greys */
        Silenced,
    };
    Q_ENUM(Marks)

    enum Openings {
        /* A click opens its menu */
        ByMenu,
        /* A click opens the sound panel */
        BySound,
        /* A click invokes its menu's first entry; right-click opens the menu */
        ByFirstEntry,
        /* A click opens its disk set; right-click opens the menu */
        BySet,
    };
    Q_ENUM(Openings)

    static QHash<int, QByteArray> roleNames();

    explicit Devices(QObject *parent = nullptr);
    ~Devices() override;

    QAbstractItemModel *rows() const;
    int                 count() const;
    bool                watching() const { return watched; }
    void                setWatching(bool watching);
    QString             statusText() const { return status; }
    Sound              *sound() const { return mixer; }
    void                setSound(Sound *sound);
    bool                making() const { return busy; }
    qreal               makingProgress() const { return fraction; }
    QString             makingText() const { return progressText; }
    int                 startRow() const { return start; }
    QString             restartedFrom() const { return restarted; }

    /* A row as a map of its roles' names, with every role set */
    Q_INVOKABLE QVariantMap row(int index) const;
    Q_INVOKABLE int         find(const QString &id) const;
    /* Whether a row takes a file, by its name and the row's patterns */
    Q_INVOKABLE bool accepts(int row, const QUrl &file) const;
    /* The row a file dropped on no drive in particular goes to, or -1: a
       drive whose own image it is, full or not, before one that reads it
       only as a dump; of those, an empty one first, then the first */
    Q_INVOKABLE int driveFor(const QUrl &file) const;

    /* Does a menu entry of a row, with what was asked for it */
    Q_INVOKABLE virtual void invoke(int row, const QString &entry, const QVariantMap &args = {}) = 0;
    /* The folder the image chooser starts in, as Preferences say; empty
       for the chooser's own choice */
    Q_INVOKABLE virtual QString imageFolder() const { return {}; }
    /* Puts a dropped file in a row's drive; false when it does not fit */
    Q_INVOKABLE virtual bool insert(int row, const QUrl &file) = 0;
    /* The new image dialog of an entry with ask "image" */
    Q_INVOKABLE virtual QVariantMap imageForm(int row, const QString &entry) = 0;
    /* Makes the image the dialog filled in and puts it in the drive; made
       says when it is done */
    Q_INVOKABLE virtual void makeImage(int row, const QString &entry, const QVariantMap &values) = 0;
    Q_INVOKABLE virtual void cancelMaking()                                                      = 0;

    /* A local path from a file argument: a URL or a path */
    static QString pathOf(const QVariant &file);

signals:
    void countChanged();
    void watchingChanged();
    void statusTextChanged();
    void soundChanged();
    void makingChanged();
    void startChanged();
    /* An image went in where there was nothing to start from: the machine
       restarts once, by itself, to start from it */
    void restartWanted();
    /* An image was made and inserted, or making it failed or was cancelled */
    void made(bool ok);
    /* The image to make is already there, named name: makeImage again with
       replace true in values makes it over the old one */
    void imageExists(const QString &name);
    /* Something the user should read, such as why an image did not go in */
    void problem(const QString &text);
    /* The user wants to change a part in Hardware, at the Hardware page's
       section for it, such as "storage" or "network" */
    void hardwareWanted(const QString &section);

protected:
    /* Sets every row. Rows with the same ids in the same order are updated
       in place; otherwise the list is rebuilt. */
    void setRows(const QVariantList &rows);
    /* Changes some roles of one row, such as its light */
    void updateRow(int row, const QVariantMap &values);
    void setStatusText(const QString &text);
    void setMaking(bool making, qreal progress = -1, const QString &text = {});
    /* Sets the row offered for an install disc, -1 for none, and the label
       of the first drive that holds something to start from, or empty */
    void setStart(int row, const QString &filled);
    /* Called when watching changes, to start or stop following lights */
    virtual void watchingSet(bool watching);

private:
    DeviceRows *list;
    Sound      *mixer    = nullptr;
    bool        watched  = false;
    bool        busy     = false;
    qreal       fraction = -1;
    QString     status;
    QString     progressText;
    int         start = -1;
    QString     restarted;
};

#endif
