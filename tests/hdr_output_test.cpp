// Copyright 2027 Reion Wong <reionwong@gmail.com>

#include <gtest/gtest.h>

#include <cmath>

#include <drm_fourcc.h>

#include "backend/drm/hdr_output.h"
#include "core/color_description.h"

namespace cutefish {

TEST(HdrColorMath, PqRoundTripAndReferenceScaling)
{
    EXPECT_NEAR(core::pqEotf(core::pqInverseEotf(203.0f)), 203.0f, 0.5f);
    EXPECT_NEAR(core::scaleReferenceWhite(1.0f, 203.0f, 100.0f), 2.03f, 1e-5f);

    auto source = core::ColorDescription::bt2020();
    source.transferFunction = core::TransferFunction::St2084Pq;
    source.referenceLuminance = 203.0f;
    source.maxLuminance = 1000.0f;
    auto target = source;
    target.referenceLuminance = 100.0f;
    target.maxLuminance = 1000.0f;
    const auto conversion = core::ColorConversion::between(source, target);
    const float signal = core::pqInverseEotf(203.0f);
    EXPECT_NEAR(conversion.apply(signal, signal, signal)[0], core::pqInverseEotf(100.0f), 2e-4f);
}

TEST(HdrColorMath, ExtendedLinearValuesRemainAboveReferenceWhite)
{
    auto linear = core::ColorDescription::srgb();
    linear.transferFunction = core::TransferFunction::Linear;
    const auto conversion = core::ColorConversion::between(linear, linear);
    const auto value = conversion.apply(2.5f, 1.0f, 0.0f);
    EXPECT_FLOAT_EQ(value[0], 2.5f);
}

TEST(HdrColorMath, HlgRoundTripAndDisplayOotf)
{
    EXPECT_NEAR(core::hlgEotf(core::hlgInverseEotf(203.0f)), 203.0f, 1.0f);
    // BT.2100 HLG display OOTF (gamma = 1.2 at 1000 cd/m²) maps neutral 0.75
    // to ~203.15 cd/m².
    EXPECT_NEAR(core::hlgEotf(0.75f), 203.15f, 0.2f);

    // Luminance-dependent OOTF on a saturated color differs from channel-wise
    // power and round-trips through HLG -> Linear -> HLG.
    auto hlg = core::ColorDescription::bt2020();
    hlg.transferFunction = core::TransferFunction::Hlg;
    hlg.referenceLuminance = 203.0f;
    hlg.maxLuminance = 1000.0f;
    auto linear = core::ColorDescription::bt2020();
    linear.transferFunction = core::TransferFunction::Linear;
    linear.referenceLuminance = 203.0f;
    linear.maxLuminance = 1000.0f;

    const auto toLinear = core::ColorConversion::between(hlg, linear);
    const auto toHlg = core::ColorConversion::between(linear, hlg);
    const auto neutralLinear = toLinear.apply(0.75f, 0.75f, 0.75f);
    EXPECT_NEAR(neutralLinear[0] * 203.0f, 203.15f, 0.2f);

    const auto redLinear = toLinear.apply(0.75f, 0.0f, 0.0f);
    // Because Y_s = 0.2627 * R_s < R_s, luminance-dependent OOTF produces
    // lower red luminance than neutral grey at the same 0.75 signal.
    EXPECT_LT(redLinear[0], neutralLinear[0]);
    const auto roundTrip = toHlg.apply(redLinear[0], redLinear[1], redLinear[2]);
    EXPECT_NEAR(roundTrip[0], 0.75f, 1e-3f);
    EXPECT_NEAR(roundTrip[1], 0.0f, 1e-4f);
    EXPECT_NEAR(roundTrip[2], 0.0f, 1e-4f);
}

TEST(HdrColorMath, ToneMapIsMonotonicAndPreservesSdr)
{
    EXPECT_FLOAT_EQ(core::toneMapToPeak(1.0f, 100.0f, 500.0f), 1.0f);
    EXPECT_LE(core::toneMapToPeak(4.0f, 100.0f, 500.0f), 4.0f);
    EXPECT_LT(core::toneMapToPeak(4.0f, 100.0f, 500.0f),
              core::toneMapToPeak(8.0f, 100.0f, 500.0f));

    // SDR highlight shoulder (outputPeak == referenceWhite) maps 1.0, 2.0, 4.0
    // strictly monotonically below the SDR ceiling without collapsing to white
    // and keeps SDR white near 0.975 instead of dimming to 0.90.
    const float m1 = core::toneMapToPeak(1.0f, 80.0f, 80.0f);
    const float m2 = core::toneMapToPeak(2.0f, 80.0f, 80.0f);
    const float m4 = core::toneMapToPeak(4.0f, 80.0f, 80.0f);
    EXPECT_NEAR(m1, 0.975f, 1e-4f);
    EXPECT_LT(m1, m2);
    EXPECT_LT(m2, m4);
    EXPECT_LT(m4, 1.0f);

    // Unbounded ext_linear -> ext_linear (e.g. Display P3 -> BT.2020 FP16 EDR)
    // soft-knee rolls off values exceeding target headroom instead of hard clipping.
    auto srcLinear = core::ColorDescription::displayP3();
    srcLinear.transferFunction = core::TransferFunction::Linear;
    srcLinear.referenceLuminance = 100.0f;
    srcLinear.maxLuminance = 200.0f;
    auto dstLinear = core::ColorDescription::bt2020();
    dstLinear.transferFunction = core::TransferFunction::Linear;
    dstLinear.referenceLuminance = 100.0f;
    dstLinear.maxLuminance = 263.0f;
    const auto linToLin = core::ColorConversion::between(srcLinear, dstLinear);
    EXPECT_NEAR(linToLin.apply(1.0f, 1.0f, 1.0f)[0], 1.0f, 1e-4f);
    const auto high1 = linToLin.apply(4.0f, 4.0f, 4.0f);
    const auto high2 = linToLin.apply(8.0f, 8.0f, 8.0f);
    EXPECT_GT(high1[0], 2.1f);
    EXPECT_LT(high1[0], high2[0]);
    EXPECT_LT(high2[0], 2.63f);

    // Chromaticity-preserving highlight shoulder for HDR -> SDR capture.
    auto hdrLinear = core::ColorDescription::srgb();
    hdrLinear.transferFunction = core::TransferFunction::Linear;
    hdrLinear.referenceLuminance = 80.0f;
    hdrLinear.maxLuminance = 400.0f;
    const auto sdr = core::ColorDescription::srgb();
    const auto toSdr = core::ColorConversion::between(hdrLinear, sdr);
    const auto c1 = toSdr.apply(1.0f, 0.5f, 0.25f);
    const auto c2 = toSdr.apply(2.0f, 1.0f, 0.5f);
    const auto c4 = toSdr.apply(4.0f, 2.0f, 1.0f);
    EXPECT_LT(c1[0], c2[0]);
    EXPECT_LT(c2[0], c4[0]);
    EXPECT_LT(c4[0], 1.0f);
    // Highlight shoulder keeps non-neutral colors from collapsing to white.
    EXPECT_GT(c4[0], c4[1]);
    EXPECT_GT(c4[1], c4[2]);
}

TEST(HdrOutput, PrefersFp16ThenTenBitThenSdr)
{
    backend::HdrOutputCapabilities caps;
    caps.primaryFormats = {{DRM_FORMAT_XRGB8888, {}}, {DRM_FORMAT_ARGB2101010, {}},
                           {DRM_FORMAT_ABGR16161616F, {}}};
    caps.eglFp16 = true;
    caps.egl10Bit = true;
    caps.fp16LinearInPq = true;
    EXPECT_EQ(backend::negotiateHdrPixelFormat(caps), backend::HdrPixelFormat::ExtendedLinearFp16);
    EXPECT_EQ(backend::activeHdrPixelFormat(DRM_FORMAT_ABGR16161616F, caps),
              backend::HdrPixelFormat::ExtendedLinearFp16);

    caps.eglFp16 = false;
    EXPECT_EQ(backend::negotiateHdrPixelFormat(caps), backend::HdrPixelFormat::Pq10Bit);
    EXPECT_EQ(backend::activeHdrPixelFormat(DRM_FORMAT_ARGB2101010, caps),
              backend::HdrPixelFormat::Pq10Bit);
    // Active format derived from XR24 never activates HDR even if caps allow it.
    EXPECT_EQ(backend::activeHdrPixelFormat(DRM_FORMAT_XRGB8888, caps),
              backend::HdrPixelFormat::Sdr);

    caps.primaryFormats.erase(DRM_FORMAT_ARGB2101010);
    EXPECT_EQ(backend::negotiateHdrPixelFormat(caps), backend::HdrPixelFormat::Sdr);
}

TEST(HdrOutput, HysteresisAvoidsTransientSdrGap)
{
    backend::HdrOutputState state(3);
    EXPECT_TRUE(state.update(true));
    EXPECT_TRUE(state.active());
    EXPECT_FALSE(state.update(false));
    EXPECT_FALSE(state.update(false));
    EXPECT_TRUE(state.update(false));
    EXPECT_FALSE(state.active());
}

TEST(HdrOutput, EmitsConnectorPropertiesOnlyWhenAvailable)
{
    backend::DrmPropertyMap properties;
    properties.insert("Colorspace", 41, 0);
    properties.insert("HDR_OUTPUT_METADATA", 42, 0);
    backend::AtomicRequest request;
    backend::addHdrConnectorProperties(request, 7, properties, true, 99);
    ASSERT_EQ(request.properties.size(), 2u);
    EXPECT_EQ(request.properties[0].objectId, 7u);
    EXPECT_EQ(request.properties[0].propertyId, 41u);
    EXPECT_EQ(request.properties[0].value, 9u);
    EXPECT_EQ(request.properties[1].value, 99u);
}

TEST(HdrOutput, SdrConnectorDepthFollowsScanout)
{
    backend::DrmPropertyMap properties;
    properties.insert("max bpc", 43, 0);
    backend::AtomicRequest request;
    backend::addHdrConnectorProperties(request, 7, properties, false, 0);
    backend::addHdrConnectorProperties(request, 7, properties, false, 0, 10);
    backend::addHdrConnectorProperties(request, 7, properties, true, 99);
    ASSERT_EQ(request.properties.size(), 3u);
    EXPECT_EQ(request.properties[0].value, 8u);
    EXPECT_EQ(request.properties[1].value, 10u);
    EXPECT_EQ(request.properties[2].value, 10u);
}

TEST(HdrOutput, AdvertisesHdrHeadroomWhileKmsRemainsSdrIdle)
{
    backend::HdrOutputCapabilities caps;
    caps.primaryFormats = {{DRM_FORMAT_ABGR16161616F, {}}};
    caps.eglFp16 = true;
    caps.fp16LinearInPq = true;
    caps.pqReferenceLuminance = 100;
    caps.hasColorspace = true;
    caps.hasHdrMetadata = true;
    caps.edidMinLuminance = 1.980f;
    caps.edidMaxLuminance = 496.743f;
    caps.edidMaxFall = 496.743f;

    const auto sdr = core::ColorDescription::displayP3();
    const auto format = backend::HdrPixelFormat::ExtendedLinearFp16;

    // While idle (active == false), KMS/renderer stays in SDR mode.
    const auto idleKms = backend::hdrOutputDescription(caps, format, false, sdr);
    auto linearSdr = sdr;
    linearSdr.transferFunction = core::TransferFunction::Linear;
    EXPECT_EQ(idleKms, linearSdr);
    for (auto other : {backend::HdrPixelFormat::Pq10Bit, backend::HdrPixelFormat::Sdr})
        EXPECT_EQ(backend::hdrOutputDescription(caps, other, false, sdr), sdr);
    auto fallback = caps;
    fallback.fp16LinearInPq = false;
    EXPECT_EQ(backend::hdrOutputDescription(fallback, format, false, sdr), sdr);

    // Wayland output advertisement exposes EDR headroom so clients (e.g. Chromium)
    // detect HDR and commit HDR surfaces without a chicken-and-egg deadlock.
    const auto advertised = backend::advertisedHdrOutputDescription(caps, format, sdr);
    EXPECT_EQ(advertised.namedPrimaries, core::NamedPrimaries::DisplayP3);
    EXPECT_EQ(advertised.transferFunction, core::TransferFunction::Linear);
    EXPECT_FLOAT_EQ(advertised.referenceLuminance, 100.0f);
    EXPECT_NEAR(advertised.maxLuminance, 496.743f, 0.05f);
    // Advertised black floor is clamped to <= 0.2 cd/m² so clients do not lift shadows.
    EXPECT_FLOAT_EQ(advertised.minLuminance, 0.2f);
    EXPECT_NEAR(advertised.masteringMaxLuminance, 496.743f, 0.05f);
    EXPECT_FLOAT_EQ(advertised.masteringMinLuminance, 0.2f);
    EXPECT_GT(advertised.maxLuminance / advertised.referenceLuminance, 4.9f);

    // Active KMS HDR description also uses the parsed panel peak rather than 10000 nits.
    const auto activeKms = backend::hdrOutputDescription(caps, format, true, sdr);
    EXPECT_EQ(activeKms.namedPrimaries, core::NamedPrimaries::Bt2020);
    EXPECT_EQ(activeKms.transferFunction, core::TransferFunction::Linear);
    EXPECT_FLOAT_EQ(activeKms.referenceLuminance, 100.0f);
    EXPECT_NEAR(activeKms.maxLuminance, 496.743f, 0.05f);
    EXPECT_NEAR(activeKms.minLuminance, 1.980f, 0.01f);

    // SDR-only output continues to advertise SDR.
    caps.hasHdrMetadata = false;
    EXPECT_EQ(backend::advertisedHdrOutputDescription(caps, format, sdr), sdr);
}

TEST(HdrOutput, FallsBackToSafeLuminancesWhenEdidHdrMissing)
{
    backend::HdrOutputCapabilities caps;
    caps.hasColorspace = true;
    caps.hasHdrMetadata = true;
    caps.pqReferenceLuminance = 203;
    const auto advertised = backend::advertisedHdrOutputDescription(
            caps, backend::HdrPixelFormat::Pq10Bit, core::ColorDescription::srgb());
    EXPECT_EQ(advertised.namedPrimaries, core::NamedPrimaries::Bt2020);
    EXPECT_EQ(advertised.transferFunction, core::TransferFunction::St2084Pq);
    EXPECT_FLOAT_EQ(advertised.referenceLuminance, 203.0f);
    EXPECT_FLOAT_EQ(advertised.maxLuminance, 1000.0f);
    EXPECT_FLOAT_EQ(advertised.minLuminance, 0.05f);
}

TEST(HdrOutput, DynamicEdrHeadroomAndBacklightAdvertisement)
{
    backend::HdrOutputCapabilities caps;
    caps.primaryFormats = {{DRM_FORMAT_ABGR16161616F, {}}};
    caps.eglFp16 = true;
    caps.fp16LinearInPq = true;
    caps.pqReferenceLuminance = 100;
    caps.hasColorspace = true;
    caps.hasHdrMetadata = true;
    caps.edidMinLuminance = 1.980f;
    caps.edidMaxLuminance = 496.743f;
    caps.liveHeadroom = 1.75f;
    caps.currentSdrLuminance = 188.76f;

    const auto sdr = core::ColorDescription::displayP3();
    const auto format = backend::HdrPixelFormat::ExtendedLinearFp16;

    // Renderer HDR description tracks live kernel fp16_headroom_milli ramp.
    const auto active = backend::hdrOutputDescription(caps, format, true, sdr);
    EXPECT_FLOAT_EQ(active.referenceLuminance, 100.0f);
    EXPECT_NEAR(active.maxLuminance, 175.0f, 0.05f);
    EXPECT_NEAR(active.masteringMaxLuminance, 175.0f, 0.05f);

    // Wayland advertisement reflects backlight-based potential headroom.
    const auto advertised = backend::advertisedHdrOutputDescription(caps, format, sdr);
    EXPECT_NEAR(advertised.referenceLuminance, 188.76f, 0.05f);
    EXPECT_NEAR(advertised.maxLuminance, 496.743f, 0.05f);
    EXPECT_FLOAT_EQ(advertised.minLuminance, 0.2f);
    EXPECT_NEAR(advertised.maxLuminance / advertised.referenceLuminance, 2.6316f, 0.01f);

    // Debounce helper ignores < 2% jitter, triggers on >= 2% change or 1.0x crossing.
    EXPECT_FALSE(backend::shouldUpdateAdvertisedHeadroom(2.63f, 2.65f));
    EXPECT_TRUE(backend::shouldUpdateAdvertisedHeadroom(2.63f, 2.70f));
    EXPECT_TRUE(backend::shouldUpdateAdvertisedHeadroom(1.0f, 1.01f));
    EXPECT_TRUE(backend::shouldUpdateAdvertisedHeadroom(1.01f, 1.0f));
}

TEST(HdrOutput, DefaultHysteresisDwellPreventsShortPingPong)
{
    backend::HdrOutputState state;
    EXPECT_TRUE(state.update(true));
    for (int i = 0; i < 44; ++i) {
        EXPECT_FALSE(state.update(false));
        EXPECT_TRUE(state.active());
    }
    EXPECT_TRUE(state.update(false));
    EXPECT_FALSE(state.active());
}

TEST(HdrOutput, MaxHeadroomCapsAdvertisedPeakWithoutAffectingActiveRendering)
{
    backend::HdrOutputCapabilities caps;
    caps.primaryFormats = {{DRM_FORMAT_ABGR16161616F, {}}};
    caps.eglFp16 = true;
    caps.fp16LinearInPq = true;
    caps.pqReferenceLuminance = 100;
    caps.hasColorspace = true;
    caps.hasHdrMetadata = true;
    caps.edidMinLuminance = 1.980f;
    caps.edidMaxLuminance = 497.0f;
    caps.liveHeadroom = 1.5f;
    caps.currentSdrLuminance = 94.0f;

    const auto sdr = core::ColorDescription::displayP3();
    const auto format = backend::HdrPixelFormat::ExtendedLinearFp16;

    // maxHeadroom == 0 (old kernel / absent sysfs): uncapped panel peak.
    caps.maxHeadroom = 0.0f;
    const auto uncapped = backend::advertisedHdrOutputDescription(caps, format, sdr);
    EXPECT_FLOAT_EQ(uncapped.referenceLuminance, 94.0f);
    EXPECT_FLOAT_EQ(uncapped.maxLuminance, 497.0f);
    EXPECT_FLOAT_EQ(uncapped.masteringMaxLuminance, 497.0f);

    // maxHeadroom == 2.0 at low brightness (94 nits): caps both maxLuminance and
    // masteringMaxLuminance to 188 nits, while active rendering still uses liveHeadroom.
    caps.maxHeadroom = 2.0f;
    const auto cappedLow = backend::advertisedHdrOutputDescription(caps, format, sdr);
    EXPECT_FLOAT_EQ(cappedLow.referenceLuminance, 94.0f);
    EXPECT_FLOAT_EQ(cappedLow.maxLuminance, 188.0f);
    EXPECT_FLOAT_EQ(cappedLow.masteringMaxLuminance, 188.0f);

    const auto active = backend::hdrOutputDescription(caps, format, true, sdr);
    EXPECT_FLOAT_EQ(active.referenceLuminance, 100.0f);
    EXPECT_FLOAT_EQ(active.maxLuminance, 150.0f);
    EXPECT_FLOAT_EQ(active.masteringMaxLuminance, 150.0f);

    // High brightness (350 nits) with maxHeadroom == 2.0 stays clamped to panelPeak (497).
    caps.currentSdrLuminance = 350.0f;
    const auto cappedHigh = backend::advertisedHdrOutputDescription(caps, format, sdr);
    EXPECT_FLOAT_EQ(cappedHigh.referenceLuminance, 350.0f);
    EXPECT_FLOAT_EQ(cappedHigh.maxLuminance, 497.0f);
    EXPECT_FLOAT_EQ(cappedHigh.masteringMaxLuminance, 497.0f);

    // maxHeadroom == 1.0 disables advertised HDR headroom (max == reference).
    caps.currentSdrLuminance = 94.0f;
    caps.maxHeadroom = 1.0f;
    const auto oneX = backend::advertisedHdrOutputDescription(caps, format, sdr);
    EXPECT_FLOAT_EQ(oneX.referenceLuminance, 94.0f);
    EXPECT_FLOAT_EQ(oneX.maxLuminance, 94.0f);
    EXPECT_FLOAT_EQ(oneX.masteringMaxLuminance, 94.0f);

    // Tiny > 1.0 headroom at very low brightness (1 nit, 1.005x) must never exceed
    // the kernel cap (e.g. bumping to 2 nits would falsely advertise 2.0x).
    caps.currentSdrLuminance = 1.0f;
    caps.maxHeadroom = 1.005f;
    const auto slightHdr = backend::advertisedHdrOutputDescription(caps, format, sdr);
    EXPECT_FLOAT_EQ(slightHdr.referenceLuminance, 1.0f);
    EXPECT_LE(slightHdr.maxLuminance, 1.005f + 1e-5f);
    EXPECT_FLOAT_EQ(slightHdr.masteringMaxLuminance, slightHdr.maxLuminance);
}

TEST(HdrOutput, AdvertisedColorUpdateDetectsPinnedRatioBrightnessChanges)
{
    backend::HdrOutputCapabilities caps;
    caps.primaryFormats = {{DRM_FORMAT_ABGR16161616F, {}}};
    caps.eglFp16 = true;
    caps.fp16LinearInPq = true;
    caps.pqReferenceLuminance = 100;
    caps.hasColorspace = true;
    caps.hasHdrMetadata = true;
    caps.edidMaxLuminance = 497.0f;
    caps.maxHeadroom = 2.0f;

    const auto sdr = core::ColorDescription::displayP3();
    const auto format = backend::HdrPixelFormat::ExtendedLinearFp16;

    caps.currentSdrLuminance = 94.0f;
    const auto at94 = backend::advertisedHdrOutputDescription(caps, format, sdr);
    caps.currentSdrLuminance = 149.0f;
    const auto at149 = backend::advertisedHdrOutputDescription(caps, format, sdr);

    // Ratio stays 2.0x, but reference (94 -> 149) and max (188 -> 298) changed >= 2%.
    EXPECT_FLOAT_EQ(at94.maxLuminance / at94.referenceLuminance, 2.0f);
    EXPECT_FLOAT_EQ(at149.maxLuminance / at149.referenceLuminance, 2.0f);
    EXPECT_TRUE(backend::shouldUpdateAdvertisedColor(at94, at149));

    // Tiny < 2% jitter at pinned ratio does not trigger re-advertisement.
    caps.currentSdrLuminance = 94.5f;
    const auto at94_5 = backend::advertisedHdrOutputDescription(caps, format, sdr);
    EXPECT_FALSE(backend::shouldUpdateAdvertisedColor(at94, at94_5));

    // Small maxHeadroom change (2.0 -> 2.02) still produces a distinct ColorDescription
    // so bypassing the 2% backlight debounce in onEdrMaxHeadroomEvent propagates to clients.
    caps.currentSdrLuminance = 94.0f;
    caps.maxHeadroom = 2.02f;
    const auto at202 = backend::advertisedHdrOutputDescription(caps, format, sdr);
    EXPECT_FALSE(at94.effectivelyEquals(at202));

    // Wire-level HDR <-> SDR transition (496 -> 497 on a 497-nit panel) is never
    // suppressed by the 2% / 1.005 debounce.
    caps.maxHeadroom = 0.0f;
    caps.currentSdrLuminance = 496.0f;
    const auto at496 = backend::advertisedHdrOutputDescription(caps, format, sdr);
    caps.currentSdrLuminance = 497.0f;
    const auto at497 = backend::advertisedHdrOutputDescription(caps, format, sdr);
    EXPECT_TRUE(backend::shouldUpdateAdvertisedColor(at496, at497));
    EXPECT_TRUE(backend::shouldUpdateAdvertisedColor(at497, at496));
}

TEST(HdrOutput, BuildHdrStaticMetadataUsesEdidPrimariesOrBt2020Fallback)
{
    backend::HdrOutputCapabilities caps;
    caps.edidMinLuminance = 1.98f;
    caps.edidMaxLuminance = 497.0f;
    caps.edidMaxFall = 400.0f;

    // Without EDID primaries, falls back to BT.2020.
    const auto fallback = backend::buildHdrStaticMetadata(caps);
    EXPECT_EQ(fallback.primaries, core::ColorPrimaries::bt2020());
    EXPECT_FLOAT_EQ(fallback.maxLuminance, 497.0f);
    EXPECT_FLOAT_EQ(fallback.minLuminance, 1.98f);
    EXPECT_EQ(fallback.maxContentLightLevel, 0u);
    EXPECT_EQ(fallback.maxFrameAverageLightLevel, 400u);

    // Invalid (degenerate) EDID primaries also fall back to BT.2020.
    caps.edidPrimaries = core::ColorPrimaries {};
    const auto invalidFallback = backend::buildHdrStaticMetadata(caps);
    EXPECT_EQ(invalidFallback.primaries, core::ColorPrimaries::bt2020());

    // With valid EDID panel primaries (e.g. Display P3), uses them in HDR_OUTPUT_METADATA.
    const auto p3 = core::ColorPrimaries::displayP3();
    caps.edidPrimaries = p3;
    const auto withEdid = backend::buildHdrStaticMetadata(caps);
    EXPECT_EQ(withEdid.primaries, p3);
}

TEST(HdrOutput, EdidHdrBlockWithoutPqDisablesHdrWhileMissingBlockKeepsKmsFallback)
{
    backend::HdrOutputCapabilities caps;
    caps.primaryFormats = {{DRM_FORMAT_ABGR16161616F, {}}};
    caps.eglFp16 = true;
    caps.fp16LinearInPq = true;
    caps.pqReferenceLuminance = 100;
    caps.hasColorspace = true;
    caps.hasHdrMetadata = true;
    caps.edidMaxLuminance = 497.0f;

    const auto sdr = core::ColorDescription::displayP3();
    const auto format = backend::HdrPixelFormat::ExtendedLinearFp16;

    // No EDID HDR block present: preserve KMS-based HDR capability.
    caps.edidHasHdrBlock = false;
    caps.edidSupportsPq = false;
    EXPECT_TRUE(backend::isHdrCapable(caps, format));
    EXPECT_EQ(backend::advertisedHdrOutputDescription(caps, format, sdr).transferFunction,
              core::TransferFunction::Linear);

    // EDID HDR static metadata block explicitly present without PQ EOTF: block PQ HDR.
    caps.edidHasHdrBlock = true;
    caps.edidSupportsPq = false;
    EXPECT_FALSE(backend::isHdrCapable(caps, format));
    EXPECT_EQ(backend::advertisedHdrOutputDescription(caps, format, sdr), sdr);
    auto linearSdr = sdr;
    linearSdr.transferFunction = core::TransferFunction::Linear;
    EXPECT_EQ(backend::hdrOutputDescription(caps, format, true, sdr), linearSdr);

    // EDID HDR static metadata block present with PQ EOTF: allow HDR.
    caps.edidSupportsPq = true;
    EXPECT_TRUE(backend::isHdrCapable(caps, format));
    EXPECT_EQ(backend::advertisedHdrOutputDescription(caps, format, sdr).transferFunction,
              core::TransferFunction::Linear);
    EXPECT_EQ(backend::hdrOutputDescription(caps, format, true, sdr).transferFunction,
              core::TransferFunction::Linear);
}

} // namespace cutefish
