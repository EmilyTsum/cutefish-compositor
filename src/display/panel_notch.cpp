// SPDX-License-Identifier: BSD-3-Clause

#include "display/panel_notch.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <sstream>
#include <string>

#include <arpa/inet.h>

namespace cutefish::display {

namespace {

base::Rect readRect(std::istream &input)
{
    int x, y, width, height;
    if (!(input >> x >> y >> width >> height) || x < 0 || y < 0 || width <= 0 || height <= 0)
        return {};
    return {x, y, width, height};
}

PanelNotchGeometry deviceTreeNotch(const std::filesystem::path &soc)
{
    // Device tree properties are arrays of big-endian 32-bit cells.
    std::error_code error;
    for (std::filesystem::directory_iterator it(soc, error), end; !error && it != end; it.increment(error)) {
        PanelNotchGeometry geometry;
        std::ifstream cutout(it->path() / "apple,panel-cutout", std::ios::binary);
        std::array<uint32_t, 4> cells;
        if (cutout.read(reinterpret_cast<char *>(cells.data()), sizeof(cells))) {
            const int x = int(ntohl(cells[0]));
            const int y = int(ntohl(cells[1]));
            const int width = int(ntohl(cells[2]));
            const int height = int(ntohl(cells[3]));
            if (x >= 0 && y == 0 && width > 0 && height > 0) {
                geometry.cutout = {x, y, width, height};
                return geometry;
            }
        }
        std::ifstream height(it->path() / "apple,notch-height", std::ios::binary);
        uint32_t rows;
        if (height.read(reinterpret_cast<char *>(&rows), sizeof(rows)) && int(ntohl(rows)) > 0) {
            geometry.notchRows = int(ntohl(rows));
            return geometry;
        }
    }
    return {};
}

} // namespace

PanelNotchGeometry parsePanelGeometry(std::istream &input)
{
    PanelNotchGeometry geometry;
    int width = 0;
    int height = 0;
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream fields(line);
        std::string key;
        fields >> key;
        if (key == "panel_width")
            fields >> width;
        else if (key == "panel_height")
            fields >> height;
        else if (key == "notch_rows")
            fields >> geometry.notchRows;
        else if (key == "cutout") {
            geometry.cutout = readRect(fields);
            if (geometry.cutout.isEmpty() || geometry.cutout.y() != 0)
                return {};
        } else if (key == "safe_area_top_left")
            geometry.topLeft = readRect(fields);
        else if (key == "safe_area_top_right")
            geometry.topRight = readRect(fields);
    }
    geometry.panel = {width, height};
    if (geometry.height() <= 0 || (height > 0 && geometry.height() >= height)
        || (width > 0 && geometry.cutout.right() > width))
        return {};
    return geometry;
}

PanelNotchGeometry readPanelNotch(const std::filesystem::path &connector, bool internal,
                                  const std::filesystem::path &soc)
{
    if (!internal)
        return {};
    if (std::ifstream state(connector / "notch"); state) {
        std::string value;
        if (!(state >> value) || value != "shown" || (state >> value))
            return {};
    }
    if (std::ifstream input(connector / "panel_geometry"); input)
        return parsePanelGeometry(input);
    return deviceTreeNotch(soc);
}

DisplayNotchGeometry PanelNotchGeometry::logical(compositor::OutputScale scale, base::Size mode) const
{
    const int width = panel.width() > 0 ? panel.width() : mode.width();
    if (mode.isEmpty() || height() <= 0 || height() >= mode.height() || cutout.right() > width)
        return {};

    // A non-native mode still needs the gap centred on the panel. Round
    // inward at each conversion, including the last fractional logical pixel.
    const auto up = [scale, mode, width](int x) {
        const auto px = (int64_t(x) * mode.width() + width - 1) / width;
        return int((px * scale.denominator + scale.numerator() - 1) / scale.numerator());
    };
    const auto down = [scale, mode, width](int x) {
        const auto px = int64_t(x) * mode.width() / width;
        return int(px * scale.denominator / scale.numerator());
    };
    // Row height - 1 has its pixel center at height - 0.5; pick the smallest
    // logical height whose rasterized edge covers it without spilling into row height.
    const auto pixelCenterCeil = [scale](int pixels) {
        const int64_t denom = int64_t(scale.numerator()) * 2;
        return int(((int64_t(pixels) * 2 - 1) * scale.denominator + denom - 1) / denom);
    };
    const int autoHeight = pixelCenterCeil(height());
    // Without horizontal data keep the two groups at their respective edges.
    const int left = cutout.isEmpty() ? width / 2 : cutout.left();
    const int right = cutout.isEmpty() ? width / 2 : cutout.right();
    DisplayNotchGeometry result {autoHeight, 0, down(left), up(right), down(width)};
    if (!topLeft.isEmpty() && topLeft.right() <= left) {
        result.leftSafeStart = up(topLeft.left());
        result.leftSafeEnd = down(topLeft.right());
    }
    if (!topRight.isEmpty() && topRight.left() >= right && topRight.right() <= width) {
        result.rightSafeStart = up(topRight.left());
        result.rightSafeEnd = down(topRight.right());
    }
    return result;
}

} // namespace cutefish::display
