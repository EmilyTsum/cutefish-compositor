// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE.chromium file.
//
// Upstream: chromium/src/components/exo/shell_surface_unittest.cc
//           chromium/src/components/exo/xdg_shell_surface_unittest.cc
// Revision: 7acd40ddefff49c9d36144999aafdbb674dbd07a

#include "shell_surface_test_fixture.h"
#include "temporary_directory.h"
#include "wm/desks/desk.h"
#include "wm/desks/desk_preferences.h"
#include "wm/gestures/wm_gesture_handler.h"
#include "wm/wm_event.h"

namespace {

display::DisplayId displayId(const char *value)
{
    return display::DisplayId(value);
}

display::DisplaySnapshot physicalDisplay(const char *name, base::Size size)
{
    display::DisplaySnapshot result;
    result.sessionId = displayId(name);
    result.persistentKey = "edid-" + std::string(name);
    result.portKey = "port-" + std::string(name);
    result.connectorName = name;
    result.devicePath = "/dev/dri/card0";
    result.physicalSizeMm = {600, 340};
    result.modes = {{size, 60000, 148500, size.width() + 100, size.height() + 50, 0, "mode", true}};
    result.currentMode = result.modes.front();
    return result;
}

display::LogicalDisplay logicalDisplay(const char *name, base::Rect bounds, bool primary)
{
    return {displayId(name),
            {displayId(name)},
            "Cutefish-" + std::string(name),
            bounds,
            bounds.adjusted(0, 24, 0, 0),
            {},
            display::DisplayRotation::Normal,
            primary};
}

const base::Rect kPrimary(0, 0, 1000, 800);
const base::Rect kSecondary(1000, 0, 800, 600);
const base::Rect kPrimaryWorkArea(0, 24, 1000, 776);
const base::Rect kSecondaryWorkArea(1000, 24, 800, 576);

} // namespace

class MultiDisplayShellSurfaceTest : public ShellSurfaceTest
{
protected:
    display::DisplayManager displays;

    void SetUp() override
    {
        ShellSurfaceTest::SetUp();
        ASSERT_TRUE(displays.installHardware(
                {"instance",
                 "seat0",
                 1,
                 {physicalDisplay("a", {1000, 800}), physicalDisplay("b", {800, 600})}}));
        ASSERT_TRUE(displays.installApplied(
                {"instance",
                 1,
                 1,
                 {},
                 {logicalDisplay("a", kPrimary, true), logicalDisplay("b", kSecondary, false)},
                 {{displayId("b"), displayId("a"), display::LayoutEdge::Right, 0}}}));
        manager.setDisplayManager(&displays);
    }

    void TearDown() override
    {
        ShellSurfaceTest::TearDown();
        manager.setDisplayManager(nullptr);
    }

    void pointerAt(const base::PointF &location) { seat.onPointerMotion(input::Timestamp(), location); }

    ShellSurface *mapApp(const std::string &applicationId, const base::Size &size,
                         Recorder **recorderOut = nullptr)
    {
        Recorder *recorder = nullptr;
        ShellSurface *shell = makeShell(&recorder);
        shell->setToplevel();
        shell->setApplicationId(applicationId);
        shell->rootSurface()->commit();
        EXPECT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
        attach(shell->rootSurface(), size);
        shell->rootSurface()->commit();
        compositor.updateTextures(renderer);
        if (recorderOut)
            *recorderOut = recorder;
        return shell;
    }
};

TEST_F(MultiDisplayShellSurfaceTest, TheActiveApplicationWindowDecidesTheOutput)
{
    pointerAt(base::PointF(100, 100));
    ShellSurface *files = mapApp("files", base::Size(300, 200));
    files->window()->setBounds(base::Rect(1100, 100, 300, 200));
    files->window()->maximize();
    ASSERT_TRUE(files->window()->isActive());
    ASSERT_EQ(kSecondaryWorkArea, files->window()->bounds());

    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->setApplicationId("files");
    shell->maximize();
    shell->rootSurface()->commit();
    ASSERT_EQ(1u, recorder->configures.size());
    EXPECT_EQ(WindowStateType::Maximized, recorder->configures.back().stateType);
    EXPECT_EQ(kSecondaryWorkArea.size(), recorder->configures.back().size);
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), kSecondaryWorkArea.size());
    shell->rootSurface()->commit();
    EXPECT_EQ(kSecondaryWorkArea, shell->window()->bounds());

    ShellSurface *terminal = mapApp("terminal", base::Size(200, 100));
    EXPECT_TRUE(kSecondaryWorkArea.contains(terminal->window()->bounds()));
    EXPECT_EQ(centerPixel(kSecondaryWorkArea), centerPixel(terminal->window()->bounds()));
}

TEST_F(MultiDisplayShellSurfaceTest, WithoutAnActiveWindowThePointerThenThePrimaryDecides)
{
    pointerAt(base::PointF(1400, 300));
    ShellSurface *first = mapApp("files", base::Size(200, 100));
    EXPECT_EQ(base::Rect(1300, 262, 200, 100), first->window()->bounds());

    manager.activation()->activate(nullptr);
    pointerAt(base::PointF(-500, -500));
    ShellSurface *second = mapApp("terminal", base::Size(200, 100));
    EXPECT_EQ(base::Rect(400, 362, 200, 100), second->window()->bounds());
}

TEST_F(MultiDisplayShellSurfaceTest, TheCascadeStaysOnTheChosenOutput)
{
    pointerAt(base::PointF(100, 100));
    ShellSurface *onPrimary = mapApp("files", base::Size(200, 100));
    ShellSurface *onSecondary = mapApp("files", base::Size(200, 100));
    onSecondary->window()->setBounds(base::Rect(1100, 100, 200, 100));
    ASSERT_TRUE(onSecondary->window()->isActive());

    ShellSurface *next = mapApp("files", base::Size(200, 100));
    EXPECT_EQ(base::Rect(1132, 132, 200, 100), next->window()->bounds());
    EXPECT_NE(onPrimary->window()->bounds().topLeft() + base::Point(32, 32),
              next->window()->bounds().topLeft());
}

TEST_F(MultiDisplayShellSurfaceTest, ADialogFollowsItsParentsOutput)
{
    pointerAt(base::PointF(100, 100));
    ShellSurface *parent = mapApp("files", base::Size(400, 300));
    parent->window()->setBounds(base::Rect(1200, 100, 400, 300));
    manager.activation()->activate(nullptr);
    ShellSurface *other = mapApp("terminal", base::Size(200, 100));
    ASSERT_TRUE(other->window()->isActive());
    ASSERT_TRUE(kPrimary.contains(other->window()->bounds()));

    Recorder *recorder = nullptr;
    ShellSurface *dialog = makeShell(&recorder);
    dialog->setToplevel();
    dialog->setApplicationId("files");
    ASSERT_TRUE(dialog->setTransientParent(parent));
    dialog->rootSurface()->commit();
    ASSERT_TRUE(dialog->acknowledgeConfigure(recorder->serials.back()));
    attach(dialog->rootSurface(), base::Size(100, 80));
    dialog->rootSurface()->commit();
    EXPECT_EQ(base::Rect(1350, 210, 100, 80), dialog->window()->bounds());
}

TEST_F(MultiDisplayShellSurfaceTest, FullscreenUsesOnlyTheRequestedOutputsNotch)
{
    auto secondary = logicalDisplay("b", kSecondary, false);
    secondary.notch = {34, 10, 340, 460, 790};
    ASSERT_TRUE(displays.installApplied(
            {"instance", 1, 2, {}, {logicalDisplay("a", kPrimary, true), secondary},
             {{displayId("b"), displayId("a"), display::LayoutEdge::Right, 0}}}));
    const base::Rect safe(1000, 34, 800, 566);
    EXPECT_EQ(kPrimary, manager.fullscreenBoundsFor(kPrimary));
    EXPECT_EQ(safe, manager.fullscreenBoundsFor(kSecondary));

    Recorder *recorder = nullptr;
    ShellSurface *shell = makeShell(&recorder);
    shell->setToplevel();
    shell->setFullscreenOutput("Cutefish-b");
    shell->setFullscreen(true);
    shell->rootSurface()->commit();
    ASSERT_EQ(1u, recorder->configures.size());
    EXPECT_EQ(safe.size(), recorder->configures.back().size);
    ASSERT_TRUE(shell->acknowledgeConfigure(recorder->serials.back()));
    attach(shell->rootSurface(), safe.size());
    shell->rootSurface()->commit();
    ASSERT_NE(nullptr, shell->window());
    EXPECT_EQ(safe, shell->window()->bounds());

    manager.setMenuBarPolicy({.notchHeightOffset = 100});
    EXPECT_EQ(16, manager.menuBarPolicy().notchHeightOffset);
    EXPECT_EQ(base::Rect(1000, 50, 800, 550), shell->window()->bounds());
    manager.setMenuBarPolicy({.notchHeightOffset = -100});
    EXPECT_EQ(-16, manager.menuBarPolicy().notchHeightOffset);
    EXPECT_EQ(base::Rect(1000, 32, 800, 568), shell->window()->bounds());
    manager.setMenuBarPolicy({.notchEnabled = false});
    EXPECT_EQ(kSecondary, shell->window()->bounds());
    manager.setMenuBarPolicy({});
    shell->setFullscreenOutput("Cutefish-a");
    EXPECT_EQ(kPrimary, shell->window()->bounds());
}

TEST_F(MultiDisplayShellSurfaceTest, LeavingFullscreenOnAnotherOutputRestoresTheOldBounds)
{
    pointerAt(base::PointF(100, 100));
    ShellSurface *shell = mapApp("video", base::Size(400, 300));
    const base::Rect normal = shell->window()->bounds();
    ASSERT_TRUE(kPrimary.contains(normal));

    shell->setFullscreenOutput("Cutefish-b");
    shell->setFullscreen(true);
    EXPECT_EQ(kSecondary, shell->window()->bounds());
    shell->setFullscreen(false);
    EXPECT_EQ(normal, shell->window()->bounds());
}

TEST_F(MultiDisplayShellSurfaceTest, FullscreenWithoutAnOutputStaysOnTheWindowsOutput)
{
    pointerAt(base::PointF(100, 100));
    ShellSurface *shell = mapApp("video", base::Size(400, 300));
    ASSERT_TRUE(kPrimary.contains(shell->window()->bounds()));

    shell->setFullscreenOutput("Cutefish-b");
    shell->setFullscreen(true);
    EXPECT_EQ(kSecondary, shell->window()->bounds());
    shell->setFullscreen(false);
    ASSERT_TRUE(kPrimary.contains(shell->window()->bounds()));

    // xdg_toplevel.set_fullscreen with a null output names none.
    shell->setFullscreen(true);
    EXPECT_EQ(kPrimary, shell->window()->bounds());
}

TEST_F(MultiDisplayShellSurfaceTest, AMoveRequestPlacesAWindowOnAnotherDisplay)
{
    pointerAt(base::PointF(100, 100));
    ShellSurface *shell = mapApp("files", base::Size(200, 100));
    shell->window()->requestBounds(base::Rect(1400, 300, 200, 100));
    EXPECT_EQ(base::Rect(1400, 300, 200, 100), shell->window()->bounds());
}

TEST_F(MultiDisplayShellSurfaceTest, AWindowCanBeDraggedOntoAnotherDisplay)
{
    pointerAt(base::PointF(100, 100));
    ShellSurface *shell = mapApp("files", base::Size(200, 100));
    Window *window = shell->window();
    window->requestBounds(base::Rect(100, 100, 200, 100));
    ASSERT_TRUE(manager.eventHandler()->beginMove(window, base::PointF(200, 110)));
    manager.eventHandler()->onPointerMotion(base::PointF(900, 210));
    manager.eventHandler()->onPointerMotion(base::PointF(1500, 310));
    EXPECT_EQ(displayId("a"), manager.desks()->deskOf(window)->outputId());
    manager.eventHandler()->completeDrag(ToplevelEventHandler::DragResult::Success);
    EXPECT_EQ(base::Rect(1400, 300, 200, 100), window->bounds());
    EXPECT_EQ(displayId("b"), manager.desks()->deskOf(window)->outputId());
}

TEST_F(MultiDisplayShellSurfaceTest, ARemovedDisplaysWindowsMoveToThePrimaryInProportion)
{
    pointerAt(base::PointF(100, 100));
    ShellSurface *normal = mapApp("files", base::Size(400, 300));
    normal->window()->setBounds(base::Rect(1400, 300, 400, 300));
    ShellSurface *maximized = mapApp("terminal", base::Size(400, 300));
    maximized->window()->setBounds(base::Rect(1700, 150, 400, 300));
    maximized->window()->maximize();
    ASSERT_EQ(kSecondaryWorkArea, maximized->window()->bounds());

    ASSERT_TRUE(displays.installApplied(
            {"instance", 1, 2, {}, {logicalDisplay("a", kPrimary, true)}, {}}));
    EXPECT_EQ(base::Rect(500, 400, 400, 300), normal->window()->bounds());
    EXPECT_EQ(kPrimaryWorkArea, maximized->window()->bounds());

    maximized->window()->restore();
    EXPECT_EQ(base::Rect(600, 200, 400, 300), maximized->window()->bounds());
}

TEST_F(MultiDisplayShellSurfaceTest, WindowsStayOnTheirDisplayWhenThePrimaryChanges)
{
    pointerAt(base::PointF(100, 100));
    ShellSurface *onPrimary = mapApp("files", base::Size(400, 300));
    onPrimary->window()->setBounds(base::Rect(100, 100, 400, 300));
    ShellSurface *onSecondary = mapApp("terminal", base::Size(200, 100));
    onSecondary->window()->setBounds(base::Rect(1100, 200, 200, 100));

    ASSERT_TRUE(displays.installApplied(
            {"instance",
             1,
             2,
             {},
             {logicalDisplay("a", base::Rect(-1000, 0, 1000, 800), false),
              logicalDisplay("b", base::Rect(0, 0, 800, 600), true)},
             {{displayId("a"), displayId("b"), display::LayoutEdge::Left, 0}}}));
    EXPECT_EQ(base::Rect(-900, 100, 400, 300), onPrimary->window()->bounds());
    EXPECT_EQ(base::Rect(100, 200, 200, 100), onSecondary->window()->bounds());
}

TEST_F(MultiDisplayShellSurfaceTest, SwipeStaysOnTheClaimedOutputAndLeavesOtherFocusAlone)
{
    auto *desks = manager.desks();
    Desk *first = desks->activeDeskForOutput(displayId("a"));
    Desk *second = desks->newDesk(DesksCreationRemovalSource::Api);
    pointerAt({1200, 200});
    Window *focused = mapApp("terminal", {250, 200})->window();
    Desk *other = desks->deskOf(focused);
    ASSERT_EQ(displayId("b"), other->outputId());

    WmGestureHandler gestures(desks);
    pointerAt({200, 200});
    ASSERT_TRUE(gestures.claimGesture({}, input::GestureType::Swipe, 3));
    pointerAt({1200, 200});
    desks->setCurrentOutput(displayId("b"));
    gestures.onGestureUpdate({}, {.unacceleratedDelta = {-100, 0}});
    gestures.onGestureEnd({}, false);
    EXPECT_FALSE(first->isActive());
    EXPECT_TRUE(second->isActive());
    EXPECT_TRUE(other->isActive());
    EXPECT_EQ(focused, manager.activation()->activeWindow());

    ASSERT_TRUE(gestures.claimGesture({}, input::GestureType::Swipe, 3));
    ASSERT_TRUE(displays.installApplied(
            {"instance", 1, 2, {}, {logicalDisplay("a", kPrimary, true)}, {}}));
    gestures.onGestureUpdate({}, {.unacceleratedDelta = {100, 0}});
    gestures.onGestureEnd({}, false);
    EXPECT_TRUE(second->isActive());
    EXPECT_EQ(nullptr, desks->desksForOutput(displayId("b")));
}

TEST_F(MultiDisplayShellSurfaceTest, FullscreenRetargetAndDisconnectLeaveNoOrphanedSpace)
{
    auto *desks = manager.desks();
    pointerAt({100, 100});
    auto *shell = mapApp("video", {250, 200});
    Desk *origin = desks->deskOf(shell->window());
    shell->setFullscreen(true);
    const auto id = desks->deskOf(shell->window())->id();
    shell->setFullscreenOutput("Cutefish-b");
    EXPECT_EQ(nullptr, desks->deskById(id));
    EXPECT_TRUE(origin->isActive());
    ASSERT_TRUE(desks->activeDeskForOutput(displayId("b"))->isFullscreen());
    EXPECT_EQ(kSecondary, shell->window()->bounds());
    ASSERT_TRUE(displays.installApplied(
            {"instance", 1, 2, {}, {logicalDisplay("a", kPrimary, true)}, {}}));
    EXPECT_FALSE(shell->window()->state()->isFullscreen());
    EXPECT_EQ(origin, desks->deskOf(shell->window()));
    EXPECT_EQ(1u, desks->desks().size());
    EXPECT_TRUE(shell->window()->isVisible());
}

TEST_F(MultiDisplayShellSurfaceTest, UserDesksMigrateOnceAndPersistByPhysicalKey)
{
    test::TemporaryDirectory directory;
    const auto file = directory.filePath("desks.conf");
    {
        base::Settings legacy(file);
        legacy.setValue("Desks/Count", 2);
        legacy.setValue("Desks/Active", 1);
        legacy.setValue("Desks/Names", std::vector<std::string>{"Work", "Music"});
    }
    auto *desks = manager.desks();
    {
        DeskPreferences preferences(desks, file);
        ASSERT_EQ("Music", desks->activeDeskForOutput(displayId("a"))->name());
        ASSERT_EQ(1u, desks->desksForOutput(displayId("b"))->desks.size());
        desks->setCurrentOutput(displayId("b"));
        auto *editing = desks->newDesk(DesksCreationRemovalSource::Api, "Editing");
        desks->activateDesk(editing, DesksSwitchSource::ApiSwitch);
        pointerAt({1200, 100});
        mapApp("video", {250, 200})->setFullscreen(true);
        ASSERT_TRUE(desks->activeDeskForOutput(displayId("b"))->isFullscreen());
    }
    base::Settings stored(file);
    EXPECT_FALSE(stored.contains("Desks/Count"));
    EXPECT_EQ(2, stored.intValue("Desks/Displays/edid-b/Count"));
    EXPECT_EQ(1, stored.intValue("Desks/Displays/edid-b/Active"));
    WindowManager restored(&compositor, &seat);
    restored.setDisplayManager(&displays);
    DeskPreferences preferences(restored.desks(), file);
    EXPECT_EQ("Music", restored.desks()->activeDeskForOutput(displayId("a"))->name());
    EXPECT_EQ("Editing", restored.desks()->activeDeskForOutput(displayId("b"))->name());
}

TEST_F(MultiDisplayShellSurfaceTest, OverflowAndZeroOutputsPreserveMembership)
{
    auto *desks = manager.desks();
    Desk *first = desks->activeDesk();
    for (int i = 1; i < DesksController::kMaxDesks; ++i)
        ASSERT_NE(nullptr, desks->newDesk(DesksCreationRemovalSource::Api));
    pointerAt({1200, 100});
    Window *window = mapApp("video", {200, 100})->window();
    window->setFullscreen(true);
    ASSERT_TRUE(displays.installApplied(
            {"instance", 1, 2, {}, {logicalDisplay("a", kPrimary, true)}, {}}));
    EXPECT_FALSE(window->state()->isFullscreen());
    EXPECT_EQ(first, desks->deskOf(window));
    EXPECT_TRUE(window->isVisible());
    ASSERT_TRUE(displays.installApplied({"instance", 1, 3, {}, {}, {}}));
    EXPECT_EQ(first, desks->activeDesk());
    EXPECT_FALSE(first->outputId().isValid());
    ASSERT_TRUE(displays.installApplied(
            {"instance", 1, 4, {}, {logicalDisplay("a", kPrimary, true)}, {}}));
    EXPECT_EQ(displayId("a"), first->outputId());
    EXPECT_EQ(first, desks->deskOf(window));
    EXPECT_EQ(first, desks->activeDesk());
    EXPECT_EQ(8u, desks->desks().size());
}

TEST_F(MultiDisplayShellSurfaceTest, ReconnectingADifferentDisplayAfterZeroOutputsRestoresItsOwnSpaces)
{
    test::TemporaryDirectory directory;
    const auto file = directory.filePath("desks.conf");
    {
        base::Settings saved(file);
        saved.setValue("Desks/Displays/edid-a/Count", 2);
        saved.setValue("Desks/Displays/edid-a/Active", 0);
        saved.setValue("Desks/Displays/edid-a/Names", std::vector<std::string>{"A1", "A2"});
        saved.setValue("Desks/Displays/edid-b/Count", 3);
        saved.setValue("Desks/Displays/edid-b/Active", 2);
        saved.setValue("Desks/Displays/edid-b/Names", std::vector<std::string>{"B1", "B2", "B3"});
    }

    ASSERT_TRUE(displays.installApplied(
            {"instance", 1, 2, {}, {logicalDisplay("a", kPrimary, true)}, {}}));
    auto *desks = manager.desks();
    DeskPreferences preferences(desks, file);
    ASSERT_EQ(2u, desks->desksForOutput(displayId("a"))->desks.size());
    ASSERT_EQ("A1", desks->activeDeskForOutput(displayId("a"))->name());

    pointerAt({100, 100});
    Window *window = mapApp("files", {300, 200})->window();
    Desk *origin = desks->deskOf(window);
    ASSERT_EQ("A1", origin->name());

    ASSERT_TRUE(displays.installApplied({"instance", 1, 3, {}, {}, {}}));
    ASSERT_TRUE(displays.installApplied(
            {"instance", 1, 4, {}, {logicalDisplay("b", kSecondary, true)}, {}}));

    const auto *bState = desks->desksForOutput(displayId("b"));
    ASSERT_NE(nullptr, bState);
    EXPECT_EQ("B3", desks->activeDeskForOutput(displayId("b"))->name());
    ASSERT_EQ(4u, bState->desks.size());
    EXPECT_EQ("B1", bState->desks[0]->name());
    EXPECT_EQ("B2", bState->desks[1]->name());
    EXPECT_EQ("B3", bState->desks[2]->name());
    EXPECT_EQ(origin, bState->desks[3].get());
    EXPECT_EQ(displayId("b"), origin->outputId());
    EXPECT_EQ(origin, desks->deskOf(window));
}

TEST_F(MultiDisplayShellSurfaceTest, ExitingFullscreenAcrossDisplaysRestoresMaximizedAndSnappedBoundsOnOriginDisplay)
{
    auto *desks = manager.desks();
    pointerAt({100, 100});
    ShellSurface *maximized = mapApp("files", {300, 200});
    Desk *origin = desks->deskOf(maximized->window());
    ASSERT_EQ(displayId("a"), origin->outputId());
    maximized->window()->maximize();
    ASSERT_EQ(kPrimaryWorkArea, maximized->window()->bounds());

    maximized->setFullscreenOutput("Cutefish-b");
    maximized->setFullscreen(true);
    ASSERT_EQ(kSecondary, maximized->window()->bounds());
    ASSERT_EQ(displayId("b"), desks->deskOf(maximized->window())->outputId());
    maximized->setFullscreen(false);
    EXPECT_TRUE(maximized->window()->state()->isMaximized());
    EXPECT_EQ(kPrimaryWorkArea, maximized->window()->bounds());
    EXPECT_EQ(origin, desks->deskOf(maximized->window()));

    ShellSurface *snapped = mapApp("editor", {300, 200});
    snapped->window()->state()->onEvent(WMEvent(WMEventType::SnapPrimary));
    const base::Rect snappedBounds = snapped->window()->bounds();
    ASSERT_TRUE(kPrimaryWorkArea.contains(snappedBounds));
    snapped->setFullscreen(true);
    snapped->setFullscreenOutput("Cutefish-b");
    ASSERT_EQ(kSecondary, snapped->window()->bounds());
    snapped->setFullscreen(false);
    EXPECT_EQ(WindowStateType::PrimarySnapped, snapped->window()->stateType());
    EXPECT_EQ(snappedBounds, snapped->window()->bounds());
    EXPECT_EQ(origin, desks->deskOf(snapped->window()));
}

TEST_F(MultiDisplayShellSurfaceTest, ExitingFullscreenAcrossDisplaysActivatesInactiveOriginWithoutHidingWindow)
{
    auto *desks = manager.desks();
    desks->setCurrentOutput(displayId("a"));
    Desk *origin = desks->activeDeskForOutput(displayId("a"));
    Desk *secondA = desks->newDesk(DesksCreationRemovalSource::Api);
    ASSERT_NE(nullptr, secondA);

    pointerAt({100, 100});
    ShellSurface *shell = mapApp("video", {300, 200});
    Window *window = shell->window();
    ASSERT_EQ(origin, desks->deskOf(window));
    ASSERT_EQ(window, manager.activation()->activeWindow());

    shell->setFullscreenOutput("Cutefish-b");
    shell->setFullscreen(true);
    ASSERT_EQ(displayId("b"), desks->deskOf(window)->outputId());
    ASSERT_EQ(window, manager.activation()->activeWindow());

    desks->setCurrentOutput(displayId("a"));
    desks->activateDesk(secondA, DesksSwitchSource::ApiSwitch);
    ASSERT_FALSE(origin->isActive());
    ASSERT_TRUE(secondA->isActive());

    shell->setFullscreen(false);
    EXPECT_TRUE(origin->isActive());
    EXPECT_FALSE(secondA->isActive());
    EXPECT_EQ(origin, desks->deskOf(window));
    EXPECT_FALSE(window->isDeskHidden());
    EXPECT_TRUE(window->isVisible());
    EXPECT_EQ(window, manager.activation()->activeWindow());
}

TEST_F(MultiDisplayShellSurfaceTest, MinimizedFullscreenWindowClearsStaleOutputWhenDisplayDisconnects)
{
    auto *desks = manager.desks();
    pointerAt({100, 100});
    ShellSurface *shell = mapApp("video", {300, 200});
    Window *window = shell->window();
    shell->setFullscreenOutput("Cutefish-b");
    shell->setFullscreen(true);
    ASSERT_EQ(kSecondary, window->bounds());

    window->minimize();
    ASSERT_TRUE(window->state()->isMinimized());

    ASSERT_TRUE(displays.installApplied(
            {"instance", 1, 2, {}, {logicalDisplay("a", kPrimary, true)}, {}}));
    ASSERT_TRUE(displays.installApplied(
            {"instance",
             1,
             3,
             {},
             {logicalDisplay("a", kPrimary, true), logicalDisplay("b", kSecondary, false)},
             {{displayId("b"), displayId("a"), display::LayoutEdge::Right, 0}}}));

    EXPECT_EQ(displayId("a"), manager.outputIdFor(window));
    window->restore();
    EXPECT_TRUE(window->state()->isFullscreen());
    EXPECT_EQ(kPrimary, window->bounds());
    EXPECT_EQ(displayId("a"), desks->deskOf(window)->outputId());
}

TEST_F(MultiDisplayShellSurfaceTest, ReprobeRetainsSpacesAcrossAProvisionalEmptyLayout)
{
    pointerAt({1200, 200});
    auto *owner = mapApp("video", {250, 200})->window();
    owner->setFullscreen(true);
    const auto space = manager.desks()->deskOf(owner)->id();
    displays.clearApplied(1);
    display::AppliedConfiguration provisional {"instance", 1, 2, {}, {}, {}};
    provisional.pendingLayout = true;
    ASSERT_TRUE(displays.installApplied(provisional));
    auto successor = logicalDisplay("b", kSecondary, false);
    successor.id = displayId("mirror");
    ASSERT_TRUE(displays.installApplied(
            {"instance", 1, 3, {}, {logicalDisplay("a", kPrimary, true), successor}, {}}));
    ASSERT_TRUE(owner->state()->isFullscreen());
    EXPECT_EQ(space, manager.desks()->deskOf(owner)->id());
    EXPECT_EQ(successor.id, manager.desks()->deskOf(owner)->outputId());
}

TEST_F(MultiDisplayShellSurfaceTest, PipPicksTheOutputContainingTheClippedLaunchRect)
{
    ShellSurface *origin = mapApp("video", {400, 200});
    origin->window()->setBounds({700, 100, 400, 200});
    ASSERT_EQ(kPrimary, manager.outputBoundsFor(origin->window()));
    Recorder *recorder = nullptr;
    ShellSurface *pip = makeShell(&recorder);
    ASSERT_TRUE(pip->setPictureInPicture([] { ADD_FAILURE(); }, [] { ADD_FAILURE(); }));
    pip->setPipOrigin(origin->rootSurface());
    pip->setPipOriginRect({320, 50, 500, 100});
    pip->rootSurface()->commit();
    ASSERT_EQ(1u, recorder->serials.size());
    EXPECT_EQ(kSecondaryWorkArea.size(), recorder->last().bounds);
    // The origin can disappear while the client is preparing its first frame.
    takeSurface(origin->rootSurface()).reset();
    ASSERT_TRUE(pip->acknowledgeConfigure(recorder->serials.back()));
    attach(pip->rootSurface(), {240, 135});
    pip->rootSurface()->commit();
    ASSERT_NE(nullptr, pip->window());
    EXPECT_EQ(base::Rect(1544, 449, 240, 135), pip->window()->bounds());
    pip->window()->setBounds({100, 100, 240, 135});
    ASSERT_EQ(2u, recorder->serials.size());
    EXPECT_EQ(kPrimaryWorkArea.size(), recorder->last().bounds);
}
