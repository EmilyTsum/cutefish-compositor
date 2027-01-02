// SPDX-License-Identifier: BSD-3-Clause

#include <sstream>

#include <gtest/gtest.h>

#include "display/panel_notch.h"
#include "temporary_directory.h"

namespace cutefish::display {
namespace {

constexpr char kPanel[] = R"(panel_width 2560
panel_height 1664
corner_radius 34 34 0 0
notch_rows 64
safe_area 0 64 2560 1600
safe_area_top_insets 34 34
safe_area_top_left 34 0 1082 64
safe_area_top_right 1444 0 1082 64
cutout 1125 0 310 58 0 20 9 9
)";

TEST(PanelNotch, UsesTheCutoutAndRoundsInwardAtFractionalScale)
{
    std::istringstream input(kPanel);
    const auto panel = parsePanelGeometry(input);
    EXPECT_EQ(base::Size(2560, 1664), panel.panel);
    EXPECT_EQ(base::Rect(1125, 0, 310, 58), panel.cutout);
    EXPECT_EQ(base::Rect(34, 0, 1082, 64), panel.topLeft);
    EXPECT_EQ(base::Rect(1444, 0, 1082, 64), panel.topRight);
    EXPECT_EQ(58, panel.height());
    const auto scale = compositor::OutputScale::fromNumerator(210);
    ASSERT_TRUE(scale);
    EXPECT_EQ((DisplayNotchGeometry {33, 20, 637, 826, 1443}), panel.logical(*scale, panel.panel));
    EXPECT_EQ(39, panel.logical(*compositor::OutputScale::fromNumerator(180), panel.panel).autoHeight);
    EXPECT_EQ((DisplayNotchGeometry {58, 17, 558, 722, 1263}), panel.logical({}, {1280, 832}));
    EXPECT_EQ(29, panel.logical(*compositor::OutputScale::fromNumerator(240), panel.panel).autoHeight);
}

TEST(PanelNotch, RowsAreOnlyAFallbackAndCutoutAloneSuppliesTheGap)
{
    std::istringstream rows("notch_rows 64\n");
    EXPECT_EQ(64, parsePanelGeometry(rows).height());
    std::istringstream cutout("panel_width 2560\ncutout 1125 0 310 58\n");
    EXPECT_EQ((DisplayNotchGeometry {58, 0, 1125, 1435, 2560}),
              parsePanelGeometry(cutout).logical({}, {2560, 1664}));
    std::istringstream malformed("notch_rows 64\ncutout 1 2 invalid\n");
    EXPECT_EQ(0, parsePanelGeometry(malformed).height());
}

TEST(PanelNotch, OnlyInternalPanelsWithExposedRowsAreReserved)
{
    test::TemporaryDirectory files;
    ASSERT_TRUE(files.write("card7-eDP-1/panel_geometry", kPanel));
    const auto connector = files.filePath("card7-eDP-1");
    EXPECT_EQ(58, readPanelNotch(connector, true).height());
    ASSERT_TRUE(files.write("card7-eDP-1/notch", "  shown\n"));
    EXPECT_EQ(58, readPanelNotch(connector, true).height());
    EXPECT_EQ(0, readPanelNotch(connector, false).height());
    ASSERT_TRUE(files.write("card7-eDP-1/notch", "hidden\n"));
    EXPECT_EQ(0, readPanelNotch(connector, true).height());
}

TEST(PanelNotch, ReadsBigEndianDeviceTreeCellsUnlessTheKernelHidesTheNotch)
{
    test::TemporaryDirectory files;
    const auto soc = files.filePath("soc");
    const auto connector = files.filePath("card7-eDP-1");
    ASSERT_TRUE(files.write("soc/display/apple,notch-height", std::string("\0\0\0\x40", 4)));
    EXPECT_EQ(64, readPanelNotch(connector, true, soc).height());
    ASSERT_TRUE(files.write("soc/display/apple,panel-cutout",
                            std::string("\0\0\x04\x65\0\0\0\0\0\0\x01\x36\0\0\0\x3a", 16)));
    EXPECT_EQ(base::Rect(1125, 0, 310, 58), readPanelNotch(connector, true, soc).cutout);
    EXPECT_EQ(0, readPanelNotch(connector, false, soc).height());
    ASSERT_TRUE(files.write("card7-eDP-1/notch", "hidden"));
    EXPECT_EQ(0, readPanelNotch(connector, true, soc).height());
}

} // namespace
} // namespace cutefish::display
