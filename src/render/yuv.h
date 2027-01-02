#pragma once

#include "core/color_description.h"

namespace cutefish::render {

enum class YuvMatrix { Bt601, Bt709, Bt2020 };
enum class YuvRange { Narrow, Full };

struct YuvEncoding {
    YuvMatrix matrix = YuvMatrix::Bt709;
    YuvRange range = YuvRange::Narrow;

    friend bool operator==(const YuvEncoding &, const YuvEncoding &) = default;
};

// wp_color_management_v1 describes RGB primaries, not the YCbCr matrix or
// quantization range. Until color-representation is available, assume video
// range and infer the usual matrix for known primaries, defaulting to BT.709.
inline YuvEncoding inferredYuvEncoding(const core::ColorDescription &color)
{
    using core::ColorPrimaries;
    if (color.namedPrimaries == core::NamedPrimaries::Bt2020
        || color.primaries.nearlyEquals(ColorPrimaries::bt2020()))
        return {YuvMatrix::Bt2020};

    constexpr ColorPrimaries ntsc525 = {
            {0.630f, 0.340f}, {0.310f, 0.595f}, {0.155f, 0.070f}, {0.3127f, 0.3290f}};
    constexpr ColorPrimaries pal625 = {
            {0.640f, 0.330f}, {0.290f, 0.600f}, {0.150f, 0.060f}, {0.3127f, 0.3290f}};
    if (color.primaries.nearlyEquals(ntsc525) || color.primaries.nearlyEquals(pal625))
        return {YuvMatrix::Bt601};
    return {};
}

} // namespace cutefish::render
