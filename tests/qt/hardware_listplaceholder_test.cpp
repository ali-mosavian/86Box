/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of a list field's text cells whose placeholder follows
 *          another cell of the row, as an FM radio station's programme
 *          follows its source.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "listfield_host.hpp"
#include "qstring_print.hpp"

#include <gtest/gtest.h>

TEST(ListPlaceholder, ACellsPlaceholderFollowsItsRowsSource)
{
    ListHost host;
    ASSERT_TRUE(host.open(QStringLiteral(R"({
        key: "stations",
        kind: "list",
        columns: [
            { key: "source", kind: "choice", width: 150, choices: [ { value: 0, text: "Audio file" }, { value: 1, text: "Network stream" }, { value: 3, text: "Test tone" }, { value: 4, text: "Other" } ] },
            { key: "path", width: 300, placeholder: "Anything",
              placeholders: { by: "source", texts: { "0": "Audio or video file", "1": "Stream address", "3": "Tone in Hz, 1000 if empty" } } }
        ],
        value: [ { source: 0, path: "" }, { source: 1, path: "" }, { source: 3, path: "" }, { source: 4, path: "" } ]
    })")))
        << qPrintable(host.error);

    QStringList shown;
    for (QQuickItem *field : itemsOf(host.quick->contentItem(), "TextField"))
        shown << field->property("placeholderText").toString();
    EXPECT_EQ(shown, (QStringList { "Audio or video file", "Stream address", "Tone in Hz, 1000 if empty", "Anything" }));
}
