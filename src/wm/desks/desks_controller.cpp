// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE.chromium file.
//
// Upstream: chromium/src/ash/wm/desks/desks_controller.cc and desks_util.cc
// Revision: 8abbac30b9cf2fe976422c58c000c94685648b65

#include "wm/desks/desks_controller.h"

#include <algorithm>

#include "base/auto_reset.h"
#include "base/strings.h"
#include "core/logging.h"
#include "display/display_manager.h"
#include "scene/slide_out_node.h"
#include "scene/window_animation.h"
#include "wm/desks/desk.h"
#include "wm/desks/desk_animation.h"
#include "wm/overview/overview_controller.h"
#include "wm/stacking.h"
#include "wm/toplevel_event_handler.h"
#include "wm/window.h"
#include "wm/window_manager.h"
#include "wm/window_state.h"
#include "wm/wm_event.h"

namespace cutefish::wm {

DesksController::DesksController(WindowManager *manager)
    : m_manager(manager)
{
    addOutput({});
    m_manager->activation()->addObserver(this);
}

DesksController::~DesksController()
{
    finishAnimations();
    m_manager->activation()->removeObserver(this);
    for (const auto &[window, desk] : m_windowDesks)
        const_cast<Window *>(window)->removeObserver(this);
}

void DesksController::addObserver(DesksObserver *observer)
{
    if (std::find(m_observers.begin(), m_observers.end(), observer) == m_observers.end())
        m_observers.push_back(observer);
}

void DesksController::removeObserver(DesksObserver *observer)
{
    std::erase(m_observers, observer);
}

const std::vector<std::unique_ptr<Desk>> &DesksController::desks() const
{
    return current().desks;
}

void DesksController::setCurrentOutput(const display::DisplayId &output)
{
    if (m_outputDesks.contains(output))
        m_currentOutput = output;
}

void DesksController::addOutput(const display::DisplayId &id)
{
    auto state = std::make_unique<OutputDesks>();
    state->output = id;
    state->desks.push_back(std::make_unique<Desk>(this, id));
    state->activeDesk = state->lastActiveUserDesk = state->desks.front().get();
    state->activeDesk->m_active = true;
    m_outputDesks.emplace(id, std::move(state));
}

DesksController::OutputDesks *DesksController::desksForOutput(const display::DisplayId &output)
{
    const auto it = m_outputDesks.find(output);
    return it == m_outputDesks.end() ? nullptr : it->second.get();
}

const DesksController::OutputDesks *
DesksController::desksForOutput(const display::DisplayId &output) const
{
    const auto it = m_outputDesks.find(output);
    return it == m_outputDesks.end() ? nullptr : it->second.get();
}

Desk *DesksController::activeDeskForOutput(const display::DisplayId &output) const
{
    const auto *state = desksForOutput(output);
    return state ? state->activeDesk : nullptr;
}

Desk *DesksController::lastUserDeskForOutput(const display::DisplayId &output) const
{
    const auto *state = desksForOutput(output);
    return state ? state->lastActiveUserDesk : nullptr;
}

Desk *DesksController::userDeskAt(int index) const
{
    for (const auto &desk : desks()) {
        if (!desk->isFullscreen() && index-- == 0)
            return desk.get();
    }
    return nullptr;
}

Desk *DesksController::nearestUser(int index, const Desk *exclude) const
{
    for (int offset = 0; offset < int(desks().size()); ++offset) {
        for (int i : {index - offset, index + offset}) {
            if (Desk *desk = deskAt(i); desk && desk != exclude && !desk->isFullscreen())
                return desk;
        }
    }
    return current().lastActiveUserDesk;
}

void DesksController::finishAnimations()
{
    const base::AutoReset selected(m_currentOutput);
    for (auto &[id, state] : m_outputDesks) {
        m_currentOutput = id;
        if (state->animation)
            state->animation->finishNow();
        if (state->switchNode)
            state->switchNode->stop();
    }
}

void DesksController::onOutputTopologyChanged(
        const std::vector<display::LogicalDisplay> &displays,
        const std::map<display::DisplayId, display::DisplayId> &successors)
{
    finishAnimations();
    const auto primary = m_manager->primaryOutputId();
    const auto previousPrimary = m_primaryOutput;
    m_primaryOutput = primary;
    // End disconnected fullscreen sessions while all origin desks still exist.
    std::vector<uint64_t> disconnected;
    for (const auto &[id, state] : m_outputDesks) {
        if (!id.isValid() || successors.contains(id))
            continue;
        for (const auto &desk : state->desks) {
            if (desk->isFullscreen())
                disconnected.push_back(desk->ownerWindowId());
        }
    }
    for (uint64_t id : disconnected) {
        if (Window *owner = m_manager->windowById(id)) {
            owner->setFullscreen(false);
            // The previous snap may no longer fit on the remaining display.
            if (owner->state()->isFullscreen())
                owner->state()->onEvent(WMEvent(WMEventType::Normal));
        }
    }

    auto previous = std::exchange(m_outputDesks, {});
    // Reuse the output's entire state, including desk identity and memberships.
    const auto adopt = [&](const display::DisplayId &from, const display::DisplayId &to) {
        auto it = previous.find(from);
        if (it == previous.end() || m_outputDesks.contains(to))
            return;
        auto &state = *it->second;
        state.output = to;
        state.switchNode = nullptr;
        state.finishedAnimation.reset();
        for (auto &desk : state.desks)
            desk->m_outputId = to;
        m_outputDesks.emplace(to, std::move(it->second));
        previous.erase(it);
    };
    const auto persistentKeyFor = [&](const display::LogicalDisplay &logical) {
        std::string key = logical.id.value();
        if (const auto &hardware = m_manager->displayManager()->hardware()) {
            for (const auto &physical : hardware->displays) {
                if (logical.hasDestination(physical.sessionId) && !physical.persistentKey.empty()) {
                    key = physical.persistentKey;
                    if (physical.sessionId == logical.id)
                        break;
                }
            }
        }
        return key;
    };
    for (const auto &[from, to] : successors)
        adopt(from, to);
    if (displays.empty()) {
        adopt(previousPrimary, {});
        if (m_outputDesks.empty())
            addOutput({});
    } else if (const auto it = previous.find({}); it != previous.end()) {
        const std::string &heldKey = it->second->persistentKey;
        if (heldKey.empty()) {
            adopt({}, primary);
        } else {
            for (const auto &logical : displays) {
                if (persistentKeyFor(logical) == heldKey) {
                    adopt({}, logical.id);
                    break;
                }
            }
        }
    }
    for (const auto &logical : displays) {
        if (!m_outputDesks.contains(logical.id))
            addOutput(logical.id);
        auto &state = *m_outputDesks.at(logical.id);
        state.bounds = logical.bounds;
        state.persistentKey = persistentKeyFor(logical);
    }
    m_currentOutput = primary;
    const base::AutoReset modifying(current().modifying, true);
    if (displays.empty())
        current().bounds = {};
    // Restore newly attached outputs before deciding which incoming desks fit.
    if (m_overlaysChanged)
        m_overlaysChanged();
    notify([](DesksObserver *observer) { observer->onDeskOutputsChanged(); });
    for (auto &[id, state] : previous) {
        for (auto &desk : state->desks) {
            if (desk->windows().empty())
                continue;
            if (canCreateDesks()) {
                desk->m_outputId = primary;
                desk->m_active = false;
                current().desks.push_back(std::move(desk));
            } else {
                desk->moveWindowsToDesk(current().lastActiveUserDesk);
            }
        }
    }
    updateDeskVisibility();
    updateFullscreenBackdrops();
    if (!previous.empty())
        notify([](DesksObserver *observer) { observer->onDeskOutputsChanged(); });
}

void DesksController::prepareFullscreenTransition(Window *window, bool entering, bool animate)
{
    if ((entering && !isDeskWindow(window)) || transientRoot(window) != window)
        return;
    Desk *desk = deskOf(window);
    if (!entering && (!desk || !desk->isFullscreen()))
        return;
    const auto output = entering ? m_manager->outputIdFor(window) : desk->outputId();
    if (!desksForOutput(output))
        return;
    m_transitioning.insert(window);
    setCurrentOutput(output);
    if (animation())
        animation()->finishNow();
    if (switchNode())
        switchNode()->stop();
    desk = deskOf(window);
    bool canAnimate = animate && !m_manager->followingDisplays() && m_manager->allowsActivation()
            && (!m_manager->overview() || !m_manager->overview()->isActive())
            && window->isVisible() && (!desk || desk->outputId() == output) && switchNode();
    if (canAnimate && !entering && desk && desk->isFullscreen()) {
        Desk *origin = deskById(desk->originDeskId());
        Desk *back = deskById(desk->returnDeskId());
        if (!back || back->outputId() != output)
            back = nearestUser(std::min(desk->originIndex(), int(desks().size()) - 1));
        if (origin && (origin->outputId() != output || origin != back))
            canAnimate = false;
    }
    if (canAnimate) {
        auto effect = std::make_unique<FullscreenSpaceAnimation>(this, window, entering);
        if (effect->prepare()) {
            current().animation = std::move(effect);
            return;
        }
    }
    if (animate) {
        if (auto *layer = dynamic_cast<scene::WindowAnimation *>(window->node()))
            layer->finish();
    }
}

void DesksController::enterFullscreenDesk(Window *window)
{
    Desk *origin = deskOf(window);
    if (m_visibleOnAllDesks.erase(window))
        m_suspendedAllDesks.insert(window);
    const uint32_t savedOrigin = origin ? origin->id() : 0;
    if (!origin || origin->outputId() != m_currentOutput)
        origin = current().lastActiveUserDesk;
    const int index = deskIndex(origin);
    auto desk = std::make_unique<Desk>(this, m_currentOutput, Desk::Kind::Fullscreen);
    Desk *space = desk.get();
    space->setFullscreenMetadata(window->id(), savedOrigin ? savedOrigin : origin->id(),
                                 index, origin->id());
    current().desks.insert(current().desks.begin() + index + 1, std::move(desk));
    // Transfer the tree before hiding the old desk, preserving the owner's focus.
    space->m_active = true;
    assignWindow(window, space);
    activateDeskInternal(space, false);
    notify([space](DesksObserver *observer) { observer->onDeskAdded(space); });
}

void DesksController::removeFullscreenDesk(Desk *desk)
{
    setCurrentOutput(desk->outputId());
    const base::AutoReset modifying(current().modifying, true);
    Desk *origin = deskById(desk->originDeskId());
    Desk *back = deskById(desk->returnDeskId());
    if (!back || back->outputId() != m_currentOutput)
        back = nearestUser(std::min(desk->originIndex(), int(desks().size()) - 1));
    if (!origin || origin->isFullscreen())
        origin = back;
    const bool wasActive = desk->isActive();
    if (wasActive && origin != back && origin->outputId() == m_currentOutput)
        back = origin;
    if (wasActive && origin->outputId() != m_currentOutput && !origin->isActive()) {
        const uint32_t originId = origin->id();
        const base::AutoReset selected(m_currentOutput, origin->outputId());
        if (current().animation)
            current().animation->finishNow();
        origin = deskById(originId);
        if (!origin || origin->isFullscreen())
            origin = back;
        else if (!origin->isActive())
            activateDeskInternal(origin, false);
    }
    if (wasActive)
        back->m_active = true;
    for (Window *root : std::vector<Window *>(desk->windows()))
        assignWindow(root, origin);
    if (wasActive)
        activateDeskInternal(back, false);
    auto &list = current().desks;
    const int index = deskIndex(desk);
    auto removed = std::move(list[index]);
    list.erase(list.begin() + index);
    notify([desk](DesksObserver *observer) { observer->onDeskRemoved(desk); });
}

void DesksController::commitFullscreenTransition(Window *window, bool entering)
{
    if (!m_transitioning.erase(window))
        return;
    Desk *desk = deskOf(window);
    setCurrentOutput(entering ? m_manager->outputIdFor(window) : desk->outputId());
    const base::AutoReset modifying(current().modifying, true);
    if (entering) {
        enterFullscreenDesk(window);
    } else {
        if (m_suspendedAllDesks.erase(window)) {
            m_visibleOnAllDesks.insert(window);
            assignWindow(window, nullptr);
        }
        removeFullscreenDesk(desk);
        if (!window->state()->isMinimized())
            m_manager->clearWindowOutput(window);
    }
    if (auto *effect = dynamic_cast<FullscreenSpaceAnimation *>(animation());
        effect && effect->includes(window))
        effect->launch();
}

void DesksController::retargetFullscreen(Window *window, const display::DisplayId &output)
{
    Desk *desk = deskOf(window);
    if (!desk || !desk->isFullscreen() || desk->ownerWindowId() != window->id()
        || desk->outputId() == output || !desksForOutput(output))
        return;
    setCurrentOutput(desk->outputId());
    if (animation())
        animation()->finishNow();
    removeFullscreenDesk(desk);
    setCurrentOutput(output);
    if (animation())
        animation()->finishNow();
    enterFullscreenDesk(window);
}

int DesksController::deskIndex(const Desk *desk) const
{
    const auto &list = desks();
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].get() == desk)
            return int(i);
    }
    return -1;
}

Desk *DesksController::deskAt(int index) const
{
    const auto &list = desks();
    return index >= 0 && index < int(list.size()) ? list[index].get() : nullptr;
}

Desk *DesksController::deskById(uint32_t id) const
{
    for (const auto &[output, state] : m_outputDesks) {
        for (const auto &desk : state->desks) {
            if (desk->id() == id)
                return desk.get();
        }
    }
    return nullptr;
}

Desk *DesksController::targetActiveDesk() const
{
    if (current().animation && !dynamic_cast<FullscreenSpaceAnimation *>(animation()))
        return deskAt(current().animation->endingDeskIndex());
    if (current().pendingActivation)
        return current().pendingActivation;
    return current().activeDesk;
}

Desk *DesksController::chosenDesk() const
{
    if (current().animation && current().animation->chosenDeskIndex() >= 0)
        return deskAt(current().animation->chosenDeskIndex());
    return current().activeDesk;
}

Desk *DesksController::nextDesk() const
{
    return deskAt(deskIndex(targetActiveDesk()) + 1);
}

Desk *DesksController::previousDesk() const
{
    return deskAt(deskIndex(targetActiveDesk()) - 1);
}

bool DesksController::areDesksBeingModified() const
{
    return current().modifying || current().animation;
}

bool DesksController::canCreateDesks() const
{
    return std::count_if(desks().begin(), desks().end(), [](const auto &desk) {
        return desk->kind() == Desk::Kind::User;
    }) < kMaxDesks;
}

bool DesksController::canRemoveDesks() const
{
    return std::count_if(desks().begin(), desks().end(), [](const auto &desk) {
        return desk->kind() == Desk::Kind::User;
    }) > 1;
}

Desk *DesksController::newDesk(DesksCreationRemovalSource, const std::string &name)
{
    if (!canCreateDesks())
        return nullptr;
    const base::AutoReset modifying(current().modifying, true);
    auto &list = current().desks;
    const display::DisplayId output = m_currentOutput;
    list.push_back(std::make_unique<Desk>(this, output, Desk::Kind::User));
    Desk *desk = list.back().get();
    // Observers learn of the desk before its name.
    notify([desk](DesksObserver *observer) {
        observer->onDeskAdded(desk);
    });
    if (!name.empty())
        desk->setName(name, /*setByUser=*/true);
    return desk;
}

void DesksController::removeDesk(Desk *desk, DesksCreationRemovalSource source)
{
    if (!desk || desk->isFullscreen())
        return;
    setCurrentOutput(desk->outputId());
    if (!canRemoveDesks() || deskIndex(desk) < 0)
        return;
    // A running switch knows its desks by index, which the removal shifts, so it lands first.
    if (current().animation) {
        current().animation->finishNow();
        if (!canRemoveDesks() || deskIndex(desk) < 0)
            return;
    }

    const OverviewController *overview = m_manager->overview();
    const bool inOverview = overview && overview->isActive();
    if (desk == current().activeDesk && !inOverview
        && source != DesksCreationRemovalSource::DesksRestore) {
        const int index = deskIndex(desk);
        const int target = deskIndex(nearestUser(index, desk));
        current().animation = std::make_unique<DeskRemovalAnimation>(this, index, target);
        current().animation->launch();
        return;
    }

    removeDeskInternal(desk, /*deskSwitched=*/false);
}

void DesksController::reorderDesk(int from, int to)
{
    auto &list = current().desks;
    const int count = int(list.size());
    if (current().animation || from == to || from < 0 || from >= count || to < 0 || to >= count)
        return;
    std::unique_ptr<Desk> desk = std::move(list[size_t(from)]);
    list.erase(list.begin() + from);
    list.insert(list.begin() + to, std::move(desk));
    notify([from, to](DesksObserver *observer) {
        observer->onDeskReordered(from, to);
    });
}

void DesksController::activateDesk(Desk *desk, DesksSwitchSource source)
{
    if (desk && desk->outputId().isValid() && desk->outputId() != m_currentOutput)
        setCurrentOutput(desk->outputId());
    if (dynamic_cast<FullscreenSpaceAnimation *>(animation()))
        animation()->finishNow();
    if (deskIndex(desk) < 0 || current().animation)
        return;
    if (desk == current().activeDesk)
        return;

    if (source == DesksSwitchSource::DeskRestored) {
        activateDeskInternal(desk, /*updateWindowActivation=*/true);
        return;
    }

    launchActivationAnimation(desk, source);
}

void DesksController::launchActivationAnimation(Desk *desk, DesksSwitchSource source)
{
    Window *active = m_manager->activation()->activeWindow();
    const bool updateWindowActivation =
            source != DesksSwitchSource::WindowActivated && (!active || deskOf(active) == activeDesk());

    current().animation = std::make_unique<DeskActivationAnimation>(this, activeDeskIndex(),
                                                            deskIndex(desk), source,
                                                            updateWindowActivation);
    current().animation->launch();
}

bool DesksController::activateAdjacentDesk(bool goingLeft, DesksSwitchSource source)
{
    if (!m_manager->allowsActivation())
        return false;

    if (current().animation) {
        if (current().animation->replace(goingLeft, source))
            return true;
        current().animation->finishNow();
    }

    if (Desk *desk = goingLeft ? previousDesk() : nextDesk())
        activateDesk(desk, source);
    else
        performHitTheWallAnimation(goingLeft);
    return true;
}

bool DesksController::startSwipeAnimation(bool moveLeft)
{
    if (!m_manager->allowsActivation() || desks().size() < 2)
        return false;

    constexpr auto source = DesksSwitchSource::DeskSwitchTouchpad;
    if (current().animation) {
        if (current().animation->replace(moveLeft, source))
            return true;
        current().animation->finishNow();
    }
    Desk *desk = moveLeft ? previousDesk() : nextDesk();
    launchActivationAnimation(desk ? desk : current().activeDesk, source);
    return true;
}

void DesksController::updateSwipeAnimation(double deskDelta, double timeMs)
{
    if (current().animation)
        current().animation->updateSwipeAnimation(deskDelta, timeMs);
}

void DesksController::endSwipeAnimation(double timeMs)
{
    if (current().animation && current().animation->endSwipeAnimation(timeMs))
        notify([](DesksObserver *observer) { observer->onChosenDeskChanged(); });
}

bool DesksController::moveWindowFromActiveDeskTo(Window *window, Desk *target)
{
    Desk *source = deskOf(window);
    return source && source->isActive() && moveWindowFromSourceDeskTo(window, source, target);
}

void DesksController::sendToDeskAtIndex(Window *window, int index)
{
    Desk *target = deskAt(index);
    if (!window || !target || target->isFullscreen()
        || transientRoot(window)->state()->isFullscreen())
        return;
    if (isVisibleOnAllDesks(window))
        setVisibleOnAllDesks(window, false);
    if (target == current().activeDesk)
        return;
    const bool goingLeft = index < activeDeskIndex();
    if (!belongsToActiveDesk(window)) {
        if (Desk *source = deskOf(window))
            moveWindowFromSourceDeskTo(window, source, target);
        return;
    }
    performWindowMoveToDeskAnimation(window, goingLeft);
    moveWindowFromActiveDeskTo(window, target);
}

bool DesksController::moveWindowFromSourceDeskTo(Window *window, Desk *source, Desk *target)
{
    if (!window || !source || !target || source == target || source->isFullscreen()
        || target->isFullscreen() || target->outputId() != source->outputId())
        return false;
    Window *root = transientRoot(window);
    if (!source->contains(root))
        return false;

    const base::AutoReset modifying(current().modifying, true);
    source->moveWindowToDesk(root, target);
    return true;
}

Desk *DesksController::deskOf(const Window *window) const
{
    if (!window)
        return nullptr;
    const auto it = m_windowDesks.find(transientRoot(window));
    return it == m_windowDesks.end() ? nullptr : it->second;
}

bool DesksController::belongsToActiveDesk(const Window *window) const
{
    const Desk *desk = deskOf(window);
    return desk && desk->isActive();
}

bool DesksController::isVisibleOnAllDesks(const Window *window) const
{
    const Window *root = transientRoot(window);
    return root && (root->isPictureInPicture() || m_visibleOnAllDesks.count(root));
}

void DesksController::setVisibleOnAllDesks(Window *window, bool visibleOnAllDesks)
{
    Window *root = transientRoot(window);
    if (!root || root->state()->isFullscreen() || root->isPictureInPicture()
        || isVisibleOnAllDesks(root) == visibleOnAllDesks)
        return;
    if (visibleOnAllDesks) {
        if (!deskOf(root))
            return;
        m_visibleOnAllDesks.insert(root);
        assignWindow(root, nullptr);
    } else {
        m_visibleOnAllDesks.erase(root);
        if (isDeskWindow(root))
            assignWindow(root, defaultDeskForWindow(root));
    }
}

void DesksController::setDeskName(Desk *desk, const std::string &name)
{
    if (!desk || desk->isFullscreen() || deskById(desk->id()) != desk)
        return;
    desk->setName(std::string(base::strings::trimmed(name)), /*setByUser=*/true);
}

bool DesksController::isDeskWindow(const Window *window) const
{
    return window->role() == WindowRole::Normal && !window->isPopup()
            && layerFor(window) == StackingLayer::Normal;
}

Desk *DesksController::defaultDeskForWindow(const Window *window) const
{
    const display::DisplayId output = m_manager->outputIdFor(window);
    const auto *state = desksForOutput(output);
    if (!state)
        state = &current();
    Desk *desk = state->pendingActivation ? state->pendingActivation : state->activeDesk;
    return desk->isFullscreen() ? state->lastActiveUserDesk : desk;
}

Window *DesksController::transientRoot(Window *window) const
{
    while (window && window->transientParent() && m_manager->hasWindow(window->transientParent()))
        window = window->transientParent();
    return window;
}

const Window *DesksController::transientRoot(const Window *window) const
{
    return transientRoot(const_cast<Window *>(window));
}

void DesksController::onWindowAdded(Window *window)
{
    window->addObserver(this);
    updateWindow(window);
}

void DesksController::onWindowRemoving(Window *window)
{
    window->removeObserver(this);
    Desk *desk = deskOf(window);
    m_transitioning.erase(window);
    const bool onAllDesks = m_suspendedAllDesks.erase(window) || isVisibleOnAllDesks(window);
    const bool owner = desk && desk->isFullscreen() && desk->ownerWindowId() == window->id();
    for (const auto &[id, state] : m_outputDesks) {
        auto *effect = dynamic_cast<FullscreenSpaceAnimation *>(state->animation.get());
        if ((effect && effect->includes(window))
            || (owner && id == desk->outputId() && state->animation))
            state->animation->finishNow();
    }
    for (Window *child : std::vector<Window *>(window->transientChildren())) {
        if (!m_manager->hasWindow(child) || !isDeskWindow(child))
            continue;
        if (onAllDesks)
            m_visibleOnAllDesks.insert(child);
        else if (desk)
            assignWindow(child, desk);
    }
    m_visibleOnAllDesks.erase(window);
    const auto it = m_windowDesks.find(window);
    if (it == m_windowDesks.end())
        return;
    it->second->removeWindow(window);
    m_windowDesks.erase(it);
    if (owner)
        removeFullscreenDesk(desk);
}

void DesksController::onWindowBoundsChanged(Window *window, const base::Rect &)
{
    if (window->isDragged() || m_manager->followingDisplays() || m_transitioning.contains(window)
        || window->state()->isFullscreen() || window->state()->isMinimized()
        || window != transientRoot(window))
        return;
    Desk *desk = deskOf(window);
    Desk *target = defaultDeskForWindow(window);
    if (desk && !desk->isFullscreen() && target && desk->outputId() != target->outputId())
        assignWindow(window, target);
}

void DesksController::onWindowDragStateChanged(Window *window, bool dragged)
{
    if (!dragged)
        onWindowBoundsChanged(window, {});
}

void DesksController::updateWindow(Window *window)
{
    if (!m_manager->hasWindow(window))
        return;
    Window *root = transientRoot(window);
    const auto existing = m_windowDesks.find(window);
    if (existing != m_windowDesks.end() && existing->second->isFullscreen()
        && (window != root || !isDeskWindow(window))) {
        Desk *space = existing->second;
        setCurrentOutput(space->outputId());
        if (animation())
            animation()->finishNow();
        m_suspendedAllDesks.erase(window);
        removeFullscreenDesk(space);
    }
    if (window != root) {
        if (m_windowDesks.count(window)) {
            m_windowDesks[window]->removeWindow(window);
            m_windowDesks.erase(window);
        }
        m_visibleOnAllDesks.erase(window);
    } else if (!isDeskWindow(window)) {
        m_visibleOnAllDesks.erase(window);
        if (m_windowDesks.count(window))
            assignWindow(window, nullptr);
    } else if (!m_windowDesks.count(window) && !m_visibleOnAllDesks.count(window)) {
        assignWindow(window, defaultDeskForWindow(window));
        return;
    }
    updateDeskVisibility(window);
}

void DesksController::onWindowTransientParentChanged(Window *window, Window *)
{
    updateWindow(window);
}

void DesksController::assignWindow(Window *window, Desk *desk)
{
    const auto it = m_windowDesks.find(window);
    Desk *previous = it == m_windowDesks.end() ? nullptr : it->second;
    if (previous == desk)
        return;
    if (previous) {
        previous->removeWindow(window);
        m_windowDesks.erase(it);
    }
    if (desk) {
        desk->addWindow(window);
        m_windowDesks[window] = desk;
    }
    updateDeskVisibility(window);
    notify([window](DesksObserver *observer) {
        observer->onWindowDeskChanged(window);
    });
}

void DesksController::updateDeskVisibility()
{
    for (Window *window : std::vector<Window *>(m_manager->windows())) {
        if (m_manager->hasWindow(window)) {
            const Desk *desk = deskOf(window);
            window->setDeskHidden(desk && !desk->isActive());
        }
    }
}

void DesksController::updateFullscreenBackdrops()
{
    if (!m_manager)
        return;
    std::vector<base::Rect> backdrops;
    for (const auto &[id, state] : m_outputDesks) {
        if (!state || !state->activeDesk || !state->activeDesk->isFullscreen())
            continue;
        const base::Rect bounds =
                state->bounds.isEmpty() ? m_manager->outputBounds() : state->bounds;
        if (!bounds.isEmpty())
            backdrops.push_back(bounds);
    }
    m_manager->setFullscreenBackdrops(backdrops);
}

void DesksController::updateDeskVisibility(Window *window)
{
    const Desk *desk = deskOf(window);
    window->setDeskHidden(desk && !desk->isActive());
    for (Window *child : std::vector<Window *>(window->transientChildren())) {
        if (m_manager->hasWindow(child))
            updateDeskVisibility(child);
    }
}

void DesksController::onWindowActivating(Window *gainingActive, Window *)
{
    if (!gainingActive || m_manager->followingDisplays())
        return;
    Desk *desk = deskOf(gainingActive);
    if (!desk || desk->isActive() || desksForOutput(desk->outputId())->modifying)
        return;
    setCurrentOutput(desk->outputId());
    if (current().animation)
        current().animation->finishNow();
    activateDesk(deskOf(gainingActive), DesksSwitchSource::WindowActivated);
}

void DesksController::activateDeskInternal(Desk *desk, bool updateWindowActivation)
{
    if (!desk || desk == current().activeDesk)
        return;

    const base::AutoReset modifying(current().modifying, true);
    const base::AutoReset toActivate(current().pendingActivation, desk);

    m_manager->dismissPopupGrabs();

    Desk *old = current().activeDesk;
    if (Window *dragged = transientRoot(m_manager->eventHandler()->draggedWindow());
        dragged && !desk->isFullscreen() && !old->isFullscreen()
        && m_windowDesks.count(dragged) && m_windowDesks[dragged] == old)
        assignWindow(dragged, desk);

    // Active first, so windows losing activation on the old desk do not pass it on there.
    Window *focused = m_manager->activation()->activeWindow();
    if (focused && deskOf(focused) != old)
        updateWindowActivation = false;
    current().activeDesk = desk;
    if (!desk->isFullscreen())
        current().lastActiveUserDesk = desk;
    // The ending desk shows before the old one hides.
    desk->activate(updateWindowActivation);
    old->deactivate(updateWindowActivation);
    updateFullscreenBackdrops();

    CF_DEBUG(cfCompositor) << "desk" << deskIndex(desk) << "active";
    notify([desk, old](DesksObserver *observer) {
        observer->onDeskActivationChanged(desk, old);
    });
}

void DesksController::removeDeskInternal(Desk *desk, bool deskSwitched)
{
    const int index = deskIndex(desk);
    if (index < 0 || !canRemoveDesks())
        return;

    const base::AutoReset modifying(current().modifying, true);
    const bool wasActive = desk->isActive() || deskSwitched;
    auto &list = current().desks;
    Desk *target = nearestUser(index, desk);
    if (current().lastActiveUserDesk == desk)
        current().lastActiveUserDesk = target;
    std::unique_ptr<Desk> removed = std::move(list[index]);
    list.erase(list.begin() + index);

    if (wasActive) {
        if (!deskSwitched)
            activateDeskInternal(target, /*updateWindowActivation=*/true);
        removed->moveWindowsToDesk(target);
    } else {
        removed->moveWindowsToDesk(current().lastActiveUserDesk);
    }
    for (auto it = m_windowDesks.begin(); it != m_windowDesks.end();)
        it = it->second == removed.get() ? m_windowDesks.erase(it) : std::next(it);
    updateDeskVisibility();

    notify([&removed](DesksObserver *observer) {
        observer->onDeskRemoved(removed.get());
    });
}

void DesksController::onAnimationFinished(DeskAnimationBase *animation)
{
    if (current().animation.get() != animation)
        return;
    // It is still on the stack.
    current().finishedAnimation = std::move(current().animation);
}

scene::DeskSwitchNode::Frames
DesksController::takeScreenshots(const std::function<void(render::Renderer &)> &paint) const
{
    if (!m_screenshotter)
        return {};
    return m_screenshotter(paint);
}

scene::DeskSwitchNode::Frames
DesksController::takeWindowScreenshots(const std::function<bool(const Window *)> &filter) const
{
    std::vector<Window *> windows;
    for (Window *window : m_manager->windows()) {
        if (window->isVisible() && filter(window))
            windows.push_back(window);
    }
    return takeScreenshots([&windows](render::Renderer &renderer) {
        renderer.clear({0, 0, 0, 0});
        for (Window *window : windows) {
            if (scene::Node *node = window->node())
                node->render(renderer);
        }
    });
}

int DesksController::referenceWidth() const
{
    return outputBounds().width();
}

base::Rect DesksController::outputBounds() const
{
    return current().bounds.isEmpty() ? m_manager->outputBounds() : current().bounds;
}

void DesksController::performWindowMoveToDeskAnimation(Window *window, bool goingLeft)
{
    Window *root = transientRoot(window);
    if (!m_windowMoveNode || !root->node() || !root->isVisible())
        return;
    auto frames = takeWindowScreenshots([this, root](const Window *candidate) {
        return transientRoot(candidate) == root;
    });
    m_windowMoveNode->setGeometry(m_manager->outputBounds());
    m_windowMoveNode->slideOut(std::move(frames), root->bounds(), m_manager->outputBoundsFor(root),
                               goingLeft);
}

void DesksController::performHitTheWallAnimation(bool goingLeft)
{
    if (!current().switchNode || current().switchNode->isActive())
        return;
    auto frames = takeScreenshots([this](render::Renderer &renderer) {
        current().switchNode->paintCoveredContent(renderer);
    });
    if (frames.empty())
        return;
    current().switchNode->setGeometry(outputBounds());
    current().switchNode->setFinishedCallback([this, id = m_currentOutput] {
        m_manager->runLater(std::chrono::milliseconds(0), [this, id] {
            // Another animation may have taken the node over meanwhile.
            if (auto *state = desksForOutput(id); state && !state->animation && state->switchNode)
                state->switchNode->stop();
        });
    });
    current().switchNode->hitTheWall(goingLeft, std::move(frames), referenceWidth());
}

} // namespace cutefish::wm
