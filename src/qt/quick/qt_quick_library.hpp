/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Library, what the Library window needs from the app: the
 *          machines and setups as models, and what it can do with them. QML
 *          knows only this; VMManagerLibrary implements it and the tests
 *          fake it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_LIBRARY_HPP
#define QT_QUICK_LIBRARY_HPP

#include <QAbstractItemModel>
#include <QObject>
#include <QRect>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

/* What the Library's setups model holds: picture is a URL, note says what
   the user needs to bring, suggested marks the one to offer first; hardware
   and checks are as a machine's. Apart from Library, as QML would mix its
   names with those of Library's roles. */
class SetupRoles {
    Q_GADGET

public:
    enum Role {
        Id = Qt::UserRole + 1,
        Name,
        Year,
        Spec,
        Picture,
        Note,
        Suggested,
        Hardware,
        Checks,
    };
    Q_ENUM(Role)
};

/* The machines the Library window lists and the actions it offers on them.
   The window only knows this interface: the app implements it on its machine
   manager, the tests on fake machines. Actions name a machine by its id. */
class Library : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its library")

    /* One row per machine, with the roles below */
    Q_PROPERTY(QAbstractItemModel *machines READ machines CONSTANT)
    /* Whether it is still looking for machines */
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)
    /* Whether remove() moves a machine's folder to the trash, not deleting it */
    Q_PROPERTY(bool removesToTrash READ removesToTrash NOTIFY settingsChanged)
    /* Whether a search is a regular expression, not words */
    Q_PROPERTY(bool regexSearch READ regexSearch NOTIFY settingsChanged)
    /* Whether quitting while machines run asks first */
    Q_PROPERTY(bool asksBeforeQuitting READ asksBeforeQuitting NOTIFY settingsChanged)
    /* The machine picked last, kept for the next time the window opens */
    Q_PROPERTY(QString lastSelectedId READ lastSelectedId WRITE setLastSelectedId NOTIFY lastSelectedIdChanged)
    /* Ready-made machines to start with, one row per setup with the
       SetupRoles roles */
    Q_PROPERTY(QAbstractItemModel *setups READ setups CONSTANT)

public:
    /* What the machines model holds. Problem and notice are those of the
       first failed check. Lists hold maps:
         hardware: { name, value, detail }, one per part, in the order to
                   show; detail optional and shown dim
         drives:   { kind ("hdd", "cd", "floppy", "removable"), name, image,
                     detail, id }, image empty for an empty drive, id the
                     drive's in a running machine's strip, such as
                     "floppy:0", empty for a hard disk
         checks:   { ok, text, problem, notice }, set only when not ok:
                   problem a short word for a list row, notice a sentence
                   naming the machine, for a status line
       parts is a map of each part's value in hardware by a key for code:
       board, processor, memory, graphics, sound, network, input. memorySize
       and diskSize are in bytes, diskSize of every hard disk together.
       folder is the path of the machine's folder, folderName its name.
       picture is the machine's picture, a URL, with pictureTime and
       pictureKind: "taken" by Beigebox itself, "chosen" by the user, or
       "screenshot" when it has none and its newest screenshot stands in;
       empty for none. screenshots is how many screenshots it has, and
       screenshotFiles each of them as { file (a URL), time }, oldest
       first. favourite says whether the user starred it. */
    enum Role {
        Id = Qt::UserRole + 1,
        Name,
        Status,
        LastUsed,
        Spec,
        Problem,
        Notice,
        Picture,
        PictureTime,
        PictureKind,
        Screenshots,
        ScreenshotFiles,
        Notes,
        Hardware,
        Drives,
        Checks,
        Parts,
        MemorySize,
        DiskSize,
        Folder,
        FolderName,
        Favourite,
    };
    Q_ENUM(Role)

    enum MachineState {
        Off,
        Running,
        Paused,
        // Only its Hardware page is open, from the Library
        ChangingHardware,
        // Its window has a dialog open, which takes no commands till closed
        Waiting,
    };
    Q_ENUM(MachineState)

    /* The QML names of the roles: of the machines, of the setups */
    static QHash<int, QByteArray> roleNames();
    static QHash<int, QByteArray> setupRoleNames();

    explicit Library(QObject *parent = nullptr);

    virtual QAbstractItemModel *machines() const                     = 0;
    virtual bool                searching() const                    = 0;
    virtual bool                removesToTrash() const               = 0;
    virtual bool                regexSearch() const                  = 0;
    virtual bool                asksBeforeQuitting() const           = 0;
    virtual QString             lastSelectedId() const               = 0;
    virtual void                setLastSelectedId(const QString &id) = 0;
    virtual QAbstractItemModel *setups() const                       = 0;

    /* The window's place, size and list width, kept while "Remember each
       window's size and place" is on: a map of place (a rect, as when not
       maximised), maximized and listWidth (0 for its own); empty while
       nothing is kept or the setting is off */
    Q_INVOKABLE virtual QVariantMap keptWindow() const = 0;
    /* Keeps them as the window closes while the setting is on; forgets
       them while it is off */
    Q_INVOKABLE virtual void keepWindow(const QRect &place, bool maximized, int listWidth) = 0;

    /* Starts a machine, or shows its window when it runs */
    Q_INVOKABLE virtual void start(const QString &id) = 0;
    /* Opens a machine's hardware; part, the Hardware page's key of one,
       opens it with that part's list open, as a row of the details asks */
    Q_INVOKABLE virtual void editHardware(const QString &id, const QString &part = {}) = 0;
    /* An image file dropped on a machine's Drives: a hard disk image opens
       its Hardware's dialog that adds it, filled in, while the machine is
       off (running, failed says to turn it off); any other goes in its
       drive as Insert an image… puts it */
    Q_INVOKABLE virtual void dropImage(const QString &id, const QUrl &image) = 0;
    /* Puts an image in a machine's drive, by the id its drives give it, or
       in the first that takes it when none is named. A machine that is off
       gets it in its settings; a running one is asked, and its window puts
       it in, or with no image asks for one with the drive's own chooser. */
    Q_INVOKABLE virtual void insertImage(const QString &id, const QString &drive, const QUrl &image) = 0;
    /* On a running machine: pauses it, or resumes it when paused; presses
       its reset button; sends it Ctrl+Alt+Del; turns it off now, which
       its window asks about first as for its own Turn off now */
    Q_INVOKABLE virtual void pauseOrResume(const QString &id)  = 0;
    Q_INVOKABLE virtual void restart(const QString &id)        = 0;
    Q_INVOKABLE virtual void sendCtrlAltDel(const QString &id) = 0;
    Q_INVOKABLE virtual void turnOff(const QString &id)        = 0;
    /* Ends a stuck machine's process at once, which can lose its data; the
       window asks first. Its end is no crash. */
    Q_INVOKABLE virtual void kill(const QString &id) = 0;
    /* Deletes the NVRAM of a machine that is off, so its firmware starts
       from its defaults; the window asks first. Says when it failed. */
    Q_INVOKABLE virtual void wipeNvram(const QString &id) = 0;
    /* Gives a machine a new name to show; an empty one shows its folder's */
    Q_INVOKABLE virtual void rename(const QString &id, const QString &name) = 0;
    /* Deletes a machine and its files; the window asks first */
    Q_INVOKABLE virtual void remove(const QString &id)          = 0;
    Q_INVOKABLE virtual void openFolder(const QString &id)      = 0;
    /* Stars a machine as a favourite, or stops it being one; kept with
       the machine */
    Q_INVOKABLE virtual void setFavourite(const QString &id, bool favourite) = 0;
    Q_INVOKABLE virtual void openScreenshots(const QString &id) = 0;
    /* Opens the folder its printers print into, made if need be */
    Q_INVOKABLE virtual void openPrinterFolder(const QString &id) = 0;
    /* Its picture: keeps the one Beigebox took, so it is not replaced; lets
       Beigebox take it by itself again, from the next start; makes one of
       its screenshots the picture, kept */
    Q_INVOKABLE virtual void keepPicture(const QString &id)                     = 0;
    Q_INVOKABLE virtual void takePictureAgain(const QString &id)                = 0;
    Q_INVOKABLE virtual void usePicture(const QString &id, const QUrl &picture) = 0;
    /* Copies a picture to the clipboard; shows a file in its folder */
    Q_INVOKABLE virtual void copyPicture(const QUrl &picture) = 0;
    Q_INVOKABLE virtual void showFile(const QUrl &file)       = 0;
    /* Brings in the machines in a folder the user picked, and in the
       folders inside it */
    Q_INVOKABLE virtual void importMachines(const QUrl &folder) = 0;
    /* Makes a machine as a plan says, a map of:
         setup:   the id of the setup it starts from
         machine: the id of a machine it copies
         name:    the name to show; empty for defaultName()
         disc:    an install disc for a setup's machine, a file URL: it
                  goes in its first CD-ROM drive, or a floppy image in
                  its first floppy drive
         settings: the text of an 86box.cfg it is made from, as
                   readSettings() understands it
       With neither setup nor machine it is empty, and its hardware opens
       first. With customise, a setup's hardware opens first, and the machine
       is made only when that is saved; a copy's opens once it is made. */
    Q_INVOKABLE virtual void create(const QVariantMap &plan, bool customise) = 0;
    /* What the text of an 86box.cfg gives a machine, as a setup's row has
       it: hardware and checks; empty when it is not such a text */
    Q_INVOKABLE virtual QVariantMap readSettings(const QString &text) const = 0;
    /* The text of a settings file, empty when it can't be read */
    Q_INVOKABLE virtual QString settingsTextOf(const QUrl &file) const = 0;
    /* The name a machine made as a plan says gets when the plan names none:
       the setup's, or the copied machine's with "copy" after it */
    Q_INVOKABLE virtual QString defaultName(const QVariantMap &plan) const = 0;

signals:
    void searchingChanged();
    /* The global settings changed, here or in a machine's window, such as
       whether removing goes to the trash */
    void settingsChanged();
    void lastSelectedIdChanged();
    /* An action made a machine, such as a copy, for the window to select */
    void added(const QString &id);
    /* An action failed, in words for the user */
    void failed(const QString &message);
    /* A running machine asks for the library's window */
    void windowRequested();
};

#endif
