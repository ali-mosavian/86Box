/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of a board's usual processor and memory, as a new
 *          machine takes them, on made-up lists.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_hardware_usual.hpp"

using namespace usual;

/* The middle of the board's range on a doubling scale, down to a size it
   lists: 8 MB to 1 GB gives 64 MB, 1 to 16 MB gives 4 MB */
TEST(Usual, MemoryIsTheMiddleOfTheBoardsRange)
{
    const std::vector<int> big { 8192, 16384, 32768, 49152, 65536, 98304, 131072, 262144, 524288, 1048576 };
    EXPECT_EQ(memory(big, 8192, 1048576), 65536);
    const std::vector<int> small { 1024, 2048, 3072, 4096, 8192, 12288, 16384 };
    EXPECT_EQ(memory(small, 1024, 16384), 4096);
}

/* A board that takes one size, or lists none under the middle, takes its
   smallest */
TEST(Usual, MemoryHasAFloor)
{
    EXPECT_EQ(memory({ 640 }, 640, 640), 640);
    EXPECT_EQ(memory({ 4096, 65536 }, 64, 65536), 4096);
    EXPECT_EQ(memory({}, 64, 640), 64);
}

/* The fastest the board takes in its own socket: not one it takes only
   through an adapter, nor the slow out-of-spec speeds first in a list */
TEST(Usual, ProcessorIsTheFastestInTheBoardsOwnSocket)
{
    const std::vector<Processor> taken {
        { 1, 66666666, true },
        { 2, 450000000, true },
        { 3, 400000000, true },
        { 4, 733000000, false },
    };
    EXPECT_EQ(processor(taken), 2);
}

/* A board whose processors all come through an adapter takes the fastest;
   one that takes none keeps what it has */
TEST(Usual, ProcessorWithoutAnOwnSocket)
{
    EXPECT_EQ(processor({ { 7, 100000000, false }, { 8, 200000000, false } }), 8);
    EXPECT_EQ(processor({}), -1);
}
