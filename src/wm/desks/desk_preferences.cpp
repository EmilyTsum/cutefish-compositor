// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE.chromium file.
//
// Upstream: chromium/src/ash/wm/desks/desks_restore_util.cc
// Revision: 8abbac30b9cf2fe976422c58c000c94685648b65

#include "wm/desks/desk_preferences.h"

#include <algorithm>
#include <string>
#include <vector>

#include "base/auto_reset.h"
#include "core/preferences.h"
#include "wm/desks/desk.h"
#include "wm/window_manager.h"

namespace cutefish::wm {

namespace {

std::string displayPrefix(const DesksController::OutputDesks &state)
{
    return state.persistentKey.empty() ? "Desks/" : "Desks/Displays/" + state.persistentKey + "/";
}

} // namespace

DeskPreferences::DeskPreferences(DesksController *desks)
    : DeskPreferences(desks, preferencesFile("compositor"))
{
}

DeskPreferences::DeskPreferences(DesksController *desks, const std::string &file)
    : m_desks(desks)
    , m_settings(file)
{
    restore();
    m_desks->addObserver(this);
}

DeskPreferences::~DeskPreferences()
{
    m_desks->removeObserver(this);
}

void DeskPreferences::restore()
{
    const auto selected = m_desks->currentOutput();
    const auto primary = m_desks->windowManager()->primaryOutputId();
    const bool migrate = primary.isValid() && m_settings.contains("Desks/Count");
    {
        const base::AutoReset restoring(m_restoring, true);
        for (const auto &[id, state] : m_desks->outputDesks()) {
            if (state->restored)
                continue;
            state->restored = id.isValid();
            std::string prefix = displayPrefix(*state);
            if (!m_settings.contains(prefix + "Count") && migrate && id == primary)
                prefix = "Desks/";
            if (!m_settings.contains(prefix + "Count"))
                continue;
            m_desks->setCurrentOutput(id);
            const int count = int(std::clamp<int64_t>(m_settings.intValue(prefix + "Count", 1),
                                                       1, DesksController::kMaxDesks));
            const auto names = m_settings.stringListValue(prefix + "Names");
            for (int i = 0; i < count; ++i) {
                Desk *desk = m_desks->userDeskAt(i);
                if (!desk)
                    desk = m_desks->newDesk(DesksCreationRemovalSource::DesksRestore);
                if (i < int(names.size()))
                    m_desks->setDeskName(desk, names[i]);
            }
            if (Desk *active = m_desks->userDeskAt(int(m_settings.intValue(prefix + "Active", 0))))
                m_desks->activateDesk(active, DesksSwitchSource::DeskRestored);
        }
        m_desks->setCurrentOutput(selected);
    }
    if (migrate) {
        m_settings.remove("Desks/Count");
        m_settings.remove("Desks/Active");
        m_settings.remove("Desks/Names");
        save();
    }
}

void DeskPreferences::onDeskOutputsChanged()
{
    restore();
    save();
}

void DeskPreferences::save()
{
    if (m_restoring)
        return;
    const auto saveSet = [this](const std::string &prefix,
                                const std::vector<std::unique_ptr<Desk>> &desks, Desk *active) {
        std::vector<std::string> names;
        int activeIndex = 0;
        int userIndex = 0;
        for (const auto &desk : desks) {
            if (desk->isFullscreen())
                continue;
            if (desk.get() == active)
                activeIndex = userIndex;
            names.push_back(desk->isNameSetByUser() ? desk->name() : std::string());
            ++userIndex;
        }
        m_settings.setValue(prefix + "Count", int(names.size()));
        m_settings.setValue(prefix + "Active", activeIndex);
        m_settings.setValue(prefix + "Names", names);
    };

    for (const auto &[id, state] : m_desks->outputDesks())
        saveSet(displayPrefix(*state), state->desks, state->lastActiveUserDesk);
    m_settings.sync();
}

} // namespace cutefish::wm
