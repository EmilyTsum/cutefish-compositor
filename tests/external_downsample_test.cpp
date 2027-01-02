#include <gtest/gtest.h>

#include "render/external_downsample.h"

namespace cutefish::render {
namespace {

constexpr float quad[] = {-1, 1, 1, 1, -1, -1, 1, -1};
constexpr float full[] = {0, 0, 1, 0, 0, 1, 1, 1};

TEST(ExternalDownsample, UsesPhysicalPixelsAndLargestRatio)
{
    EXPECT_EQ(externalDownsample(quad, full, 100, 100, 100, 100).gridSize, 0);
    EXPECT_EQ(externalDownsample(quad, full, 100, 100, 149, 100).gridSize, 0);
    EXPECT_EQ(externalDownsample(quad, full, 100, 100, 150, 100).gridSize, 2);
    EXPECT_EQ(externalDownsample(quad, full, 100, 100, 100, 349).gridSize, 2);
    EXPECT_EQ(externalDownsample(quad, full, 100, 100, 100, 350).gridSize, 4);
    EXPECT_EQ(externalDownsample(quad, full, 200, 200, 100, 350).gridSize, 2);
    EXPECT_EQ(externalDownsample(quad, full, 0, 100, 850, 850).gridSize, 0);
    EXPECT_EQ(externalDownsample(quad, full, 100, 100, 850, 0).gridSize, 0);
}

TEST(ExternalDownsample, RotatedCropWithInvertedV)
{
    const float uv[] = {0.25f, 0.75f, 0.25f, 0.25f, 0.75f, 0.75f, 0.75f, 0.25f};
    const auto sample = externalDownsample(quad, uv, 100, 50, 200, 400);
    EXPECT_EQ(sample.gridSize, 2);
    EXPECT_FLOAT_EQ(sample.stepX[0], 0);
    EXPECT_FLOAT_EQ(sample.stepX[1], -0.005f);
    EXPECT_FLOAT_EQ(sample.stepY[0], 0.01f);
    EXPECT_FLOAT_EQ(sample.stepY[1], 0);
    EXPECT_FLOAT_EQ(sample.uvMin[0], 0.2525f);
    EXPECT_FLOAT_EQ(sample.uvMax[0], 0.7475f);
    EXPECT_FLOAT_EQ(sample.uvMin[1], 0.25125f);
    EXPECT_FLOAT_EQ(sample.uvMax[1], 0.74875f);
}

TEST(ExternalDownsample, QuarterTurnOutputAndMirroredSubTexelCrop)
{
    const float rotated[] = {-1, -1, -1, 1, 0, -1, 0, 1};
    const float uv[] = {0.501f, 0, 0.499f, 0, 0.501f, 1, 0.499f, 1};
    const auto sample = externalDownsample(rotated, uv, 200, 50, 100, 850);
    EXPECT_EQ(sample.gridSize, 4);
    EXPECT_FLOAT_EQ(sample.stepX[1], 0.01f);
    EXPECT_NEAR(sample.stepY[0], 0.00004f, 1e-9f);
    EXPECT_FLOAT_EQ(sample.uvMin[0], 0.5f);
    EXPECT_FLOAT_EQ(sample.uvMax[0], 0.5f);
}

} // namespace
} // namespace cutefish::render
