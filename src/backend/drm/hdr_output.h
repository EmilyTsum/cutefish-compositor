// Copyright 2027 Reion Wong <reionwong@gmail.com>
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CUTEFISH_BACKEND_DRM_HDR_OUTPUT_H_
#define CUTEFISH_BACKEND_DRM_HDR_OUTPUT_H_

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include <drm_fourcc.h>

#include "backend/drm/drm_device_api.h"
#include "backend/drm/drm_properties.h"
#include "core/color_description.h"

namespace cutefish::backend {

enum class HdrPixelFormat {
    Sdr,
    Pq10Bit,
    ExtendedLinearFp16,
};

struct HdrOutputCapabilities {
    std::map<uint32_t, std::vector<uint64_t>> primaryFormats;
    bool eglFp16 = false;
    bool egl10Bit = false;
    bool fp16LinearInPq = false;
    uint32_t pqReferenceLuminance = 203;
    bool hasColorspace = false;
    bool hasHdrMetadata = false;
    float edidMinLuminance = 0.0f;
    float edidMaxLuminance = 0.0f;
    float edidMaxFall = 0.0f;
    bool edidHasHdrBlock = false;
    bool edidSupportsPq = false;
    std::optional<core::ColorPrimaries> edidPrimaries;
    // Live EDR headroom from kernel sysfs (`fp16_headroom_milli / 1000.0`),
    // 0 when unavailable (falls back to EDID panel peak).
    float liveHeadroom = 0.0f;
    // Maximum EDR headroom cap from kernel sysfs (`fp16_max_headroom_milli / 1000.0`),
    // 0 when unavailable (uncapped, falls back to EDID panel peak).
    float maxHeadroom = 0.0f;
    // Current SDR white luminance in cd/m² derived from internal panel
    // backlight brightness (`panelMax * brightness / max_brightness`),
    // 0 when unavailable (falls back to pqReferenceLuminance).
    float currentSdrLuminance = 0.0f;
};

uint32_t hdrPixelFormat(HdrPixelFormat format);
HdrPixelFormat negotiateHdrPixelFormat(const HdrOutputCapabilities &capabilities);
HdrPixelFormat activeHdrPixelFormat(uint32_t scanoutFormat,
                                    const HdrOutputCapabilities &capabilities);
bool isHdrCapable(const HdrOutputCapabilities &capabilities, HdrPixelFormat activeFormat);
float panelMinLuminance(const HdrOutputCapabilities &capabilities);
float panelMaxLuminance(const HdrOutputCapabilities &capabilities);
bool shouldUpdateAdvertisedHeadroom(float previousRatio, float nextRatio);
bool shouldUpdateAdvertisedColor(const core::ColorDescription &previous,
                                 const core::ColorDescription &next);

// Hysteresis is frame based so it is deterministic in both the compositor and
// unit tests. A single HDR frame enables the mode, while 45 consecutive SDR
// frames (~0.75s at 60Hz) are required before dropping it to prevent ping-pong.
class HdrOutputState
{
public:
    explicit HdrOutputState(unsigned dropDwellFrames = 45)
        : m_dropDwellFrames(dropDwellFrames)
    {
    }

    bool update(bool visibleHdr);
    bool active() const { return m_active; }
    unsigned sdrFrames() const { return m_sdrFrames; }
    bool forceSdr()
    {
        const bool changed = m_active;
        m_active = false;
        m_sdrFrames = 0;
        return changed;
    }

private:
    bool m_active = false;
    unsigned m_sdrFrames = 0;
    unsigned m_dropDwellFrames = 45;
};

struct HdrStaticMetadata {
    core::ColorPrimaries primaries = core::ColorPrimaries::bt2020();
    float minLuminance = 0.005f;
    float maxLuminance = 10000.0f;
    uint32_t maxContentLightLevel = 0;
    uint32_t maxFrameAverageLightLevel = 0;
};

// Builds CTA-861 static metadata from parsed EDID primaries and luminances,
// falling back to BT.2020 primaries when EDID primaries are unavailable.
HdrStaticMetadata buildHdrStaticMetadata(const HdrOutputCapabilities &capabilities);

// Creates a CTA-861 static metadata blob for HDR_OUTPUT_METADATA. The caller
// owns the blob id and must destroy it after the KMS commit no longer uses it.
bool createHdrMetadataBlob(DrmDeviceApi *device, const HdrStaticMetadata &metadata,
                           uint32_t *blobId);

// Adds connector properties when they are available. The immutable PQ
// reference property is read from the connector and is never written.
void addHdrConnectorProperties(AtomicRequest &request, uint32_t connectorId,
                               const DrmPropertyMap &properties, bool active,
                               uint32_t metadataBlob, uint64_t sdrMaxBpc = 8);

core::ColorDescription hdrOutputDescription(const HdrOutputCapabilities &capabilities,
                                            bool active,
                                            const core::ColorDescription &sdrDescription);
core::ColorDescription hdrOutputDescription(const HdrOutputCapabilities &capabilities,
                                            HdrPixelFormat activeFormat,
                                            bool active,
                                            const core::ColorDescription &sdrDescription);
// Output capability description advertised to Wayland clients via
// wp_color_management_output_v1 / surface_feedback_v1. Advertises HDR headroom
// whenever the output is HDR-capable even while KMS stays in idle SDR mode.
core::ColorDescription advertisedHdrOutputDescription(const HdrOutputCapabilities &capabilities,
                                                      HdrPixelFormat activeFormat,
                                                      const core::ColorDescription &sdrDescription);

} // namespace cutefish::backend

#endif // CUTEFISH_BACKEND_DRM_HDR_OUTPUT_H_
