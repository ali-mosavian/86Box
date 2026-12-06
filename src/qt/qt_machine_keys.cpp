/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The keys a real keyboard sends differently from the rest, and
 *          the keys that type a text.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_keys.hpp"

namespace {

constexpr uint16_t leftCtrl    = 0x1d;
constexpr uint16_t rightCtrl   = 0x11d;
constexpr uint16_t leftAlt     = 0x38;
constexpr uint16_t rightAlt    = 0x138;
constexpr uint16_t sysRq       = 0x54;
constexpr uint16_t printScreen = 0x137;
constexpr uint16_t fakeShift   = 0x12a;
constexpr uint16_t pause       = 0x145;
constexpr uint16_t ctrlBreak   = 0x146;
constexpr uint16_t pausePrefix = 0xe11d;
constexpr uint16_t scrollUpWin = 0x10b;

/* Keys whose make code is a break code: the regular and E0 break codes,
   and the Microsoft keyboards' scroll keys */
bool
sendsBreakAsMake(uint32_t code)
{
    return ((code >= 0x80) && (code <= 0xff)) || (code == scrollUpWin) || ((code >= 0x180) && (code <= 0x1ff));
}

}

void
sendKey(KeyboardPort &port, bool down, uint32_t code, const KeyRules &rules)
{
    if (rules.passThrough) {
        port.input(down, code);
        return;
    }

    if (sendsBreakAsMake(code)) {
        /* Sent as bytes, on the press only */
        if (down && rules.breakCodesAllowed) {
            if (code & 0x100)
                port.send(0xe0);
            port.send(code & 0xff);
        }
        return;
    }

    switch (code) {
        case sysRq:
            /* Alt with Print Screen, as some hosts give it: Alt goes too */
            if (down)
                port.input(down, leftAlt);
            else {
                port.input(down, code);
                code = leftAlt;
            }
            break;

        case rightCtrl:
            if (rules.rightCtrlIsLeftAlt)
                code = leftAlt;
            break;

        case printScreen:
            /* With Alt it is SysRq; on its own a fake Shift goes around it */
            if (port.held(leftAlt) || port.held(rightAlt))
                code = sysRq;
            else if (down)
                port.input(down, fakeShift);
            else {
                port.input(down, code);
                code = fakeShift;
            }
            break;

        case pause:
            /* With Ctrl it is Break; on its own it starts with E1 1D */
            if (port.held(leftCtrl) || port.held(rightCtrl))
                code = ctrlBreak;
            else {
                port.input(down, pausePrefix);
                code &= 0x00ff;
            }
            break;

        default:
            break;
    }

    port.input(down, code);
}

QList<TypedKey>
keysForText(const QString &text)
{
    // clang-format off
    /* The US keyboard's printable characters from the space on, each with
       its key and whether Shift goes with it */
    static const TypedKey printable[] = {
        { 0x39, false }, { 0x02, true },  { 0x28, true },  { 0x04, true },  /*   ! " # */
        { 0x05, true },  { 0x06, true },  { 0x08, true },  { 0x28, false }, /* $ % & ' */
        { 0x0a, true },  { 0x0b, true },  { 0x09, true },  { 0x0d, true },  /* ( ) * + */
        { 0x33, false }, { 0x0c, false }, { 0x34, false }, { 0x35, false }, /* , - . / */
        { 0x0b, false }, { 0x02, false }, { 0x03, false }, { 0x04, false }, /* 0 1 2 3 */
        { 0x05, false }, { 0x06, false }, { 0x07, false }, { 0x08, false }, /* 4 5 6 7 */
        { 0x09, false }, { 0x0a, false }, { 0x27, true },  { 0x27, false }, /* 8 9 : ; */
        { 0x33, true },  { 0x0d, false }, { 0x34, true },  { 0x35, true },  /* < = > ? */
        { 0x03, true },                                                     /* @ */
    };
    /* The letters, a to z */
    static const uint16_t letters[] = {
        0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
        0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c,
    };
    /* [ \ ] ^ _ ` and { | } ~ */
    static const TypedKey brackets[] = {
        { 0x1a, false }, { 0x2b, false }, { 0x1b, false }, { 0x07, true }, { 0x0c, true }, { 0x29, false },
    };
    static const TypedKey braces[] = {
        { 0x1a, true }, { 0x2b, true }, { 0x1b, true }, { 0x29, true },
    };
    // clang-format on
    static constexpr TypedKey enter { 0x1c, false };
    static constexpr TypedKey tab { 0x0f, false };

    QList<TypedKey> keys;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const char16_t c = text.at(i).unicode();
        if (c == u'\r') {
            /* A Windows line end is one Enter */
            if ((i + 1 < text.size()) && (text.at(i + 1) == u'\n'))
                continue;
            keys << enter;
        } else if (c == u'\n')
            keys << enter;
        else if (c == u'\t')
            keys << tab;
        else if ((c >= u' ') && (c <= u'@'))
            keys << printable[c - u' '];
        else if ((c >= u'A') && (c <= u'Z'))
            keys << TypedKey { letters[c - u'A'], true };
        else if ((c >= u'[') && (c <= u'`'))
            keys << brackets[c - u'['];
        else if ((c >= u'a') && (c <= u'z'))
            keys << TypedKey { letters[c - u'a'], false };
        else if ((c >= u'{') && (c <= u'~'))
            keys << braces[c - u'{'];
    }
    return keys;
}
