// Copyright 2027 Reion Wong <reionwong@gmail.com>

#include <gtest/gtest.h>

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
    auto target = source;
    target.referenceLuminance = 100.0f;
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

TEST(HdrColorMath, HlgRoundTrip)
{
    EXPECT_NEAR(core::hlgEotf(core::hlgInverseEotf(203.0f)), 203.0f, 1.0f);
}

TEST(HdrColorMath, ToneMapIsMonotonicAndPreservesSdr)
{
    EXPECT_FLOAT_EQ(core::toneMapToPeak(1.0f, 100.0f, 500.0f), 1.0f);
    EXPECT_LE(core::toneMapToPeak(4.0f, 100.0f, 500.0f), 4.0f);
    EXPECT_LT(core::toneMapToPeak(4.0f, 100.0f, 500.0f),
              core::toneMapToPeak(8.0f, 100.0f, 500.0f));
}

TEST(HdrOutput, PrefersFp16ThenTenBitThenSdr)
{
    backend::HdrOutputCapabilities caps;
    caps.primaryFormats = {{DRM_FORMAT_XRGB8888, {}}, {DRM_FORMAT_ARGB2101010, {}},
                           {DRM_FORMAT_ABGR16161616F, {}}};
    caps.eglFp16 = true;
    caps.fp16LinearInPq = true;
    EXPECT_EQ(backend::negotiateHdrPixelFormat(caps), backend::HdrPixelFormat::ExtendedLinearFp16);

    caps.eglFp16 = false;
    EXPECT_EQ(backend::negotiateHdrPixelFormat(caps), backend::HdrPixelFormat::Pq10Bit);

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

} // namespace cutefish
