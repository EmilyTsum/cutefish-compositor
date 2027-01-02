// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <filesystem>
#include <iosfwd>

#include "base/geometry.h"
#include "compositor/output_scale.h"

namespace cutefish::display {

// Half-open spans in output-local logical pixels, rounded into the safe area.
struct DisplayNotchGeometry {
    int autoHeight = 0;
    int leftSafeStart = 0;
    int leftSafeEnd = 0;
    int rightSafeStart = 0;
    int rightSafeEnd = 0;

    bool operator==(const DisplayNotchGeometry &) const = default;
};

struct PanelNotchGeometry {
    base::Size panel;
    base::Rect cutout;
    base::Rect topLeft;
    base::Rect topRight;
    int notchRows = 0;

    int height() const { return cutout.isEmpty() ? notchRows : cutout.height(); }
    DisplayNotchGeometry logical(compositor::OutputScale scale, base::Size mode) const;
};

PanelNotchGeometry parsePanelGeometry(std::istream &input);
PanelNotchGeometry readPanelNotch(const std::filesystem::path &connector, bool internal,
                                  const std::filesystem::path &soc = "/proc/device-tree/soc");

} // namespace cutefish::display
