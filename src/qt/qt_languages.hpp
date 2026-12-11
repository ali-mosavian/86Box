/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The languages the UI comes in: the configuration's language
 *          ids, the translations installed for the chosen one, and the
 *          font Windows uses for it. qt_platform answers the emulator's
 *          language hooks through it; qt_main and qt_quick install the
 *          translations.
 *
 * Authors: Joakim L. Gilje <jgilje@jgilje.net>
 *          Cacodemon345
 *          Ali Mosavian
 *
 *          Copyright 2021 Joakim L. Gilje
 *          Copyright 2021-2022 Cacodemon345
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_LANGUAGES_HPP
#define QT_LANGUAGES_HPP

#include <QString>

#ifdef Q_OS_WINDOWS
#    include <QFont>
#endif

class QObject;

namespace Languages {

/* The configuration's language id of a code such as "de-DE"; 0, the
   system's language, for one the UI does not come in */
int codeToId(const QString &code);
/* The code of a language id, "system" for the system's language */
QString idToCode(int id);

/* Installs the translations of the configured language, or of the first
   of the system's languages the UI comes in, for the UI and for Qt's own
   texts, in place of those installed before */
void loadTranslators(QObject *parent = nullptr);
/* Whether loadTranslators has run */
bool translationsLoaded();

/* The platform's messages (plat_get_string) again, in the language now
   installed; qt_platform has them */
void reloadStrings();

#ifdef Q_OS_WINDOWS
/* Windows' own message font, or a better one for an East Asian language
   that is not the system's */
QFont uiFont();
#endif

}

#endif
