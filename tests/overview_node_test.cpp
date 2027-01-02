// Copyright 2026 Reion Wong <reionwong@gmail.com>
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <vector>

#include <gtest/gtest.h>

#include "fake_renderer.h"
#include "scene/overview_node.h"
#include "scene/scene.h"
#include "scene/wallpaper_node.h"
#include "scene/window_animation.h"
#include "base/geometry.h"

using namespace cutefish;
using Node = scene::OverviewNode;
using Track = scene::motion::FingerTrack;

namespace {

class FrameTexture : public render::Texture
{
public:
    explicit FrameTexture(base::Size size)
        : m_size(size)
    {
    }

    base::Size size() const override { return m_size; }

private:
    base::Size m_size;
};

class FrameRenderer : public testsupport::FakeRenderer
{
public:
    bool renderToTexture(std::unique_ptr<render::Texture> &texture, const base::Rect &bounds,
                         const std::function<void()> &paint) override
    {
        paint();
        if (!texture || texture->size() != bounds.size())
            texture = std::make_unique<FrameTexture>(bounds.size());
        return true;
    }

    void drawTextureF(render::Texture *texture, const base::RectF &target, float alpha) override
    {
        FakeRenderer::drawTextureF(texture, target, alpha);
        calls.back().target = target;
    }

    std::vector<render::Texture *> trilinear;

    void enableTrilinearFiltering(render::Texture *texture) override { trilinear.push_back(texture); }

    struct Outline {
        base::RectF bounds;
        float alpha = 0;
    };
    std::vector<Outline> outlines;

    void drawRoundedOutline(const render::RoundedShape &shape, const render::Color &color,
                            double) override
    {
        outlines.push_back({shape.bounds, color.a});
    }
};

const base::Rect kViewport(0, 0, 1000, 800);
const base::Rect kWindow(100, 100, 400, 300);
const base::RectF kPlace(600, 400, 200, 150);
constexpr int kSettleMs = 1500;

struct Fixture {
    int64_t now = 1000;
    scene::Scene scene;
    scene::Node *container =
            scene.root()->addChild(std::make_unique<scene::Node>("surfaces"));
    scene::ColorNode *desktop = static_cast<scene::ColorNode *>(
            container->addChild(std::make_unique<scene::ColorNode>(render::Color {0, 0, 1, 1})));
    scene::WindowAnimation *window = static_cast<scene::WindowAnimation *>(
            container->addChild(std::make_unique<scene::WindowAnimation>([this] {
                return double(now);
            })));
    Node *node = static_cast<Node *>(container->addChild(std::make_unique<Node>([this] {
        return now;
    })));
    FrameRenderer renderer;
    std::vector<double> finished;

    Fixture()
    {
        scene.setSize(kViewport.size());
        desktop->setGeometry(kViewport);
        window->setGeometry(kWindow);
        window->addChild(std::make_unique<scene::ColorNode>(render::Color {1, 0, 0, 1}))
                ->setGeometry(base::Rect(base::Point(), kWindow.size()));
        window->finish();
        node->setGeometry(kViewport);
        node->setBackdrop({desktop});
        node->setItems({item()}, false);
        node->setFinishedCallback([this](double target) {
            finished.push_back(target);
        });
    }

    Node::Item item(const base::RectF &to = kPlace) const
    {
        Node::Item item;
        item.windows = {window};
        item.to = to;
        item.title = "Window";
        return item;
    }

    void paint()
    {
        renderer.calls.clear();
        renderer.outlines.clear();
        renderer.setOutputContext({"out", kViewport, kViewport.size(), 1, 0, 0, {}});
        renderer.frameTime = double(now);
        container->render(renderer);
    }

    void settle()
    {
        paint();
        now += kSettleMs;
        paint();
    }

    base::RectF rect(double progress) const
    {
        return node->presentedRect(0, progress, double(now));
    }
};

base::RectF lerp(const base::RectF &a, const base::RectF &b, double t)
{
    return base::RectF(a.x() + (b.x() - a.x()) * t, a.y() + (b.y() - a.y()) * t,
                  a.width() + (b.width() - a.width()) * t,
                  a.height() + (b.height() - a.height()) * t);
}

} // namespace

TEST(OverviewNode, AtZeroItCoversNothingAndDrawsNothing)
{
    Fixture f;
    EXPECT_FALSE(f.node->isActive());
    EXPECT_EQ(scene::Node::Content::None, f.node->content());
    EXPECT_FALSE(f.node->occludesOutput(f.renderer));
    f.paint();
    const auto kinds = f.renderer.kinds();
    EXPECT_EQ(2, std::count(kinds.begin(), kinds.end(), "fill"));
}

TEST(OverviewNode, TheShortcutSetsOffAtOnceAndLandsOnTime)
{
    Fixture f;
    const int64_t start = f.now;
    f.node->animateTo(1);
    EXPECT_TRUE(f.node->isActive());
    EXPECT_TRUE(f.node->occludesOutput(f.renderer));
    double last = 0;
    while (f.now - start < int64_t(Node::kTransitionDurationMs)) {
        f.now += 4;
        f.paint();
        const double progress = f.node->progress(double(f.now));
        EXPECT_GE(progress, last);
        EXPECT_LE(progress, 1);
        last = progress;
        if (f.now - start == 4)
            EXPECT_LT(progress, 0.01);
        if (f.now - start == 32)
            EXPECT_GT(progress, 0.1);
    }
    EXPECT_EQ(1, last);
    f.paint();
    EXPECT_EQ(std::vector<double>({1}), f.finished);
    EXPECT_TRUE(f.node->isSettled());
    EXPECT_EQ(1, f.node->target());

    f.node->animateTo(0);
    f.settle();
    EXPECT_EQ(std::vector<double>({1, 0}), f.finished);
    EXPECT_FALSE(f.node->isActive());
}

TEST(OverviewNode, AWindowMovesFromWhereItIsToItsPlace)
{
    Fixture f;
    EXPECT_EQ(base::RectF(kWindow), f.rect(0));
    EXPECT_EQ(kPlace, f.rect(1));
    EXPECT_EQ(lerp(kWindow, kPlace, 0.5), f.rect(0.5));
}

TEST(OverviewNode, TheWindowIsDrawnScaledOntoItsPlace)
{
    Fixture f;
    f.node->jumpTo(1);
    f.paint();
    const double scale = kPlace.width() / kWindow.width();
    const base::RectF coverage = base::RectF(kWindow).adjusted(-64, -64, 64, 64);
    const base::RectF expected(kPlace.topLeft() + (coverage.topLeft() - kWindow.topLeft()) * scale,
                          coverage.size() * scale);
    const auto drawn = std::find_if(f.renderer.calls.begin(), f.renderer.calls.end(),
                                    [](const auto &call) {
                                        return call.kind == "texture";
                                    });
    ASSERT_NE(f.renderer.calls.end(), drawn);
    EXPECT_EQ(expected, drawn->target);
    EXPECT_EQ(1, f.renderer.trilinear.size());
    ASSERT_GE(f.renderer.calls.size(), 2);
    EXPECT_EQ("fill", f.renderer.calls[0].kind);
    EXPECT_FLOAT_EQ(1, f.renderer.calls[0].color.b);
    EXPECT_FLOAT_EQ(1, f.renderer.calls[0].color.a);
    for (const auto &call : f.renderer.calls) {
        const bool black = call.color.r == 0 && call.color.g == 0 && call.color.b == 0;
        EXPECT_FALSE(call.kind == "fill" && black && call.color.a > 0);
    }
}

TEST(OverviewNode, ADesktopShortOfTheOutputIsDrawnOverBlack)
{
    Fixture f;
    f.desktop->setGeometry(kViewport.adjusted(0, 0, 0, -100));
    f.node->jumpTo(1);
    f.paint();
    ASSERT_GE(f.renderer.calls.size(), 2);
    EXPECT_EQ("fill", f.renderer.calls[0].kind);
    EXPECT_EQ(kViewport, f.renderer.calls[0].rect);
    EXPECT_FLOAT_EQ(0, f.renderer.calls[0].color.b);
    EXPECT_FLOAT_EQ(1, f.renderer.calls[0].color.a);
    EXPECT_FLOAT_EQ(1, f.renderer.calls[1].color.b);
    EXPECT_FLOAT_EQ(1, f.renderer.calls[1].color.a);
}

TEST(OverviewNode, TheFingersMoveItAndStopAtTheEnds)
{
    Fixture f;
    f.node->startTracking();
    for (int step = 1; step <= 5; ++step) {
        f.now += 10;
        f.node->updateTracking(0.1, double(f.now));
    }
    const double shown = f.node->progress(double(f.now) + Track::kResampleLatencyMs);
    EXPECT_NEAR(0.5, shown, 1e-9);

    for (int step = 0; step < 20; ++step) {
        f.now += 10;
        f.node->updateTracking(0.1, double(f.now));
        EXPECT_LE(f.node->progress(double(f.now)), 1);
    }
    EXPECT_DOUBLE_EQ(1, f.node->progress(double(f.now) + 100));
    f.now += 10;
    f.node->updateTracking(-0.1, double(f.now));
    f.now += 100;
    EXPECT_LT(f.node->progress(double(f.now)), 1);
}

TEST(OverviewNode, AHeldReleaseGoesToTheNearerEndAndAFlickGoesOn)
{
    for (const bool flick : {false, true}) {
        SCOPED_TRACE(flick);
        Fixture f;
        f.node->startTracking();
        if (flick) {
            for (int step = 0; step < 4; ++step) {
                f.now += 8;
                f.node->updateTracking(0.3 / 4, double(f.now));
            }
        } else {
            for (int step = 0; step < 6; ++step) {
                f.now += 8;
                f.node->updateTracking(0.1, double(f.now));
            }
            for (int step = 0; step < 6; ++step) {
                f.now += 8;
                f.node->updateTracking(-0.05, double(f.now));
            }
            f.now += 150;
        }
        EXPECT_EQ(flick ? 1 : 0, f.node->endTracking(double(f.now)));
        f.settle();
        EXPECT_EQ(std::vector<double>({flick ? 1.0 : 0.0}), f.finished);
    }
}

TEST(OverviewNode, ReleasedItCarriesOnAtTheFingersSpeed)
{
    Fixture f;
    f.node->startTracking();
    for (int step = 0; step < 150; ++step) {
        f.now += 10;
        f.node->updateTracking(0.004, double(f.now));
    }
    EXPECT_EQ(1, f.node->endTracking(double(f.now)));
    const double now = double(f.now);
    const double speed = (f.node->progress(now + 0.01) - f.node->progress(now)) * 100000;
    EXPECT_NEAR(0.4, speed, 0.02);
    f.now += int64_t(Node::kTransitionDurationMs);
    f.paint();
    EXPECT_EQ(std::vector<double>({1}), f.finished);
    f.settle();
    EXPECT_EQ(std::vector<double>({1}), f.finished);
}

TEST(OverviewNode, ASlowReleaseSpeedsUpGentlyInsteadOfLunging)
{
    Fixture f;
    f.node->startTracking();
    for (int step = 0; step < 150; ++step) {
        f.now += 10;
        f.node->updateTracking(0.004, double(f.now));
    }
    ASSERT_EQ(1, f.node->endTracking(double(f.now)));
    const double start = double(f.now);
    const double from = f.node->progress(start);
    const double duration = Node::kTransitionDurationMs * std::sqrt(1 - from);
    const double average = (1 - from) / duration * 1000;
    double fastest = 0;
    for (double t = start; t < start + duration; t += 1)
        fastest = std::max(fastest, (f.node->progress(t + 1) - f.node->progress(t)) * 1000);
    EXPECT_LT(fastest, 2 * average);
}

TEST(OverviewNode, TheFingersCatchTheTweenWhereItIsShown)
{
    Fixture f;
    f.node->animateTo(1);
    f.now += 120;
    const double before = f.node->progress(double(f.now));
    ASSERT_GT(before, 0.1);
    ASSERT_LT(before, 0.9);
    f.node->startTracking();
    EXPECT_NEAR(before, f.node->progress(double(f.now)), 1e-9);
    f.node->updateTracking(0.1, double(f.now));
    f.now += 20;
    const double tracked = f.node->progress(double(f.now));
    f.node->animateTo(0);
    EXPECT_NEAR(tracked, f.node->progress(double(f.now)), 1e-9);
}

TEST(OverviewNode, ANewLayoutMovesWindowsThereOnATween)
{
    Fixture f;
    f.node->jumpTo(1);
    const base::RectF moved(200, 150, 300, 225);
    f.node->setItems({f.item(moved)}, true);
    EXPECT_EQ(kPlace, f.rect(1));
    f.now += 100;
    const base::RectF partway = f.rect(1);
    EXPECT_NE(kPlace, partway);
    EXPECT_NE(moved, partway);
    f.now += kSettleMs;
    EXPECT_EQ(moved, f.rect(1));

    const base::RectF dragged(700, 50, 300, 225);
    f.node->setDragged(0, dragged);
    EXPECT_EQ(dragged, f.rect(1));
    f.node->setItems({f.item(moved)}, true);
    EXPECT_EQ(dragged, f.rect(1));
    f.now += kSettleMs;
    EXPECT_EQ(moved, f.rect(1));
}

TEST(OverviewNode, TheTitleShowsOnceItIsIn)
{
    Fixture f;
    int painted = 0;
    f.node->setTextPainter([&painted](const std::string &, int, const render::Color &, double, int) {
        ++painted;
        ui::Bitmap image(60, 16, ui::Bitmap::Format::Rgba8888Premultiplied);
        image.fill(0xffffffff);
        return image;
    });
    f.node->setChrome({0, -1});
    f.node->animateTo(1);
    f.now += 16;
    f.paint();
    EXPECT_EQ(0, painted);
    f.settle();
    f.now += 1000;
    f.paint();
    EXPECT_EQ(1, painted);
    const auto targets = [&] {
        std::vector<base::RectF> result;
        for (const auto &call : f.renderer.calls) {
            if (call.kind == "texture")
                result.push_back(call.target);
        }
        return result;
    }();
    EXPECT_TRUE(std::any_of(targets.begin(), targets.end(), [](const base::RectF &target) {
        return target.size() == base::SizeF(60, 16) && kPlace.contains(target)
                && std::abs(target.center().x() - kPlace.center().x()) <= 1
                && std::abs(target.center().y() - kPlace.center().y()) <= 1;
    }));
}

TEST(OverviewNode, EveryWindowGetsTheOverviewsCornersShadowAndOutline)
{
    Fixture f;
    struct Drawn {
        base::RectF body;
        double radius;
        double uniform;
        float opacity;
    };
    std::vector<Drawn> shadows;
    std::vector<Drawn> outlines;
    scene::OverviewWindowFrame frame;
    frame.radius = 14;
    frame.shadow = [&](render::Renderer &, const scene::WindowAnimation &,
                       const render::RoundedShape &body, double uniform, float opacity, bool) {
        shadows.push_back({body.bounds, body.radius, uniform, opacity});
    };
    frame.outline = [&](render::Renderer &, const render::RoundedShape &body, float opacity) {
        outlines.push_back({body.bounds, body.radius, 1, opacity});
    };
    f.node->setWindowFrame(frame);

    f.node->jumpTo(1);
    f.paint();
    ASSERT_EQ(1, shadows.size());
    EXPECT_EQ(kPlace, shadows[0].body);
    EXPECT_EQ(7, shadows[0].radius);
    EXPECT_EQ(1, shadows[0].uniform);
    ASSERT_EQ(1, outlines.size());
    EXPECT_EQ(kPlace, outlines[0].body);
    EXPECT_FLOAT_EQ(1, outlines[0].opacity);

    shadows.clear();
    outlines.clear();
    f.node->jumpTo(0.5);
    f.paint();
    ASSERT_EQ(1, shadows.size());
    EXPECT_DOUBLE_EQ(14 * 0.75 / 2, shadows[0].radius);
    EXPECT_DOUBLE_EQ(0.5, shadows[0].uniform);
    ASSERT_EQ(1, outlines.size());
    EXPECT_FLOAT_EQ(0.5, outlines[0].opacity);
}

TEST(OverviewNode, ADraggedWindowIsDrawnOverTheDeskBar)
{
    Fixture f;
    f.container->addChild(std::make_unique<scene::OverviewDeskBarNode>(f.node));
    f.node->jumpTo(1);
    const base::RectF dragged(50, 20, 100, 75);
    f.node->setDragged(0, dragged);
    f.paint();
    std::vector<base::RectF> targets;
    for (const auto &call : f.renderer.calls) {
        if (call.kind == "texture")
            targets.push_back(call.target);
    }
    ASSERT_EQ(1, targets.size());
    const double scale = dragged.width() / kWindow.width();
    const base::RectF coverage = base::RectF(kWindow).adjusted(-64, -64, 64, 64);
    EXPECT_EQ(base::RectF(dragged.topLeft() + (coverage.topLeft() - kWindow.topLeft()) * scale,
                     coverage.size() * scale),
              targets[0]);
    EXPECT_EQ("texture", f.renderer.calls.back().kind);
}

namespace {

using Bar = scene::OverviewDeskBarNode::Bar;
using DeskBar = scene::OverviewDeskBarNode;

constexpr float kOutlineAlpha = 0.22f;

DeskBar::Desk barDesk(uintptr_t id, double x)
{
    DeskBar::Desk desk;
    desk.id = id;
    desk.bounds = base::RectF(x, 20, 100, 60);
    desk.name = std::format("Desk {}", id);
    return desk;
}

Bar bar(std::vector<DeskBar::Desk> desks, double newDeskX)
{
    Bar bar;
    bar.output = kViewport;
    bar.bounds = base::RectF(0, 0, 1000, 100);
    bar.desks = std::move(desks);
    bar.newDesk = base::RectF(newDeskX, 20, 50, 60);
    return bar;
}

} // namespace

TEST(OverviewNode, ABarPutUpAnewStandsWhereItIsPut)
{
    Fixture f;
    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    f.node->jumpTo(1);
    deskBar->setBars({bar({barDesk(1, 340), barDesk(2, 450)}, 560)});
    f.paint();
    ASSERT_EQ(2, f.renderer.outlines.size());
    EXPECT_EQ(base::RectF(340, 20, 100, 60), f.renderer.outlines[0].bounds);
    EXPECT_EQ(base::RectF(450, 20, 100, 60), f.renderer.outlines[1].bounds);
    EXPECT_FLOAT_EQ(kOutlineAlpha, f.renderer.outlines[1].alpha);
}

TEST(OverviewNode, TheBarsBackdropSpansTheTopAndFollowsTheAppearance)
{
    Fixture f;
    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    f.node->jumpTo(1);
    deskBar->setBars({bar({barDesk(1, 340)}, 450)});
    const base::Rect strip(0, 0, 1000, 100);
    for (const bool dark : {false, true}) {
        deskBar->setDarkMode(dark);
        f.renderer.calls.clear();
        f.paint();
        const auto fill = std::find_if(f.renderer.calls.begin(), f.renderer.calls.end(),
                                       [&](const auto &call) {
                                           return call.kind == "fill" && call.rect == strip;
                                       });
        ASSERT_NE(f.renderer.calls.end(), fill);
        EXPECT_EQ(dark, fill->color.r < 0.5f);
        EXPECT_LT(fill->color.a, 1);
    }
}

TEST(OverviewNode, OnlyTheActiveDeskIsRingedAndAPressedOneDims)
{
    Fixture f;
    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    f.node->jumpTo(1);
    DeskBar::Desk active = barDesk(1, 340);
    active.active = true;
    DeskBar::Desk pressed = barDesk(2, 450);
    pressed.pressed = true;
    deskBar->setBars({bar({active, pressed}, 560)});
    f.paint();
    ASSERT_EQ(2, f.renderer.outlines.size());
    EXPECT_EQ(base::RectF(337, 17, 106, 66), f.renderer.outlines[0].bounds);
    EXPECT_EQ(base::RectF(450, 20, 100, 60), f.renderer.outlines[1].bounds);
    EXPECT_FLOAT_EQ(kOutlineAlpha, f.renderer.outlines[1].alpha);
    const auto dims = std::count_if(f.renderer.calls.begin(), f.renderer.calls.end(),
                                    [](const auto &call) {
                                        return call.kind == "fill"
                                                && call.rect == base::Rect(450, 20, 100, 60)
                                                && call.color.r == 0 && call.color.a > 0
                                                && call.color.a < 1;
                                    });
    EXPECT_EQ(1, dims);
}

TEST(OverviewNode, ADraggedDeskFollowsAtOnceOverTheOnesThatEaseAside)
{
    Fixture f;
    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    f.node->jumpTo(1);
    deskBar->setBars({bar({barDesk(1, 340), barDesk(2, 450)}, 560)});
    f.paint();

    DeskBar::Desk dragged = barDesk(1, 420);
    dragged.dragged = true;
    deskBar->setBars({bar({barDesk(2, 340), dragged}, 560)});
    f.now += DeskBar::kShiftDurationMs / 2;
    f.paint();
    ASSERT_EQ(2, f.renderer.outlines.size());
    EXPECT_GT(f.renderer.outlines[0].bounds.x(), 340);
    EXPECT_LT(f.renderer.outlines[0].bounds.x(), 450);
    EXPECT_EQ(base::RectF(420, 20, 100, 60), f.renderer.outlines[1].bounds);

    deskBar->setBars({bar({barDesk(2, 340), barDesk(1, 450)}, 560)});
    f.now += DeskBar::kShiftDurationMs / 2;
    f.paint();
    EXPECT_GT(f.renderer.outlines[1].bounds.x(), 420);
    EXPECT_LT(f.renderer.outlines[1].bounds.x(), 450);
    f.now += DeskBar::kShiftDurationMs;
    f.paint();
    EXPECT_EQ(base::RectF(450, 20, 100, 60), f.renderer.outlines[1].bounds);
}

TEST(OverviewNode, ANewDeskScalesUpAndFadesInWhileTheRestMoveOver)
{
    Fixture f;
    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    f.node->jumpTo(1);
    deskBar->setBars({bar({barDesk(1, 400)}, 510)});
    f.paint();
    deskBar->setBars({bar({barDesk(1, 340), barDesk(2, 450)}, 560)});

    f.paint();
    ASSERT_EQ(1, f.renderer.outlines.size());
    EXPECT_EQ(base::RectF(400, 20, 100, 60), f.renderer.outlines[0].bounds);

    f.now += 125;
    f.paint();
    ASSERT_EQ(2, f.renderer.outlines.size());
    const base::RectF moving = f.renderer.outlines[0].bounds;
    EXPECT_LT(340, moving.x());
    EXPECT_GT(400, moving.x());
    EXPECT_EQ(base::SizeF(100, 60), moving.size());
    const base::RectF growing = f.renderer.outlines[1].bounds;
    EXPECT_EQ(20, growing.top());
    EXPECT_NEAR(500, growing.center().x(), 0.5);
    EXPECT_GT(100, growing.width());
    EXPECT_LT(10, growing.width());
    EXPECT_NEAR(kOutlineAlpha * 0.25f, f.renderer.outlines[1].alpha, 0.01f);

    f.now += kSettleMs;
    f.paint();
    ASSERT_EQ(2, f.renderer.outlines.size());
    EXPECT_EQ(base::RectF(340, 20, 100, 60), f.renderer.outlines[0].bounds);
    EXPECT_EQ(base::RectF(450, 20, 100, 60), f.renderer.outlines[1].bounds);
    EXPECT_FLOAT_EQ(kOutlineAlpha, f.renderer.outlines[1].alpha);
}

TEST(OverviewNode, ARemovedDeskFadesOutWhereItWasUnderTheRest)
{
    Fixture f;
    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    f.node->jumpTo(1);
    deskBar->setBars({bar({barDesk(1, 340), barDesk(2, 450)}, 560)});
    f.paint();
    deskBar->setBars({bar({barDesk(1, 400)}, 510)});

    f.now += 100;
    f.paint();
    ASSERT_EQ(2, f.renderer.outlines.size());
    EXPECT_EQ(base::RectF(450, 20, 100, 60), f.renderer.outlines[0].bounds);
    EXPECT_GT(kOutlineAlpha, f.renderer.outlines[0].alpha);
    EXPECT_LT(0, f.renderer.outlines[0].alpha);
    EXPECT_LT(340, f.renderer.outlines[1].bounds.x());
    EXPECT_GT(400, f.renderer.outlines[1].bounds.x());

    f.now += kSettleMs;
    f.paint();
    ASSERT_EQ(1, f.renderer.outlines.size());
    EXPECT_EQ(base::RectF(400, 20, 100, 60), f.renderer.outlines[0].bounds);
}

namespace {

class PreviewTexture : public render::Texture
{
public:
    PreviewTexture(base::Size size, int &live)
        : m_size(size)
        , m_live(live)
    {
        ++m_live;
    }

    ~PreviewTexture() override { --m_live; }

    base::Size size() const override { return m_size; }

private:
    base::Size m_size;
    int &m_live;
};

class PreviewRenderer : public FrameRenderer
{
public:
    bool renderToTexture(std::unique_ptr<render::Texture> &texture, const base::Rect &bounds,
                         const std::function<void()> &paint) override
    {
        if (bounds.size() != base::Size(100, 60))
            return FrameRenderer::renderToTexture(texture, bounds, paint);
        previewDraws.push_back(bounds);
        paint();
        if (!texture || texture->size() != bounds.size())
            texture = std::make_unique<PreviewTexture>(bounds.size(), previews);
        return true;
    }

    void drawBackgroundBlur(const base::Rect &bounds, int, const base::Rect &,
                            const render::GlassParams &, const ui::Path &, uint64_t owner) override
    {
        blurs.push_back({bounds, owner});
    }

    struct BlurCall {
        base::Rect bounds;
        uint64_t owner = 0;
    };

    int previews = 0;
    std::vector<base::Rect> previewDraws;
    std::vector<BlurCall> blurs;
};

} // namespace

TEST(OverviewNode, APreviewGoesWithItsDeskAndItsOutput)
{
    Fixture f;
    PreviewRenderer renderer;
    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    const auto paint = [&] {
        renderer.setOutputContext({"out", kViewport, kViewport.size(), 1, 0, 0, {}});
        renderer.frameTime = double(f.now);
        f.container->render(renderer);
        f.now += 16;
    };
    f.node->jumpTo(1);
    deskBar->setBars({bar({barDesk(1, 340), barDesk(2, 450)}, 560)});
    paint();
    paint();
    EXPECT_EQ(2, renderer.previews);

    deskBar->setBars({});
    EXPECT_EQ(2, renderer.previews);
    deskBar->setBars({bar({barDesk(1, 400)}, 510)});
    EXPECT_EQ(1, renderer.previews);

    Bar moved = bar({barDesk(1, 400)}, 510);
    moved.output = base::Rect(0, 0, 1200, 800);
    deskBar->setBars({moved});
    EXPECT_EQ(0, renderer.previews);
}

TEST(OverviewNode, PreviewsRedrawImmediatelyOnContentDamageAndSkipWhenUnchanged)
{
    Fixture f;
    PreviewRenderer renderer;
    auto *inactiveWindow = static_cast<scene::WindowAnimation *>(
            f.container->addChild(std::make_unique<scene::WindowAnimation>([&f] {
                return double(f.now);
            })));
    inactiveWindow->setGeometry(kWindow);
    inactiveWindow->addChild(std::make_unique<scene::ColorNode>(render::Color {0, 1, 0, 1}))
            ->setGeometry(base::Rect(base::Point(), kWindow.size()));
    inactiveWindow->finish();
    inactiveWindow->setVisible(false);

    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    const auto paint = [&] {
        renderer.previewDraws.clear();
        renderer.setOutputContext({"out", kViewport, kViewport.size(), 1, 0, 0, {}});
        renderer.frameTime = double(f.now);
        f.container->render(renderer);
    };

    f.node->jumpTo(1);
    DeskBar::Desk active = barDesk(1, 340);
    active.active = true;
    DeskBar::Desk inactive = barDesk(2, 450);
    deskBar->setBars({bar({active, inactive}, 560)});
    deskBar->setContent({f.desktop}, {{1, {f.window}}, {2, {inactiveWindow}}});

    // Initial frame renders all dirty previews at once (no 1-per-frame pop-in).
    paint();
    EXPECT_EQ(2, renderer.previews);
    EXPECT_EQ(2u, renderer.previewDraws.size());

    // Unchanged frames skip redraws even across long intervals.
    f.now += 16;
    paint();
    EXPECT_TRUE(renderer.previewDraws.empty());
    f.now += 1000;
    paint();
    EXPECT_TRUE(renderer.previewDraws.empty());

    // Active desk window content damage triggers immediate redraw (no 500ms wait).
    f.window->children().front()->notifyDamage(base::Rect(0, 0, 10, 10));
    f.now += 16;
    paint();
    ASSERT_EQ(1u, renderer.previewDraws.size());
    EXPECT_EQ(base::Rect(340, 20, 100, 60), renderer.previewDraws[0]);

    // Inactive desk window content damage also triggers immediate redraw.
    inactiveWindow->children().front()->notifyDamage(base::Rect(0, 0, 10, 10));
    f.now += 16;
    paint();
    ASSERT_EQ(1u, renderer.previewDraws.size());
    EXPECT_EQ(base::Rect(450, 20, 100, 60), renderer.previewDraws[0]);
}

TEST(OverviewNode, SetContentOnlyInvalidatesChangedDesks)
{
    Fixture f;
    PreviewRenderer renderer;
    auto *otherWindow = static_cast<scene::WindowAnimation *>(
            f.container->addChild(std::make_unique<scene::WindowAnimation>([&f] {
                return double(f.now);
            })));
    otherWindow->setGeometry(kWindow);
    otherWindow->addChild(std::make_unique<scene::ColorNode>(render::Color {0, 1, 0, 1}))
            ->setGeometry(base::Rect(base::Point(), kWindow.size()));
    otherWindow->finish();

    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    const auto paint = [&] {
        renderer.previewDraws.clear();
        renderer.setOutputContext({"out", kViewport, kViewport.size(), 1, 0, 0, {}});
        renderer.frameTime = double(f.now);
        f.container->render(renderer);
        f.now += 16;
    };

    f.node->jumpTo(1);
    deskBar->setBars({bar({barDesk(1, 340), barDesk(2, 450)}, 560)});
    deskBar->setContent({f.desktop}, {{1, {f.window}}, {2, {otherWindow}}});
    paint();
    ASSERT_EQ(2u, renderer.previewDraws.size());

    // Only desk 2's window list changes; desk 1 keeps its cached preview.
    deskBar->setContent({f.desktop}, {{1, {f.window}}, {2, {}}});
    paint();
    ASSERT_EQ(1u, renderer.previewDraws.size());
    EXPECT_EQ(base::Rect(450, 20, 100, 60), renderer.previewDraws[0]);

    // Calling setContent with identical lists invalidates nothing.
    deskBar->setContent({f.desktop}, {{1, {f.window}}, {2, {}}});
    paint();
    EXPECT_TRUE(renderer.previewDraws.empty());
}

TEST(OverviewNode, DeskBarBackdropBlurLeavesOwnerZeroToReuseScratchTexture)
{
    Fixture f;
    PreviewRenderer renderer;
    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    f.node->jumpTo(1);

    const base::Rect secondOutput(1000, 0, 800, 600);
    Bar first = bar({barDesk(1, 340)}, 450);
    Bar second = bar({barDesk(2, 1340)}, 1450);
    second.output = secondOutput;
    second.bounds = base::RectF(1000, 0, 800, 100);
    deskBar->setBars({first, second});

    const auto paintOutput = [&](const char *name, const base::Rect &output) {
        renderer.blurs.clear();
        renderer.setOutputContext({name, output, output.size(), 1, 0, 0, {}});
        renderer.frameTime = double(f.now);
        f.container->render(renderer);
        ASSERT_FALSE(renderer.blurs.empty());
        EXPECT_EQ(0u, renderer.blurs.back().owner);
    };

    paintOutput("a", kViewport);
    paintOutput("b", secondOutput);
    f.now += 16;
    paintOutput("a", kViewport);
    paintOutput("b", secondOutput);
}

TEST(OverviewNode, DeskBarBackdropBottomInterpolatesSmoothlyOnResize)
{
    Fixture f;
    PreviewRenderer renderer;
    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    f.node->jumpTo(1);

    Bar tall = bar({barDesk(1, 340)}, 450);
    tall.bounds = base::RectF(0, 0, 1000, 120);
    deskBar->setBars({tall});

    const auto backdropBottom = [&] {
        renderer.blurs.clear();
        renderer.setOutputContext({"out", kViewport, kViewport.size(), 1, 0, 0, {}});
        renderer.frameTime = double(f.now);
        f.container->render(renderer);
        return renderer.blurs.empty() ? 0 : renderer.blurs.back().bounds.bottom();
    };

    EXPECT_EQ(120, backdropBottom());

    Bar shorter = tall;
    shorter.bounds = base::RectF(0, 0, 1000, 80);
    deskBar->setBars({shorter});

    f.now += DeskBar::kShiftDurationMs / 2;
    const int midBottom = backdropBottom();
    EXPECT_LT(midBottom, 120);
    EXPECT_GT(midBottom, 80);

    f.now += kSettleMs;
    EXPECT_EQ(80, backdropBottom());
}

TEST(OverviewNode, DeskPreviewRendersUncachedAndUpdatingWindowsDirectlyInOnePass)
{
    Fixture f;

    class SnapshotCountingRenderer : public PreviewRenderer
    {
    public:
        bool renderToTexture(std::unique_ptr<render::Texture> &texture, const base::Rect &bounds,
                             const std::function<void()> &paint) override
        {
            if (bounds.size() != base::Size(100, 60))
                ++windowSnapshots;
            return PreviewRenderer::renderToTexture(texture, bounds, paint);
        }

        int windowSnapshots = 0;
    };

    SnapshotCountingRenderer renderer;
    auto *inactiveWindow = static_cast<scene::WindowAnimation *>(
            f.container->addChild(std::make_unique<scene::WindowAnimation>([&f] {
                return double(f.now);
            })));
    inactiveWindow->setGeometry(kWindow);
    inactiveWindow->addChild(std::make_unique<scene::ColorNode>(render::Color {0, 1, 0, 1}))
            ->setGeometry(base::Rect(base::Point(), kWindow.size()));
    inactiveWindow->finish();
    inactiveWindow->setVisible(false);

    auto *translucentWindow = static_cast<scene::WindowAnimation *>(
            f.container->addChild(std::make_unique<scene::WindowAnimation>([&f] {
                return double(f.now);
            })));
    translucentWindow->setGeometry(kWindow);
    translucentWindow->addChild(std::make_unique<scene::ColorNode>(render::Color {1, 1, 0, 1}))
            ->setGeometry(base::Rect(base::Point(), kWindow.size()));
    translucentWindow->finish();
    translucentWindow->setVisible(false);
    translucentWindow->setOpacity(0.5f);

    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    const auto paint = [&] {
        renderer.previewDraws.clear();
        renderer.windowSnapshots = 0;
        renderer.setOutputContext({"out", kViewport, kViewport.size(), 1, 0, 0, {}});
        renderer.frameTime = double(f.now);
        f.container->render(renderer);
    };

    // Only desk 2 has the uncached inactive window; OverviewNode itself renders f.window on desk 1.
    f.node->jumpTo(1);
    f.node->setItems({}, false);
    deskBar->setBars({bar({barDesk(1, 340), barDesk(2, 450)}, 560)});
    deskBar->setContent({f.desktop}, {{1, {f.window}}, {2, {inactiveWindow}}});

    // Initial uncached previews render directly without allocating any window snapshot FBO.
    paint();
    EXPECT_EQ(2u, renderer.previewDraws.size());
    EXPECT_EQ(0, renderer.windowSnapshots);

    // Frequent damage (e.g. live video) redraws the desk preview in 1 pass with 0 window snapshots.
    f.window->children().front()->notifyDamage(base::Rect(0, 0, 10, 10));
    inactiveWindow->children().front()->notifyDamage(base::Rect(0, 0, 10, 10));
    f.now += 16;
    paint();
    EXPECT_EQ(2u, renderer.previewDraws.size());
    EXPECT_EQ(0, renderer.windowSnapshots);

    // When OverviewNode has already baked a fresh snapshot for f.window, the preview reuses it
    // with 0 extra snapshots.
    f.node->setItems({f.item()}, false);
    f.now += 16;
    paint();
    // 1 snapshot from OverviewNode's tile; damage again only on desk bar reuses it.
    EXPECT_EQ(1, renderer.windowSnapshots);
    deskBar->invalidatePreviews();
    f.now += 16;
    paint();
    EXPECT_EQ(2u, renderer.previewDraws.size());
    EXPECT_EQ(0, renderer.windowSnapshots);

    // A translucent window (opacity < 1) safely falls back to the snapshot path.
    deskBar->setContent({f.desktop}, {{1, {f.window}}, {2, {translucentWindow}}});
    f.now += 16;
    paint();
    EXPECT_EQ(1u, renderer.previewDraws.size());
    EXPECT_EQ(1, renderer.windowSnapshots);
}

TEST(OverviewNode, FullscreenDeskPreviewSkipsWallpaperBackdrop)
{
    Fixture f;
    PreviewRenderer renderer;
    auto *wallpaper = static_cast<scene::WallpaperNode *>(
            f.container->addChild(std::make_unique<scene::WallpaperNode>()));
    wallpaper->setGeometry(kViewport);
    wallpaper->setColor(render::Color {0, 1, 1, 1});
    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    f.node->jumpTo(1);
    f.node->setItems({}, false);
    deskBar->setBars({bar({barDesk(1, 340), barDesk(2, 450)}, 560)});

    const base::Rect desk1Rect(340, 20, 100, 60);
    const base::Rect desk2Rect(450, 20, 100, 60);
    const auto countFills = [&](const base::Rect &rect, float r, float g, float b) {
        return int(std::count_if(renderer.calls.begin(), renderer.calls.end(),
                                 [&](const auto &call) {
                                     return call.kind == "fill" && call.rect == rect
                                             && call.color.r == r && call.color.g == g
                                             && call.color.b == b;
                                 }));
    };

    const auto paint = [&] {
        renderer.calls.clear();
        renderer.setOutputContext({"out", kViewport, kViewport.size(), 1, 0, 0, {}});
        renderer.frameTime = double(f.now);
        f.container->render(renderer);
    };

    // Both normal desks render the WallpaperNode backdrop in their previews.
    deskBar->setContent({wallpaper}, {{1, {}, false}, {2, {}, false}});
    paint();
    EXPECT_EQ(1, countFills(desk1Rect, 0.0f, 1.0f, 1.0f));
    EXPECT_EQ(1, countFills(desk2Rect, 0.0f, 1.0f, 1.0f));

    // Switching desk 2 to fullscreen skips m_backdrop for desk 2 and renders pure black instead.
    deskBar->setContent({wallpaper}, {{1, {}, false}, {2, {}, true}});
    deskBar->invalidatePreviews();
    f.now += 16;
    paint();
    EXPECT_EQ(1, countFills(desk1Rect, 0.0f, 1.0f, 1.0f));
    EXPECT_EQ(0, countFills(desk2Rect, 0.0f, 1.0f, 1.0f));
    EXPECT_GE(countFills(desk2Rect, 0.0f, 0.0f, 0.0f), 1);
}

TEST(OverviewNode, DeskBarPreviewRegeneratesWhenOutputColorDescriptionChanges)
{
    Fixture f;
    class CountingPreviewRenderer : public PreviewRenderer
    {
    public:
        bool renderToTexture(std::unique_ptr<render::Texture> &texture, const base::Rect &bounds,
                             const std::function<void()> &paint) override
        {
            if (bounds.size() == base::Size(100, 60))
                ++renders;
            return PreviewRenderer::renderToTexture(texture, bounds, paint);
        }
        int renders = 0;
    } renderer;

    auto *deskBar = static_cast<DeskBar *>(
            f.container->addChild(std::make_unique<DeskBar>(f.node)));
    f.node->jumpTo(1);
    deskBar->setBars({bar({barDesk(1, 340, false)}, 560)});

    const auto paintWithColor = [&](const core::ColorDescription &color) {
        renderer.setOutputContext({"out", kViewport, kViewport.size(), 1, 0, 0, {}, color});
        renderer.frameTime = double(f.now);
        f.container->render(renderer);
        f.now += 16;
    };

    const auto sdr = core::ColorDescription::displayP3();
    auto hdr = core::ColorDescription::bt2020();
    hdr.transferFunction = core::TransferFunction::Linear;
    hdr.referenceLuminance = 100.0f;
    hdr.maxLuminance = 263.0f;

    paintWithColor(sdr);
    EXPECT_EQ(1, renderer.renders);
    // Same output color description hits the preview cache.
    paintWithColor(sdr);
    EXPECT_EQ(1, renderer.renders);
    // Switching output encoding to HDR invalidates and regenerates the preview.
    paintWithColor(hdr);
    EXPECT_EQ(2, renderer.renders);
    // Same HDR encoding stays cached.
    paintWithColor(hdr);
    EXPECT_EQ(2, renderer.renders);
    // SDR-only desk preview does not churn when only HDR maxLuminance ramps.
    auto hdrRamped = hdr;
    hdrRamped.maxLuminance = 320.0f;
    paintWithColor(hdrRamped);
    EXPECT_EQ(2, renderer.renders);
    // Returning to SDR regenerates again.
    paintWithColor(sdr);
    EXPECT_EQ(3, renderer.renders);
}
