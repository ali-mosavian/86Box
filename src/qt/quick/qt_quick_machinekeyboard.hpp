/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineKeyboard, part of the running Machine: how the keys
 *          reach the guest, and the key combinations and text the user can
 *          send it. The app implements it over the emulator; the tests on
 *          a fake.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MACHINEKEYBOARD_HPP
#define QT_QUICK_MACHINEKEYBOARD_HPP

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class MachineKeyboard : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The machine gives its keyboard")

    /* Whether the guest has the keys only while the mouse is captured */
    Q_PROPERTY(bool needsCapture READ needsCapture WRITE setNeedsCapture NOTIFY optionsChanged)
    Q_PROPERTY(bool rightCtrlIsLeftAlt READ rightCtrlIsLeftAlt WRITE setRightCtrlIsLeftAlt NOTIFY optionsChanged)
    /* The key combinations the user can send: { name, text } */
    Q_PROPERTY(QVariantList combinations READ combinations CONSTANT)

public:
    explicit MachineKeyboard(QObject *parent = nullptr);

    virtual bool needsCapture() const           = 0;
    virtual void setNeedsCapture(bool need)     = 0;
    virtual bool rightCtrlIsLeftAlt() const     = 0;
    virtual void setRightCtrlIsLeftAlt(bool on) = 0;
    QVariantList combinations() const;

    /* Sends a combination by its name in combinations */
    Q_INVOKABLE virtual void send(const QString &name) = 0;
    /* Types the clipboard's text into the machine, key by key */
    Q_INVOKABLE virtual void typeClipboard() = 0;

signals:
    void optionsChanged();
};

#endif
