/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the slot list's model over cards kept in the test:
 *          each bus's rows and columns in words, reading again, and the
 *          list as text.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "fake_slots.hpp"
#include "qstring_print.hpp"

#include <QClipboard>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>

#include <memory>

/* The setting the emulator keeps in 86box.c, which the module reads */
extern "C" {
int color_scheme = 0;
}

namespace {

class SlotListTest : public ::testing::Test {
protected:
    void show(FakeSlots *fake)
    {
        machine.reset(fake);
        list.setMachine(fake);
    }

    QString cell(int row, SlotList::Role role) const { return list.data(list.index(row), role).toString(); }
    /* A row's wiring of the pins, a pin a text, as one */
    QString routing(int row) const { return list.data(list.index(row), SlotList::RoutingRole).toStringList().join(QStringLiteral("  ·  ")); }

    QStringList titles() const
    {
        QStringList found;
        for (const QVariant &column : list.columns())
            found << column.toMap().value(QStringLiteral("title")).toString();
        return found;
    }

    /* Where each of the cells starts in a line of text, in order */
    static QList<int> starts(const QString &line, const QStringList &cells)
    {
        QList<int> found;
        int        from = 0;
        for (const QString &cell : cells) {
            found << int(line.indexOf(cell, from));
            from = found.last() + int(cell.size());
        }
        return found;
    }

    std::unique_ptr<FakeSlots> machine;
    SlotList                   list;
};

}

/* Each PCI function is a row: where it is, its IDs, its kind, and the IRQ
   its pin reaches */
TEST_F(SlotListTest, ShowsPciCardsAsTheMachineSeesThem)
{
    show(FakeSlots::board());
    ASSERT_EQ(list.bus(), MachineSlots::Pci);
    ASSERT_EQ(list.count(), 8);
    EXPECT_TRUE(list.loaded());

    EXPECT_EQ(cell(0, SlotList::SlotRole), QStringLiteral("00:00.0"));
    EXPECT_EQ(cell(0, SlotList::NameRole), QStringLiteral("Intel 440BX"));
    EXPECT_EQ(cell(0, SlotList::IdsRole), QStringLiteral("8086:7190"));
    EXPECT_EQ(cell(0, SlotList::KindRole), QStringLiteral("Bridge"));
    EXPECT_EQ(cell(0, SlotList::IrqRole), QString());
    EXPECT_EQ(cell(0, SlotList::PlaceRole), QString());

    /* A function of a card on the board, with a pin */
    EXPECT_EQ(cell(4, SlotList::SlotRole), QStringLiteral("00:07.2"));
    EXPECT_EQ(cell(4, SlotList::KindRole), QStringLiteral("USB"));
    EXPECT_EQ(cell(4, SlotList::IrqRole), QStringLiteral("11"));

    /* Cards in add-in slots say which */
    EXPECT_EQ(cell(5, SlotList::SlotRole), QStringLiteral("00:0B.0"));
    EXPECT_EQ(cell(5, SlotList::PlaceRole), QStringLiteral("slot 2"));
    EXPECT_EQ(cell(5, SlotList::IdsRole), QStringLiteral("10EC:8139"));
    EXPECT_EQ(cell(5, SlotList::KindRole), QStringLiteral("Network"));
    EXPECT_EQ(cell(5, SlotList::IrqRole), QStringLiteral("10"));
    EXPECT_EQ(cell(6, SlotList::IrqRole), QStringLiteral("Not routed"));

    EXPECT_EQ(cell(7, SlotList::SlotRole), QStringLiteral("01:00.0"));
    EXPECT_EQ(cell(7, SlotList::KindRole), QStringLiteral("Display"));
}

/* The machine hands PCI functions over in the order the cards were added,
   with the AGP bridge last; the list goes by bus, device and function */
TEST_F(SlotListTest, ListsPciCardsInAddressOrder)
{
    auto      *fake  = FakeSlots::board();
    auto      &pci   = fake->cards[MachineSlots::Pci];
    const auto agp   = pci.takeAt(1);
    const auto video = pci.takeLast();
    pci.prepend(video);
    pci.append(agp);
    pci.swapItemsAt(3, 4);
    show(fake);
    ASSERT_EQ(list.count(), 8);

    QStringList shown;
    for (int row = 0; row < list.count(); row++)
        shown << cell(row, SlotList::SlotRole);
    EXPECT_EQ(shown, (QStringList { "00:00.0", "00:01.0", "00:07.0", "00:07.1", "00:07.2", "00:0B.0", "00:0C.0", "01:00.0" }));
}

/* The kinds come from the class codes, older cards' too */
TEST_F(SlotListTest, NamesKindsByClassCode)
{
    EXPECT_EQ(SlotList::kindOf(0x00, 0x01), QStringLiteral("Display"));
    EXPECT_EQ(SlotList::kindOf(0x00, 0x00), QStringLiteral("Other"));
    EXPECT_EQ(SlotList::kindOf(0x04, 0x01), QStringLiteral("Multimedia"));
    EXPECT_EQ(SlotList::kindOf(0x0c, 0x03), QStringLiteral("USB"));
    EXPECT_EQ(SlotList::kindOf(0x0c, 0x05), QStringLiteral("Serial bus"));
    EXPECT_EQ(SlotList::kindOf(0x42, 0x00), QStringLiteral("Other"));
}

/* Each bus has its columns; a bus the machine lacks can't be picked */
TEST_F(SlotListTest, GivesEachBusItsColumns)
{
    show(FakeSlots::board());
    EXPECT_EQ(titles(), (QStringList { "Slot", "Card", "Maker and device", "IRQ", "Kind" }));
    EXPECT_TRUE(list.has(MachineSlots::Eisa));
    EXPECT_FALSE(list.has(MachineSlots::Mca));

    QSignalSpy busChanged(&list, &SlotList::busChanged);
    list.setBus(MachineSlots::Eisa);
    EXPECT_EQ(busChanged.count(), 1);
    EXPECT_EQ(titles(), (QStringList { "Slot", "Card", "Adapter ID", "Setup file" }));

    list.setBus(MachineSlots::Mca);
    EXPECT_EQ(list.bus(), MachineSlots::Eisa);
    EXPECT_EQ(busChanged.count(), 1);
}

/* EISA slot 0 is the system board; each card's setup file is named by its ID */
TEST_F(SlotListTest, ListsEisaCardsAndTheBoard)
{
    show(FakeSlots::board());
    list.setBus(MachineSlots::Eisa);
    ASSERT_EQ(list.count(), 3);
    EXPECT_EQ(cell(0, SlotList::SlotRole), QStringLiteral("0"));
    EXPECT_EQ(cell(0, SlotList::NameRole), QStringLiteral("System board"));
    EXPECT_EQ(cell(0, SlotList::FileRole), QStringLiteral("!ACR1201.CFG"));
    EXPECT_EQ(cell(1, SlotList::NameRole), QStringLiteral("Adaptec AHA-1740"));
    EXPECT_EQ(cell(1, SlotList::IdsRole), QStringLiteral("ADP0000"));
    EXPECT_EQ(cell(2, SlotList::SlotRole), QStringLiteral("3"));
    EXPECT_EQ(cell(2, SlotList::NameRole), QString());
    EXPECT_EQ(cell(2, SlotList::IrqRole), QString());
}

/* An MCA machine starts on MCA; its adapters show their setup bytes */
TEST_F(SlotListTest, ListsMcaAdaptersWithTheirSetupBytes)
{
    show(FakeSlots::mca());
    ASSERT_EQ(list.bus(), MachineSlots::Mca);
    EXPECT_EQ(titles(), (QStringList { "Slot", "Card", "Adapter ID", "Setup bytes", "Setup file" }));
    ASSERT_EQ(list.count(), 2);
    EXPECT_EQ(cell(0, SlotList::SlotRole), QStringLiteral("1"));
    EXPECT_EQ(cell(0, SlotList::IdsRole), QStringLiteral("DDFF"));
    EXPECT_EQ(cell(0, SlotList::SetupRole), QStringLiteral("01 3E 00 00"));
    EXPECT_EQ(cell(0, SlotList::FileRole), QStringLiteral("@DDFF.ADF"));
}

/* A busy machine leaves the rows as they were, and says so */
TEST_F(SlotListTest, KeepsTheListWhileBusy)
{
    show(FakeSlots::board());
    machine->busy = true;
    list.setMachine(nullptr);
    list.setMachine(machine.get());
    EXPECT_TRUE(list.busy());
    EXPECT_FALSE(list.loaded());
    EXPECT_EQ(list.count(), 0);

    machine->busy = false;
    list.refresh();
    EXPECT_FALSE(list.busy());
    EXPECT_EQ(list.count(), 8);

    machine->busy = true;
    list.refresh();
    EXPECT_TRUE(list.busy());
    EXPECT_TRUE(list.loaded());
    EXPECT_EQ(list.count(), 8);
}

/* Reading the same cards again changes nothing; a change resets the rows */
TEST_F(SlotListTest, ChangesOnlyWhenTheCardsDo)
{
    show(FakeSlots::board());
    QSignalSpy reset(&list, &QAbstractItemModel::modelReset);
    list.refresh();
    list.refresh();
    EXPECT_EQ(reset.count(), 0);

    /* The firmware routes the SCSI card's pin */
    machine->cards[MachineSlots::Pci][6].irq = 9;
    list.refresh();
    EXPECT_EQ(reset.count(), 1);
    EXPECT_EQ(cell(6, SlotList::IrqRole), QStringLiteral("9"));
}

/* While live it reads again on its own */
TEST_F(SlotListTest, ReadsAgainWhileLive)
{
    show(FakeSlots::board());
    const int before = machine->reads;
    list.setLive(true);
    EXPECT_TRUE(QTest::qWaitFor([&] { return machine->reads >= before + 2; }, 3000));
    list.setLive(false);
}

/* A PCI card's first row says how its slot wires each interrupt pin, A to
   D, leaving out the pins it does not wire; the text has it under the row */
TEST_F(SlotListTest, ShowsHowEachSlotWiresItsPins)
{
    show(FakeSlots::wired());

    const QString wired = QString::fromUtf8("INTA → PIRQ A → IRQ 11  ·  INTB → PIRQ B → IRQ 10  ·  INTC → PIRQ C, not routed  ·  "
                                            "INTD → PIRQ D → IRQ 11");
    EXPECT_EQ(routing(2), wired);
    EXPECT_EQ(routing(3), QString());
    EXPECT_EQ(routing(4), QString());
    EXPECT_EQ(routing(5), QString::fromUtf8("INTA → PIRQ B → IRQ 10  ·  INTC → IRQ 5, direct  ·  INTD → inside the chipset"));
    EXPECT_EQ(routing(0), QString());

    const QStringList lines = list.text().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const int         at    = int(lines.indexOf(QRegularExpression(QStringLiteral("^00:07\\.0 .*"))));
    ASSERT_GE(at, 0);
    EXPECT_EQ(lines.value(at + 1).trimmed(), wired);
}

/* The text has a line naming the machine and bus, then aligned columns */
TEST_F(SlotListTest, CopiesAsAlignedText)
{
    show(FakeSlots::board());
    const QStringList lines = list.text().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    ASSERT_EQ(lines.size(), 10);
    EXPECT_EQ(lines[0], QStringLiteral("Windows 98 SE gaming, PCI slots"));

    const QList<int> columns = starts(lines[1], { "Slot", "Card", "Maker and device", "IRQ", "Kind" });
    EXPECT_EQ(columns[0], 0);
    EXPECT_EQ(starts(lines[7], { "00:0B.0 slot 2", "Realtek RTL8139C+", "10EC:8139", "10", "Network" }), columns);

    list.copyText();
    EXPECT_EQ(QGuiApplication::clipboard()->text(), list.text());
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
