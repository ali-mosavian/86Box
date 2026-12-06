/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Message and Messages, what the emulator tells and asks the user:
 *          errors, questions and waits, one shown at a time. The app posts
 *          them from any thread; the machine's window, or a small window
 *          of their own before it opens, shows them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MESSAGES_HPP
#define QT_QUICK_MESSAGES_HPP

#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>

/* One answer to a message */
struct MessageChoice {
    QString text;
    /* A choice beside the others rather than an answer, such as "Change
       hardware…": shown without a box */
    bool quiet = false;
    /* It loses work, such as "Turn off now" */
    bool danger = false;
    /* What choosing it sets going, on the thread that asked, before ask()
       returns, such as starting the machine again */
    std::function<void()> then;
};

/* What a message says and offers. A message with no choices gets an OK. */
struct MessageContent {
    enum Kind {
        Info,
        Warning,
        Error,
        /* The machine has stopped */
        Fatal,
        Question,
        /* Something the user waits for, with no answer */
        Wait,
    };

    Kind    kind = Info;
    QString title;
    QString text;
    /* A list under the text, such as the parts a machine can't have */
    QStringList items;
    /* A paragraph after the list */
    QString note;
    /* The emulator's own words, folded away */
    QString              details;
    QList<MessageChoice> choices;
    /* The safe answer, which Enter gives; the main button */
    int defaultChoice = 0;
    /* The answer Escape gives, or -1 when Escape gives none */
    int escapeChoice = 0;
};

class Message : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app posts the messages")

    Q_PROPERTY(Kind kind READ kind CONSTANT)
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QString text READ text CONSTANT)
    Q_PROPERTY(QStringList items READ items CONSTANT)
    Q_PROPERTY(QString note READ note CONSTANT)
    Q_PROPERTY(QString details READ details CONSTANT)
    /* { text, quiet, danger } for each answer, in the order shown */
    Q_PROPERTY(QVariantList choices READ choiceList CONSTANT)
    Q_PROPERTY(int defaultChoice READ defaultChoice CONSTANT)
    Q_PROPERTY(int escapeChoice READ escapeChoice CONSTANT)
    /* For a wait: how far it is, from 0 to 1, or -1 when not known */
    Q_PROPERTY(qreal progress READ progress NOTIFY progressChanged)
    /* For a wait: how far in words, such as "3.2 of 8 GB" */
    Q_PROPERTY(QString progressText READ progressText NOTIFY progressChanged)
    /* For a wait: how long is left, such as "About a minute left" */
    Q_PROPERTY(QString timeLeft READ timeLeft NOTIFY progressChanged)

public:
    enum Kind {
        Info     = MessageContent::Info,
        Warning  = MessageContent::Warning,
        Error    = MessageContent::Error,
        Fatal    = MessageContent::Fatal,
        Question = MessageContent::Question,
        Wait     = MessageContent::Wait,
    };
    Q_ENUM(Kind)

    explicit Message(const MessageContent &content, QObject *parent = nullptr);

    Kind         kind() const { return Kind(content.kind); }
    QString      title() const { return content.title; }
    QString      text() const { return content.text; }
    QStringList  items() const { return content.items; }
    QString      note() const { return content.note; }
    QString      details() const { return content.details; }
    QVariantList choiceList() const;
    int          defaultChoice() const { return content.defaultChoice; }
    int          escapeChoice() const { return content.escapeChoice; }
    qreal        progress() const { return fraction; }
    QString      progressText() const { return progressWords; }
    QString      timeLeft() const { return leftWords; }
    /* The answer, or -1 while there is none */
    int answer() const { return chosen; }

    void setProgress(qreal progress, const QString &text, const QString &timeLeft = {});

    /* The user answered; a second answer is ignored */
    Q_INVOKABLE void choose(int choice);

signals:
    void progressChanged();
    void answered(int choice);

private:
    MessageContent content;
    qreal          fraction = -1;
    QString        progressWords;
    QString        leftWords;
    int            chosen = -1;
};

/* The messages waiting to be shown, the first one shown. Lives on the GUI
   thread; ask() and post() take content from any thread. */
class Messages : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its messages")

    /* The message to show, or null */
    Q_PROPERTY(Message *current READ current NOTIFY currentChanged)

public:
    explicit Messages(QObject *parent = nullptr);
    ~Messages() override;

    Message *current() const;

    /* Shows a message and waits for its answer, from any thread; on the GUI
       thread events go on meanwhile. Runs the choice's then, and returns the
       choice; a message still open when the messages go gets its Escape
       answer, else its default. */
    int ask(const MessageContent &content);
    /* Shows a message without waiting, from any thread */
    void post(const MessageContent &content);
    /* Shows a message on the GUI thread and gives it, for a wait to follow
       and take down */
    Message *show(const MessageContent &content);
    /* Takes a message down unanswered, such as a finished wait */
    void dismiss(Message *message);

    /* Puts text on the clipboard, such as a message's details */
    Q_INVOKABLE void copy(const QString &text) const;

signals:
    void currentChanged();

private:
    int  answerOf(const MessageContent &content);
    void add(Message *message);
    void remove(Message *message);

    QList<QPointer<Message>> queue;
};

#endif
