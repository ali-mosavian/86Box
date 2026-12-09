/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests for the Hardware page's clashes: two parts that ask for
 *          the same IRQ, DMA channel or address, and the note under each.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_clashes.hpp"

#include <gtest/gtest.h>

using namespace hardware;

namespace {

const Claim sound5 { QStringLiteral("sound.0"), QStringLiteral("Sound Blaster AWE64"), Claim::Kind::Irq, 5 };
const Claim net5 { QStringLiteral("net.1.card"), QStringLiteral("Novell NE2000"), Claim::Kind::Irq, 5 };

QVariantMap
row(const char *key, const char *label, const char *section, bool options = false)
{
    return { { "key", key }, { "label", label }, { "section", section }, { "kind", "choice" }, { "options", options } };
}

}

TEST(Clashes, PartsAskingForTheSameThingClashBothWays)
{
    const Claim dma { QStringLiteral("sound.0"), QStringLiteral("Sound Blaster AWE64"), Claim::Kind::Dma, 1 };
    const Claim port { QStringLiteral("net.1.card"), QStringLiteral("Novell NE2000"), Claim::Kind::Address, 0x300 };
    const auto  clashes = clashesOf({ sound5, dma, net5, port });

    ASSERT_EQ(clashes.value("sound.0").size(), 1);
    EXPECT_EQ(clashes.value("sound.0").first().claim.kind, Claim::Kind::Irq);
    EXPECT_EQ(clashes.value("sound.0").first().claim.value, 5);
    EXPECT_EQ(clashes.value("sound.0").first().other.part, QStringLiteral("net.1.card"));
    ASSERT_EQ(clashes.value("net.1.card").size(), 1);
    EXPECT_EQ(clashes.value("net.1.card").first().other.part, QStringLiteral("sound.0"));
}

/* An IRQ 5 and a DMA channel 5 are not the same thing, and a part does
   not clash with itself */
TEST(Clashes, OnlyTheSameKindOfAnotherPartClashes)
{
    const Claim dma5 { QStringLiteral("net.1.card"), QStringLiteral("Novell NE2000"), Claim::Kind::Dma, 5 };
    const Claim again { QStringLiteral("sound.0"), QStringLiteral("Sound Blaster AWE64"), Claim::Kind::Irq, 5 };
    EXPECT_TRUE(clashesOf({ sound5, dma5, again }).isEmpty());
}

/* The note goes under each part and names the other, with Go to its
   section: "the sound card", but "network card 2" */
TEST(Clashes, ANoteUnderEachPartNamesTheOther)
{
    QList<QVariantMap> rows { row("sound.0", "Sound card", "sound", true), row("sound.fm", "FM synth", "sound"), row("net.1.card", "Network card 2", "network") };
    noteClashes(rows, clashesOf({ sound5, net5 }), { { "sound", "Sound" }, { "network", "Network" } });

    ASSERT_EQ(rows.size(), 5);
    const QVariantMap under = rows.at(1);
    EXPECT_EQ(under.value("kind"), QStringLiteral("note"));
    EXPECT_EQ(under.value("section"), QStringLiteral("sound"));
    EXPECT_TRUE(under.value("warn").toBool());
    EXPECT_EQ(under.value("label"), QStringLiteral("IRQ 5 is also used by network card 2, Novell NE2000. One of the two will not work until either moves; the sliders button has the IRQ."));
    EXPECT_EQ(under.value("goTo"), QStringLiteral("net.1.card"));
    EXPECT_EQ(under.value("goToText"), QStringLiteral("Go to Network"));

    EXPECT_EQ(rows.at(3).value("key"), QStringLiteral("net.1.card"));
    EXPECT_EQ(rows.at(4).value("label"), QStringLiteral("IRQ 5 is also used by the sound card, Sound Blaster AWE64. One of the two will not work until either moves."));
    EXPECT_EQ(rows.at(4).value("goTo"), QStringLiteral("sound.0"));
}

TEST(Clashes, AddressesAndChannelsAreNamedAsTheBoardShowsThem)
{
    const Claim a { QStringLiteral("a"), QStringLiteral("A"), Claim::Kind::Address, 0x220 };
    const Claim b { QStringLiteral("b"), QStringLiteral("B"), Claim::Kind::Address, 0x220 };
    QList<QVariantMap> rows { row("a", "Card 1", "x"), row("b", "Card 2", "x") };
    noteClashes(rows, clashesOf({ a, b }), {});
    EXPECT_TRUE(rows.at(1).value("label").toString().startsWith(QStringLiteral("Address 220h is also used by card 2, B.")));

    const Claim c { QStringLiteral("a"), QStringLiteral("A"), Claim::Kind::Dma, 1 };
    const Claim d { QStringLiteral("b"), QStringLiteral("B"), Claim::Kind::Dma, 1 };
    rows = { row("a", "Card 1", "x"), row("b", "Card 2", "x") };
    noteClashes(rows, clashesOf({ c, d }), {});
    EXPECT_TRUE(rows.at(1).value("label").toString().startsWith(QStringLiteral("DMA channel 1 is also used by card 2, B.")));
}
