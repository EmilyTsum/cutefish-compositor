// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE.chromium file.
//
// Upstream: chromium/src/components/exo/shell_surface_unittest.cc
//           chromium/src/components/exo/xdg_shell_surface_unittest.cc
// Revision: 7acd40ddefff49c9d36144999aafdbb674dbd07a

#include "fake_fence.h"
#include "shell_surface_test_fixture.h"

namespace {

class SnapshotRenderer final : public testsupport::FakeRenderer
{
public:
    bool renderToTexture(std::unique_ptr<render::Texture> &texture, const base::Rect &bounds,
                         const std::function<void()> &paint) override
    {
        paint();
        std::vector<uint8_t> pixels(bounds.width() * bounds.height() * 4);
        texture = createTexture(bounds.size(), pixels.data(), bounds.width() * 4,
                                render::PixelFormat::Bgrx8888);
        return bool(texture);
    }
};

} // namespace

TEST_F(ShellSurfaceTest, TheFirstCommitWithoutABufferAsksForTheInitialConfigure)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();

    EXPECT_TRUE(recorder->configures.empty());
    shell->rootSurface()->commit();

    ASSERT_EQ(1u, recorder->configures.size());
    EXPECT_EQ(nullptr, shell->window());
    EXPECT_EQ(base::Size(0, 0), recorder->last().size);
    EXPECT_EQ(WindowStateType::Normal, recorder->last().stateType);
    EXPECT_FALSE(recorder->last().activated);
}

TEST_F(ShellSurfaceTest, NoRoleMeansNoConfigure)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);

    shell->rootSurface()->commit();

    EXPECT_TRUE(recorder->configures.empty());
    EXPECT_EQ(nullptr, shell->window());
}

TEST_F(ShellSurfaceTest, TheInitialConfigureCarriesARequestedMaximizedState)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->maximize();

    shell->rootSurface()->commit();

    ASSERT_EQ(1u, recorder->configures.size());
    EXPECT_EQ(WindowStateType::Maximized, recorder->last().stateType);
    EXPECT_EQ(kOutput.size(), recorder->last().size);
}

TEST_F(ShellSurfaceTest, TheInitialConfigureCarriesARequestedFullscreenState)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->setFullscreen(true);

    shell->rootSurface()->commit();

    ASSERT_EQ(1u, recorder->configures.size());
    EXPECT_EQ(WindowStateType::Fullscreen, recorder->last().stateType);
    EXPECT_EQ(kOutput.size(), recorder->last().size);
}

TEST_F(ShellSurfaceTest, ABufferAfterTheAckMapsAWindow)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);

    Window *window = shell->window();
    ASSERT_NE(nullptr, window);
    EXPECT_EQ(base::Size(300, 200), window->bounds().size());
    EXPECT_TRUE(window->isVisible());
    EXPECT_TRUE(window->isActive());
    EXPECT_TRUE(recorder->last().activated);
}

TEST_F(ShellSurfaceTest, AStateRequestedBeforeMappingIsAppliedOnMap)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->maximize();
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));

    attach(shell->rootSurface(), kOutput.size());
    shell->rootSurface()->commit();

    ASSERT_NE(nullptr, shell->window());
    EXPECT_EQ(WindowStateType::Maximized, shell->window()->stateType());
    EXPECT_EQ(kOutput, shell->window()->bounds());
}

TEST_F(ShellSurfaceTest, ANewWindowOfAnApplicationWithAMaximizedWindowOpensNormal)
{
    Recorder *firstRecorder = nullptr;
    ShellSurface *first = makeShell(&firstRecorder);
    first->setToplevel();
    first->setApplicationId("app");
    first->maximize();
    first->rootSurface()->commit();
    ASSERT_TRUE(first->acknowledgeConfigure(firstRecorder->serials.back()));
    attach(first->rootSurface(), kOutput.size());
    first->rootSurface()->commit();
    ASSERT_NE(nullptr, first->window());
    ASSERT_TRUE(first->window()->state()->isMaximized());

    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->setApplicationId("app");
    shell->rootSurface()->commit();

    ASSERT_EQ(1u, recorder->configures.size());
    EXPECT_EQ(WindowStateType::Normal, recorder->last().stateType);
    EXPECT_EQ(base::Size(0, 0), recorder->last().size);
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), base::Size(300, 200));
    shell->rootSurface()->commit();
    ASSERT_NE(nullptr, shell->window());
    EXPECT_EQ(WindowStateType::Normal, shell->window()->stateType());
    EXPECT_EQ(base::Size(300, 200), shell->window()->bounds().size());
}

TEST_F(ShellSurfaceTest, AWindowMappedMaximizedRestoresToItsRestoreSize)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->rootSurface()->setRestoreSize(base::Size(300, 200));
    shell->maximize();
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), kOutput.size());
    shell->rootSurface()->commit();
    ASSERT_NE(nullptr, shell->window());
    ASSERT_TRUE(shell->window()->state()->isMaximized());

    shell->unmaximize();

    EXPECT_EQ(base::Rect(350, 300, 300, 200), shell->window()->bounds());
    EXPECT_EQ(base::Size(300, 200), recorder->last().size);
}

TEST_F(ShellSurfaceTest, AWindowMappedMaximizedWithoutARestoreSizeChoosesItsOwnOnRestore)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->maximize();
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), kOutput.size());
    shell->rootSurface()->commit();

    shell->unmaximize();

    EXPECT_EQ(WindowStateType::Normal, recorder->last().stateType);
    EXPECT_EQ(base::Size(0, 0), recorder->last().size);

    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    auto chosenBuffer =
            pool->createBuffer({300, 200}, 0, 300 * 4, render::PixelFormat::Bgrx8888, nullptr);
    shell->rootSurface()->attach(chosenBuffer, {});
    shell->rootSurface()->commit();

    EXPECT_EQ(base::Rect(350, 300, 300, 200), shell->window()->bounds());

    shell->maximize();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    auto maximizedBuffer = pool->createBuffer(kOutput.size(), 0, kOutput.width() * 4,
                                              render::PixelFormat::Bgrx8888, nullptr);
    shell->rootSurface()->attach(maximizedBuffer, {});
    shell->rootSurface()->commit();
    shell->unmaximize();

    EXPECT_EQ(base::Rect(350, 300, 300, 200), shell->window()->bounds());
    EXPECT_EQ(base::Size(300, 200), recorder->last().size);
}

TEST_F(ShellSurfaceTest, TheRestoreCrossFadeLandsWhereTheChosenSizeIsPlaced)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->maximize();
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), kOutput.size());
    shell->rootSurface()->commit();
    auto *animation = static_cast<scene::WindowAnimation *>(shell->window()->node());
    animation->finish();

    shell->unmaximize();
    ASSERT_TRUE(animation->isRunning());
    ASSERT_EQ(scene::WindowAnimation::Type::Bounds, animation->type());
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    auto chosenBuffer =
            pool->createBuffer({300, 200}, 0, 300 * 4, render::PixelFormat::Bgrx8888, nullptr);
    shell->rootSurface()->attach(chosenBuffer, {});
    shell->rootSurface()->commit();

    ASSERT_EQ(base::Rect(350, 300, 300, 200), shell->window()->bounds());
    EXPECT_FALSE(animation->isWaitingForBoundsContent());
    EXPECT_EQ(base::RectF(350, 300, 300, 200), animation->targetBounds());
}

TEST_F(ShellSurfaceTest, ASizeChosenOnRestorePastTheWorkAreaIsPlacedInsideIt)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->maximize();
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), kOutput.size());
    shell->rootSurface()->commit();

    shell->unmaximize();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    auto chosenBuffer =
            pool->createBuffer({1060, 850}, 0, 1060 * 4, render::PixelFormat::Bgrx8888, nullptr);
    shell->rootSurface()->attach(chosenBuffer, {});
    shell->rootSurface()->commit();

    EXPECT_EQ(kOutput, shell->window()->bounds());
    EXPECT_EQ(WindowStateType::Normal, recorder->last().stateType);
    EXPECT_EQ(kOutput.size(), recorder->last().size);
}

TEST_F(ShellSurfaceTest, AWindowMappedMaximizedAndDraggedOutKeepsTheDraggedSize)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->maximize();
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), kOutput.size());
    shell->rootSurface()->commit();
    compositor.updateTextures(renderer);
    Window *window = shell->window();

    ASSERT_TRUE(manager.eventHandler()->beginMove(window, base::PointF(kOutput.width() / 2, 10)));
    manager.eventHandler()->onPointerMotion(base::PointF(kOutput.width() / 2, 300));

    ASSERT_EQ(WindowStateType::Normal, window->presentedStateType());
    EXPECT_FALSE(recorder->last().size.isEmpty());

    manager.eventHandler()->completeDrag(ToplevelEventHandler::DragResult::Success);

    ASSERT_EQ(WindowStateType::Normal, window->stateType());
    EXPECT_EQ(WindowStateType::Normal, recorder->last().stateType);
    EXPECT_EQ(window->contentBounds().size(), recorder->last().size);
}

TEST_F(ShellSurfaceTest, ARevertedDragOutOfAWindowMappedMaximizedStillLeavesItsSizeToTheClient)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->maximize();
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), kOutput.size());
    shell->rootSurface()->commit();
    compositor.updateTextures(renderer);
    Window *window = shell->window();

    ASSERT_TRUE(manager.eventHandler()->beginMove(window, base::PointF(kOutput.width() / 2, 10)));
    manager.eventHandler()->onPointerMotion(base::PointF(kOutput.width() / 2, 300));
    ASSERT_EQ(WindowStateType::Normal, window->presentedStateType());
    manager.eventHandler()->completeDrag(ToplevelEventHandler::DragResult::Revert);
    ASSERT_EQ(WindowStateType::Maximized, window->stateType());

    shell->unmaximize();

    EXPECT_EQ(WindowStateType::Normal, recorder->last().stateType);
    EXPECT_EQ(base::Size(0, 0), recorder->last().size);
}

TEST_F(ShellSurfaceTest, AWindowKeepingItsSizeOnRestoreIsTakenToHaveChosenIt)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->maximize();
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), kOutput.size());
    shell->rootSurface()->commit();
    auto *animation = static_cast<scene::WindowAnimation *>(shell->window()->node());

    shell->unmaximize();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    auto keptBuffer = pool->createBuffer(kOutput.size(), 0, kOutput.width() * 4,
                                         render::PixelFormat::Bgrx8888, nullptr);
    shell->rootSurface()->attach(keptBuffer, {});
    shell->rootSurface()->commit();
    EXPECT_TRUE(animation->isWaitingForBoundsContent());

    EXPECT_TRUE(test::runUntil([animation] {
        return !animation->isWaitingForBoundsContent();
    }));
    EXPECT_EQ(WindowStateType::Normal, shell->window()->stateType());
    EXPECT_EQ(kOutput, shell->window()->bounds());
}

TEST_F(ShellSurfaceTest, AFrameDrawnBeforeTheRestoreConfigureIsNotTheSizeChosen)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->maximize();
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), kOutput.size());
    shell->rootSurface()->commit();
    auto *animation = static_cast<scene::WindowAnimation *>(shell->window()->node());

    shell->unmaximize();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    auto staleBuffer = pool->createBuffer(kOutput.size(), 0, kOutput.width() * 4,
                                          render::PixelFormat::Bgrx8888, nullptr);
    shell->rootSurface()->attach(staleBuffer, {});
    shell->rootSurface()->commit();
    ASSERT_TRUE(animation->isWaitingForBoundsContent());

    auto chosenBuffer =
            pool->createBuffer({300, 200}, 0, 300 * 4, render::PixelFormat::Bgrx8888, nullptr);
    shell->rootSurface()->attach(chosenBuffer, {});
    shell->rootSurface()->commit();

    EXPECT_FALSE(animation->isWaitingForBoundsContent());
    EXPECT_EQ(base::Rect(350, 300, 300, 200), shell->window()->bounds());
}

TEST_F(ShellSurfaceTest, ConfiguresAreCoalescedIntoOnePerCommit)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    const size_t before = recorder->configures.size();

    shell->maximize();

    EXPECT_EQ(before + 1, recorder->configures.size());
}

TEST_F(ShellSurfaceTest, AcknowledgingDrainsEveryOlderConfigure)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);

    shell->maximize();
    shell->unmaximize();
    ASSERT_GE(shell->pendingConfigureCount(), 2u);

    const uint32_t newest = recorder->serials.back();
    EXPECT_TRUE(shell->acknowledgeConfigure(newest));
    EXPECT_EQ(0u, shell->pendingConfigureCount());
}

TEST_F(ShellSurfaceTest, AnAlreadySupersededAcknowledgementIsRejected)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);

    shell->maximize();
    shell->unmaximize();
    const uint32_t oldest = recorder->serials[recorder->serials.size() - 2];
    const uint32_t newest = recorder->serials.back();

    EXPECT_TRUE(shell->acknowledgeConfigure(newest));
    EXPECT_FALSE(shell->acknowledgeConfigure(oldest));
}

TEST_F(ShellSurfaceTest, AnUnknownAcknowledgementIsRejected)
{
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200));

    EXPECT_FALSE(shell->acknowledgeConfigure(0xdeadbeef));
}

TEST_F(ShellSurfaceTest, AcknowledgingTheSameSerialTwiceIsRejected)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);

    shell->maximize();
    const uint32_t serial = recorder->serials.back();

    EXPECT_TRUE(shell->acknowledgeConfigure(serial));
    EXPECT_FALSE(shell->acknowledgeConfigure(serial));
}

TEST_F(ShellSurfaceTest, TitleAndApplicationIdReachTheWindow)
{
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200));

    shell->setTitle("Editor");
    shell->setApplicationId("org.cutefish.Editor");

    EXPECT_EQ("Editor", shell->window()->title());
    EXPECT_EQ("org.cutefish.Editor", shell->window()->applicationId());
}

TEST_F(ShellSurfaceTest, TitleSetBeforeMappingSurvivesTheMap)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->setTitle("Early");
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), base::Size(200, 100));
    shell->rootSurface()->commit();

    EXPECT_EQ("Early", shell->window()->title());
}

TEST_F(ShellSurfaceTest, MinimumAndMaximumSizeApplyAtTheNextCommit)
{
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200));

    shell->setMinimumSize(base::Size(120, 90));
    shell->setMaximumSize(base::Size(500, 400));
    EXPECT_EQ(base::Size(1, 1), shell->window()->minimumSize());

    shell->rootSurface()->commit();

    EXPECT_EQ(base::Size(120, 90), shell->window()->minimumSize());
    EXPECT_EQ(base::Size(500, 400), shell->window()->maximumSize());
    EXPECT_TRUE(shell->window()->isResizable());
}

TEST_F(ShellSurfaceTest, EqualMinimumAndMaximumSizeMakesTheWindowUnresizable)
{
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200));

    shell->setMinimumSize(base::Size(300, 200));
    shell->setMaximumSize(base::Size(300, 200));
    shell->rootSurface()->commit();

    EXPECT_FALSE(shell->window()->isResizable());
    shell->maximize();
    EXPECT_EQ(WindowStateType::Normal, shell->window()->stateType());
}

TEST_F(ShellSurfaceTest, MaximizeConfiguresTheWorkAreaSize)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);

    shell->maximize();

    EXPECT_EQ(WindowStateType::Maximized, recorder->last().stateType);
    EXPECT_EQ(kOutput.size(), recorder->last().size);
}

TEST_F(ShellSurfaceTest, UnmaximizeReturnsToTheRestoreBounds)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    const base::Rect original = shell->window()->bounds();

    shell->maximize();
    shell->unmaximize();

    EXPECT_EQ(WindowStateType::Normal, recorder->last().stateType);
    EXPECT_EQ(original, shell->window()->bounds());
}

TEST_F(ShellSurfaceTest, FullscreenRestoresIntoTheMaximizedStateItCameFrom)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);

    shell->maximize();
    shell->setFullscreen(true);

    EXPECT_EQ(WindowStateType::Fullscreen, recorder->last().stateType);
    EXPECT_EQ(WindowStateType::Maximized, recorder->last().restoreStateType);

    shell->setFullscreen(false);
    EXPECT_EQ(WindowStateType::Maximized, recorder->last().stateType);
}

TEST_F(ShellSurfaceTest, MinimizeHidesTheWindowAndDropsActivation)
{
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200));

    shell->minimize();

    EXPECT_EQ(WindowStateType::Minimized, shell->window()->stateType());
    EXPECT_FALSE(shell->window()->isVisible());
    EXPECT_FALSE(shell->window()->isActive());
}

TEST_F(ShellSurfaceTest, ActivationChangesAreConfigured)
{
    Recorder *first = nullptr;
    Recorder *second = nullptr;
    ShellSurface *a = makeMappedToplevel(base::Size(300, 200), &first);
    ShellSurface *b = makeMappedToplevel(base::Size(300, 200), &second);
    ASSERT_TRUE(b->window()->isActive());

    const size_t before = first->configures.size();
    manager.activation()->activate(a->window());

    EXPECT_TRUE(first->configures.size() > before);
    EXPECT_TRUE(first->last().activated);
    EXPECT_FALSE(second->last().activated);
}

TEST_F(ShellSurfaceTest, TheResizingStateIsConfiguredForTheDurationOfADrag)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    shell->window()->setBounds(base::Rect(100, 100, 300, 200));

    ASSERT_TRUE(manager.eventHandler()->beginResize(shell->window(), ResizeEdge::Right,
                                                    base::PointF(400, 200)));
    EXPECT_TRUE(recorder->last().resizing);

    manager.eventHandler()->completeDrag(ToplevelEventHandler::DragResult::Success);
    EXPECT_FALSE(recorder->last().resizing);
}

TEST_F(ShellSurfaceTest, WindowGeometryDecidesTheWindowSize)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));

    shell->setGeometry(base::Rect(10, 10, 300, 200));
    attach(shell->rootSurface(), base::Size(320, 220));
    shell->rootSurface()->commit();

    ASSERT_NE(nullptr, shell->window());
    EXPECT_EQ(base::Size(300, 200), shell->window()->bounds().size());
    EXPECT_EQ(base::Point(-10, -10), shell->window()->surfaceOrigin());
    EXPECT_EQ(shell->window()->bounds().topLeft() + base::Point(-10, -10), surfacePosition(shell));
}

TEST_F(ShellSurfaceTest, ClearingTheGeometryFallsBackToTheContentBounds)
{
    ShellSurface *shell = makeMappedToplevel(base::Size(320, 220));
    shell->setGeometry(base::Rect(10, 10, 300, 200));
    shell->rootSurface()->commit();
    ASSERT_EQ(base::Size(300, 200), shell->visibleBounds().size());

    shell->setGeometry(base::Rect());
    shell->rootSurface()->commit();

    EXPECT_EQ(base::Rect(0, 0, 320, 220), shell->visibleBounds());
}

TEST_F(ShellSurfaceTest, AClientResizeMovesTheWindowSizeWithIt)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    const base::Point origin = shell->window()->bounds().topLeft();

    attach(shell->rootSurface(), base::Size(400, 260));
    shell->rootSurface()->commit();

    EXPECT_EQ(base::Rect(origin, base::Size(400, 260)), shell->window()->bounds());
}

TEST_F(ShellSurfaceTest, AClientGrowingPastTheWorkAreaIsToldTheSizeItKeeps)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    const base::Rect workArea = manager.workAreaFor(shell->window());
    shell->window()->setBounds(base::Rect(100, workArea.top(), 300, 200));
    const size_t configures = recorder->configures.size();

    attach(shell->rootSurface(), base::Size(300, workArea.height() + 100));
    shell->rootSurface()->commit();

    EXPECT_EQ(base::Rect(100, workArea.top(), 300, workArea.height()), shell->window()->bounds());
    ASSERT_GT(recorder->configures.size(), configures);
    EXPECT_EQ(base::Size(300, workArea.height()), recorder->last().size);

    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), base::Size(300, workArea.height() + 50));
    shell->rootSurface()->commit();
    EXPECT_EQ(workArea.height(), shell->window()->bounds().height());
    EXPECT_EQ(base::Size(300, workArea.height()), recorder->last().size);
}

TEST_F(ShellSurfaceTest, AFixedSizeClientGrowingPastTheWorkAreaIsLimitedToo)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    const base::Rect workArea = manager.workAreaFor(shell->window());
    shell->window()->setBounds(base::Rect(100, workArea.top() + 40, 300, 200));

    const base::Size grown(300, workArea.height() + 100);
    shell->setMinimumSize(grown);
    shell->setMaximumSize(grown);
    shell->rootSurface()->commit();
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), grown);
    shell->rootSurface()->commit();

    EXPECT_EQ(base::Rect(100, workArea.top() + 40, 300, workArea.height()), shell->window()->bounds());
    EXPECT_EQ(base::Size(300, workArea.height()), recorder->last().size);
}

TEST_F(ShellSurfaceTest, ACentreAnchoredClientResizeKeepsTheWindowCentre)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    shell->rootSurface()->setResizeAnchor(compositor::ResizeAnchor::Center);
    shell->window()->setBounds(base::Rect(300, 200, 300, 200));

    attach(shell->rootSurface(), base::Size(401, 261));
    shell->rootSurface()->commit();
    EXPECT_EQ(base::Rect(250, 170, 401, 261), shell->window()->bounds());
    EXPECT_EQ(base::Point(250, 170), surfacePosition(shell));

    attach(shell->rootSurface(), base::Size(300, 200));
    shell->rootSurface()->commit();
    EXPECT_EQ(base::Rect(300, 200, 300, 200), shell->window()->bounds());
}

TEST_F(ShellSurfaceTest, ACentreAnchoredClientResizeStaysInsideTheWorkArea)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    shell->rootSurface()->setResizeAnchor(compositor::ResizeAnchor::Center);
    shell->window()->setBounds(base::Rect(650, 20, 300, 200));

    attach(shell->rootSurface(), base::Size(500, 300));
    shell->rootSurface()->commit();

    const base::Rect workArea = manager.workAreaFor(shell->window());
    EXPECT_EQ(base::Rect(workArea.right() - 500, workArea.top(), 500, 300),
              shell->window()->bounds());
}

TEST_F(ShellSurfaceTest, AResizeFromTheLeftKeepsTheContentsInPlaceUntilTheClientCatchesUp)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    Window *window = shell->window();
    window->setBounds(base::Rect(400, 100, 300, 200));
    ASSERT_EQ(base::Point(400, 100), surfacePosition(shell));

    ASSERT_TRUE(manager.eventHandler()->beginResize(window, ResizeEdge::Left, base::PointF(400, 200)));
    manager.eventHandler()->onPointerMotion(base::PointF(350, 200));
    EXPECT_EQ(base::Rect(350, 100, 350, 200), window->bounds());
    EXPECT_EQ(base::Point(400, 100), surfacePosition(shell));

    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), base::Size(350, 200));
    shell->rootSurface()->commit();

    EXPECT_EQ(base::Point(350, 100), surfacePosition(shell));
}

TEST_F(ShellSurfaceTest, ResizeAnchorsCommittedPixelsWhenGeometryRunsAhead)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    Window *window = shell->window();
    window->setBounds(base::Rect(400, 100, 300, 200));
    shell->setGeometry({0, 0, 300, 200});
    shell->rootSurface()->commit();
    ASSERT_TRUE(manager.eventHandler()->beginResize(window, ResizeEdge::TopLeft, {400, 100}));

    for (const base::Size target : {base::Size(350, 250), base::Size(280, 180)}) {
        manager.compositor()->frameStarted(0);
        manager.eventHandler()->onPointerMotion(
                base::PointF(700 - target.width(), 300 - target.height()));
        ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
        shell->setGeometry(base::Rect(base::Point(), target));
        attach(shell->rootSurface(), {300, 200});
        shell->rootSurface()->commit();
        EXPECT_EQ(surfacePosition(shell) + base::Point(300, 200), base::Point(700, 300));

        attach(shell->rootSurface(), target);
        shell->rootSurface()->commit();
        EXPECT_EQ(surfacePosition(shell) + base::Point(target.width(), target.height()),
                  base::Point(700, 300));
    }
}

TEST_F(ShellSurfaceTest, AResizeFromTheRightLeavesTheOriginAlone)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    Window *window = shell->window();
    window->setBounds(base::Rect(400, 100, 300, 200));

    ASSERT_TRUE(manager.eventHandler()->beginResize(window, ResizeEdge::Right, base::PointF(700, 200)));
    manager.eventHandler()->onPointerMotion(base::PointF(750, 200));

    EXPECT_EQ(base::Rect(400, 100, 350, 200), window->bounds());
    EXPECT_EQ(base::Point(400, 100), surfacePosition(shell));
}

TEST_F(ShellSurfaceTest, InteractiveResizePacesConfiguresByClientCommitWithTimeoutFallback)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    Window *window = shell->window();
    window->setBounds(base::Rect(100, 100, 300, 200));
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    shell->rootSurface()->commit();

    ASSERT_TRUE(manager.eventHandler()->beginResize(window, ResizeEdge::BottomRight,
                                                    base::PointF(400, 300)));
    manager.eventHandler()->onPointerMotion(base::PointF(420, 310));
    ASSERT_EQ(base::Size(320, 210), window->bounds().size());
    EXPECT_TRUE(window->hasPendingResizeConfigure());
    const size_t afterFirstMove = recorder->configures.size();

    // Intermediate pointer moves stay held across frames while a resize configure is in flight.
    manager.eventHandler()->onPointerMotion(base::PointF(450, 330));
    manager.eventHandler()->onPointerMotion(base::PointF(480, 360));
    manager.compositor()->frameStarted(16);
    manager.compositor()->frameStarted(32);
    EXPECT_EQ(base::Size(320, 210), window->bounds().size());
    EXPECT_EQ(afterFirstMove, recorder->configures.size());

    // Acknowledging without committing keeps the hold until the client commits its buffer.
    const uint32_t firstResizeSerial = recorder->serials.back();
    ASSERT_TRUE(shell->acknowledgeConfigure(firstResizeSerial));
    manager.compositor()->frameStarted(48);
    EXPECT_EQ(base::Size(320, 210), window->bounds().size());
    EXPECT_EQ(afterFirstMove, recorder->configures.size());

    // Committing flushes the latest held pointer position immediately.
    attach(shell->rootSurface(), base::Size(320, 210));
    shell->rootSurface()->commit();
    EXPECT_EQ(base::Size(380, 260), window->bounds().size());
    EXPECT_EQ(afterFirstMove + 1, recorder->configures.size());
    EXPECT_TRUE(window->hasPendingResizeConfigure());

    // A stalled client that never acknowledges still receives the held resize after the fallback timeout.
    manager.eventHandler()->onPointerMotion(base::PointF(510, 390));
    EXPECT_EQ(base::Size(380, 260), window->bounds().size());
    EXPECT_TRUE(test::runUntil([window] {
        return window->bounds().size() == base::Size(410, 290);
    }));
    EXPECT_EQ(afterFirstMove + 2, recorder->configures.size());

    manager.eventHandler()->completeDrag(ToplevelEventHandler::DragResult::Success);
    EXPECT_FALSE(window->hasPendingResizeConfigure());
}

TEST_F(ShellSurfaceTest, TopLeftResizeKeepsOppositeEdgesPinnedFromStartThroughFinalSettle)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    Window *window = shell->window();
    window->setBounds(base::Rect(400, 200, 300, 200));
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    shell->rootSurface()->commit();

    const base::Point pinnedBottomRight(700, 400);
    ASSERT_TRUE(manager.eventHandler()->beginResize(window, ResizeEdge::TopLeft,
                                                    base::PointF(400, 200)));

    // Before the first client ack+commit, opposite edges stay pinned.
    manager.eventHandler()->onPointerMotion(base::PointF(345, 155));
    EXPECT_EQ(base::Rect(345, 155, 355, 245), window->bounds());
    EXPECT_EQ(pinnedBottomRight, surfacePosition(shell) + base::Point(300, 200));

    // Mid-drag commit from a grid-snapping client (smaller than requested) stays pinned.
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), base::Size(340, 240));
    shell->rootSurface()->commit();
    EXPECT_EQ(pinnedBottomRight, surfacePosition(shell) + base::Point(340, 240));

    // Ending the resize keeps opposite edges pinned while the post-resize configure is in flight.
    manager.eventHandler()->completeDrag(ToplevelEventHandler::DragResult::Success);
    EXPECT_FALSE(window->isResizing());
    EXPECT_EQ(pinnedBottomRight, surfacePosition(shell) + base::Point(340, 240));

    // Final post-resize commit settles window bounds without jumping the pinned edges.
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), base::Size(340, 240));
    shell->rootSurface()->commit();
    EXPECT_EQ(base::Rect(360, 160, 340, 240), window->bounds());
    EXPECT_EQ(base::Point(360, 160), surfacePosition(shell));
    EXPECT_EQ(pinnedBottomRight, surfacePosition(shell) + base::Point(340, 240));
}

TEST_F(ShellSurfaceTest, StateTransitionDuringInteractiveResizeAbortsHeldMotionAndPreservesBounds)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    Window *window = shell->window();
    window->setBounds(base::Rect(100, 100, 300, 200));
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    shell->rootSurface()->commit();

    ASSERT_TRUE(manager.eventHandler()->beginResize(window, ResizeEdge::BottomRight,
                                                    base::PointF(400, 300)));
    manager.eventHandler()->onPointerMotion(base::PointF(420, 310));
    ASSERT_EQ(base::Size(320, 210), window->bounds().size());
    const uint32_t resizeSerial = recorder->serials.back();

    // Queue held drag coordinates while the resize configure is in flight.
    manager.eventHandler()->onPointerMotion(base::PointF(480, 360));
    ASSERT_EQ(base::Size(320, 210), window->bounds().size());

    // An external state transition must abort the resize and discard held motion.
    window->setFullscreen(true);
    EXPECT_EQ(WindowStateType::Fullscreen, window->stateType());
    EXPECT_EQ(kOutput, window->bounds());
    EXPECT_FALSE(window->isResizing());
    EXPECT_FALSE(window->isDragged());
    EXPECT_FALSE(window->hasPendingResizeConfigure());
    EXPECT_FALSE(manager.eventHandler()->isDragging());

    // Acknowledging the superseded resize, waiting past the fallback timeout, and releasing
    // the pointer must not overwrite the fullscreen bounds.
    ASSERT_TRUE(shell->acknowledgeConfigure(resizeSerial));
    attach(shell->rootSurface(), base::Size(320, 210));
    shell->rootSurface()->commit();
    EXPECT_EQ(kOutput, window->bounds());

    test::runFor(std::chrono::milliseconds(150));
    EXPECT_EQ(kOutput, window->bounds());
    EXPECT_FALSE(manager.eventHandler()->onPointerButtonReleased());
    EXPECT_EQ(kOutput, window->bounds());

    // Same for transitioning to Maximized while a resize has held motion.
    window->setFullscreen(false);
    ASSERT_EQ(WindowStateType::Normal, window->stateType());
    window->setBounds(base::Rect(100, 100, 300, 200));
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), base::Size(300, 200));
    shell->rootSurface()->commit();

    ASSERT_TRUE(manager.eventHandler()->beginResize(window, ResizeEdge::BottomRight,
                                                    base::PointF(400, 300)));
    manager.eventHandler()->onPointerMotion(base::PointF(430, 320));
    manager.eventHandler()->onPointerMotion(base::PointF(490, 370));
    window->maximize();
    EXPECT_EQ(WindowStateType::Maximized, window->stateType());
    EXPECT_EQ(kOutput, window->bounds());
    EXPECT_FALSE(window->isResizing());
    EXPECT_FALSE(manager.eventHandler()->isDragging());
    EXPECT_FALSE(manager.eventHandler()->onPointerButtonReleased());
    EXPECT_EQ(kOutput, window->bounds());
}

TEST_F(ShellSurfaceTest, StateOnlyFinalCommitPreservesTopLeftResizeAnchorUntilResizedBufferArrives)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    Window *window = shell->window();
    window->setBounds(base::Rect(400, 200, 300, 200));
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    shell->rootSurface()->commit();

    const base::Point pinnedBottomRight(700, 400);
    ASSERT_TRUE(manager.eventHandler()->beginResize(window, ResizeEdge::TopLeft,
                                                    base::PointF(400, 200)));
    manager.eventHandler()->onPointerMotion(base::PointF(350, 160));
    ASSERT_EQ(base::Rect(350, 160, 350, 240), window->bounds());

    manager.eventHandler()->completeDrag(ToplevelEventHandler::DragResult::Success);
    EXPECT_FALSE(window->isResizing());

    // Client acknowledges the final configure with a state-only commit (no new buffer yet).
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    shell->rootSurface()->commit();
    EXPECT_EQ(pinnedBottomRight, surfacePosition(shell) + base::Point(300, 200));

    // A follow-up state-only commit still preserves the settling anchor.
    shell->rootSurface()->commit();
    EXPECT_EQ(pinnedBottomRight, surfacePosition(shell) + base::Point(300, 200));

    // When the resized buffer arrives on a later commit, the opposite edges remain pinned.
    attach(shell->rootSurface(), base::Size(350, 240));
    shell->rootSurface()->commit();
    EXPECT_EQ(base::Rect(350, 160, 350, 240), window->bounds());
    EXPECT_EQ(base::Point(350, 160), surfacePosition(shell));
    EXPECT_EQ(pinnedBottomRight, surfacePosition(shell) + base::Point(350, 240));
}

TEST_F(ShellSurfaceTest, QueuedFencedCommitsOnlyReleaseResizePacingForLatestConfigure)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    Window *window = shell->window();
    window->setBounds(base::Rect(100, 100, 300, 200));
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    shell->rootSurface()->commit();

    ASSERT_TRUE(manager.eventHandler()->beginResize(window, ResizeEdge::BottomRight,
                                                    base::PointF(400, 300)));
    manager.eventHandler()->onPointerMotion(base::PointF(420, 310));
    ASSERT_EQ(base::Size(320, 210), window->bounds().size());
    const uint32_t serialA = recorder->serials.back();

    // Commit A acknowledges configure A, but is held behind an unsignaled GPU fence.
    // Keep the buffer alive across commit() so Surface::commit() locks it and arms the fence.
    testsupport::FakeFence fenceA;
    ASSERT_TRUE(shell->acknowledgeConfigure(serialA));
    auto bufferA = pool->createBuffer(base::Size(320, 210), 0, 320 * 4,
                                      render::PixelFormat::Bgrx8888, nullptr);
    shell->rootSurface()->attach(bufferA, {});
    shell->rootSurface()->damage(base::Rect(0, 0, 320, 210));
    shell->rootSurface()->setAcquireFence(fenceA.take());
    shell->rootSurface()->commit();
    ASSERT_EQ(1u, shell->rootSurface()->heldCommitCount());
    EXPECT_TRUE(window->hasPendingResizeConfigure());

    // Timeout fallback sends configure B while commit A is still waiting on fence A.
    manager.eventHandler()->onPointerMotion(base::PointF(450, 330));
    ASSERT_TRUE(test::runUntil([window] {
        return window->bounds().size() == base::Size(350, 230);
    }));
    const uint32_t serialB = recorder->serials.back();
    ASSERT_NE(serialA, serialB);

    // Commit B acknowledges configure B and is queued behind fence B.
    testsupport::FakeFence fenceB;
    ASSERT_TRUE(shell->acknowledgeConfigure(serialB));
    auto bufferB = pool->createBuffer(base::Size(350, 230), 0, 350 * 4,
                                      render::PixelFormat::Bgrx8888, nullptr);
    shell->rootSurface()->attach(bufferB, {});
    shell->rootSurface()->damage(base::Rect(0, 0, 350, 230));
    shell->rootSurface()->setAcquireFence(fenceB.take());
    shell->rootSurface()->commit();
    ASSERT_EQ(2u, shell->rootSurface()->heldCommitCount());
    EXPECT_TRUE(window->hasPendingResizeConfigure());

    // Queue another drag coordinate while commit B is still in flight.
    manager.eventHandler()->onPointerMotion(base::PointF(490, 360));
    EXPECT_EQ(base::Size(350, 230), window->bounds().size());

    // Applying stale commit A must NOT clear pending resize state or release the held move.
    fenceA.signal();
    ASSERT_TRUE(test::runUntil([shell] {
        return shell->rootSurface()->heldCommitCount() == 1u;
    }));
    EXPECT_TRUE(window->hasPendingResizeConfigure());
    EXPECT_EQ(base::Size(350, 230), window->bounds().size());

    // Applying commit B matches the latest generation and releases the held move immediately.
    fenceB.signal();
    ASSERT_TRUE(test::runUntil([shell] {
        return shell->rootSurface()->heldCommitCount() == 0u;
    }));
    EXPECT_EQ(base::Size(390, 260), window->bounds().size());

    manager.eventHandler()->completeDrag(ToplevelEventHandler::DragResult::Success);
    EXPECT_FALSE(window->hasPendingResizeConfigure());
}

TEST_F(ShellSurfaceTest, SetParentMapsOntoTheTransientRelationship)
{
    ShellSurface *parent = makeMappedToplevel(base::Size(400, 300));
    ShellSurface *child = makeMappedToplevel(base::Size(200, 150));

    EXPECT_TRUE(child->setTransientParent(parent));

    EXPECT_EQ(parent->window(), child->window()->transientParent());
    ASSERT_EQ(1u, parent->window()->transientChildren().size());
    EXPECT_EQ(child->window(), parent->window()->transientChildren().front());
}

TEST_F(ShellSurfaceTest, SetParentBeforeMappingIsAppliedOnMap)
{
    ShellSurface *parent = makeMappedToplevel(base::Size(400, 300));

    Recorder *recorder = nullptr;
    ShellSurface *child = makeShell(&recorder);
    child->setToplevel();
    EXPECT_TRUE(child->setTransientParent(parent));
    child->rootSurface()->commit();
    ASSERT_TRUE(child->acknowledgeConfigure(recorder->serials.back()));
    attach(child->rootSurface(), base::Size(200, 150));
    child->rootSurface()->commit();

    EXPECT_EQ(parent->window(), child->window()->transientParent());
}

TEST_F(ShellSurfaceTest, SetParentRefusesACycle)
{
    ShellSurface *a = makeMappedToplevel(base::Size(400, 300));
    ShellSurface *b = makeMappedToplevel(base::Size(200, 150));
    ASSERT_TRUE(b->setTransientParent(a));

    EXPECT_FALSE(a->setTransientParent(a));
    EXPECT_FALSE(a->setTransientParent(b));
}

TEST_F(ShellSurfaceTest, CommittingANullBufferUnmapsTheWindow)
{
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200));
    ASSERT_EQ(1u, manager.windows().size());

    shell->rootSurface()->attach(nullptr, {});
    shell->rootSurface()->commit();

    EXPECT_EQ(nullptr, shell->window());
    EXPECT_TRUE(manager.windows().empty());
}

TEST_F(ShellSurfaceTest, ARemapStartsTheConfigureSequenceOver)
{
    Recorder *recorder = nullptr;
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200), &recorder);
    shell->rootSurface()->attach(nullptr, {});
    shell->rootSurface()->commit();
    const size_t afterUnmap = recorder->configures.size();

    shell->rootSurface()->commit();
    ASSERT_EQ(afterUnmap + 1, recorder->configures.size());
    EXPECT_FALSE(recorder->last().activated);
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));

    attach(shell->rootSurface(), base::Size(300, 200));
    shell->rootSurface()->commit();

    ASSERT_NE(nullptr, shell->window());
    EXPECT_EQ(1u, manager.windows().size());
}

TEST_F(ShellSurfaceTest, DestroyingTheSurfaceDestroysTheWindow)
{
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200));
    compositor::Surface *surface = shell->rootSurface();
    ASSERT_EQ(1u, manager.windows().size());

    takeSurface(surface).reset();

    EXPECT_EQ(nullptr, shell->rootSurface());
    EXPECT_EQ(nullptr, shell->window());
    EXPECT_TRUE(manager.windows().empty());
}

TEST_F(ShellSurfaceTest, DestroyingTheShellSurfaceDestroysTheWindow)
{
    makeMappedToplevel(base::Size(300, 200));
    ASSERT_EQ(1u, manager.windows().size());

    takeShell(shells.back().get()).reset();

    EXPECT_TRUE(manager.windows().empty());
}

TEST_F(ShellSurfaceTest, AClosedWindowLeavesTheSceneWhenItsCloseAnimationEnds)
{
    SnapshotRenderer snapshots;
    for (int i = 0; i < 3; ++i) {
        ShellSurface *shell = makeMappedToplevel(base::Size(300, 200));
        scene.render(snapshots);
        compositor::Surface *surface = shell->rootSurface();
        takeShell(shell).reset();
        takeSurface(surface).reset();
        ASSERT_TRUE(manager.windows().empty());
    }

    scene.render(snapshots);
    EXPECT_EQ(3u, surfaceContainer->children().size());

    std::this_thread::sleep_for(std::chrono::milliseconds(
            scene::WindowAnimation::duration(scene::WindowAnimation::Type::Close, {}, {}) + 50));
    scene.render(snapshots);
    EXPECT_TRUE(surfaceContainer->children().empty());
}

TEST_F(ShellSurfaceTest, AWindowClosedBeforeItWasDrawnLeavesTheSceneWithTheNextFrame)
{
    scene.render(renderer);
    for (int i = 0; i < 3; ++i) {
        ShellSurface *shell = makeMappedToplevel(base::Size(300, 200));
        compositor::Surface *surface = shell->rootSurface();
        takeShell(shell).reset();
        takeSurface(surface).reset();
    }
    EXPECT_EQ(3u, surfaceContainer->children().size());

    ASSERT_TRUE(scene.hasDamage(renderer.outputContext()));
    scene.render(renderer);
    EXPECT_TRUE(surfaceContainer->children().empty());
}

TEST_F(ShellSurfaceTest, ANewToplevelCanBeCreatedWhileAnotherIsBeingDestroyed)
{
    ShellSurface *victim = makeMappedToplevel(base::Size(300, 200));
    ShellSurface *survivor = makeMappedToplevel(base::Size(200, 100));

    bool created = false;
    base::Subscription connection = manager.windowRemoved.connect([&](Window *) {
        if (created)
            return;
        created = true;
        makeMappedToplevel(base::Size(150, 150));
    });

    takeShell(victim).reset();
    connection.reset();

    EXPECT_TRUE(created);
    EXPECT_EQ(2u, manager.windows().size());
    EXPECT_NE(nullptr, survivor->window());
}

TEST_F(ShellSurfaceTest, TheShellSurfaceMayBeDestroyedFromInsideAConfigureCallback)
{
    ShellSurface *shell = makeMappedToplevel(base::Size(300, 200));

    std::unique_ptr<ShellSurface> owned;
    shell->setConfigureCallback([&](const ShellSurface::ConfigureState &) -> uint32_t {
        owned = takeShell(shell);
        owned.reset();
        return 0;
    });

    shell->maximize();

    EXPECT_TRUE(manager.windows().empty());
}

TEST_F(ShellSurfaceTest, TheShellSurfaceMayBeDestroyedFromInsideAnActivationConfigure)
{
    ShellSurface *first = makeMappedToplevel(base::Size(300, 200));
    makeMappedToplevel(base::Size(200, 150));

    std::unique_ptr<ShellSurface> owned;
    first->setConfigureCallback([&](const ShellSurface::ConfigureState &) -> uint32_t {
        owned = takeShell(first);
        owned.reset();
        return 0;
    });

    manager.activation()->activate(first->window());

    EXPECT_EQ(1u, manager.windows().size());
}
