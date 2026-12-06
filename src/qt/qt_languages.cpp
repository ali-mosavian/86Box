/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The languages the UI comes in, their translations and the font
 *          Windows uses for them. See qt_languages.hpp.
 *
 * Authors: Joakim L. Gilje <jgilje@jgilje.net>
 *          Cacodemon345
 *          Ali Mosavian
 *
 *          Copyright 2021 Joakim L. Gilje
 *          Copyright 2021-2022 Cacodemon345
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_languages.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QLibraryInfo>
#include <QLocale>
#include <QStringList>
#include <QTranslator>

#include <iterator>

#ifdef Q_OS_WINDOWS
#    include <QSysInfo>
#    include <QVersionNumber>
#    define WIN32_LEAN_AND_MEAN
#    include <windows.h>
#endif

extern "C" {
#include <86box/86box.h>
}

namespace {

/* The language codes by the configuration's language id; the names are
   in the Preferences table */
const char *const codes[] = {
    "system",
    "ca-ES",
    "cs-CZ",
    "de-DE",
    "el-GR",
    "en-GB",
    "en-US",
    "es-ES",
    "fi-FI",
    "fr-FR",
    "hr-HR",
    "it-IT",
    "ja-JP",
    "ko-KR",
    "nb-NO",
    "nl-NL",
    "pl-PL",
    "pt-BR",
    "pt-PT",
    "ru-RU",
    "ro-RO",
    "sk-SK",
    "sl-SI",
    "sv-SE",
    "tr-TR",
    "uk-UA",
    "vi-VN",
    "zh-CN",
    "zh-TW",
};
constexpr int count = int(std::size(codes));

/* The UI's translations: their texts have no context */
class UiTranslator final : public QTranslator {
public:
    using QTranslator::QTranslator;

    QString translate(const char *, const char *sourceText, const char *disambiguation = nullptr, int n = -1) const override
    {
        return QTranslator::translate("", sourceText, disambiguation, n);
    }
};

QTranslator *uiTranslator = nullptr;
QTranslator *qtTranslator = nullptr;
bool         loaded       = false;

void
remove(QTranslator *&translator)
{
    if (!translator)
        return;
    QCoreApplication::removeTranslator(translator);
    delete translator;
    translator = nullptr;
}

/* Qt's own translations by a name such as qtbase_de_DE, or by its language
   alone: the system's, then those built in, then those next to the program */
bool
loadQtTranslations(QTranslator *translator, const QString &name)
{
    const QString     language = name.left(name.indexOf('_'));
    const QStringList folders  = { QLibraryInfo::path(QLibraryInfo::TranslationsPath), QStringLiteral(":/"),
                                   QCoreApplication::applicationDirPath() + QStringLiteral("/./translations/") };
    for (const QString &folder : folders)
        if (translator->load(name, folder) || translator->load(language, folder))
            return true;
    return false;
}

/* Installs the UI's translation of a language and Qt's */
void
install(const QString &code, QObject *parent)
{
    uiTranslator = new UiTranslator(parent);
    if (uiTranslator->load(QStringLiteral("86box_") + code, QStringLiteral(":/")))
        qDebug() << "Translations loaded.";
    QCoreApplication::installTranslator(uiTranslator);

    /* First qtbase, then the legacy qt_* translations */
    const QString qtCode = QString(code).replace('-', '_');
    qtTranslator         = new QTranslator(parent);
    if (!loadQtTranslations(qtTranslator, QStringLiteral("qtbase_") + qtCode) && !loadQtTranslations(qtTranslator, QStringLiteral("qt_") + qtCode))
        qDebug() << "Failed to find Qt translations!";
    if (QCoreApplication::installTranslator(qtTranslator))
        qDebug() << "Qt translations loaded.";
}

/* The first of the system's languages the UI comes in, or nothing */
QString
systemLanguage()
{
    QTranslator probe;
    for (const QString &language : QLocale::system().uiLanguages())
        if (probe.load(QStringLiteral("86box_") + language, QStringLiteral(":/")))
            return language;
    return {};
}

}

namespace Languages {

int
codeToId(const QString &code)
{
    for (int i = 0; i < count; i++)
        if (code == QLatin1String(codes[i]))
            return i;
    return 0;
}

QString
idToCode(int id)
{
    return ((id <= 0) || (id >= count)) ? QStringLiteral("system") : QString::fromLatin1(codes[id]);
}

void
loadTranslators(QObject *parent)
{
    remove(uiTranslator);
    remove(qtTranslator);

    if ((lang_id > 0) && (lang_id < count))
        install(QString::fromLatin1(codes[lang_id]), parent);
    else if (const QString language = systemLanguage(); !language.isEmpty())
        install(language, parent);
    loaded = true;
}

bool
translationsLoaded()
{
    return loaded;
}

#ifdef Q_OS_WINDOWS
QFont
uiFont()
{
    /* Windows' default fonts for these languages look poor */
    const QString code = idToCode(lang_id);
    if (code == QLatin1String("ja-JP"))
        return QFont((QVersionNumber::fromString(QSysInfo::kernelVersion()).majorVersion() >= 10) ? "Yu Gothic UI" : "Meiryo UI", 9);
    if (code == QLatin1String("ko-KR"))
        return QFont("Malgun Gothic", 9);
    if (code == QLatin1String("zh-CN"))
        return QFont("Microsoft YaHei", 9);
    if (code == QLatin1String("zh-TW"))
        return QFont("Microsoft JhengHei", 9);

    /* The message font, which most of Windows uses, scaled by the primary
       monitor's DPI; Segoe UI should Windows not say */
    HDC hdc       = GetDC(NULL);
    int systemDpi = GetDeviceCaps(hdc, LOGPIXELSY);
    ReleaseDC(NULL, hdc);

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize            = sizeof(ncm);
    if (!SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0))
        return QFont("Segoe UI", 9);

    /* Windows takes -MulDiv(points, dpi, 72) pixels; this undoes it */
    return QFont(QString::fromWCharArray(ncm.lfMessageFont.lfFaceName), -MulDiv(ncm.lfMessageFont.lfHeight, 72, systemDpi));
}
#endif

}
