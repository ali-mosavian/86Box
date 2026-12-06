/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What About shows of the app and of its updates. AboutInfo holds
 *          the facts the app was built with; Updates is the interface to
 *          a check for a newer version, which the app implements on its
 *          release feed and the tests on a fake.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_ABOUT_HPP
#define QT_QUICK_ABOUT_HPP

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

/* The facts About shows, as the app was built: the texts around them are the
   window's, so they follow the language */
class AboutInfo : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its facts")

    Q_PROPERTY(QString productName READ productName CONSTANT)
    /* Such as "1.0.2" */
    Q_PROPERTY(QString version READ version CONSTANT)
    /* The build number or name, or nothing for a local build */
    Q_PROPERTY(QString build READ build CONSTANT)
    /* The processor it was built for, such as "x86_64" */
    Q_PROPERTY(QString architecture READ architecture CONSTANT)
    Q_PROPERTY(int bits READ bits CONSTANT)
    Q_PROPERTY(QString gitHash READ gitHash CONSTANT)
    Q_PROPERTY(bool dynarec READ dynarec CONSTANT)
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    Q_PROPERTY(QString documentationUrl READ documentationUrl CONSTANT)
    Q_PROPERTY(QString whatsNewUrl READ whatsNewUrl CONSTANT)
    /* The people the emulator it is built on names, in one line */
    Q_PROPERTY(QString upstreamAuthors READ upstreamAuthors CONSTANT)

public:
    struct Facts {
        QString productName;
        QString version;
        QString build;
        QString architecture;
        int     bits = 64;
        QString gitHash;
        bool    dynarec = false;
        QString documentationUrl;
        QString whatsNewUrl;
        QString upstreamAuthors;
    };

    explicit AboutInfo(const Facts &facts, QObject *parent = nullptr);

    QString productName() const { return facts.productName; }
    QString version() const { return facts.version; }
    QString build() const { return facts.build; }
    QString architecture() const { return facts.architecture; }
    int     bits() const { return facts.bits; }
    QString gitHash() const { return facts.gitHash; }
    bool    dynarec() const { return facts.dynarec; }
    QString qtVersion() const;
    QString documentationUrl() const { return facts.documentationUrl; }
    QString whatsNewUrl() const { return facts.whatsNewUrl; }
    QString upstreamAuthors() const { return facts.upstreamAuthors; }

    /* Puts text on the clipboard, such as the version details */
    Q_INVOKABLE void copy(const QString &text) const;

private:
    Facts facts;
};

/* A check for a newer version: how it stands, and the release it found. It
   keeps what it says; an implementation tells it what happened. */
class Updates : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its updates")

    Q_PROPERTY(State state READ state NOTIFY changed)
    /* The version running, as the releases name versions */
    Q_PROPERTY(QString current READ current CONSTANT)
    /* Whether versions are build numbers rather than releases */
    Q_PROPERTY(bool builds READ builds CONSTANT)
    /* The newest version the check found, and its notes in Markdown */
    Q_PROPERTY(QString latest READ latest NOTIFY changed)
    Q_PROPERTY(QString notes READ notes NOTIFY changed)
    /* Why the last check failed, in words for the user */
    Q_PROPERTY(QString error READ error NOTIFY changed)
    /* Whether the user chose to skip the newest version */
    Q_PROPERTY(bool skipped READ skipped NOTIFY changed)

public:
    enum State {
        /* Not checked yet */
        Idle,
        Checking,
        UpToDate,
        Available,
        Failed,
    };
    Q_ENUM(State)

    explicit Updates(const QString &current, bool builds, QObject *parent = nullptr);

    State   state() const { return now; }
    QString current() const { return running; }
    bool    builds() const { return numbered; }
    QString latest() const { return newest; }
    QString notes() const { return newestNotes; }
    QString error() const { return reason; }
    bool    skipped() const { return skippedNewest; }

    /* Looks for a newer version now */
    Q_INVOKABLE virtual void check() = 0;
    /* Stops reminding of the newest version, until a newer one comes */
    Q_INVOKABLE virtual void skip() = 0;
    /* Takes the user to the newest version */
    Q_INVOKABLE virtual void getUpdate() = 0;

signals:
    void changed();

protected:
    /* Moves to a state: the release found for Available, why for Failed */
    void setState(State state, const QString &latest = {}, const QString &notes = {}, const QString &error = {});
    void setSkipped(bool skipped);

private:
    State   now = Idle;
    QString running;
    bool    numbered = false;
    QString newest;
    QString newestNotes;
    QString reason;
    bool    skippedNewest = false;
};

#endif
