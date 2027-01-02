// Copyright 2026 Reion Wong <reionwong@gmail.com>
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "core/color_description.h"

namespace cutefish::display {

// Parsed CTA-861 HDR Static Metadata Data Block (Extended Tag 0x06).
struct HdrEdidMetadata {
    uint8_t eotfMask = 0;
    uint8_t staticMetadataMask = 0;
    std::optional<float> maxLuminance;
    std::optional<float> maxFrameAverageLuminance;
    std::optional<float> minLuminance;

    bool supportsSdr() const { return (eotfMask & 0x01u) != 0; }
    bool supportsPq() const { return (eotfMask & 0x04u) != 0; }
    bool supportsHlg() const { return (eotfMask & 0x08u) != 0; }
    bool supportsStaticType1() const { return (staticMetadataMask & 0x01u) != 0; }

    friend bool operator==(const HdrEdidMetadata &, const HdrEdidMetadata &) = default;
};

// Empty when the block is missing, has no EDID header or fails its checksum.
struct EdidInfo {
    // SHA-256 over the vendor/product/serial bytes and the serial string.
    std::string key;
    // The three-letter PNP manufacturer ID, such as "DEL".
    std::string make;
    // The monitor name descriptor; panels often leave it out.
    std::string model;
    std::optional<core::ColorPrimaries> primaries;
    std::optional<float> gamma;
    std::optional<HdrEdidMetadata> hdr;
};

EdidInfo parseEdid(std::string_view edid);

// Maps parsed EDID chromaticity to an output SDR color description, falling back to sRGB.
core::ColorDescription colorDescriptionFromEdid(const EdidInfo &edid);

} // namespace cutefish::display
