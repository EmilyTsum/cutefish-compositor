#include <gtest/gtest.h>

#include "render/egl_yuv_hints.h"

namespace cutefish::render {

TEST(EglYuvHints, LeavesRgbAndUnknownFormatsAlone)
{
    constexpr uint32_t formats[] = {DRM_FORMAT_ARGB8888, DRM_FORMAT_XRGB2101010, DRM_FORMAT_INVALID};
    for (uint32_t format : formats) {
        std::vector<EGLint> attributes{EGL_WIDTH, 32};
        appendEglYuvHints(attributes, format, {YuvMatrix::Bt2020, YuvRange::Full});
        EXPECT_EQ(attributes, (std::vector<EGLint>{EGL_WIDTH, 32}));
    }
}

#ifdef EGL_EXT_image_dma_buf_import
TEST(EglYuvHints, SelectsMatrixAndRangeIndependently)
{
    const auto check = [](uint32_t format, YuvEncoding encoding, EGLint matrix, EGLint range) {
        std::vector<EGLint> attributes;
        appendEglYuvHints(attributes, format, encoding);
        EXPECT_EQ(attributes, (std::vector<EGLint>{EGL_YUV_COLOR_SPACE_HINT_EXT, matrix,
                                                   EGL_SAMPLE_RANGE_HINT_EXT, range}));
    };
    check(DRM_FORMAT_NV12, {}, EGL_ITU_REC709_EXT, EGL_YUV_NARROW_RANGE_EXT);
    check(DRM_FORMAT_YUV420, {YuvMatrix::Bt601, YuvRange::Full},
          EGL_ITU_REC601_EXT, EGL_YUV_FULL_RANGE_EXT);
#ifdef EGL_ITU_REC2020_EXT
    check(DRM_FORMAT_P010, inferredYuvEncoding(core::ColorDescription::bt2020()),
          EGL_ITU_REC2020_EXT, EGL_YUV_NARROW_RANGE_EXT);
#endif
}
#endif

TEST(EglYuvHints, InfersVideoRangeForSurfacePrimaries)
{
    auto color = core::ColorDescription::srgb();
    EXPECT_EQ(inferredYuvEncoding(color), YuvEncoding{});
    color.namedPrimaries = core::NamedPrimaries::Custom;
    color.primaries.green = {0.290f, 0.600f};
    EXPECT_EQ(inferredYuvEncoding(color).matrix, YuvMatrix::Bt601);
    color.primaries = core::ColorPrimaries::bt2020();
    EXPECT_EQ(inferredYuvEncoding(color).matrix, YuvMatrix::Bt2020);
    EXPECT_EQ(inferredYuvEncoding(color).range, YuvRange::Narrow);
}

} // namespace cutefish::render
