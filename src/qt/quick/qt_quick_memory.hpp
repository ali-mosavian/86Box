/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The memory viewer's C++ side. GuestMemory is the interface to a
 *          machine's memory, which a machine's process implements over the
 *          emulator and the tests over bytes of their own. MemoryView is
 *          the model MemoryWindow shows: a page of rows of sixteen bytes,
 *          what changed since the last refresh, the selection, and a
 *          search through the mapped memory.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MEMORY_HPP
#define QT_QUICK_MEMORY_HPP

#include <QAbstractListModel>
#include <QByteArray>
#include <QList>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

/* A machine's memory, read without side effects: no device sees a read */
class GuestMemory : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("A machine's process gives the viewer its memory")

    Q_PROPERTY(QString machineName READ machineName CONSTANT)
    /* Whether the machine runs, rather than being paused */
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)

public:
    /* What a byte is, as the emulator's debugger classes it */
    enum Class : quint8 {
        /* Nothing answers there */
        Unmapped,
        Ram,
        Rom,
        /* Only a device's handlers could answer, or no page maps it */
        Inaccessible,
        Video,
    };

    enum Space {
        Physical,
        Linear,
    };
    Q_ENUM(Space)

    /* Mapped memory, from start for length bytes */
    struct Range {
        quint32 start  = 0;
        quint64 length = 0;
    };

    using QObject::QObject;

    virtual QString machineName() const = 0;
    virtual bool    running() const     = 0;

    /* Reads length bytes from address into data and their classes into
       classes, or returns false with nothing read when the machine can't
       be read now, as while it resets */
    virtual bool read(Space space, quint32 address, quint32 length, quint8 *data, quint8 *classes) = 0;
    /* The mapped ranges of a space, lowest first; none when it can't be
       read now */
    virtual QList<Range> ranges(Space space) = 0;

    /* Whether a byte of a class has a value to show */
    static bool readable(quint8 kind) { return (kind == Ram) || (kind == Rom) || (kind == Video); }

signals:
    void runningChanged();
};

/* A page of a machine's memory in rows of sixteen bytes, from address on.
   Each row has its address, its bytes as hex and as text, and masks of the
   bytes that changed since the last refresh, that a match covers, and that
   are selected. It refreshes on its own while live and the machine runs. */
class MemoryView : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(GuestMemory *memory READ memory WRITE setMemory NOTIFY memoryChanged)
    Q_PROPERTY(int space READ space WRITE setSpace NOTIFY spaceChanged)
    /* The first row's address */
    Q_PROPERTY(qint64 address READ address NOTIFY addressChanged)
    /* How many rows the page has: as many as the window has room for */
    Q_PROPERTY(int rows READ rows WRITE setRows NOTIFY rowsChanged)
    Q_PROPERTY(bool live READ live WRITE setLive NOTIFY liveChanged)
    /* Refreshes a second while live */
    Q_PROPERTY(int rate READ rate WRITE setRate NOTIFY rateChanged)
    /* Whether the last read found the machine busy, so the page is older */
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

    Q_PROPERTY(qint64 selectionStart READ selectionStart NOTIFY selectionChanged)
    Q_PROPERTY(int selectionLength READ selectionLength NOTIFY selectionChanged)
    /* The selection in words, such as 000B805A · 44h · 68 · "D" */
    Q_PROPERTY(QString selectionInfo READ selectionInfo NOTIFY selectionInfoChanged)

    /* What to find: hex bytes such as "44 17", or text */
    Q_PROPERTY(QString findText READ findText WRITE setFindText NOTIFY findChanged)
    Q_PROPERTY(FindKind findKind READ findKind WRITE setFindKind NOTIFY findChanged)
    /* Whether findText makes bytes to look for */
    Q_PROPERTY(bool findValid READ findValid NOTIFY findChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY matchesChanged)
    /* The matches found, -1 before a search; the current one from 0, -1
       for none */
    Q_PROPERTY(int matchCount READ matchCount NOTIFY matchesChanged)
    Q_PROPERTY(int matchIndex READ matchIndex NOTIFY matchesChanged)
    /* Whether there are more matches than it counts */
    Q_PROPERTY(bool moreMatches READ moreMatches NOTIFY matchesChanged)

public:
    enum Role {
        AddressRole = Qt::UserRole + 1,
        AddressTextRole,
        /* The sixteen bytes as hex, "--" where nothing is mapped and "??"
           where the viewer can't read */
        HexRole,
        TextRole,
        ChangedRole,
        MatchedRole,
        SelectedRole,
    };

    enum FindKind {
        HexBytes,
        Text,
    };
    Q_ENUM(FindKind)

    static constexpr int     bytesPerRow  = 16;
    static constexpr int     matchLimit   = 1000;
    static constexpr quint64 addressSpace = Q_UINT64_C(0x100000000);

    explicit MemoryView(QObject *parent = nullptr);

    int                    rowCount(const QModelIndex &parent = {}) const override;
    QVariant               data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    GuestMemory *memory() const { return guest; }
    void         setMemory(GuestMemory *memory);
    int          space() const { return currentSpace; }
    void         setSpace(int space);
    qint64       address() const { return top; }
    int          rows() const { return pageRows; }
    void         setRows(int rows);
    bool         live() const { return isLive; }
    void         setLive(bool live);
    int          rate() const { return perSecond; }
    void         setRate(int rate);
    bool         busy() const { return wasBusy; }

    qint64  selectionStart() const { return selStart; }
    int     selectionLength() const { return selLength; }
    QString selectionInfo() const;

    QString  findText() const { return wanted; }
    void     setFindText(const QString &text);
    FindKind findKind() const { return kind; }
    void     setFindKind(FindKind kind);
    bool     findValid() const { return !pattern().isEmpty(); }
    bool     searching() const { return scanning; }
    int      matchCount() const { return searched ? int(matches.size()) : -1; }
    int      matchIndex() const { return current; }
    bool     moreMatches() const { return capped; }

    /* An address as the user writes it: hex such as B8000, 000B8000h or
       0xB8000, or segment:offset such as B800:0000. -1 when it isn't one. */
    Q_INVOKABLE qint64 parseAddress(const QString &text) const { return toAddress(text); }
    static qint64      toAddress(const QString &text);
    /* An address as the viewer writes it, such as 000B8000 */
    Q_INVOKABLE QString addressText(qint64 address) const { return textOf(address); }
    static QString      textOf(qint64 address);

    /* Shows the address written and selects its byte; false when it isn't
       an address */
    Q_INVOKABLE bool goTo(const QString &text);
    /* Moves the page by rows, up when negative */
    Q_INVOKABLE void scrollBy(int rows);
    /* Selects a byte, or with extend the bytes from the selection's start
       to it, and keeps it on the page */
    Q_INVOKABLE void select(qint64 address, bool extend = false);
    /* Moves the selection by bytes, a row being sixteen */
    Q_INVOKABLE void moveSelection(int bytes, bool extend = false);
    /* Reads the page again, marking what changed */
    Q_INVOKABLE void refresh();

    /* Goes to the next match, or the previous one; searches first when
       the text changed since the last search */
    Q_INVOKABLE void findNext();
    Q_INVOKABLE void findPrevious();

    /* The selected bytes as hex, sixteen to a line, for the clipboard */
    Q_INVOKABLE QString selectionHex();
    Q_INVOKABLE void    copySelection();
    /* Saves length bytes from from to a file, unreadable ones as FF. An
       empty string when it saved, else why it didn't. */
    Q_INVOKABLE QString saveRange(qint64 from, qint64 length, const QUrl &file);

signals:
    void memoryChanged();
    void spaceChanged();
    void addressChanged();
    void rowsChanged();
    void liveChanged();
    void rateChanged();
    void busyChanged();
    void selectionChanged();
    void selectionInfoChanged();
    void findChanged();
    void matchesChanged();

private:
    void       setTop(qint64 address);
    void       pageChanged();
    void       finishSearch();
    void       show(qint64 address, qint64 length, int context = 0);
    void       setSelection(qint64 start, qint64 length);
    void       restartTimer();
    QByteArray pattern() const;
    void       forgetMatches();
    void       startSearch(bool forward);
    void       searchStep();
    void       goToMatch(int index);
    int        matchMask(qint64 rowAddress) const;
    int        rowMask(qint64 rowAddress, const QByteArray &flags) const;

    QPointer<GuestMemory> guest;
    int                   currentSpace = GuestMemory::Physical;
    qint64                top          = 0;
    int                   pageRows     = 16;
    bool                  isLive       = true;
    int                   perSecond    = 4;
    bool                  wasBusy      = false;
    QTimer                timer;

    /* The page as last read, and which of its bytes changed since the
       read before */
    qint64     pageAddress = -1;
    QByteArray bytes;
    QByteArray classes;
    QByteArray changed;

    /* The selection, and the byte it was started from */
    qint64 selStart  = 0;
    int    selLength = 1;
    qint64 anchor    = 0;

    QString  wanted;
    FindKind kind = HexBytes;
    /* The search: its bytes, where it is in which range, what it found */
    QByteArray                searchedFor;
    QList<GuestMemory::Range> searchRanges;
    int                       searchRange   = 0;
    quint64                   searchAt      = 0;
    bool                      scanning      = false;
    bool                      searched      = false;
    bool                      capped        = false;
    bool                      forwardWanted = true;
    int                       searchRun     = 0;
    QList<quint32>            matches;
    int                       current = -1;
};

#endif
