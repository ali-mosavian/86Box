/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Helpers the Qt UI shares: file dialog filters, the clipboard,
 *          the color scheme, and a machine's identity (its folder's UUID
 *          and network addresses) for telling a moved machine from a copy.
 *
 * Authors: Teemu Korhonen
 *
 *          Copyright 2022 Teemu Korhonen
 */
#ifndef QT_UTIL_HPP
#define QT_UTIL_HPP

#include <QString>
#include <QStringList>

#include <initializer_list>

class QImage;
class QScreen;
class QWidget;
namespace util {
static constexpr auto UUID_MIN_LENGTH = 36;
/* Creates extension list for qt filedialog */
QString DlgFilter(std::initializer_list<QString> extensions, bool last = false);
QString DlgFilter(QStringList extensions, bool last = false);
/* Returns screen the widget is on; for the old renderers, in
   qt_rendererwindow.cpp */
QScreen *screenOfWidget(QWidget *widget);
/* Puts an image on the clipboard, offering PNG ahead of the other formats */
void copyImageToClipboard(const QImage &image);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
/* Qt can switch color schemes on its own from 6.8 on, where the platform supports it */
#    define HAS_COLOR_SCHEME_HINT
/* Applies the configured color scheme */
void applyColorScheme(void);
#endif
QString currentUuid();
QString generateUuid(const QString &path);
void    storeCurrentUuid();
bool    compareUuid();
void    generateNewMacAdresses();
bool    hasConfiguredNICs();
}

#endif
