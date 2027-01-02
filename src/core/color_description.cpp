// Copyright 2026 Reion Wong <reionwong@gmail.com>
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/color_description.h"

#include <algorithm>
#include <cmath>

namespace cutefish::core {

namespace {

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

// Row-major 3x3 double-precision matrix for colorimetry math.
struct Mat3d {
    double v[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
};

bool validChromaticity(const CieXy &xy)
{
    return std::isfinite(xy.x) && std::isfinite(xy.y) && xy.x > 1e-4f && xy.y > 1e-4f
            && (xy.x + xy.y) <= 1.0f + 1e-5f;
}

Vec3 xyToXyz(const CieXy &xy)
{
    const double x = xy.x;
    const double y = xy.y;
    return {x / y, 1.0, (1.0 - x - y) / y};
}

Vec3 mul(const Mat3d &m, const Vec3 &v)
{
    return {m.v[0][0] * v.x + m.v[0][1] * v.y + m.v[0][2] * v.z,
            m.v[1][0] * v.x + m.v[1][1] * v.y + m.v[1][2] * v.z,
            m.v[2][0] * v.x + m.v[2][1] * v.y + m.v[2][2] * v.z};
}

Mat3d mul(const Mat3d &a, const Mat3d &b)
{
    Mat3d out {};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            out.v[r][c] = a.v[r][0] * b.v[0][c] + a.v[r][1] * b.v[1][c]
                    + a.v[r][2] * b.v[2][c];
        }
    }
    return out;
}

bool invert(const Mat3d &m, Mat3d &out)
{
    const double c00 = m.v[1][1] * m.v[2][2] - m.v[1][2] * m.v[2][1];
    const double c01 = -(m.v[1][0] * m.v[2][2] - m.v[1][2] * m.v[2][0]);
    const double c02 = m.v[1][0] * m.v[2][1] - m.v[1][1] * m.v[2][0];
    const double det = m.v[0][0] * c00 + m.v[0][1] * c01 + m.v[0][2] * c02;
    if (!std::isfinite(det) || std::abs(det) < 1e-12)
        return false;
    const double invDet = 1.0 / det;
    out.v[0][0] = c00 * invDet;
    out.v[0][1] = -(m.v[0][1] * m.v[2][2] - m.v[0][2] * m.v[2][1]) * invDet;
    out.v[0][2] = (m.v[0][1] * m.v[1][2] - m.v[0][2] * m.v[1][1]) * invDet;
    out.v[1][0] = c01 * invDet;
    out.v[1][1] = (m.v[0][0] * m.v[2][2] - m.v[0][2] * m.v[2][0]) * invDet;
    out.v[1][2] = -(m.v[0][0] * m.v[1][2] - m.v[0][2] * m.v[1][0]) * invDet;
    out.v[2][0] = c02 * invDet;
    out.v[2][1] = -(m.v[0][0] * m.v[2][1] - m.v[0][1] * m.v[2][0]) * invDet;
    out.v[2][2] = (m.v[0][0] * m.v[1][1] - m.v[0][1] * m.v[1][0]) * invDet;
    return true;
}

bool rgbToXyzMatrix(const ColorPrimaries &p, Mat3d &out)
{
    if (!validChromaticity(p.red) || !validChromaticity(p.green) || !validChromaticity(p.blue)
        || !validChromaticity(p.white))
        return false;
    const Vec3 r = xyToXyz(p.red);
    const Vec3 g = xyToXyz(p.green);
    const Vec3 b = xyToXyz(p.blue);
    const Vec3 w = xyToXyz(p.white);
    const Mat3d raw {{{r.x, g.x, b.x}, {r.y, g.y, b.y}, {r.z, g.z, b.z}}};
    Mat3d rawInv;
    if (!invert(raw, rawInv))
        return false;
    const Vec3 s = mul(rawInv, w);
    if (!std::isfinite(s.x) || !std::isfinite(s.y) || !std::isfinite(s.z) || !(s.x > 0.0)
        || !(s.y > 0.0) || !(s.z > 0.0))
        return false;
    out.v[0][0] = r.x * s.x;
    out.v[0][1] = g.x * s.y;
    out.v[0][2] = b.x * s.z;
    out.v[1][0] = r.y * s.x;
    out.v[1][1] = g.y * s.y;
    out.v[1][2] = b.y * s.z;
    out.v[2][0] = r.z * s.x;
    out.v[2][1] = g.z * s.y;
    out.v[2][2] = b.z * s.z;
    return true;
}

Mat3d bradfordAdaptation(const CieXy &srcWhite, const CieXy &dstWhite)
{
    if (!validChromaticity(srcWhite) || !validChromaticity(dstWhite))
        return {};
    if (std::abs(srcWhite.x - dstWhite.x) < 1e-5f && std::abs(srcWhite.y - dstWhite.y) < 1e-5f)
        return {};
    static constexpr Mat3d kBradford {{
            {0.8951000, 0.2664000, -0.1614000},
            {-0.7502000, 1.7135000, 0.0367000},
            {0.0389000, -0.0685000, 1.0296000},
    }};
    static constexpr Mat3d kBradfordInv {{
            {0.9869929, -0.1470543, 0.1599627},
            {0.4323053, 0.5183603, 0.0492912},
            {-0.0085287, 0.0400428, 0.9684867},
    }};
    const Vec3 srcCone = mul(kBradford, xyToXyz(srcWhite));
    const Vec3 dstCone = mul(kBradford, xyToXyz(dstWhite));
    if (!std::isfinite(srcCone.x) || !std::isfinite(srcCone.y) || !std::isfinite(srcCone.z)
        || !std::isfinite(dstCone.x) || !std::isfinite(dstCone.y) || !std::isfinite(dstCone.z)
        || !(std::abs(srcCone.x) >= 1e-9) || !(std::abs(srcCone.y) >= 1e-9)
        || !(std::abs(srcCone.z) >= 1e-9))
        return {};
    const Mat3d scale {{
            {dstCone.x / srcCone.x, 0.0, 0.0},
            {0.0, dstCone.y / srcCone.y, 0.0},
            {0.0, 0.0, dstCone.z / srcCone.z},
    }};
    return mul(kBradfordInv, mul(scale, kBradford));
}

float srgbToLinear(float c)
{
    c = std::max(c, 0.0f);
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float linearToSrgb(float c)
{
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

float sanitizePower(float power)
{
    return (std::isfinite(power) && power >= 1e-4f) ? power : 1.0f;
}

float applyEotf(float c, TransferFunction tf, float power)
{
    if (!std::isfinite(c))
        return 0.0f;
    // ext_linear is defined over all real numbers; preserve negative values
    // through the gamut matrix so out-of-gamut colors convert accurately.
    if (tf == TransferFunction::Linear)
        return c;
    if (tf == TransferFunction::Power)
        return std::copysign(std::pow(std::abs(c), sanitizePower(power)), c);
    c = std::max(c, 0.0f);
    switch (tf) {
    case TransferFunction::Srgb:
        return srgbToLinear(c);
    case TransferFunction::Gamma22:
        return std::pow(c, 2.2f);
    case TransferFunction::Linear:
        return c;
    case TransferFunction::Power:
        return std::pow(c, sanitizePower(power));
    case TransferFunction::St2084Pq:
        return pqEotf(c);
    case TransferFunction::Hlg:
        return hlgEotf(c) / 1000.0f;
    }
    return srgbToLinear(c);
}

float applyInvEotf(float c, TransferFunction tf, float power)
{
    if (!std::isfinite(c))
        return 0.0f;
    switch (tf) {
    case TransferFunction::Srgb:
        return linearToSrgb(c);
    case TransferFunction::Gamma22:
        return std::pow(c, 1.0f / 2.2f);
    case TransferFunction::Linear:
        return c;
    case TransferFunction::Power:
        return std::copysign(std::pow(std::abs(c), 1.0f / sanitizePower(power)), c);
    case TransferFunction::St2084Pq:
        return pqInverseEotf(c);
    case TransferFunction::Hlg:
        return hlgInverseEotf(c);
    }
    return linearToSrgb(c);
}

bool transferFunctionsEqual(const ColorDescription &a, const ColorDescription &b)
{
    if (a.transferFunction != b.transferFunction) {
        if (a.transferFunction == TransferFunction::Gamma22
            && b.transferFunction == TransferFunction::Power)
            return std::abs(b.transferPower - 2.2f) < 1e-4f;
        if (b.transferFunction == TransferFunction::Gamma22
            && a.transferFunction == TransferFunction::Power)
            return std::abs(a.transferPower - 2.2f) < 1e-4f;
        return false;
    }
    if (a.transferFunction == TransferFunction::Power)
        return std::abs(a.transferPower - b.transferPower) < 1e-4f;
    return true;
}

float finitePositive(float value, float fallback)
{
    return std::isfinite(value) && value > 0.0f ? value : fallback;
}

} // namespace

bool ColorPrimaries::isValid() const
{
    if (!validChromaticity(red) || !validChromaticity(green) || !validChromaticity(blue)
        || !validChromaticity(white))
        return false;
    const double area = 0.5
            * ((green.x - red.x) * (blue.y - red.y) - (blue.x - red.x) * (green.y - red.y));
    if (std::abs(area) <= 0.02)
        return false;
    Mat3d m;
    return rgbToXyzMatrix(*this, m);
}

bool ColorPrimaries::nearlyEquals(const ColorPrimaries &other, float tolerance) const
{
    const auto near = [tolerance](const CieXy &a, const CieXy &b) {
        return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance;
    };
    return near(red, other.red) && near(green, other.green) && near(blue, other.blue)
            && near(white, other.white);
}

bool ColorDescription::isSrgb() const
{
    return effectivelyEquals(srgb());
}

bool ColorDescription::isHdr() const
{
    return transferFunction == TransferFunction::St2084Pq
            || transferFunction == TransferFunction::Hlg
            || (transferFunction == TransferFunction::Linear
                && maxLuminance > referenceLuminance);
}

bool ColorDescription::sameBaseEncoding(const ColorDescription &other) const
{
    return primaries.nearlyEquals(other.primaries, 1e-4f) && transferFunctionsEqual(*this, other)
            && std::abs(referenceLuminance - other.referenceLuminance) < 1e-3f;
}

bool ColorDescription::effectivelyEquals(const ColorDescription &other) const
{
    return primaries.nearlyEquals(other.primaries, 1e-4f) && transferFunctionsEqual(*this, other)
            && std::abs(minLuminance - other.minLuminance) < 1e-4f
            && std::abs(maxLuminance - other.maxLuminance) < 1e-3f
            && std::abs(referenceLuminance - other.referenceLuminance) < 1e-3f
            && masteringPrimaries == other.masteringPrimaries
            && std::abs(masteringMinLuminance - other.masteringMinLuminance) < 1e-4f
            && std::abs(masteringMaxLuminance - other.masteringMaxLuminance) < 1e-3f
            && maxContentLightLevel == other.maxContentLightLevel
            && maxFrameAverageLightLevel == other.maxFrameAverageLightLevel;
}

std::array<float, 3> Mat3::multiply(float r, float g, float b) const
{
    return {m[0] * r + m[3] * g + m[6] * b,
            m[1] * r + m[4] * g + m[7] * b,
            m[2] * r + m[5] * g + m[8] * b};
}

ColorConversion ColorConversion::between(const ColorDescription &source,
                                         const ColorDescription &target)
{
    ColorConversion result;
    result.sourceTf = source.transferFunction;
    result.sourcePower = source.transferPower;
    result.targetTf = target.transferFunction;
    result.targetPower = target.transferPower;
    result.sourceReferenceLuminance = finitePositive(source.referenceLuminance, 80.0f);
    result.sourceMaxLuminance = std::max(finitePositive(source.maxLuminance,
                                                        result.sourceReferenceLuminance),
                                         result.sourceReferenceLuminance);
    result.targetReferenceLuminance = finitePositive(target.referenceLuminance, 80.0f);
    result.targetMaxLuminance = std::max(finitePositive(target.maxLuminance,
                                                        result.targetReferenceLuminance),
                                         result.targetReferenceLuminance);

    if (source.effectivelyEquals(target)) {
        result.isNoop = true;
        result.matrix = Mat3::identity();
        return result;
    }

    Mat3d srcToXyz;
    Mat3d dstToXyz;
    Mat3d xyzToDst;
    if (!rgbToXyzMatrix(source.primaries, srcToXyz) || !rgbToXyzMatrix(target.primaries, dstToXyz)
        || !invert(dstToXyz, xyzToDst)) {
        result.isNoop = true;
        result.matrix = Mat3::identity();
        return result;
    }

    const Mat3d adapt = bradfordAdaptation(source.primaries.white, target.primaries.white);
    const Mat3d combined = mul(xyzToDst, mul(adapt, srcToXyz));

    // Store column-major for glUniformMatrix3fv(..., GL_FALSE, ...).
    for (int col = 0; col < 3; ++col) {
        for (int row = 0; row < 3; ++row)
            result.matrix.m[col * 3 + row] = static_cast<float>(combined.v[row][col]);
    }
    result.isNoop = false;
    return result;
}

std::array<float, 3> ColorConversion::apply(float r, float g, float b) const
{
    if (isNoop)
        return {r, g, b};
    auto hlgInverseOetf = [](float signal) {
        if (!std::isfinite(signal))
            return 0.0;
        const double a = 0.17883277;
        const double b = 1.0 - 4.0 * a;
        const double c = 0.5 - a * std::log(4.0 * a);
        const double e = std::clamp(static_cast<double>(signal), 0.0, 1.0);
        return e <= 0.5 ? e * e / 3.0 : (std::exp((e - c) / a) + b) / 12.0;
    };
    auto hlgOetf = [](double scene) {
        const double a = 0.17883277;
        const double b = 1.0 - 4.0 * a;
        const double c = 0.5 - a * std::log(4.0 * a);
        const double s = std::clamp(scene, 0.0, 1.0);
        const double v = s <= 1.0 / 12.0 ? std::sqrt(3.0 * s)
                                         : a * std::log(12.0 * s - b) + c;
        return static_cast<float>(std::clamp(v, 0.0, 1.0));
    };

    float lr = 0.0f;
    float lg = 0.0f;
    float lb = 0.0f;
    if (sourceTf == TransferFunction::Hlg) {
        // BT.2100 HLG display EOTF = inverse OETF followed by luminance-dependent
        // display OOTF (gamma = 1.2 for the 1000 cd/m² reference display).
        const double sr = hlgInverseOetf(r);
        const double sg = hlgInverseOetf(g);
        const double sb = hlgInverseOetf(b);
        const double ys = 0.2627 * sr + 0.6780 * sg + 0.0593 * sb;
        const double ootf = ys > 0.0 ? std::pow(ys, 0.2) * 1000.0 : 0.0;
        lr = static_cast<float>(sr * ootf);
        lg = static_cast<float>(sg * ootf);
        lb = static_cast<float>(sb * ootf);
    } else {
        lr = applyEotf(r, sourceTf, sourcePower);
        lg = applyEotf(g, sourceTf, sourcePower);
        lb = applyEotf(b, sourceTf, sourcePower);
    }
    const auto dst = matrix.multiply(lr, lg, lb);
    // ColorConversion's linear working space is relative to reference white.
    // PQ and HLG EOTFs return absolute luminance in cd/m², so normalize here.
    const float sourceScale = (sourceTf == TransferFunction::St2084Pq
                               || sourceTf == TransferFunction::Hlg)
            ? 1.0f / sourceReferenceLuminance
            : 1.0f;
    const float linearR = dst[0] * sourceScale;
    const float linearG = dst[1] * sourceScale;
    const float linearB = dst[2] * sourceScale;

    const float sourceHeadroom = std::max(sourceMaxLuminance / sourceReferenceLuminance, 1.0f);
    const float targetHeadroom = std::max(targetMaxLuminance / targetReferenceLuminance, 1.0f);
    const bool sourceIsHdr = sourceTf == TransferFunction::St2084Pq
            || sourceTf == TransferFunction::Hlg
            || (sourceTf == TransferFunction::Linear && sourceHeadroom > 1.0f + 1e-4f);
    const bool needsToneMap = sourceIsHdr || sourceHeadroom > targetHeadroom + 1e-4f
            || (sourceTf == TransferFunction::Linear && targetTf != TransferFunction::Linear);

    float mappedR = linearR;
    float mappedG = linearG;
    float mappedB = linearB;
    if (needsToneMap) {
        // Tone-map by max-RGB component and scale all three channels together
        // so no channel clips while highlight chromaticity stays intact.
        // Blend smoothly between a tight 0.95*H knee (when an ext_linear client
        // already adapted to this display's headroom) and the standard 0.8*H
        // knee across [1.02, 1.35] so EDR ramps never exhibit a brightness jump.
        const float peakChannel = std::max({0.0f, linearR, linearG, linearB});
        const float defaultKnee =
                std::max(0.8f * targetHeadroom, std::min(0.95f, 0.95f * targetHeadroom));
        const float tightKnee = 0.95f * targetHeadroom;
        const float t = (sourceTf == TransferFunction::Linear
                         && targetTf == TransferFunction::Linear)
                ? std::clamp((sourceHeadroom / targetHeadroom - 1.02f) / 0.33f, 0.0f, 1.0f)
                : 1.0f;
        const float knee = tightKnee + (defaultKnee - tightKnee) * t;
        float mappedPeak = peakChannel;
        if (peakChannel > knee) {
            const float span = std::max(targetHeadroom - knee, 1e-5f);
            const float excess = peakChannel - knee;
            mappedPeak = knee + span * excess / (excess + span);
        }
        const float ratio = peakChannel > 1e-6f ? mappedPeak / peakChannel : 1.0f;
        mappedR = linearR * ratio;
        mappedG = linearG * ratio;
        mappedB = linearB * ratio;
    }

    if (targetTf == TransferFunction::Hlg) {
        const double dr = std::max(0.0, static_cast<double>(mappedR) * targetReferenceLuminance
                                                / 1000.0);
        const double dg = std::max(0.0, static_cast<double>(mappedG) * targetReferenceLuminance
                                                / 1000.0);
        const double db = std::max(0.0, static_cast<double>(mappedB) * targetReferenceLuminance
                                                / 1000.0);
        const double yd = 0.2627 * dr + 0.6780 * dg + 0.0593 * db;
        const double invOotf = yd > 0.0 ? std::pow(yd, (1.0 - 1.2) / 1.2) : 0.0;
        return {hlgOetf(dr * invOotf), hlgOetf(dg * invOotf), hlgOetf(db * invOotf)};
    }

    const float targetScale =
            targetTf == TransferFunction::St2084Pq ? targetReferenceLuminance : 1.0f;
    return {applyInvEotf(mappedR * targetScale, targetTf, targetPower),
            applyInvEotf(mappedG * targetScale, targetTf, targetPower),
            applyInvEotf(mappedB * targetScale, targetTf, targetPower)};
}

float pqEotf(float signal)
{
    if (!std::isfinite(signal))
        return 0.0f;
    constexpr double m1 = 2610.0 / 16384.0;
    constexpr double m2 = 2523.0 / 4096.0 * 128.0;
    constexpr double c1 = 3424.0 / 4096.0;
    constexpr double c2 = 2413.0 / 4096.0 * 32.0;
    constexpr double c3 = 2392.0 / 4096.0 * 32.0;
    const double v = std::clamp(static_cast<double>(signal), 0.0, 1.0);
    const double p = std::pow(v, 1.0 / m2);
    const double numerator = std::max(p - c1, 0.0);
    const double denominator = c2 - c3 * p;
    if (denominator <= 0.0)
        return 10000.0f;
    return static_cast<float>(10000.0 * std::pow(numerator / denominator, 1.0 / m1));
}

float pqInverseEotf(float luminance)
{
    if (!std::isfinite(luminance))
        return 0.0f;
    constexpr double m1 = 2610.0 / 16384.0;
    constexpr double m2 = 2523.0 / 4096.0 * 128.0;
    constexpr double c1 = 3424.0 / 4096.0;
    constexpr double c2 = 2413.0 / 4096.0 * 32.0;
    constexpr double c3 = 2392.0 / 4096.0 * 32.0;
    const double l = std::clamp(static_cast<double>(luminance), 0.0, 10000.0) / 10000.0;
    const double p = std::pow(l, m1);
    const double value = std::pow((c1 + c2 * p) / (1.0 + c3 * p), m2);
    return static_cast<float>(std::clamp(value, 0.0, 1.0));
}

float hlgEotf(float signal)
{
    if (!std::isfinite(signal))
        return 0.0f;
    const double a = 0.17883277;
    const double b = 1.0 - 4.0 * a;
    const double c = 0.5 - a * std::log(4.0 * a);
    const double e = std::clamp(static_cast<double>(signal), 0.0, 1.0);
    const double scene = e <= 0.5 ? e * e / 3.0 : (std::exp((e - c) / a) + b) / 12.0;
    // BT.2100 applies the display OOTF after the scene-linear HLG EOTF. The
    // reference display is 1000 cd/m², so gamma is 1.2 at the reference peak.
    const double gamma = 1.2 + 0.42 * std::log10(1000.0 / 1000.0);
    return static_cast<float>(std::pow(scene, gamma) * 1000.0);
}

float hlgInverseEotf(float relativeLuminance)
{
    if (!std::isfinite(relativeLuminance))
        return 0.0f;
    const double a = 0.17883277;
    const double b = 1.0 - 4.0 * a;
    const double c = 0.5 - a * std::log(4.0 * a);
    const double gamma = 1.2 + 0.42 * std::log10(1000.0 / 1000.0);
    const double display = std::clamp(static_cast<double>(relativeLuminance), 0.0, 1000.0)
            / 1000.0;
    const double scene = std::pow(display, 1.0 / gamma);
    const double value = scene <= 1.0 / 12.0 ? std::sqrt(3.0 * scene)
                                             : a * std::log(12.0 * scene - b) + c;
    return static_cast<float>(std::clamp(value, 0.0, 1.0));
}

float scaleReferenceWhite(float value, float sourceReference, float targetReference)
{
    if (!std::isfinite(value))
        return 0.0f;
    const float source = finitePositive(sourceReference, 80.0f);
    const float target = finitePositive(targetReference, source);
    return value * source / target;
}

float toneMapToPeak(float value, float referenceWhite, float outputPeak)
{
    if (!std::isfinite(value))
        return 0.0f;
    const float white = finitePositive(referenceWhite, 80.0f);
    const float peak = std::max(finitePositive(outputPeak, white), white);
    const float headroom = peak / white;
    // Smooth C1 highlight shoulder starting at max(0.8 * headroom, min(0.95, 0.95 * headroom)).
    // When headroom >= 1.25, SDR [0..1] passes through completely untouched; even
    // at headroom == 1.0 (ramp start / 100% brightness), SDR white 1.0 maps to
    // 0.975 while HDR highlights roll off smoothly toward `headroom` without clipping.
    const float knee = std::max(0.8f * headroom, std::min(0.95f, 0.95f * headroom));
    if (value <= knee)
        return value;
    const float span = std::max(headroom - knee, 1e-5f);
    const float excess = value - knee;
    return knee + span * excess / (excess + span);
}

} // namespace cutefish::core
