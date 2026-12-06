/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the USB port lights: the ports a device's traffic
 *          lights, its own and each hub port up to the root port.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

extern "C" {
#include <86box/usb_dev.h>
#include <86box/usb_lights.h>
}

namespace {

/* Root ports 1 and 2, then the four ports of the hub in root port 2 */
struct Ports {
    usb_dev_t mouse {};
    usb_dev_t hub {};
    usb_dev_t flash {};
    usb_dev_t keyboard {};
    usb_dev_t loose {};

    const usb_dev_t *shown[6] { &mouse, &hub, &flash, nullptr, &keyboard, nullptr };

    Ports()
    {
        flash.parent    = &hub;
        keyboard.parent = &hub;
    }

    std::vector<int> lit(const usb_dev_t *dev, int max = 8) const
    {
        int path[8] {};
        return std::vector<int>(path, path + usb_lights_path(shown, 6, dev, path, max));
    }
};

}

TEST(UsbLights, ADeviceInARootPortLightsThatPort)
{
    Ports ports;
    EXPECT_EQ(ports.lit(&ports.mouse), std::vector<int> { 0 });
}

TEST(UsbLights, ADeviceOnAHubLightsItsPortAndTheHubsRootPort)
{
    Ports ports;
    EXPECT_EQ(ports.lit(&ports.flash), (std::vector<int> { 2, 1 }));
    EXPECT_EQ(ports.lit(&ports.keyboard), (std::vector<int> { 4, 1 }));
}

TEST(UsbLights, TheHubsOwnTrafficLightsOnlyItsRootPort)
{
    Ports ports;
    EXPECT_EQ(ports.lit(&ports.hub), std::vector<int> { 1 });
}

TEST(UsbLights, ADeviceInNoShownPortLightsNothing)
{
    Ports ports;
    EXPECT_TRUE(ports.lit(&ports.loose).empty());
}

TEST(UsbLights, ThePathStopsAtTheRoomGiven)
{
    Ports ports;
    EXPECT_EQ(ports.lit(&ports.flash, 1), std::vector<int> { 2 });
}
