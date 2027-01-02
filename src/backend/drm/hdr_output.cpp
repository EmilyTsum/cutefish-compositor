// Copyright 2027 Reion Wong <reionwong@gmail.com>
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "backend/drm/hdr_output.h"

#include <algorithm>
#include <cmath>

#include <drm_mode.h>

namespace cutefish::backend {
namespace {

// DRM_MODE_COLORIMETRY_BT2020_RGB is 9 in the kernel UAPI. Older libdrm
// headers shipped by some distributions omit the enum while the property is
// still accepted by the driver.
constexpr uint64_t kBt2020Rgb = 9;

bool supports(const HdrOutputCapabilities &capabilities, uint32_t format)
{
    const auto it = capabilities.primaryFormats.find(format);
    // An empty modifier vector is the legacy DRM format list and still means
    // the format is supported with the implicit modifier.
    return it != capabilities.primaryFormats.end();
}

uint16_t encodeChromaticity(float value)
{
    if (!std::isfinite(value))
        return 0;
    return static_cast<uint16_t>(std::clamp(std::lround(value / 0.00002f), 0l, 65535l));
}

} // namespace

uint32_t hdrPixelFormat(HdrPixelFormat format)
{
    switch (format) {
    case HdrPixelFormat::ExtendedLinearFp16:
        return DRM_FORMAT_ABGR16161616F;
    case HdrPixelFormat::Pq10Bit:
        return DRM_FORMAT_ARGB2101010;
    case HdrPixelFormat::Sdr:
        return DRM_FORMAT_XRGB8888;
    }
    return DRM_FORMAT_XRGB8888;
}

HdrPixelFormat negotiateHdrPixelFormat(const HdrOutputCapabilities &capabilities)
{
    if (capabilities.fp16LinearInPq && capabilities.eglFp16
        && supports(capabilities, DRM_FORMAT_ABGR16161616F))
        return HdrPixelFormat::ExtendedLinearFp16;
    if (capabilities.egl10Bit && supports(capabilities, DRM_FORMAT_ARGB2101010))
        return HdrPixelFormat::Pq10Bit;
    return HdrPixelFormat::Sdr;
}

HdrPixelFormat activeHdrPixelFormat(uint32_t scanoutFormat,
                                    const HdrOutputCapabilities &capabilities)
{
    if (scanoutFormat == DRM_FORMAT_ABGR16161616F && capabilities.fp16LinearInPq
        && supports(capabilities, DRM_FORMAT_ABGR16161616F))
        return HdrPixelFormat::ExtendedLinearFp16;
    if (scanoutFormat == DRM_FORMAT_ARGB2101010
        && supports(capabilities, DRM_FORMAT_ARGB2101010))
        return HdrPixelFormat::Pq10Bit;
    return HdrPixelFormat::Sdr;
}

bool isHdrCapable(const HdrOutputCapabilities &capabilities, HdrPixelFormat activeFormat)
{
    if (!capabilities.hasColorspace || !capabilities.hasHdrMetadata
        || activeFormat == HdrPixelFormat::Sdr)
        return false;
    if (capabilities.edidHasHdrBlock && !capabilities.edidSupportsPq)
        return false;
    return true;
}

float panelMinLuminance(const HdrOutputCapabilities &capabilities)
{
    return std::isfinite(capabilities.edidMinLuminance) && capabilities.edidMinLuminance > 0.0f
            ? capabilities.edidMinLuminance
            : 0.05f;
}

float panelMaxLuminance(const HdrOutputCapabilities &capabilities)
{
    return std::isfinite(capabilities.edidMaxLuminance) && capabilities.edidMaxLuminance > 0.0f
            ? capabilities.edidMaxLuminance
            : 1000.0f;
}

bool shouldUpdateAdvertisedHeadroom(float previousRatio, float nextRatio)
{
    if (!std::isfinite(nextRatio) || nextRatio <= 0.0f)
        return false;
    if (!std::isfinite(previousRatio) || previousRatio <= 0.0f)
        return true;
    const bool prevExtended = previousRatio > 1.005f;
    const bool nextExtended = nextRatio > 1.005f;
    if (prevExtended != nextExtended)
        return true;
    return std::abs(nextRatio - previousRatio) / previousRatio >= 0.02f;
}

bool shouldUpdateAdvertisedColor(const core::ColorDescription &previous,
                                 const core::ColorDescription &next)
{
    if (!std::isfinite(next.referenceLuminance) || next.referenceLuminance <= 0.0f
        || !std::isfinite(next.maxLuminance) || next.maxLuminance <= 0.0f)
        return false;
    if (!std::isfinite(previous.referenceLuminance) || previous.referenceLuminance <= 0.0f
        || !std::isfinite(previous.maxLuminance) || previous.maxLuminance <= 0.0f)
        return true;
    const bool prevWireHdr =
            std::lround(previous.maxLuminance) > std::lround(previous.referenceLuminance);
    const bool nextWireHdr =
            std::lround(next.maxLuminance) > std::lround(next.referenceLuminance);
    if (prevWireHdr != nextWireHdr)
        return true;
    const float prevRatio = previous.maxLuminance / previous.referenceLuminance;
    const float nextRatio = next.maxLuminance / next.referenceLuminance;
    if (shouldUpdateAdvertisedHeadroom(prevRatio, nextRatio))
        return true;
    if (std::abs(next.referenceLuminance - previous.referenceLuminance)
                / previous.referenceLuminance
        >= 0.02f)
        return true;
    return std::abs(next.maxLuminance - previous.maxLuminance) / previous.maxLuminance >= 0.02f;
}

bool HdrOutputState::update(bool visibleHdr)
{
    const bool old = m_active;
    if (visibleHdr) {
        m_active = true;
        m_sdrFrames = 0;
    } else if (m_active) {
        ++m_sdrFrames;
        if (m_sdrFrames >= m_dropDwellFrames)
            m_active = false;
    }
    return old != m_active;
}

HdrStaticMetadata buildHdrStaticMetadata(const HdrOutputCapabilities &capabilities)
{
    HdrStaticMetadata metadata;
    if (capabilities.edidPrimaries && capabilities.edidPrimaries->isValid())
        metadata.primaries = *capabilities.edidPrimaries;
    metadata.minLuminance = panelMinLuminance(capabilities);
    metadata.maxLuminance = panelMaxLuminance(capabilities);
    if (capabilities.edidMaxFall > 0.0f) {
        metadata.maxFrameAverageLightLevel =
                static_cast<uint32_t>(std::lround(capabilities.edidMaxFall));
    }
    return metadata;
}

bool createHdrMetadataBlob(DrmDeviceApi *device, const HdrStaticMetadata &metadata,
                           uint32_t *blobId)
{
    if (!device || !blobId)
        return false;
    hdr_output_metadata blob = {};
    blob.metadata_type = 0;
    auto &info = blob.hdmi_metadata_type1;
    info.eotf = 2; // SMPTE ST 2084 PQ
    info.metadata_type = 0;
    info.display_primaries[0] = {encodeChromaticity(metadata.primaries.red.x),
                                 encodeChromaticity(metadata.primaries.red.y)};
    info.display_primaries[1] = {encodeChromaticity(metadata.primaries.green.x),
                                 encodeChromaticity(metadata.primaries.green.y)};
    info.display_primaries[2] = {encodeChromaticity(metadata.primaries.blue.x),
                                 encodeChromaticity(metadata.primaries.blue.y)};
    info.white_point = {encodeChromaticity(metadata.primaries.white.x),
                        encodeChromaticity(metadata.primaries.white.y)};
    info.max_display_mastering_luminance = static_cast<uint16_t>(
            std::clamp(std::lround(metadata.maxLuminance), 1l, 65535l));
    info.min_display_mastering_luminance = static_cast<uint16_t>(
            std::clamp(std::lround(metadata.minLuminance * 10000.0f), 1l, 65535l));
    info.max_cll = static_cast<uint16_t>(std::clamp(metadata.maxContentLightLevel, 0u, 65535u));
    info.max_fall = static_cast<uint16_t>(
            std::clamp(metadata.maxFrameAverageLightLevel, 0u, 65535u));
    return device->createPropertyBlob(&blob, sizeof(blob), blobId);
}

void addHdrConnectorProperties(AtomicRequest &request, uint32_t connectorId,
                               const DrmPropertyMap &properties, bool active,
                               uint32_t metadataBlob, uint64_t sdrMaxBpc)
{
    if (properties.id("Colorspace"))
        request.add(connectorId, properties.id("Colorspace"), active ? kBt2020Rgb : 0);
    if (properties.id("HDR_OUTPUT_METADATA"))
        request.add(connectorId, properties.id("HDR_OUTPUT_METADATA"), active ? metadataBlob : 0);
    if (properties.id("max bpc"))
        request.add(connectorId, properties.id("max bpc"), active ? 10 : sdrMaxBpc);
}

core::ColorDescription hdrOutputDescription(const HdrOutputCapabilities &capabilities,
                                            bool active,
                                            const core::ColorDescription &sdrDescription)
{
    return hdrOutputDescription(capabilities, negotiateHdrPixelFormat(capabilities), active,
                                sdrDescription);
}

core::ColorDescription hdrOutputDescription(const HdrOutputCapabilities &capabilities,
                                            HdrPixelFormat activeFormat,
                                            bool active,
                                            const core::ColorDescription &sdrDescription)
{
    if (!active || (capabilities.edidHasHdrBlock && !capabilities.edidSupportsPq)) {
        // DCP consumes the FP16 primary plane as linear light even in SDR mode.
        auto description = sdrDescription;
        if (activeFormat == HdrPixelFormat::ExtendedLinearFp16 && capabilities.fp16LinearInPq)
            description.transferFunction = core::TransferFunction::Linear;
        return description;
    }
    core::ColorDescription description = sdrDescription;
    description.primaries = core::ColorPrimaries::bt2020();
    description.namedPrimaries = core::NamedPrimaries::Bt2020;
    switch (activeFormat) {
    case HdrPixelFormat::ExtendedLinearFp16:
        description.transferFunction = core::TransferFunction::Linear;
        break;
    case HdrPixelFormat::Pq10Bit:
        description.transferFunction = core::TransferFunction::St2084Pq;
        break;
    case HdrPixelFormat::Sdr:
        return sdrDescription;
    }
    description.referenceLuminance = capabilities.pqReferenceLuminance > 0
            ? static_cast<float>(capabilities.pqReferenceLuminance)
            : 203.0f;
    description.minLuminance = panelMinLuminance(capabilities);
    if (std::isfinite(capabilities.liveHeadroom) && capabilities.liveHeadroom >= 1.0f) {
        description.maxLuminance = description.referenceLuminance * capabilities.liveHeadroom;
    } else {
        description.maxLuminance =
                std::max(panelMaxLuminance(capabilities), description.referenceLuminance * 2.0f);
    }
    description.masteringMinLuminance = description.minLuminance;
    description.masteringMaxLuminance = description.maxLuminance;
    return description;
}

core::ColorDescription advertisedHdrOutputDescription(const HdrOutputCapabilities &capabilities,
                                                      HdrPixelFormat activeFormat,
                                                      const core::ColorDescription &sdrDescription)
{
    if (!isHdrCapable(capabilities, activeFormat))
        return sdrDescription;
    core::ColorDescription description = sdrDescription;
    if (description.namedPrimaries == core::NamedPrimaries::Srgb) {
        description.primaries = core::ColorPrimaries::bt2020();
        description.namedPrimaries = core::NamedPrimaries::Bt2020;
    }
    switch (activeFormat) {
    case HdrPixelFormat::ExtendedLinearFp16:
        description.transferFunction = core::TransferFunction::Linear;
        break;
    case HdrPixelFormat::Pq10Bit:
        description.transferFunction = core::TransferFunction::St2084Pq;
        break;
    case HdrPixelFormat::Sdr:
        return sdrDescription;
    }
    const float panelPeak = panelMaxLuminance(capabilities);
    const bool hasBacklightSdr =
            std::isfinite(capabilities.currentSdrLuminance) && capabilities.currentSdrLuminance > 0.0f;
    description.referenceLuminance = hasBacklightSdr
            ? std::clamp(capabilities.currentSdrLuminance, 1.0f, panelPeak)
            : (capabilities.pqReferenceLuminance > 0
                       ? static_cast<float>(capabilities.pqReferenceLuminance)
                       : 203.0f);
    // Clamp advertised black floor to <= 0.2 cd/m² so panels reporting high
    // EDID min-luminance codes (e.g. 1.98 cd/m²) do not trigger washed-out
    // black-point compensation in Wayland clients.
    description.minLuminance = std::min(panelMinLuminance(capabilities), 0.2f);
    float advertisedPeak = hasBacklightSdr
            ? std::max(panelPeak, description.referenceLuminance)
            : std::max(panelPeak, description.referenceLuminance * 2.0f);
    if (std::isfinite(capabilities.maxHeadroom) && capabilities.maxHeadroom >= 1.0f) {
        const float cappedPeak =
                std::min(advertisedPeak, description.referenceLuminance * capabilities.maxHeadroom);
        advertisedPeak = std::max(description.referenceLuminance, cappedPeak);
    }
    description.maxLuminance = advertisedPeak;
    description.masteringMinLuminance = description.minLuminance;
    description.masteringMaxLuminance = description.maxLuminance;
    return description;
}

} // namespace cutefish::backend
