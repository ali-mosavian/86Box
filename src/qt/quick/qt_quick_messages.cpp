/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Message and Messages: the queue of what the emulator tells and
 *          asks, and the waiting for answers across threads.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_messages.hpp"

#include <QClipboard>
#include <QEventLoop>
#include <QGuiApplication>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QSemaphore>
#include <QThread>
#include <QVariantMap>

#include <iterator>
#include <memory>

namespace {

/* The answer a message gets when nobody gives one */
int
fallbackAnswer(const MessageContent &content)
{
    return content.escapeChoice >= 0 ? content.escapeChoice : content.defaultChoice;
}

/* What a message without a title of its own is titled, by its kind */
constexpr const char *standardTitles[] = {
    QT_TRANSLATE_NOOP("Message", "Something to know"),
    QT_TRANSLATE_NOOP("Message", "Something may not work as it should"),
    QT_TRANSLATE_NOOP("Message", "Something went wrong"),
    QT_TRANSLATE_NOOP("Message", "The machine had to stop"),
    QT_TRANSLATE_NOOP("Message", "Something to decide"),
    QT_TRANSLATE_NOOP("Message", "Please wait"),
};
static_assert(std::size(standardTitles) == MessageContent::Wait + 1, "Each kind of message has a title");

/* A thread waiting for an answer */
struct Waiter {
    QSemaphore done;
    int        answer = -1;
};

/* The threads waiting, for each Messages: they get their answers even when
   the messages go before the question is shown */
struct Waiting {
    QMutex                                                  lock;
    QHash<const Messages *, QList<std::shared_ptr<Waiter>>> waiters;
};

Waiting &
waiting()
{
    static Waiting instance;
    return instance;
}

void
release(const std::shared_ptr<Waiter> &waiter, int answer)
{
    waiter->answer = answer;
    waiter->done.release();
}

/* Gives a waiting thread its answer, once */
void
finish(const Messages *messages, const std::shared_ptr<Waiter> &waiter, int answer)
{
    {
        QMutexLocker locked(&waiting().lock);
        if (!waiting().waiters[messages].removeOne(waiter))
            return;
    }
    release(waiter, answer);
}

}

Message::Message(const MessageContent &message, QObject *parent)
    : QObject(parent)
    , content(message)
{
    if (content.title.isEmpty())
        content.title = tr(standardTitles[content.kind]);
    if (content.choices.isEmpty() && content.kind != MessageContent::Wait) {
        content.choices       = { { tr("OK") } };
        content.defaultChoice = 0;
        content.escapeChoice  = 0;
    }
}

QVariantList
Message::choiceList() const
{
    QVariantList list;
    for (const MessageChoice &choice : content.choices)
        list << QVariantMap {
            { QStringLiteral("text"),   choice.text   },
            { QStringLiteral("quiet"),  choice.quiet  },
            { QStringLiteral("danger"), choice.danger }
        };
    return list;
}

void
Message::setProgress(qreal progress, const QString &text, const QString &timeLeft)
{
    if (fraction == progress && progressWords == text && leftWords == timeLeft)
        return;
    fraction      = progress;
    progressWords = text;
    leftWords     = timeLeft;
    emit progressChanged();
}

void
Message::choose(int choice)
{
    if (chosen >= 0 || choice < 0 || choice >= content.choices.size())
        return;
    chosen = choice;
    emit answered(choice);
}

Messages::Messages(QObject *parent)
    : QObject(parent)
{
}

Messages::~Messages()
{
    /* Threads still waiting get the answer nobody gave */
    QList<std::shared_ptr<Waiter>> left;
    {
        QMutexLocker locked(&waiting().lock);
        left = waiting().waiters.take(this);
    }
    for (const auto &waiter : left)
        release(waiter, -1);
}

Message *
Messages::current() const
{
    return queue.isEmpty() ? nullptr : queue.first().data();
}

int
Messages::ask(const MessageContent &content)
{
    const int answer = answerOf(content);
    if (answer >= 0 && answer < content.choices.size() && content.choices.at(answer).then)
        content.choices.at(answer).then();
    return answer;
}

int
Messages::answerOf(const MessageContent &content)
{
    const int fallback = fallbackAnswer(content);

    if (QThread::currentThread() == thread()) {
        Message   *message = show(content);
        int        answer  = -1;
        QEventLoop loop;
        connect(message, &Message::answered, &loop, [&loop, &answer](int choice) {
            answer = choice;
            loop.quit();
        });
        connect(message, &QObject::destroyed, &loop, &QEventLoop::quit);
        loop.exec();
        return answer >= 0 ? answer : fallback;
    }

    auto waiter = std::make_shared<Waiter>();
    {
        QMutexLocker locked(&waiting().lock);
        waiting().waiters[this] << waiter;
    }
    QMetaObject::invokeMethod(
        this,
        [this, content, waiter] {
            Message *message = show(content);
            connect(message, &Message::answered, this, [this, waiter](int choice) { finish(this, waiter, choice); });
            connect(message, &QObject::destroyed, this, [this, waiter] { finish(this, waiter, -1); });
        },
        Qt::QueuedConnection);
    waiter->done.acquire();
    return waiter->answer >= 0 ? waiter->answer : fallback;
}

void
Messages::post(const MessageContent &content)
{
    if (QThread::currentThread() == thread())
        show(content);
    else
        QMetaObject::invokeMethod(this, [this, content] { show(content); }, Qt::QueuedConnection);
}

Message *
Messages::show(const MessageContent &content)
{
    auto *message = new Message(content, this);
    connect(message, &Message::answered, this, [this, message] { remove(message); });
    add(message);
    return message;
}

void
Messages::dismiss(Message *message)
{
    remove(message);
}

void
Messages::copy(const QString &text) const
{
    QGuiApplication::clipboard()->setText(text);
}

void
Messages::add(Message *message)
{
    queue << message;
    if (queue.size() == 1)
        emit currentChanged();
}

void
Messages::remove(Message *message)
{
    const qsizetype at = queue.indexOf(message);
    if (at < 0)
        return;
    queue.removeAt(at);
    message->deleteLater();
    if (at == 0)
        emit currentChanged();
}
