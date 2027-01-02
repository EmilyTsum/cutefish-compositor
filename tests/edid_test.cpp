// Copyright 2026 Reion Wong <reionwong@gmail.com>
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <gtest/gtest.h>

#include <optional>
#include <string>

#include "base/strings.h"
#include "display/edid.h"

using namespace cutefish::display;
using cutefish::base::strings::fromHex;

namespace {

std::string hex(std::string_view text)
{
    return fromHex(text).value();
}

std::string descriptor(unsigned char tag, const std::string &text)
{
    std::string result = hex("000000") + char(tag) + '\0';
    std::string padded = (text + '\n').substr(0, 13);
    padded.resize(13, ' ');
    return result + padded;
}

std::string edid(const std::optional<std::string> &name, bool validChecksum = true)
{
    std::string block = hex("00ffffffffffff00");
    block += hex("10ac7ea04c4d5a30"); // "DEL", product, serial number
    block += std::string(54 - block.size(), '\0');
    block += hex("565e00a0a0a029503020350055502100001a"); // Detailed timing.
    block += descriptor(0xff, "ABC1234");
    block += name ? descriptor(0xfc, *name) : descriptor(0x10, {});
    block += descriptor(0x10, {});
    block += std::string(127 - block.size(), '\0');
    unsigned sum = 0;
    for (char byte : block)
        sum += static_cast<unsigned char>(byte);
    block += char((256 - sum % 256) % 256 + (validChecksum ? 0 : 1));
    return block;
}

// SHA-256 of the vendor, product and serial bytes and "ABC1234".
constexpr const char *kDellKey = "1cef42bf6b30eeafa4758e08eee61214ebde6f51215038162873d639632e2b3c";

} // namespace

TEST(Edid, ReadsManufacturerAndMonitorName)
{
    const auto info = parseEdid(edid("DELL U2720Q"));
    EXPECT_EQ(info.make, "DEL");
    EXPECT_EQ(info.model, "DELL U2720Q");
}

TEST(Edid, KeyCoversVendorProductSerialOnly)
{
    EXPECT_EQ(parseEdid(edid("DELL U2720Q")).key, kDellKey);
    EXPECT_EQ(parseEdid(edid("Other name")).key, kDellKey);
}

TEST(Edid, ModelIsLatin1TrimmedAsText)
{
    EXPECT_EQ(parseEdid(edid("Caf\xe9\xa0")).model, "Caf\xc3\xa9");
}

TEST(Edid, PanelWithoutNameDescriptorHasEmptyModel)
{
    const auto info = parseEdid(edid(std::nullopt));
    EXPECT_EQ(info.make, "DEL");
    EXPECT_TRUE(info.model.empty());
    EXPECT_FALSE(info.key.empty());
}

TEST(Edid, RejectsBadChecksumShortBlockAndMissingHeader)
{
    EXPECT_TRUE(parseEdid(edid("DELL U2720Q", false)).key.empty());
    EXPECT_TRUE(parseEdid(edid("DELL U2720Q").substr(0, 127)).make.empty());
    std::string noHeader = edid("DELL U2720Q");
    noHeader[0] = 1;
    EXPECT_TRUE(parseEdid(noHeader).model.empty());
}

namespace {

std::string edidWithChromaticity(uint16_t rx, uint16_t ry, uint16_t gx, uint16_t gy,
                                 uint16_t bx, uint16_t by, uint16_t wx, uint16_t wy,
                                 unsigned char gammaByte = 120)
{
    std::string block = edid("WIDE PANEL");
    block[23] = static_cast<char>(gammaByte);
    block[25] = static_cast<char>(((rx & 3u) << 6) | ((ry & 3u) << 4) | ((gx & 3u) << 2)
                                  | (gy & 3u));
    block[26] = static_cast<char>(((bx & 3u) << 6) | ((by & 3u) << 4) | ((wx & 3u) << 2)
                                  | (wy & 3u));
    block[27] = static_cast<char>(rx >> 2);
    block[28] = static_cast<char>(ry >> 2);
    block[29] = static_cast<char>(gx >> 2);
    block[30] = static_cast<char>(gy >> 2);
    block[31] = static_cast<char>(bx >> 2);
    block[32] = static_cast<char>(by >> 2);
    block[33] = static_cast<char>(wx >> 2);
    block[34] = static_cast<char>(wy >> 2);
    unsigned sum = 0;
    for (size_t i = 0; i < 127; ++i)
        sum += static_cast<unsigned char>(block[i]);
    block[127] = static_cast<char>((256 - sum % 256) % 256);
    return block;
}

} // namespace

TEST(Edid, ParsesDisplayP3ChromaticityAndSnapsToDisplayP3)
{
    // 10-bit fixed-point coordinates for an Apple Display P3 panel.
    const auto info = parseEdid(edidWithChromaticity(696, 328, 271, 707, 154, 61, 320, 337, 120));
    ASSERT_TRUE(info.primaries.has_value());
    EXPECT_NEAR(info.primaries->red.x, 0.6797f, 0.001f);
    EXPECT_NEAR(info.primaries->red.y, 0.3203f, 0.001f);
    EXPECT_NEAR(info.primaries->green.x, 0.2646f, 0.001f);
    EXPECT_NEAR(info.primaries->green.y, 0.6904f, 0.001f);
    ASSERT_TRUE(info.gamma.has_value());
    EXPECT_NEAR(*info.gamma, 2.20f, 0.001f);

    const auto desc = colorDescriptionFromEdid(info);
    EXPECT_EQ(desc, cutefish::core::ColorDescription::displayP3());
}

TEST(Edid, SnapsNearSrgbChromaticityToSrgb)
{
    // Slightly rounded sRGB primaries (within 0.01 tolerance).
    const auto info = parseEdid(edidWithChromaticity(652, 340, 309, 612, 156, 63, 320, 337));
    ASSERT_TRUE(info.primaries.has_value());
    EXPECT_EQ(colorDescriptionFromEdid(info), cutefish::core::ColorDescription::srgb());
}

TEST(Edid, PreservesCustomWideGamutPrimaries)
{
    // AdobeRGB-like primaries (green x=0.21, y=0.71).
    const auto info = parseEdid(edidWithChromaticity(655, 338, 215, 727, 154, 61, 320, 337));
    ASSERT_TRUE(info.primaries.has_value());
    const auto desc = colorDescriptionFromEdid(info);
    EXPECT_EQ(desc.namedPrimaries, cutefish::core::NamedPrimaries::Custom);
    EXPECT_NEAR(desc.primaries.green.x, 215.0f / 1024.0f, 1e-4f);
}

TEST(Edid, ZeroedChromaticityFallsBackToSrgb)
{
    const auto info = parseEdid(edid("DELL U2720Q"));
    EXPECT_FALSE(info.primaries.has_value());
    EXPECT_EQ(colorDescriptionFromEdid(info), cutefish::core::ColorDescription::srgb());
    EXPECT_FALSE(info.hdr.has_value());
}

namespace {

std::string ctaExtensionWithHdrBlock(uint8_t eotf, uint8_t staticType,
                                     std::optional<uint8_t> cvMax,
                                     std::optional<uint8_t> cvFall,
                                     std::optional<uint8_t> cvMin,
                                     bool validChecksum = true)
{
    std::string ext(128, '\0');
    ext[0] = 0x02; // CTA-861 Extension tag
    ext[1] = 0x03; // Revision 3
    std::string payload;
    payload.push_back(0x06); // Extended Tag: HDR Static Metadata Data Block
    payload.push_back(static_cast<char>(eotf));
    payload.push_back(static_cast<char>(staticType));
    if (cvMax) {
        payload.push_back(static_cast<char>(*cvMax));
        if (cvFall) {
            payload.push_back(static_cast<char>(*cvFall));
            if (cvMin)
                payload.push_back(static_cast<char>(*cvMin));
        }
    }
    const size_t dtdOffset = 4 + 1 + payload.size();
    ext[2] = static_cast<char>(dtdOffset);
    ext[4] = static_cast<char>((0x07u << 5) | (payload.size() & 0x1fu));
    for (size_t i = 0; i < payload.size(); ++i)
        ext[5 + i] = payload[i];
    unsigned sum = 0;
    for (size_t i = 0; i < 127; ++i)
        sum += static_cast<unsigned char>(ext[i]);
    ext[127] = static_cast<char>((256 - sum % 256) % 256 + (validChecksum ? 0 : 1));
    return ext;
}

} // namespace

TEST(Edid, ParsesCta861HdrStaticMetadataForJ813Panel)
{
    // Exact J813 MacBook Air eDP-1 CTA-861 HDR Static Metadata values:
    // EOTF = SDR (0x01) | PQ (0x04) = 0x05, Static Type 1 = 0x01,
    // maxLum CV = 106 (496.743 cd/m²), maxFall CV = 106, minLum CV = 161 (1.980 cd/m²).
    std::string full = edidWithChromaticity(696, 328, 271, 707, 154, 61, 320, 337, 120);
    full[126] = 1;
    unsigned sum = 0;
    for (size_t i = 0; i < 127; ++i)
        sum += static_cast<unsigned char>(full[i]);
    full[127] = static_cast<char>((256 - sum % 256) % 256);
    full += ctaExtensionWithHdrBlock(0x05, 0x01, 106, 106, 161);

    const auto info = parseEdid(full);
    ASSERT_TRUE(info.hdr.has_value());
    EXPECT_TRUE(info.hdr->supportsSdr());
    EXPECT_TRUE(info.hdr->supportsPq());
    EXPECT_FALSE(info.hdr->supportsHlg());
    EXPECT_TRUE(info.hdr->supportsStaticType1());
    ASSERT_TRUE(info.hdr->maxLuminance.has_value());
    ASSERT_TRUE(info.hdr->maxFrameAverageLuminance.has_value());
    ASSERT_TRUE(info.hdr->minLuminance.has_value());
    EXPECT_NEAR(*info.hdr->maxLuminance, 496.743f, 0.05f);
    EXPECT_NEAR(*info.hdr->maxFrameAverageLuminance, 496.743f, 0.05f);
    EXPECT_NEAR(*info.hdr->minLuminance, 1.980f, 0.01f);
}

TEST(Edid, IgnoresInvalidCtaChecksumAndZeroedLuminances)
{
    std::string badExt = edid("HDR PANEL");
    badExt += ctaExtensionWithHdrBlock(0x05, 0x01, 106, 106, 161, false);
    EXPECT_FALSE(parseEdid(badExt).hdr.has_value());

    std::string zeroLum = edid("HDR PANEL");
    zeroLum += ctaExtensionWithHdrBlock(0x0d, 0x01, 0, 0, 0, true);
    const auto info = parseEdid(zeroLum);
    ASSERT_TRUE(info.hdr.has_value());
    EXPECT_TRUE(info.hdr->supportsPq());
    EXPECT_TRUE(info.hdr->supportsHlg());
    EXPECT_FALSE(info.hdr->maxLuminance.has_value());
    EXPECT_FALSE(info.hdr->maxFrameAverageLuminance.has_value());
    EXPECT_FALSE(info.hdr->minLuminance.has_value());
}

TEST(Edid, ParsesCta861HdrBlockWhenDtdOffsetIsZero)
{
    // CTA-861 dtdOffset == 0 means no DTDs and data blocks run through byte 127.
    std::string ext = ctaExtensionWithHdrBlock(0x05, 0x01, 106, 106, 161, true);
    ext[2] = 0;
    unsigned sum = 0;
    for (size_t i = 0; i < 127; ++i)
        sum += static_cast<unsigned char>(ext[i]);
    ext[127] = static_cast<char>((256 - sum % 256) % 256);

    const auto info = parseEdid(edid("NO DTD HDR") + ext);
    ASSERT_TRUE(info.hdr.has_value());
    ASSERT_TRUE(info.hdr->maxLuminance.has_value());
    EXPECT_NEAR(*info.hdr->maxLuminance, 496.743f, 0.05f);
}
