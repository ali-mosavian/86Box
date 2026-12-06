/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of parts whose changes are done at once on a running
 *          machine for some values only, as a port taking a device that
 *          can be plugged in while it runs, and of how such a change is
 *          written.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_parts.hpp"

#include <gtest/gtest.h>

using namespace parts;

namespace {

/* A pretend port: "printer" can be plugged in while the machine runs,
   "modem" only at a restart */
struct Port {
    QString     device = QStringLiteral("none");
    QStringList written;
};

class LiveParts : public ::testing::Test {
protected:
    void SetUp() override
    {
        Part port("lpt", "ports", "choice", "LPT1");
        port.read    = [this] { return p.device; };
        port.write   = [this](const QVariant &v) { p.device = v.toString(); p.written << "write " + v.toString(); };
        port.live    = [this](const QVariant &v) { p.device = v.toString(); p.written << "live " + v.toString(); };
        port.choices = [](const Draft &) {
            return Choices {
                { QStringLiteral("none"),    QStringLiteral("None")    },
                { QStringLiteral("printer"), QStringLiteral("Printer") },
                { QStringLiteral("modem"),   QStringLiteral("Modem")   },
            };
        };
        port.applies = [](const Draft &d) {
            return (d.value("lpt") == QStringLiteral("modem")) ? Apply::Restart : Apply::Live;
        };
        parts.add(port);
        parts.load();
    }

    Port   p;
    Engine parts;
};

}

/* The draft decides: a device that plugs in while running is done at once,
   another waits for the restart and says so */
TEST_F(LiveParts, TheDraftDecidesWhenAChangeIsDone)
{
    ASSERT_TRUE(parts.set("lpt", QStringLiteral("printer")));
    EXPECT_EQ(parts.differing(Apply::Live), QStringList { "lpt" });
    EXPECT_TRUE(parts.differing(Apply::Restart).isEmpty());
    EXPECT_FALSE(parts.row(*parts.part("lpt"), true).contains("waiting"));

    ASSERT_TRUE(parts.set("lpt", QStringLiteral("modem")));
    EXPECT_TRUE(parts.differing(Apply::Live).isEmpty());
    EXPECT_EQ(parts.differing(Apply::Restart), QStringList { "lpt" });
    EXPECT_TRUE(parts.row(*parts.part("lpt"), true).value("waiting").toBool());
}

/* A change done at once is written the live way; at a restart, or while
   the machine is off, the plain way */
TEST_F(LiveParts, AChangeDoneAtOnceIsWrittenTheLiveWay)
{
    ASSERT_TRUE(parts.set("lpt", QStringLiteral("printer")));
    parts.writeLive(parts.differing(Apply::Live));
    EXPECT_EQ(p.written, QStringList { "live printer" });

    ASSERT_TRUE(parts.set("lpt", QStringLiteral("modem")));
    parts.write(parts.differing(Apply::Restart));
    EXPECT_EQ(p.written, (QStringList { "live printer", "write modem" }));
}

/* A part with no live way of its own is written the plain way */
TEST_F(LiveParts, APartWithNoLiveWayIsWrittenPlainly)
{
    Part volume("volume", "sound", "number", "Volume");
    int  level   = 1;
    volume.read  = [&level] { return level; };
    volume.write = [&level](const QVariant &v) { level = v.toInt(); };
    volume.apply = Apply::Live;
    parts.add(volume);
    parts.load();

    ASSERT_TRUE(parts.set("volume", 4));
    parts.writeLive(parts.differing(Apply::Live));
    EXPECT_EQ(level, 4);
}

/* A drive whose one change is a setting done at once, as a CD drive's
   EDC/ECC check, goes in at once; any other change waits */
TEST(DriveSettings, OnlyTheLiveSettingsDiffering)
{
    const QVariantMap now {
        { "bus",   1    },
        { "speed", 8    },
        { "check", true }
    };
    QVariantMap       wanted = now;
    const QStringList live { "check" };

    wanted["check"] = false;
    EXPECT_TRUE(differsOnlyIn(now, wanted, live));

    wanted["speed"] = 24;
    EXPECT_FALSE(differsOnlyIn(now, wanted, live));

    EXPECT_FALSE(differsOnlyIn({}, wanted, live));
    EXPECT_FALSE(differsOnlyIn(now, {}, live));
}
