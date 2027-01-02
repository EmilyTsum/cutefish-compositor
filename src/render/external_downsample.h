#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace cutefish::render {

struct ExternalDownsample {
    int gridSize = 0;
    std::array<float, 2> stepX{}, stepY{}, uvMin{}, uvMax{};
};

// Strip order (TL, TR, BL, BR). Clip coordinates already include rasterScale
// and the output transform. Invert the two screen edges to get UV per pixel.
inline ExternalDownsample externalDownsample(const float (&vertices)[8], const float (&uv)[8],
                                             int viewportWidth, int viewportHeight,
                                             int textureWidth, int textureHeight)
{
    if (viewportWidth <= 0 || viewportHeight <= 0 || textureWidth <= 0 || textureHeight <= 0)
        return {};
    const float xx = (vertices[2] - vertices[0]) * viewportWidth * 0.5f;
    const float xy = (vertices[3] - vertices[1]) * viewportHeight * -0.5f;
    const float yx = (vertices[4] - vertices[0]) * viewportWidth * 0.5f;
    const float yy = (vertices[5] - vertices[1]) * viewportHeight * -0.5f;
    const float det = xx * yy - xy * yx;
    if (!std::isfinite(det) || std::abs(det) < 1e-6f)
        return {};

    ExternalDownsample result;
    for (int i = 0; i < 2; ++i) {
        const float dx = uv[2 + i] - uv[i];
        const float dy = uv[4 + i] - uv[i];
        result.stepX[i] = (dx * yy - dy * xy) / det;
        result.stepY[i] = (dy * xx - dx * yx) / det;
        const auto [lo, hi] = std::minmax({uv[i], uv[2 + i], uv[4 + i], uv[6 + i]});
        const float inset = 0.5f / (i == 0 ? textureWidth : textureHeight);
        const float center = (lo + hi) * 0.5f;
        result.uvMin[i] = std::min(lo + inset, center);
        result.uvMax[i] = std::max(hi - inset, center);
    }
    const auto ratio = [&](const auto &step) {
        return std::hypot(step[0] * textureWidth, step[1] * textureHeight);
    };
    const float maxRatio = std::max(ratio(result.stepX), ratio(result.stepY));
    result.gridSize = maxRatio >= 3.5f ? 4 : maxRatio >= 1.5f ? 2 : 0;
    return result;
}

} // namespace cutefish::render
