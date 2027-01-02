// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE.chromium file.
//
// Upstream: chromium/src/ash/wm/desks/desk.h
// Revision: 8abbac30b9cf2fe976422c58c000c94685648b65
//
// Adapted for Cutefish: a desk owns no container; Window::setDeskHidden hides its windows.

#ifndef CUTEFISH_WM_DESKS_DESK_H_
#define CUTEFISH_WM_DESKS_DESK_H_

#include <cstdint>
#include <string>
#include <vector>

#include "display/display_types.h"

namespace cutefish::wm {

class DesksController;
class Window;

class Desk
{
public:
    enum class Kind {
        User,
        Fullscreen,
    };

    explicit Desk(DesksController *controller,
                  display::DisplayId outputId = {},
                  Kind kind = Kind::User);
    Desk(const Desk &) = delete;
    Desk &operator=(const Desk &) = delete;
    ~Desk();

    // Stable for the desk's lifetime and never reused.
    uint32_t id() const { return m_id; }

    Kind kind() const { return m_kind; }
    bool isFullscreen() const { return m_kind == Kind::Fullscreen; }
    const display::DisplayId &outputId() const { return m_outputId; }

    uint64_t ownerWindowId() const { return m_ownerWindowId; }
    uint32_t originDeskId() const { return m_originDeskId; }
    int originIndex() const { return m_originIndex; }
    uint32_t returnDeskId() const { return m_returnDeskId; }

    void setFullscreenMetadata(uint64_t ownerWindowId, uint32_t originDeskId,
                               int originIndex, uint32_t returnDeskId = 0)
    {
        m_ownerWindowId = ownerWindowId;
        m_originDeskId = originDeskId;
        m_originIndex = originIndex;
        m_returnDeskId = returnDeskId;
    }

    // Transient roots in the order they came; their descendants go wherever the root goes.
    const std::vector<Window *> &windows() const { return m_windows; }

    bool contains(const Window *window) const;

    // Empty while the desk has its default name, which the shell words itself.
    const std::string &name() const { return m_name; }
    bool isNameSetByUser() const { return m_nameSetByUser; }
    void setName(const std::string &name, bool setByUser);

    bool isActive() const { return m_active; }

    void activate(bool updateWindowActivation);

    void deactivate(bool updateWindowActivation);

    void moveWindowsToDesk(Desk *target);

    // `window` must be on this desk.
    void moveWindowToDesk(Window *window, Desk *target);

private:
    friend class DesksController;

    void addWindow(Window *window);
    void removeWindow(Window *window);

    DesksController *m_controller = nullptr;
    const uint32_t m_id;
    std::vector<Window *> m_windows;
    std::string m_name;
    bool m_nameSetByUser = false;
    display::DisplayId m_outputId;
    Kind m_kind = Kind::User;
    uint64_t m_ownerWindowId = 0;
    uint32_t m_originDeskId = 0;
    int m_originIndex = -1;
    uint32_t m_returnDeskId = 0;
    bool m_active = false;
};

} // namespace cutefish::wm

#endif // CUTEFISH_WM_DESKS_DESK_H_
