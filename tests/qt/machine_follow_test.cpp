/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the machine's settings that follow the app's: a
 *          machine without its own takes the app's at load and when the
 *          app's change, keeps its own where it has one, and saves only
 *          what differs from the app's.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/ini.h>

void harness_new_machine_config(void);
void harness_store_app_settings(void);

extern int vid_resize;
extern int scale;
extern int fixed_size_x;
extern int fixed_size_y;
extern int force_43;
extern int force_device_aspect;
extern int vid_api;
extern int video_filter_method;
extern int video_fullscreen_scale;
extern int video_fullscreen_scale_maximized;
extern int dpi_scale;
extern int update_icons;
extern int usb_activity;
extern int video_vk_device;
extern int video_framerate;
extern int video_vsync;
extern int midi_output_device_current;
}

#include <cstring>

namespace {

class FollowTheApp : public testing::Test {
protected:
    void SetUp() override
    {
        harness_new_machine_config();
        default_scale        = 1;
        vid_resize           = 0;
        scale                = 1;
        default_screen_shape = 2;
        force_43 = force_device_aspect = 0;
    }

    static bool saved(const char *section, const char *key) { return ini_get_string(config_get_ini(), section, key, nullptr) != nullptr; }
};

}

TEST_F(FollowTheApp, AMachineWithoutItsOwnTakesTheAppsScreenSize)
{
    // Steps, the window's fit and an exact size
    default_scale = 3;
    config_follow_app();
    EXPECT_EQ(vid_resize, 0);
    EXPECT_EQ(scale, 3);

    default_scale = -1;
    config_follow_app();
    EXPECT_EQ(vid_resize, 1);

    default_scale        = -2;
    default_fixed_size_x = 800;
    default_fixed_size_y = 600;
    config_follow_app();
    EXPECT_EQ(vid_resize, 2);
    EXPECT_EQ(fixed_size_x, 800);
    EXPECT_EQ(fixed_size_y, 600);
}

TEST_F(FollowTheApp, AMachinesOwnSettingComesFirst)
{
    ini_set_int(config_get_ini(), "General", "scale", 2);
    ini_set_int(config_get_ini(), "General", "video_filter_method", 0);
    scale                       = 2;
    video_filter_method         = 0;
    default_scale               = 5;
    default_video_filter_method = 1;
    config_follow_app();
    EXPECT_EQ(scale, 2);
    EXPECT_EQ(video_filter_method, 0);
}

TEST_F(FollowTheApp, EveryNumberTheAppKeepsIsFollowed)
{
    default_video_filter_method              = 0;
    default_video_fullscreen_scale           = 3;
    default_video_fullscreen_scale_maximized = 1;
    default_dpi_scale                        = 0;
    default_update_icons                     = 0;
    show_usb_activity                        = 1;
    default_video_framerate                  = 60;
    default_video_vsync                      = 1;
    // Automatic is the first device to a machine
    default_video_vk_device = -1;
    config_follow_app();
    EXPECT_EQ(video_filter_method, 0);
    EXPECT_EQ(video_fullscreen_scale, 3);
    EXPECT_EQ(video_fullscreen_scale_maximized, 1);
    EXPECT_EQ(dpi_scale, 0);
    EXPECT_EQ(update_icons, 0);
    EXPECT_EQ(usb_activity, 1);
    EXPECT_EQ(video_framerate, 60);
    EXPECT_EQ(video_vsync, 1);
    EXPECT_EQ(video_vk_device, 0);
}

/* The machine's window draws by the renderer's name: automatic is the
   app's alone, so a machine whose renderer is the app's draws by its name */
TEST_F(FollowTheApp, TheRendererIsNamedAsTheAppsWhereItIsTheSame)
{
    default_vid_renderer[0] = '\0';
    vid_api                 = 0;
    EXPECT_STREQ(config_renderer_name(), "");
    vid_api = 1;
    EXPECT_STREQ(config_renderer_name(), "qt_vulkan");
    std::strcpy(default_vid_renderer, "qt_vulkan");
    EXPECT_STREQ(config_renderer_name(), "qt_vulkan");
    vid_api = 0;
    EXPECT_STREQ(config_renderer_name(), "default");
    default_vid_renderer[0] = '\0';
}

/* What changed, for what applies it while the machine runs: the MIDI
   output opens its new device */
TEST_F(FollowTheApp, FollowingSaysWhatChanged)
{
    std::strcpy(default_midi_out_device, "none");
    midi_output_device_current = 0;
    EXPECT_FALSE(config_follow_app() & CONFIG_FOLLOWS_MIDI_OUT);
    std::strcpy(default_midi_out_device, "rtmidi");
    EXPECT_TRUE(config_follow_app() & CONFIG_FOLLOWS_MIDI_OUT);
    EXPECT_FALSE(config_follow_app() & CONFIG_FOLLOWS_MIDI_OUT);

    ini_set_string(config_get_ini(), "Sound", "midi_device", "rtmidi");
    std::strcpy(default_midi_out_device, "none");
    EXPECT_FALSE(config_follow_app() & CONFIG_FOLLOWS_MIDI_OUT);
    EXPECT_EQ(midi_output_device_current, 1);
}

TEST_F(FollowTheApp, TheShapeRendererAndMidiOutputAreFollowed)
{
    default_screen_shape = 0;
    std::strcpy(default_vid_renderer, "qt_vulkan");
    std::strcpy(default_midi_out_device, "rtmidi");
    config_follow_app();
    EXPECT_EQ(force_43, 1);
    EXPECT_EQ(force_device_aspect, 0);
    EXPECT_EQ(vid_api, 1);
    EXPECT_EQ(midi_output_device_current, 1);

    default_screen_shape    = 1;
    default_vid_renderer[0] = '\0';
    std::strcpy(default_midi_out_device, "none");
    config_follow_app();
    EXPECT_EQ(force_43, 0);
    EXPECT_EQ(force_device_aspect, 1);
    EXPECT_EQ(vid_api, 0);
    EXPECT_EQ(midi_output_device_current, 0);
}

TEST_F(FollowTheApp, SavingKeepsOnlyWhatDiffersFromTheApps)
{
    default_scale = 3;
    config_follow_app();
    harness_store_app_settings();
    EXPECT_FALSE(saved("General", "scale"));
    EXPECT_FALSE(saved("General", "vid_resize"));

    // The user picks a size of the machine's own, the old default among them
    scale = 1;
    harness_store_app_settings();
    EXPECT_TRUE(saved("General", "scale"));
    default_scale = 4;
    config_follow_app();
    EXPECT_EQ(scale, 1);
}
