// Copyright 2026 Reion Wong <reionwong@gmail.com>
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <GLES3/gl3.h>
#include <gtest/gtest.h>

#include "egl_test_util.h"
#include "pixel_test_util.h"
#include "scene/overview_node.h"
#include "scene/scene.h"
#include "scene/surface_node.h"
#include "scene/window_animation.h"
#include "base/geometry.h"

using namespace cutefish;
using namespace cutefish::render;

namespace {

const base::Rect kViewport(0, 0, 32, 16);
constexpr base::Size kNative(64, 32);
const base::Rect kWindow(0, 0, 16, 16);
const base::RectF kPlace(16, 4, 8, 8);

class OverviewPixels : public testing::Test
{
protected:
    void SetUp() override
    {
        renderer = EglRendererTestAccess::create();
        ASSERT_TRUE(renderer);
        const EGLint attributes[] = {EGL_WIDTH, kNative.width(), EGL_HEIGHT, kNative.height(),
                                     EGL_NONE};
        const auto surface =
                eglCreatePbufferSurface(renderer->eglDisplay(), renderer->eglConfig(), attributes);
        ASSERT_NE(surface, EGL_NO_SURFACE);
        target = std::make_unique<EglRenderTarget>(renderer->eglDisplay(), surface, nullptr,
                                                   kNative);
        renderer->setOutputContext({"out", kViewport, kNative, 2, 0, 1});
        ASSERT_TRUE(renderer->beginFrame(target.get()));

        scene.setSize(kViewport.size());
        desktop->setGeometry(kViewport);
        window->setGeometry(kWindow);
        window->addChild(std::make_unique<scene::ColorNode>(Color {1, 0, 0, 1}))
                ->setGeometry(base::Rect(base::Point(), kWindow.size()));
        window->finish();
        node->setGeometry(kViewport);
        node->setBackdrop({desktop});
        scene::OverviewNode::Item item;
        item.windows = {window};
        item.to = kPlace;
        node->setItems({item}, false);
    }

    void TearDown() override
    {
        if (renderer && target)
            renderer->releaseTarget(target.get());
        target.reset();
        renderer.reset();
    }

    ui::Bitmap paint()
    {
        renderer->setOutputContext({"out", kViewport, kNative, 2, 0, 1});
        renderer->frameTime = double(now);
        renderer->clear({1, 0, 1, 1});
        container->render(*renderer);
        return test::readFramebuffer(kNative).mirrored(false, true);
    }

    // Logical coordinates to the pixel at their centre.
    static base::Point pixel(double x, double y) { return base::Point(int(x * 2), int(y * 2)); }

    int64_t now = 1000;
    scene::Scene scene;
    scene::Node *container =
            scene.root()->addChild(std::make_unique<scene::Node>("surfaces"));
    scene::ColorNode *desktop = static_cast<scene::ColorNode *>(
            container->addChild(std::make_unique<scene::ColorNode>(Color {0, 0, 1, 1})));
    scene::WindowAnimation *window = static_cast<scene::WindowAnimation *>(
            container->addChild(std::make_unique<scene::WindowAnimation>([this] {
                return double(now);
            })));
    scene::OverviewNode *node = static_cast<scene::OverviewNode *>(
            container->addChild(std::make_unique<scene::OverviewNode>([this] {
                return now;
            })));
    std::unique_ptr<EglRenderer> renderer;
    std::unique_ptr<EglRenderTarget> target;
};

} // namespace

TEST_F(OverviewPixels, AtRestTheDeskIsAsItIs)
{
    const ui::Bitmap image = paint();
    ASSERT_FALSE(image.isNull());
    EXPECT_EQ(test::kRed, test::pixelAt(image, pixel(8, 8)));
    EXPECT_EQ(test::kBlue, test::pixelAt(image, pixel(28, 8)));
}

TEST_F(OverviewPixels, TheWindowIsAtItsPlaceOverTheDesktop)
{
    node->jumpTo(1);
    const ui::Bitmap image = paint();
    ASSERT_FALSE(image.isNull());
    EXPECT_EQ(test::kRed, test::pixelAt(image, pixel(20, 8)));
    EXPECT_EQ(test::kRed, image.pixel(32, 8));
    EXPECT_EQ(test::kRed, image.pixel(47, 23));
    const uint32_t desktopPixel = test::pixelAt(image, pixel(4, 4));
    EXPECT_EQ(0, test::red(desktopPixel));
    EXPECT_NEAR(255, test::blue(desktopPixel), 2);
    EXPECT_EQ(desktopPixel, image.pixel(31, 8));
    EXPECT_EQ(desktopPixel, image.pixel(48, 8));
    EXPECT_EQ(desktopPixel, image.pixel(40, 7));
    EXPECT_EQ(desktopPixel, image.pixel(40, 24));
}

TEST_F(OverviewPixels, HalfwayTheWindowIsHalfwayThere)
{
    node->animateTo(1);
    while (node->progress(double(now)) < 0.5)
        ++now;
    const double progress = node->progress(double(now));
    const base::RectF rect = node->presentedRect(0, progress, double(now));
    const ui::Bitmap image = paint();
    EXPECT_EQ(test::kRed, test::pixelAt(image, pixel(rect.center().x(), rect.center().y())));
    EXPECT_NE(test::kRed, test::pixelAt(image, pixel(rect.right() + 1, rect.center().y())));
}

TEST_F(OverviewPixels, AnOpaqueRegionOverAnAlphaBufferReplacesTheLastFrame)
{
    auto *surface = static_cast<scene::SurfaceNode *>(
            container->addChild(std::make_unique<scene::SurfaceNode>()));
    container->reorderChildren({surface, desktop, window, node});
    surface->setGeometry(kViewport);
    surface->setOpaque(true);
    std::vector<uint8_t> pixels(kNative.width() * kNative.height() * 4, 0);
    for (size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i + 1] = 128;
        pixels[i + 3] = 128;
    }
    surface->setTexture(renderer->createTexture(kNative, pixels.data(), kNative.width() * 4,
                                                PixelFormat::Rgba8888));
    node->setBackdrop({surface});
    node->jumpTo(1);
    const ui::Bitmap image = paint();
    ASSERT_FALSE(image.isNull());
    const uint32_t desktopPixel = test::pixelAt(image, pixel(4, 4));
    EXPECT_EQ(0, test::red(desktopPixel));
    EXPECT_EQ(0, test::blue(desktopPixel));
    EXPECT_EQ(255, test::alpha(desktopPixel));
}

TEST_F(OverviewPixels, ADesktopDrawnThroughItsSnapshotReplacesTheLastFrame)
{
    auto *desk = static_cast<scene::WindowAnimation *>(
            container->addChild(std::make_unique<scene::WindowAnimation>([this] {
                return double(now);
            })));
    container->reorderChildren({desk, desktop, window, node});
    desk->setGeometry(kViewport);
    auto *surface = static_cast<scene::SurfaceNode *>(
            desk->addChild(std::make_unique<scene::SurfaceNode>()));
    surface->setGeometry(base::Rect(base::Point(), kViewport.size()));
    surface->setOpaque(true);
    const std::vector<uint8_t> pixels(kNative.width() * kNative.height() * 4, 255);
    surface->setTexture(renderer->createTexture(kNative, pixels.data(), kNative.width() * 4,
                                                PixelFormat::Rgbx8888));
    desk->finish();
    node->setBackdrop({desk});
    node->jumpTo(1);
    const ui::Bitmap image = paint();
    ASSERT_FALSE(image.isNull());
    const uint32_t desktopPixel = test::pixelAt(image, pixel(4, 4));
    EXPECT_EQ(test::green(desktopPixel), test::red(desktopPixel));
    EXPECT_EQ(test::green(desktopPixel), test::blue(desktopPixel));
    EXPECT_NEAR(255, test::green(desktopPixel), 2);
    EXPECT_EQ(255, test::alpha(desktopPixel));
}

TEST_F(OverviewPixels, AnOpaqueDesktopDrawnInPlaceStaysOpaque)
{
    auto *surface = static_cast<scene::SurfaceNode *>(
            container->addChild(std::make_unique<scene::SurfaceNode>()));
    container->reorderChildren({surface, desktop, window, node});
    surface->setGeometry(kViewport);
    surface->setOpaque(true);
    const std::vector<uint8_t> pixels(kNative.width() * kNative.height() * 4, 255);
    surface->setTexture(renderer->createTexture(kNative, pixels.data(), kNative.width() * 4,
                                                PixelFormat::Rgbx8888));
    node->setBackdrop({surface});
    node->jumpTo(1);
    const ui::Bitmap image = paint();
    ASSERT_FALSE(image.isNull());
    const uint32_t desktopPixel = test::pixelAt(image, pixel(4, 4));
    EXPECT_EQ(255, test::alpha(desktopPixel));
    EXPECT_NEAR(255, test::green(desktopPixel), 2);
}

TEST_F(OverviewPixels, TheDesktopIconsFadeOutOnTheWayIn)
{
    auto *icons = static_cast<scene::ColorNode *>(
            container->addChild(std::make_unique<scene::ColorNode>(Color {0, 1, 0, 1})));
    container->reorderChildren({desktop, icons, window, node});
    icons->setGeometry(base::Rect(0, 0, 8, 8));
    node->setFadingBackdrop({icons});

    node->animateTo(1);
    while (node->progress(double(now)) < 0.5)
        ++now;
    const double progress = node->progress(double(now));
    const uint32_t halfway = test::pixelAt(paint(), pixel(4, 4));
    EXPECT_NEAR(255 * (1 - progress), test::green(halfway), 3);
    EXPECT_NEAR(255 * progress, test::blue(halfway), 3);

    node->jumpTo(1);
    const ui::Bitmap image = paint();
    ASSERT_FALSE(image.isNull());
    const uint32_t shown = test::pixelAt(image, pixel(4, 4));
    EXPECT_EQ(0, test::green(shown));
    EXPECT_EQ(test::pixelAt(image, pixel(12, 4)), shown);
}

TEST_F(OverviewPixels, LinearLightMipmappingPreservesPhysicalMidGrayOnCheckerboard)
{
    // 16x16 black/white checkerboard (0 and 255 in sRGB).
    // Naive sRGB mipmapping averages to ~128; linear-light mipmapping averages
    // 0.5 linear light -> linearToSrgb(0.5) * 255 ≈ 188.
    constexpr int kSide = 16;
    std::vector<uint8_t> pixels(kSide * kSide * 4, 255);
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < kSide; ++x) {
            const uint8_t value = ((x + y) & 1) ? 255 : 0;
            const size_t offset = (size_t(y) * kSide + x) * 4;
            pixels[offset + 0] = value;
            pixels[offset + 1] = value;
            pixels[offset + 2] = value;
            pixels[offset + 3] = 255;
        }
    }
    auto texture = renderer->createTexture(base::Size(kSide, kSide), pixels.data(), kSide * 4,
                                           PixelFormat::Rgba8888);
    ASSERT_TRUE(texture);
    texture->contentOpaque = true;
    renderer->enableTrilinearFiltering(texture.get());

    // 1:1 draw (8x8 logical at 2x scale = 16x16 device pixels) preserves level 0 exactly.
    renderer->setOutputContext({"out", kViewport, kNative, 2, 0, 1});
    renderer->clear({0, 0, 0, 1});
    renderer->drawTextureF(texture.get(), base::RectF(0, 0, 8, 8), 1.0f);
    // Downscaled draw (2x2 logical at 2x scale = 4x4 device pixels -> mip level 2).
    renderer->drawTextureF(texture.get(), base::RectF(12, 2, 2, 2), 1.0f);
    const ui::Bitmap image = test::readFramebuffer(kNative).mirrored(false, true);
    ASSERT_FALSE(image.isNull());

    EXPECT_EQ(0, test::red(image.pixel(0, 0)));
    EXPECT_EQ(255, test::red(image.pixel(1, 0)));

    const uint32_t downscaled = image.pixel(25, 5);
    EXPECT_NEAR(188, test::red(downscaled), 4);
    EXPECT_NEAR(188, test::green(downscaled), 4);
    EXPECT_NEAR(188, test::blue(downscaled), 4);
    EXPECT_EQ(255, test::alpha(downscaled));
}

TEST_F(OverviewPixels, LinearLightMipmappingPreservesPremultipliedAlphaEdge)
{
    // Alternating opaque white and fully transparent pixels.
    // Energy-weighted linear downscale must keep straight RGB = 1.0 and alpha = 0.5,
    // so premultiplied sRGB is (128, 128, 128, 128) with no dark halo.
    constexpr int kSide = 8;
    std::vector<uint8_t> pixels(kSide * kSide * 4, 0);
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < kSide; ++x) {
            if (((x + y) & 1) == 0) {
                const size_t offset = (size_t(y) * kSide + x) * 4;
                pixels[offset + 0] = 255;
                pixels[offset + 1] = 255;
                pixels[offset + 2] = 255;
                pixels[offset + 3] = 255;
            }
        }
    }
    auto texture = renderer->createTexture(base::Size(kSide, kSide), pixels.data(), kSide * 4,
                                           PixelFormat::Rgba8888);
    ASSERT_TRUE(texture);
    renderer->enableTrilinearFiltering(texture.get());

    renderer->setOutputContext({"out", kViewport, kNative, 2, 0, 1});
    renderer->clear({0, 0, 0, 0});
    // 1x1 logical at 2x scale = 2x2 device pixels -> mip level 2.
    renderer->drawTextureF(texture.get(), base::RectF(4, 4, 1, 1), 1.0f);
    const ui::Bitmap image = test::readFramebuffer(kNative).mirrored(false, true);
    ASSERT_FALSE(image.isNull());

    const uint32_t sample = image.pixel(8, 8);
    EXPECT_NEAR(128, test::red(sample), 4);
    EXPECT_NEAR(128, test::green(sample), 4);
    EXPECT_NEAR(128, test::blue(sample), 4);
    EXPECT_NEAR(128, test::alpha(sample), 4);
}

TEST_F(OverviewPixels, LinearLightMipmappingHandlesOddNpotDimensions)
{
    // 15x15 solid mid-value sRGB (180, 120, 60) must remain uniform across
    // odd-dimension polyphase mip levels (15 -> 7 -> 3 -> 1) without darkening
    // or edge weight drift.
    constexpr int kSide = 15;
    std::vector<uint8_t> pixels(kSide * kSide * 4);
    for (size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i + 0] = 180;
        pixels[i + 1] = 120;
        pixels[i + 2] = 60;
        pixels[i + 3] = 255;
    }
    auto texture = renderer->createTexture(base::Size(kSide, kSide), pixels.data(), kSide * 4,
                                           PixelFormat::Rgba8888);
    ASSERT_TRUE(texture);
    texture->contentOpaque = true;
    renderer->enableTrilinearFiltering(texture.get());

    renderer->setOutputContext({"out", kViewport, kNative, 2, 0, 1});
    renderer->clear({0, 0, 0, 1});
    // 1.5x1.5 logical at 2x scale = 3x3 device pixels -> mip level 2 (3x3).
    renderer->drawTextureF(texture.get(), base::RectF(4, 4, 1.5, 1.5), 1.0f);
    const ui::Bitmap image = test::readFramebuffer(kNative).mirrored(false, true);
    ASSERT_FALSE(image.isNull());

    const uint32_t sample = image.pixel(9, 9);
    EXPECT_NEAR(180, test::red(sample), 2);
    EXPECT_NEAR(120, test::green(sample), 2);
    EXPECT_NEAR(60, test::blue(sample), 2);
    EXPECT_EQ(255, test::alpha(sample));
}

TEST_F(OverviewPixels, DeskBarPreviewDirectRenderMatchesUncachedInactiveWindow)
{
    auto *inactiveWindow = static_cast<scene::WindowAnimation *>(
            container->addChild(std::make_unique<scene::WindowAnimation>([this] {
                return double(now);
            })));
    inactiveWindow->setGeometry(base::Rect(0, 0, 16, 16));
    inactiveWindow->addChild(std::make_unique<scene::ColorNode>(Color {0, 1, 0, 1}))
            ->setGeometry(base::Rect(0, 0, 16, 16));
    inactiveWindow->finish();
    inactiveWindow->setVisible(false);

    auto *deskBar = static_cast<scene::OverviewDeskBarNode *>(
            container->addChild(std::make_unique<scene::OverviewDeskBarNode>(node)));
    scene::OverviewDeskBarNode::Bar bar;
    bar.output = kViewport;
    bar.bounds = base::RectF(0, 0, 32, 16);
    scene::OverviewDeskBarNode::Desk desk;
    desk.id = 2;
    desk.bounds = base::RectF(4, 2, 16, 8);
    bar.desks = {desk};
    deskBar->setBars({bar});
    deskBar->setContent({desktop}, {{2, {inactiveWindow}}});

    node->jumpTo(1);
    const ui::Bitmap image = paint();
    ASSERT_FALSE(image.isNull());
    // Left half of the desk preview (4..12, 2..10) shows the green window at (0..16, 0..16).
    const uint32_t winPixel = test::pixelAt(image, pixel(8, 6));
    EXPECT_EQ(0, test::red(winPixel));
    EXPECT_NEAR(255, test::green(winPixel), 2);
    EXPECT_EQ(0, test::blue(winPixel));
    // Right half of the desk preview (12..20, 2..10) shows the black/empty background (desktop is ColorNode, not WallpaperNode).
    const uint32_t bgPixel = test::pixelAt(image, pixel(16, 6));
    EXPECT_EQ(0, test::red(bgPixel));
    EXPECT_EQ(0, test::green(bgPixel));
}
