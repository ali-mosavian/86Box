/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Vérité's developer options: their place in Tools
 *          in a build made with them, the form they open, and what
 *          EmulatorVeriteDebug hands the card's debug hooks.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_fakes.hpp"
#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"
#include "qt_machine_veritedebug.hpp"

extern "C" {
#include <86box/vid_rdv2x_debug.h>
}

using namespace machineui;

/* The card's debug hooks, as the tests set them */
namespace {

unsigned           cardOptions = RDV86_DEBUG_DEFAULT;
rdv86_debug_clocks cardClocks {};
int                profiles = 0;

}

extern "C" {
unsigned
rdv86_debug_get_options(void)
{
    return cardOptions;
}

void
rdv86_debug_set_options(unsigned options)
{
    cardOptions = options;
}

rdv86_debug_clocks
rdv86_debug_get_clocks(void)
{
    return cardClocks;
}

void
rdv86_debug_set_clocks(rdv86_debug_clocks clocks)
{
    cardClocks = clocks;
}

void
rdv86_debug_request_profile(void)
{
    profiles++;
}
}

namespace {

/* A field of a form by its name */
QVariantMap
field(const QVariantList &fields, const QString &name)
{
    for (const QVariant &each : fields)
        if (each.toMap().value(QStringLiteral("name")) == name)
            return each.toMap();
    return {};
}

class VeriteMenuTest : public ::testing::Test {
protected:
    void open(bool withVerite)
    {
        if (withVerite)
            machine.toolbox.veriteDebug = &verite;
        object = create(engine, "MachineWindow {}\n", {
                                                          { "machine",     QVariant::fromValue<QObject *>(&machine) },
                                                          { "productName", QStringLiteral("Beigebox")               }
        });
        window = qobject_cast<QQuickWindow *>(object.get());
        ASSERT_NE(window, nullptr);
        window->show();
        settle(window);
        // Each menu has laid out its items before one is clicked, as a person sees them
        ASSERT_TRUE(clickIcon(window, QStringLiteral("more")));
        settle(window);
        ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Tools")));
        settle(window);
    }

    QStringList texts()
    {
        settle(window);
        return shownTexts(window);
    }

    void TearDown() override { EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString(); }

    Complaints               collecting;
    FakeMachine              machine;
    FakeVerite               verite { machine.calls };
    QQmlEngine               engine;
    std::unique_ptr<QObject> object;
    QQuickWindow            *window = nullptr;
};

}

TEST_F(VeriteMenuTest, ABuildWithoutThemShowsNone)
{
    open(false);
    const QStringList shown = texts();
    EXPECT_TRUE(shown.contains("Send a non-maskable interrupt")) << shown.join(", ").toStdString();
    EXPECT_FALSE(shown.contains("Dynarec settings…"));
}

TEST_F(VeriteMenuTest, TheDynarecSettingsOpenAsAForm)
{
    open(true);
    const QStringList menu = texts();
    for (const char *text : { "Vérité", "Dynarec settings…", "Allow one depth step in multipass blending", "Clock overrides…", "Log dynarec statistics" })
        EXPECT_TRUE(menu.contains(QString::fromUtf8(text))) << text << ": " << menu.join(", ").toStdString();
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Dynarec settings…")));
    const QStringList form = texts();
    for (const char *text : { "Vérité dynarec settings", "Direct block chaining", "On", "Maximum instructions per block", "2 to 64", "Defaults", "Done" })
        EXPECT_TRUE(form.contains(QString::fromUtf8(text))) << text << ": " << form.join(", ").toStdString();
    // A long name shows in full
    const QQuickItem *longName = findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("Maximum instructions per block")));
    ASSERT_NE(longName, nullptr);
    EXPECT_FALSE(longName->property("truncated").toBool());

    // A switch turned off and a number typed in
    ASSERT_TRUE(clickText(window, QStringLiteral("On")));
    QQuickItem *number = findItem(window->contentItem(), itemWith("QQuickTextInput", "text", QStringLiteral("32")));
    ASSERT_NE(number, nullptr);
    number->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
    for (const char digit : { '2', '0' })
        QTest::keyClick(window, digit);
    ASSERT_TRUE(clickText(window, QStringLiteral("Done")));
    EXPECT_TRUE(machine.calls.contains(QStringLiteral("dynarec:blockLimit=20,chaining=false"))) << machine.calls.join(", ").toStdString();
}

TEST_F(VeriteMenuTest, DefaultsPutEveryFieldBackAndStay)
{
    open(true);
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Dynarec settings…")));
    settle(window);
    ASSERT_TRUE(clickText(window, QStringLiteral("Defaults")));
    settle(window);
    EXPECT_NE(findItem(window->contentItem(), itemWith("QQuickTextInput", "text", QStringLiteral("64"))), nullptr);
    ASSERT_TRUE(clickText(window, QStringLiteral("Done")));
    EXPECT_TRUE(machine.calls.contains(QStringLiteral("dynarec:blockLimit=64,chaining=true"))) << machine.calls.join(", ").toStdString();
}

TEST_F(VeriteMenuTest, AClockLeftEmptyGoesToTheGuest)
{
    open(true);
    ASSERT_TRUE(clickMenuItem(window, QStringLiteral("Clock overrides…")));
    EXPECT_TRUE(texts().contains("Guest PLL"));
    // In full, with the unit beside it
    const QQuickItem *guest = findItem(window->contentItem(), itemWith("QQuickText", "text", QStringLiteral("Guest PLL")));
    ASSERT_NE(guest, nullptr);
    EXPECT_FALSE(guest->property("truncated").toBool());
    ASSERT_TRUE(clickText(window, QStringLiteral("Done")));
    EXPECT_TRUE(machine.calls.contains(QStringLiteral("clocks:system=0"))) << machine.calls.join(", ").toStdString();
}

TEST(EmulatorVeriteDebug, ShowsTheCardsOptionsAsFields)
{
    cardOptions = RDV86_DEBUG_INTERPRET | RDV86_DEBUG_FOLD | (16u << RDV86_DEBUG_SHIFT);
    cardClocks  = { 60000, 0, 0 };
    EmulatorVeriteDebug verite;
    EXPECT_TRUE(field(verite.dynarec(), QStringLiteral("interpret")).value(QStringLiteral("value")).toBool());
    EXPECT_FALSE(field(verite.dynarec(), QStringLiteral("chaining")).value(QStringLiteral("value")).toBool());
    EXPECT_TRUE(field(verite.dynarec(), QStringLiteral("chaining")).value(QStringLiteral("standard")).toBool());
    EXPECT_EQ(field(verite.dynarec(), QStringLiteral("blockLimit")).value(QStringLiteral("value")).toUInt(), 16u);
    EXPECT_DOUBLE_EQ(field(verite.clocks(), QStringLiteral("system")).value(QStringLiteral("value")).toDouble(), 60.0);
    EXPECT_EQ(field(verite.clocks(), QStringLiteral("memory")).value(QStringLiteral("zeroText")).toString(), QStringLiteral("Guest PLL"));
}

TEST(EmulatorVeriteDebug, HandsTheFormsValuesToTheCard)
{
    cardOptions = RDV86_DEBUG_MULTIPASS_Z;
    EmulatorVeriteDebug verite;
    verite.setDynarec({
        { QStringLiteral("chaining"),   true },
        { QStringLiteral("loops"),      true },
        { QStringLiteral("blockLimit"), 40   }
    });
    // The blending switch isn't on the form, so it stays
    EXPECT_EQ(cardOptions, RDV86_DEBUG_MULTIPASS_Z | RDV86_DEBUG_CHAIN | RDV86_DEBUG_LOOPS | (40u << RDV86_DEBUG_SHIFT));
    verite.setMultipassDepth(false);
    EXPECT_EQ(cardOptions & RDV86_DEBUG_MULTIPASS_Z, 0u);

    verite.setClocks({
        { QStringLiteral("system"), 62.5 },
        { QStringLiteral("memory"), 0    },
        { QStringLiteral("pixel"),  25.2 }
    });
    EXPECT_EQ(cardClocks.system_khz, 62500u);
    EXPECT_EQ(cardClocks.memory_khz, 0u);
    EXPECT_EQ(cardClocks.pixel_khz, 25200u);

    verite.logStatistics();
    EXPECT_EQ(profiles, 1);
}
