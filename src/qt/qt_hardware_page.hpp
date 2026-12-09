/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          HardwarePage, the Hardware page over the emulator of this
 *          process: the parts table run through the parts engine. While
 *          the machine is off each change is saved at once; while it
 *          runs, disks and a few parts change at once and the rest wait
 *          for a restart, which a RunningMachine does.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_PAGE_HPP
#define QT_HARDWARE_PAGE_HPP

#include "qt_hardware_table.hpp"
#include "qt_quick_hardware.hpp"

#include <functional>

/* Restarts the running machine for the Hardware page, so the page can be
   opened in a running machine's process without knowing its window */
class RunningMachine {
public:
    virtual ~RunningMachine() = default;

    /* Pauses the machine, runs apply, then resets it and lets it run */
    virtual void restart(const std::function<void()> &apply) = 0;
};

/* The old Settings dialog's sequence: pause, apply, hard reset, save the
   configuration, redraw the screens, run */
class EmulatorRestart final : public RunningMachine {
public:
    /* Called after each restart, as to tell the VM manager */
    explicit EmulatorRestart(std::function<void()> restarted = {});

    void restart(const std::function<void()> &apply) override;

private:
    std::function<void()> restarted;
};

class HardwarePage final : public Hardware, private hardware::Host {
    Q_OBJECT

public:
    /* With no machine the machine is off: changes are saved at once. A
       machine not made yet saves nothing until create(). */
    explicit HardwarePage(RunningMachine *machine = nullptr, QObject *parent = nullptr, bool made = true);
    ~HardwarePage() override;

    QString      machineName() const override;
    bool         running() const override { return machine != nullptr; }
    bool         made() const override { return isMade; }
    QVariantList sections() const override { return table.sections; }
    QStringList  pending() const override;
    QString      lastSaved() const override { return saved; }
    bool         canUndo() const override { return !undoStack.isEmpty(); }

    void         setValue(const QString &key, const QVariant &value) override;
    QVariantList choices(const QString &key, bool all) override;
    Form        *act(const QString &key, const QString &action) override;
    Form        *addFile(const QUrl &file) override;
    void         undo() override;
    void         start() override;
    void         create() override;
    void         discardPending() override;

    /* Machine off: whether Start was pressed, so the caller starts it */
    bool startWanted() const { return wantsStart; }

signals:
    /* A change was saved to the configuration: one done at once on a
       running machine, any on one that is off, or an undo. Restarts tell
       their own. */
    void configurationSaved();

private:
    /* A device option as it was before a change, to undo it */
    struct OptionBefore {
        QString section;
        QString key;
        QString value;
        bool    existed = false;
    };
    struct Option {
        QString              section;
        QString              key;
        hardware::OptionType type;
        QVariant             value;
    };
    struct Change {
        parts::Engine::Snapshot before;
        QList<OptionBefore>     options;
        QString                 what;
        parts::FitMarks         marks;
    };

    /* Host */
    const parts::Draft &draft() const override { return table.parts.draft(); }
    void                set(const QString &key, const QVariant &value) override;
    void                setOption(const QString &section, const QString &key, hardware::OptionType type, const QVariant &value) override;
    QVariant            pendingOption(const QString &section, const QString &key) const override;
    void                setLiveOption(const QString &section, const QString &key, hardware::OptionType type, const QVariant &value) override;
    void                refresh() override;
    void                fail(const QString &message) override;
    QObject            *owner() override { return this; }

    /* Opens a change, or adds to the one open in this turn of the event
       loop, so a dialog's several edits undo as one */
    Change &changing(const QString &what);
    /* Saves or applies what the open change did */
    void commit();
    /* Saves the configuration, once the machine is made */
    void        save();
    static void writeOption(const Option &option);
    Form       *keep(Form *form);

    RunningMachine *machine;
    hardware::Table table;
    QList<Change>   undoStack;
    bool            open = false;
    QList<Option>   waitingOptions;
    QString         saved;
    bool            wantsStart = false;
    bool            isMade     = true;
    /* The parts the last changes moved to fit, marked on their rows */
    parts::FitMarks fitted;
};

#endif
