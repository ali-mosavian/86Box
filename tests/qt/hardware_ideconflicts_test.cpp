/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The IDE conflict warning in Sound lists the conflicts the
 *          sound cards are in, not those of disk controllers alone that
 *          Storage lists.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_hardware_ideconflicts.hpp"

using namespace hardware;

namespace {

/* Stand-ins for the devices: only their addresses count */
const int diskController = 1;
const int secondDisk     = 2;
const int soundCard      = 3;

/* A conflict's devices: the one left without channels, then those that
   have them */
using Conflict = QList<const void *>;

const QList<const void *> sound { &soundCard };

}

TEST(IdeConflicts, DiskControllersAloneAreNoSoundCardsConflict)
{
    const Conflict disks { &secondDisk, &diskController };
    EXPECT_TRUE(ownConflicts({ disks }, sound).isEmpty());
}

TEST(IdeConflicts, ASoundCardLeftWithoutChannelsIsListed)
{
    const Conflict disks { &secondDisk, &diskController };
    const Conflict card { &soundCard, &diskController };
    EXPECT_EQ(ownConflicts({ disks, card }, sound), QList<int>({ 1 }));
}

TEST(IdeConflicts, ASoundCardHoldingADiskControllersChannelsIsListed)
{
    const Conflict disk { &diskController, &soundCard };
    EXPECT_EQ(ownConflicts({ disk }, sound), QList<int>({ 0 }));
}

TEST(IdeConflicts, AConflictWithoutOwnersIsTheLosersAlone)
{
    const Conflict disk { &diskController };
    const Conflict card { &soundCard };
    EXPECT_EQ(ownConflicts({ disk, card }, sound), QList<int>({ 1 }));
}
