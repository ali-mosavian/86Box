/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of FramePolicy, which says whether a window's own top bar
 *          is its title bar: by the Window frame choice, on each system and
 *          desktop.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_framepolicy.hpp"

#include <gtest/gtest.h>

using FramePolicy::Choice;
using FramePolicy::Desktop;
using Host::System;

namespace {

Desktop
desktop(const char *buttonLayout, bool highContrast)
{
    Desktop made;
    made.buttonLayout = QString::fromLatin1(buttonLayout);
    made.highContrast = highContrast;
    return made;
}

const Desktop plain        = desktop(":minimize,maximize,close", false);
const Desktop gnome        = desktop("appmenu:close", false);
const Desktop highContrast = desktop(":minimize,maximize,close", true);
}

/* Automatic merges on the Mac, as an app with a toolbar does */
TEST(FramePolicy, AutomaticMergesOnTheMac)
{
    EXPECT_TRUE(FramePolicy::merged(Choice::Automatic, System::MacOS, plain, true));
}

/* On Windows, but for high contrast, whose colours only the system's title
   bar takes */
TEST(FramePolicy, AutomaticMergesOnWindowsButInHighContrast)
{
    EXPECT_TRUE(FramePolicy::merged(Choice::Automatic, System::Windows, plain, true));
    EXPECT_FALSE(FramePolicy::merged(Choice::Automatic, System::Windows, highContrast, true));
}

/* Elsewhere on every desktop, whether or not its window manager draws
   frames: KDE Plasma's, Xfce's and the rest look as GNOME's do */
TEST(FramePolicy, AutomaticMergesOnEveryOtherDesktop)
{
    EXPECT_TRUE(FramePolicy::merged(Choice::Automatic, System::Other, gnome, true));
    EXPECT_TRUE(FramePolicy::merged(Choice::Automatic, System::Other, plain, true));
}

/* System never merges; Merged merges wherever the system can */
TEST(FramePolicy, TheUsersChoiceWins)
{
    for (const System system : { System::MacOS, System::Windows, System::Other }) {
        for (const Desktop &desktop : { plain, gnome, highContrast }) {
            EXPECT_FALSE(FramePolicy::merged(Choice::System, system, desktop, true));
            EXPECT_TRUE(FramePolicy::merged(Choice::Merged, system, desktop, true));
        }
    }
}

/* A system whose native piece cannot start keeps its frame, whatever the
   choice */
TEST(FramePolicy, NoMergeWhereTheSystemCannot)
{
    for (const Choice choice : { Choice::Automatic, Choice::System, Choice::Merged })
        EXPECT_FALSE(FramePolicy::merged(choice, System::MacOS, plain, false));
}

/* A setting out of range counts as Automatic */
TEST(FramePolicy, UnknownSettingsAreAutomatic)
{
    EXPECT_EQ(FramePolicy::choice(0), Choice::Automatic);
    EXPECT_EQ(FramePolicy::choice(1), Choice::System);
    EXPECT_EQ(FramePolicy::choice(2), Choice::Merged);
    EXPECT_EQ(FramePolicy::choice(7), Choice::Automatic);
    EXPECT_EQ(FramePolicy::choice(-1), Choice::Automatic);
}

/* GNOME and its relatives keep their window buttons in GNOME's settings;
   KDE Plasma, Xfce, the tiling window managers and an unknown desktop keep
   theirs elsewhere */
TEST(FramePolicy, GnomeAndItsRelativesFollowGnomesSettings)
{
    for (const char *desktop : { "GNOME", "ubuntu:GNOME", "GNOME-Classic:GNOME", "Unity", "Pantheon", "Budgie:GNOME", "gnome" })
        EXPECT_TRUE(FramePolicy::followsGnomeSettings(QString::fromLatin1(desktop))) << desktop;
    for (const char *desktop : { "KDE", "XFCE", "LXQt", "MATE", "X-Cinnamon", "sway", "i3", "Hyprland", "" })
        EXPECT_FALSE(FramePolicy::followsGnomeSettings(QString::fromLatin1(desktop))) << desktop;
}

/* A layout such as GNOME's names the buttons at each end; its app menu,
   icon and spacers are not buttons, and a name twice counts once */
TEST(FramePolicy, ButtonLayoutsNameEachEnd)
{
    const auto check = [](const char *layout, const QStringList &left, const QStringList &right) {
        const FramePolicy::Buttons found = FramePolicy::buttons(QString::fromLatin1(layout));
        EXPECT_EQ(found.left, left) << layout;
        EXPECT_EQ(found.right, right) << layout;
    };
    check("appmenu:close", {}, { "close" });
    check("appmenu:minimize,maximize,close", {}, { "minimize", "maximize", "close" });
    check("close,minimize,maximize:", { "close", "minimize", "maximize" }, {});
    check("icon:minimize,spacer,close", {}, { "minimize", "close" });
    check("close:close", { "close" }, {});
    check("", {}, {});
}

/* Once Windows' caption is client area, its top edge still resizes the
   window, over the buttons too, as the system's own caption does */
TEST(FramePolicy, TheTopEdgeResizesOverTheBar)
{
    const QRectF maximize(548, 0, 46, 41);
    EXPECT_EQ(FramePolicy::hit({ 100, 3 }, 8, maximize), FramePolicy::Hit::TopEdge);
    EXPECT_EQ(FramePolicy::hit({ 560, 3 }, 8, maximize), FramePolicy::Hit::TopEdge);
    EXPECT_EQ(FramePolicy::hit({ 100, 8 }, 8, maximize), FramePolicy::Hit::Bar);
}

/* Beigebox's maximise button stands for the system's, for its snap
   layouts; maximised, with no edge, it reaches the top of the screen */
TEST(FramePolicy, TheMaximiseButtonIsTheSystemsBelowTheEdge)
{
    const QRectF maximize(548, 0, 46, 41);
    EXPECT_EQ(FramePolicy::hit({ 560, 20 }, 8, maximize), FramePolicy::Hit::Maximize);
    EXPECT_EQ(FramePolicy::hit({ 560, 0 }, 0, maximize), FramePolicy::Hit::Maximize);
    EXPECT_EQ(FramePolicy::hit({ 540, 20 }, 8, maximize), FramePolicy::Hit::Bar);
    EXPECT_EQ(FramePolicy::hit({ 560, 20 }, 8, QRectF()), FramePolicy::Hit::Bar);
}
