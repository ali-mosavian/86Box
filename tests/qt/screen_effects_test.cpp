/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of ScreenEffects, a machine's screen effects as the
 *          Screen effects panel edits them, on effects kept in memory:
 *          the list, the settings, trying one first, every machine's list
 *          and what the screens are handed.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QSignalSpy>

#include "machine_fakes.hpp"
#include "qstring_print.hpp"

namespace {

QStringList
paths(const EffectChain &chain)
{
    QStringList list;
    for (const EffectChain::Effect &effect : chain.effects)
        list << effect.path;
    return list;
}

QVariantMap
row(const ScreenEffects &effects, int index)
{
    return effects.effects().at(index).toMap();
}

class ScreenEffectsTest : public ::testing::Test {
protected:
    FakeEffectsStore store;
    QString          geom     = FakeEffectsStore::path(0);
    QString          royale   = FakeEffectsStore::path(1);
    QString          sharp    = FakeEffectsStore::path(2);
    QString          ntsc     = FakeEffectsStore::path(3);
};

}

TEST_F(ScreenEffectsTest, AnEffectAddedGoesLastSelectedAndIsKept)
{
    ScreenEffects effects(&store);
    QSignalSpy    drawn(&effects, &ScreenEffects::chainChanged);
    ASSERT_TRUE(effects.add(sharp));
    ASSERT_TRUE(effects.add(geom));
    EXPECT_FALSE(effects.add(geom));
    EXPECT_EQ(effects.count(), 2);
    EXPECT_EQ(effects.selected(), 1);
    EXPECT_EQ(row(effects, 1).value("name").toString(), "crt-geom");
    EXPECT_EQ(paths(effects.chain()), QStringList({ sharp, geom }));
    EXPECT_EQ(store.stored.effects.size(), 2);
    EXPECT_TRUE(effects.own());
    EXPECT_GE(drawn.count(), 2);
}

TEST_F(ScreenEffectsTest, TheScreensGetOnlyTheEffectsThatAreOnAndCanShow)
{
    store.stored.effects = { { geom, true, {} }, { sharp, false, {} }, { ntsc, true, {} } };
    ScreenEffects effects(&store);
    EXPECT_EQ(paths(effects.chain()), QStringList({ geom, ntsc }));
    effects.setOn(1, true);
    EXPECT_EQ(paths(effects.chain()), QStringList({ geom, sharp, ntsc }));
    EXPECT_TRUE(store.stored.effects.at(1).on);

    store.openGL = false;
    ScreenEffects elsewhere(&store);
    EXPECT_TRUE(elsewhere.chain().isEmpty());
    EXPECT_EQ(row(elsewhere, 0).value("needs").toString(), "OpenGL");
    EXPECT_FALSE(elsewhere.drawsOpenGL());
}

TEST_F(ScreenEffectsTest, MovingAndRemovingKeepTheSelectedEffect)
{
    store.stored.effects = { { geom, true, {} }, { sharp, true, {} }, { ntsc, true, {} } };
    ScreenEffects effects(&store);
    effects.select(0);
    effects.move(0, 2);
    EXPECT_EQ(paths(effects.chain()), QStringList({ sharp, ntsc, geom }));
    EXPECT_EQ(effects.selected(), 2);
    effects.remove(0);
    EXPECT_EQ(effects.selected(), 1);
    EXPECT_EQ(paths(effects.chain()), QStringList({ ntsc, geom }));
    effects.removeAll();
    EXPECT_EQ(effects.count(), 0);
    EXPECT_EQ(effects.selected(), -1);
    EXPECT_TRUE(store.stored.effects.isEmpty());
}

TEST_F(ScreenEffectsTest, SettingsKeepToTheirRangeAndGoBack)
{
    ScreenEffects effects(&store);
    effects.add(geom);
    ASSERT_EQ(effects.settings().size(), 2);
    EXPECT_EQ(effects.settings().at(0).toMap().value("text").toString(), "Curvature");
    EXPECT_FALSE(row(effects, 0).value("changed").toBool());

    effects.setValue("CURVATURE", 4.0);
    EXPECT_EQ(effects.settings().at(0).toMap().value("value").toDouble(), 1.0);
    EXPECT_EQ(effects.chain().effects.at(0).values.value("CURVATURE"), 1.0);
    EXPECT_TRUE(row(effects, 0).value("changed").toBool());
    EXPECT_EQ(store.stored.effects.at(0).values.value("CURVATURE"), 1.0);

    effects.resetValue("CURVATURE");
    EXPECT_EQ(effects.settings().at(0).toMap().value("value").toDouble(), 0.1);
    effects.setValue("SCANLINE", 0.5);
    effects.setValue("CURVATURE", 0.2);
    effects.resetEffect();
    EXPECT_TRUE(effects.chain().effects.at(0).values.isEmpty());
    EXPECT_FALSE(row(effects, 0).value("changed").toBool());
}

TEST_F(ScreenEffectsTest, AnEffectTriedShowsUntilItIsPutBackOrAdded)
{
    ScreenEffects effects(&store);
    effects.add(geom);
    effects.preview(royale);
    EXPECT_EQ(paths(effects.chain()), QStringList({ geom, royale }));
    EXPECT_EQ(store.stored.effects.size(), 1);
    effects.endPreview();
    EXPECT_EQ(paths(effects.chain()), QStringList({ geom }));

    effects.preview(royale);
    effects.add(royale);
    EXPECT_TRUE(effects.previewing().isEmpty());
    EXPECT_EQ(paths(effects.chain()), QStringList({ geom, royale }));
}

TEST_F(ScreenEffectsTest, AMachineFollowsEveryMachinesListUntilItChangesIt)
{
    store.ownList = false;
    store.every   = { sharp };
    ScreenEffects effects(&store);
    EXPECT_FALSE(effects.own());
    EXPECT_TRUE(effects.everyMachines());
    EXPECT_EQ(paths(effects.chain()), QStringList({ sharp }));
    EXPECT_EQ(store.saves, 0);

    effects.add(geom);
    EXPECT_TRUE(effects.own());
    EXPECT_FALSE(effects.everyMachines());
    effects.useForEveryMachine();
    EXPECT_EQ(store.every, QStringList({ sharp, geom }));
    EXPECT_TRUE(effects.everyMachines());
}

TEST_F(ScreenEffectsTest, AFullListTakesNoMore)
{
    store.full = 2;
    ScreenEffects effects(&store);
    EXPECT_TRUE(effects.add(geom));
    EXPECT_TRUE(effects.add(sharp));
    EXPECT_FALSE(effects.add(ntsc));
    EXPECT_EQ(effects.most(), 2);
}

TEST_F(ScreenEffectsTest, ThePresetsToAddAreGroupedByTheirFolder)
{
    store.stored.effects = { { sharp, true, {} } };
    ScreenEffects effects(&store);
    effects.findPresets();
    const QVariantList found = effects.found();
    ASSERT_EQ(found.size(), 4);
    // Those in the folder itself first
    EXPECT_EQ(found.at(0).toMap().value("name").toString(), "ntsc-composite");
    EXPECT_EQ(found.at(0).toMap().value("group").toString(), "");
    EXPECT_EQ(found.at(1).toMap().value("name").toString(), "crt-geom");
    EXPECT_EQ(found.at(1).toMap().value("group").toString(), "crt");
    EXPECT_EQ(found.at(1).toMap().value("kind").toString(), "OpenGL");
    EXPECT_TRUE(found.at(3).toMap().value("inUse").toBool());
}

TEST_F(ScreenEffectsTest, WhatKeptAnEffectFromShowingIsOnItsRow)
{
    store.stored.effects = { { geom, true, {} }, { sharp, true, {} } };
    ScreenEffects effects(&store);
    effects.setProblems({ { sharp, "Could not compile shader" }, { geom, QString() } });
    EXPECT_EQ(row(effects, 1).value("problem").toString(), "Could not compile shader");
    EXPECT_EQ(row(effects, 0).value("problem").toString(), "");
    effects.setProblems({ { sharp, QString() } });
    EXPECT_EQ(row(effects, 1).value("problem").toString(), "");
}

TEST_F(ScreenEffectsTest, ThePictureGivenToTheEffectsIsKept)
{
    ScreenEffects effects(&store);
    effects.add(geom);
    effects.setScale(2.0);
    effects.setTube(true);
    EXPECT_EQ(effects.chain().scale, 2.0);
    EXPECT_TRUE(effects.chain().tube);
    EXPECT_EQ(store.stored.scale, 2.0);
    EXPECT_TRUE(store.stored.tube);
}

TEST_F(ScreenEffectsTest, DrawingWithOpenGLWaitsForTheNextStart)
{
    store.openGL = false;
    ScreenEffects effects(&store);
    effects.drawWithOpenGL();
    EXPECT_TRUE(store.openGLAsked);
    EXPECT_TRUE(effects.openGLNext());
    EXPECT_FALSE(effects.drawsOpenGL());
}
