/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of EmulatorEffectsStore, a machine's screen effects in
 *          the emulator's settings: its own list or every machine's, the
 *          effects turned off, the presets' settings, the presets to add
 *          and the drawing method.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QQuickWindow>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <cstring>

#include "qt_machine_graphics.hpp"
#include "qstring_print.hpp"
#include "qt_machine_effects.hpp"
#include "screen_effects_stubs.hpp"
#include "test_presets.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/video.h>

extern char gl3_shader_file[20][512];
extern int  gl3_shader_off[20];
extern int  gl3_shaders_own;
}

namespace {

class EmulatorEffectsStoreTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        ASSERT_TRUE(presets.made());
        ASSERT_TRUE(data.isValid());
        stubs::dataFolder = data.path();
        stubs::savedGlobally.clear();
        memset(gl3_shader_file, 0, sizeof(gl3_shader_file));
        memset(gl3_shader_off, 0, sizeof(gl3_shader_off));
        gl3_shaders_own           = 0;
        default_shader_preset[0]  = 0;
        video_gl_input_scale      = 1.0;
        video_gl_input_scale_mode = FULLSCR_SCALE_FULL;
        vid_api                   = 0;
        config_delete_var("GL3 Shaders - invert.glslp", "AMOUNT");
    }

    QString invert() const { return presets.path("invert.glslp"); }
    QString broken() const { return presets.path("broken.glslp"); }

    TestPresets          presets;
    QTemporaryDir        data;
    int                  kept = 0;
    EmulatorEffectsStore store { [this] { kept++; } };
};

QStringList
paths(const ScreenEffectsStore::Saved &saved)
{
    QStringList list;
    for (const ScreenEffectsStore::Effect &effect : saved.effects)
        list << effect.path;
    return list;
}

}

TEST_F(EmulatorEffectsStoreTest, AMachineWithoutItsOwnListDrawsEveryMachines)
{
    snprintf(default_shader_preset, sizeof(default_shader_preset), "%s;%s", qPrintable(invert()), qPrintable(broken()));
    bool own = true;
    EXPECT_EQ(paths(store.load(&own)), QStringList({ invert(), broken() }));
    EXPECT_FALSE(own);
    EXPECT_EQ(EmulatorEffectsStore::drawn(), QStringList({ invert(), broken() }));
}

TEST_F(EmulatorEffectsStoreTest, TheMachinesOwnListKeepsTheEffectsTurnedOff)
{
    snprintf(default_shader_preset, sizeof(default_shader_preset), "%s", qPrintable(broken()));
    store.save({ { { invert(), true, {} }, { broken(), false, {} } }, 1.0, false });
    EXPECT_EQ(QString::fromLocal8Bit(gl3_shader_file[0]), invert());
    EXPECT_EQ(gl3_shader_off[0], 0);
    EXPECT_EQ(gl3_shader_off[1], 1);
    EXPECT_EQ(gl3_shaders_own, 1);
    EXPECT_EQ(kept, 1);
    EXPECT_EQ(EmulatorEffectsStore::drawn(), QStringList({ invert() }));

    bool own = false;
    const ScreenEffectsStore::Saved saved = store.load(&own);
    EXPECT_TRUE(own);
    ASSERT_EQ(saved.effects.size(), 2);
    EXPECT_FALSE(saved.effects.at(1).on);
}

TEST_F(EmulatorEffectsStoreTest, AnEmptyListOfItsOwnIsNotEveryMachines)
{
    snprintf(default_shader_preset, sizeof(default_shader_preset), "%s", qPrintable(invert()));
    store.save({});
    EXPECT_TRUE(EmulatorEffectsStore::drawn().isEmpty());
}

TEST_F(EmulatorEffectsStoreTest, OnlyTheSettingsChangedAreKept)
{
    const EffectPreset read = store.describe(invert());
    EXPECT_EQ(read.name, "invert");
    ASSERT_EQ(read.settings.size(), 1);
    EXPECT_EQ(read.settings.at(0).text, "Amount");
    EXPECT_EQ(read.settings.at(0).standard, 1.0);

    store.save({ { { invert(), true, { { "AMOUNT", 0.5 } } } }, 1.0, false });
    EXPECT_EQ(config_get_double("GL3 Shaders - invert.glslp", "AMOUNT", -1), 0.5);
    bool own = false;
    EXPECT_EQ(store.load(&own).effects.at(0).values.value("AMOUNT"), 0.5);

    store.save({ { { invert(), true, {} } }, 1.0, false });
    EXPECT_EQ(config_get_double("GL3 Shaders - invert.glslp", "AMOUNT", -1), -1);
}

TEST_F(EmulatorEffectsStoreTest, ThePictureGivenToTheEffectsIsKept)
{
    store.save({ {}, 2.0, true });
    EXPECT_EQ(video_gl_input_scale, 2.0);
    EXPECT_EQ(video_gl_input_scale_mode, FULLSCR_SCALE_43);
    /* Whole steps stay while the shape does */
    video_gl_input_scale_mode = FULLSCR_SCALE_INT43;
    store.save({ {}, 2.0, true });
    EXPECT_EQ(video_gl_input_scale_mode, FULLSCR_SCALE_INT43);
    bool own = false;
    EXPECT_TRUE(store.load(&own).tube);
}

TEST_F(EmulatorEffectsStoreTest, EveryMachinesListIsSavedInTheGlobalSettings)
{
    store.setEveryMachine({ invert(), broken() });
    EXPECT_EQ(store.everyMachine(), QStringList({ invert(), broken() }));
    EXPECT_EQ(stubs::savedGlobally, QStringList({ "Screen/shader_preset" }));
}

TEST_F(EmulatorEffectsStoreTest, ThePresetsToAddAreInTheDataFoldersShaders)
{
    const QString crt = QDir(data.path()).filePath("shaders/crt");
    ASSERT_TRUE(QDir().mkpath(crt));
    QFile preset(crt + "/crt-geom.glslp");
    ASSERT_TRUE(preset.open(QIODevice::WriteOnly));
    preset.close();
    const QList<EffectPreset> found = store.found();
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found.at(0).name, "crt-geom");
    EXPECT_EQ(store.folder(), QDir(data.path()).filePath("shaders"));
}

/* Qt reports OpenGL while Qt Quick draws in software, so a list waiting
   for OpenGL said nothing */
TEST_F(EmulatorEffectsStoreTest, TheEffectsWaitForQtQuickToDrawWithOpenGL)
{
    MachineGraphics::apply(QSGRendererInterface::Software, false, -1);
    EXPECT_FALSE(store.draws("OpenGL"));
    MachineGraphics::apply(QSGRendererInterface::OpenGL, false, -1);
    EXPECT_TRUE(store.draws("OpenGL"));
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Unknown);
}

TEST_F(EmulatorEffectsStoreTest, DrawingWithOpenGLIsTheMachinesOwnMethod)
{
    store.drawWithOpenGL();
    EXPECT_EQ(vid_api, 3);
    EXPECT_EQ(kept, 1);
}
