/**
 * @file
 * @author Damir Zainullin <zaidamilda@gmail.com>
 * @brief Fixed-capacity vector with in-place storage.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <amon-internal/Test.hpp>
#include <amon/types/InplaceVector.hpp>

namespace amon::types {

// TESTS
#ifdef AMON_ENABLE_TESTS

namespace {

/// Element type counting its live instances to verify that elements are properly destroyed.
struct Tracked {
    static inline int liveCount = 0;

    Tracked() { ++liveCount; }

    Tracked(const Tracked& other) = delete;

    Tracked& operator=(const Tracked& other) = delete;

    ~Tracked() { --liveCount; }
};

} // namespace

TEST(AmonTypesInplaceVector, InplaceVectorResizeGrowsToRequestedSize)
{
    InplaceVector<int, 4> vec;

    vec.resize(3);

    EXPECT_EQ(vec.size(), 3U);
    EXPECT_EQ(vec.end() - vec.begin(), 3);
}

TEST(AmonTypesInplaceVector, InplaceVectorResizeKeepsExistingElementsWhenGrowing)
{
    InplaceVector<int, 4> vec;
    vec.pushBack(1);
    vec.pushBack(2);

    vec.resize(4);

    EXPECT_EQ(vec.size(), 4U);
    EXPECT_EQ(vec[0], 1);
    EXPECT_EQ(vec[1], 2);
}

TEST(AmonTypesInplaceVector, InplaceVectorResizeRemovesTrailingElementsWhenShrinking)
{
    InplaceVector<int, 4> vec;
    vec.pushBack(1);
    vec.pushBack(2);
    vec.pushBack(3);

    vec.resize(1);

    EXPECT_EQ(vec.size(), 1U);
    EXPECT_EQ(vec[0], 1);
}

TEST(AmonTypesInplaceVector, InplaceVectorResizeToZeroEmptiesVector)
{
    InplaceVector<int, 4> vec;
    vec.pushBack(1);
    vec.pushBack(2);

    vec.resize(0);

    EXPECT_TRUE(vec.empty());
    EXPECT_EQ(vec.begin(), vec.end());
}

TEST(AmonTypesInplaceVector, InplaceVectorResizeToSameSizeKeepsElements)
{
    InplaceVector<int, 4> vec;
    vec.pushBack(1);
    vec.pushBack(2);

    vec.resize(2);

    EXPECT_EQ(vec.size(), 2U);
    EXPECT_EQ(vec[0], 1);
    EXPECT_EQ(vec[1], 2);
}

TEST(AmonTypesInplaceVector, InplaceVectorResizeToCapacityFillsVector)
{
    InplaceVector<int, 3> vec;

    vec.pushBack(1);

    vec.resize(vec.capacity());

    EXPECT_TRUE(vec.full());
    EXPECT_EQ(vec.size(), 3U);
    EXPECT_EQ(vec.front(), 1);
}

TEST(AmonTypesInplaceVector, InplaceVectorResizeThrowsWhenCountExceedsCapacity)
{
    InplaceVector<int, 2> vec;
    vec.pushBack(1);

    EXPECT_THROW(vec.resize(3), std::length_error);

    EXPECT_EQ(vec.size(), 1U);
    EXPECT_EQ(vec[0], 1);
}

TEST(AmonTypesInplaceVector, InplaceVectorResizeConstructsAndDestroysNonTrivialElements)
{
    Tracked::liveCount = 0;

    {
        InplaceVector<Tracked, 4> vec;

        vec.resize(3);
        EXPECT_EQ(vec.size(), 3U);
        EXPECT_EQ(Tracked::liveCount, 3);

        vec.resize(1);
        EXPECT_EQ(vec.size(), 1U);
        EXPECT_EQ(Tracked::liveCount, 1);

        vec.resize(2);
        EXPECT_EQ(vec.size(), 2U);
        EXPECT_EQ(Tracked::liveCount, 2);

        vec.resize(0);
        EXPECT_EQ(Tracked::liveCount, 0);
    }

    EXPECT_EQ(Tracked::liveCount, 0);
}

#endif // AMON_ENABLE_TESTS

} // namespace amon::types
