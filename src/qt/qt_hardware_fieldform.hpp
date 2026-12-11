/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          FieldForm, a dialog made of data: a map of values, a function
 *          that draws its fields from them, and one that keeps them. The
 *          Hardware page's drive dialogs and list editors (joystick, port
 *          forwarding, TV stations, FM radio) are ones.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_FIELDFORM_HPP
#define QT_HARDWARE_FIELDFORM_HPP

#include "qt_quick_form.hpp"

#include <QVariantMap>

#include <functional>

class FieldForm : public Form {
    Q_OBJECT

public:
    /* The fields for the values as they are; each field's key names its
       value */
    using Fields = std::function<QList<QVariantMap>(const QVariantMap &values)>;
    /* Keeps the values; returns why it could not, or nothing */
    using Keep = std::function<QString(const QVariantMap &values)>;
    /* What follows from an edit, such as a size from a geometry: may change
       other values */
    using Follow = std::function<void(const QString &key, QVariantMap &values)>;
    /* A button: may change values, or do something */
    using Press = std::function<void(const QString &key, const QString &action, QVariantMap &values)>;
    /* Why the main button cannot be pressed yet, or nothing */
    using Check = std::function<QString(const QVariantMap &values)>;

    FieldForm(const QString &title, const QString &subtitle, const QVariantMap &values, Fields fields, Keep keep, QObject *parent = nullptr);

    void setFollow(Follow follow) { this->follow = std::move(follow); }
    void setPress(Press press) { this->press = std::move(press); }
    void setCheck(Check check);
    /* Offers Defaults, which takes the values back to these */
    void setDefaults(const QVariantMap &defaults);
    using Form::setAcceptText;
    using Form::setBusy;
    using Form::setCancellable;
    using Form::setProgress;
    using Form::setSearchable;
    using Form::setTitle;
    /* Ends work that keep started after setBusy(): with an error the
       dialog stays and says it, else it closes */
    void finish(const QString &error = {});

    const QVariantMap &values() const { return now; }

    void setValue(const QString &key, const QVariant &value) override;
    void act(const QString &key, const QString &action) override;
    void reset() override;
    void accept() override;

    /* Draws the fields again, as after a change from outside */
    void update();

private:
    QVariantMap now;
    QVariantMap defaults;
    Fields      fields;
    Keep        keep;
    Follow      follow;
    Press       press;
    Check       check;
};

#endif
