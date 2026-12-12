#include "ui/ime_bubble_model.h"

#include <gtest/gtest.h>

#include <optional>

using namespace atrium;
using Box = ImeBubbleModel::Box;

namespace {

// A 1920 x 1080 display at 150 %, its work area the whole screen but for a 48 px strip at the bottom.
constexpr float kScale = 1.5f;
const Box kWork{0, 0, 1920, 1032};
constexpr float kScreenBottom = 1080;

float Diameter() { return ImeBubbleModel::kDiameter * kScale; }

} // namespace

TEST(ImeBubblePlace, SitsJustUnderTheCaretAndPopsOutOfIt)
{
    const Box caret{600, 400, 602, 427};
    const auto p = ImeBubbleModel::Place(caret, kWork, kScreenBottom, kScale);
    EXPECT_TRUE(p.atCaret);
    EXPECT_FALSE(p.above);
    EXPECT_FLOAT_EQ(p.rect.top, caret.bottom + ImeBubbleModel::kGap * kScale) << "a gap under the line, not over the text";
    EXPECT_FLOAT_EQ((p.rect.left + p.rect.right) / 2, 601) << "centred on the caret";
    EXPECT_FLOAT_EQ(p.rect.Width(), Diameter());
    EXPECT_FLOAT_EQ(p.rect.Height(), Diameter()) << "a circle";
    EXPECT_FLOAT_EQ(p.anchorX, 601);
    EXPECT_FLOAT_EQ(p.anchorY, caret.bottom) << "it comes out of the caret and goes back into it";
}

TEST(ImeBubblePlace, GoesOverTheLineWhenNothingFitsUnderIt)
{
    const Box caret{600, 1000, 602, 1026};
    const auto p = ImeBubbleModel::Place(caret, kWork, kScreenBottom, kScale);
    EXPECT_TRUE(p.atCaret);
    EXPECT_TRUE(p.above);
    EXPECT_FLOAT_EQ(p.rect.bottom, caret.top - ImeBubbleModel::kGap * kScale);
    EXPECT_FLOAT_EQ(p.anchorY, caret.top);
    EXPECT_LE(p.rect.bottom, kWork.bottom - ImeBubbleModel::kEdge * kScale);
}

TEST(ImeBubblePlace, StaysOnTheWorkAreaAtItsSides)
{
    const auto left = ImeBubbleModel::Place(Box{2, 300, 4, 326}, kWork, kScreenBottom, kScale);
    EXPECT_GE(left.rect.left, kWork.left + ImeBubbleModel::kEdge * kScale);
    EXPECT_FLOAT_EQ(left.anchorX, 3) << "the bubble is moved in, its anchor stays on the caret";
    const auto right = ImeBubbleModel::Place(Box{1916, 300, 1918, 326}, kWork, kScreenBottom, kScale);
    EXPECT_LE(right.rect.right, kWork.right - ImeBubbleModel::kEdge * kScale);
}

TEST(ImeBubblePlace, NoCaretSitsAtTheBottomWhereTheBarLives)
{
    const auto p = ImeBubbleModel::Place(std::nullopt, kWork, kScreenBottom, kScale);
    EXPECT_FALSE(p.atCaret);
    EXPECT_FLOAT_EQ((p.rect.left + p.rect.right) / 2, 960) << "centred on the display";
    EXPECT_FLOAT_EQ(p.rect.bottom, kWork.bottom - ImeBubbleModel::kBottom * kScale);
    EXPECT_FLOAT_EQ(p.anchorY, kScreenBottom) << "out of the screen's bottom edge";
}

TEST(ImeBubblePlace, DistrustsCaretsThatAreNotWhereTheNextKeyLands)
{
    // An IME's 1x1 stand-in caret, a caret off this display, a selection-sized rectangle, garbage.
    const Box dummy{600, 400, 601, 401}, offscreen{2500, 400, 2502, 426}, huge{0, 0, 1920, 900};
    const Box nan{600, std::nanf(""), 602, 426};
    for (const Box& c : {dummy, offscreen, huge, nan}) {
        const auto p = ImeBubbleModel::Place(c, kWork, kScreenBottom, kScale);
        EXPECT_FALSE(p.atCaret);
        EXPECT_FLOAT_EQ(p.anchorY, kScreenBottom);
    }
}

TEST(ImeBubblePlace, ThinCaretsAreLines)
{
    // Many apps' carets are one pixel wide or report no width at all: the height is what counts.
    EXPECT_TRUE(ImeBubbleModel::Trusted(Box{600, 400, 600, 420}, kWork));
    EXPECT_TRUE(ImeBubbleModel::Trusted(Box{600, 400, 601, 404}, kWork));
    EXPECT_FALSE(ImeBubbleModel::Trusted(Box{600, 400, 601, 403}, kWork));
}

TEST(ImeBubbleTimeline, FirstStateShowsAtOnceWithoutAFade)
{
    ImeBubbleModel m;
    EXPECT_FALSE(m.Shown());
    m.Show(1000);
    EXPECT_TRUE(m.Shown());
    EXPECT_FLOAT_EQ(m.Mix(1000), 1.f) << "nothing to fade from: the pop carries the glyph";
    EXPECT_FALSE(m.Swapping(1000));
    EXPECT_DOUBLE_EQ(m.CloseAt(), 1000 + ImeBubbleModel::kHoldMs);
}

TEST(ImeBubbleTimeline, AFurtherStateCrossfadesInPlaceAndStaysLonger)
{
    ImeBubbleModel m;
    m.Show(1000);
    m.Show(1400);
    EXPECT_TRUE(m.Swapping(1400));
    EXPECT_FLOAT_EQ(m.Mix(1400), 0.f);
    const float mid = m.Mix(1400 + ImeBubbleModel::kSwapMs / 2);
    EXPECT_GT(mid, 0.5f) << "ease-out: most of the change early";
    EXPECT_LT(mid, 1.f);
    EXPECT_FLOAT_EQ(m.Mix(1400 + ImeBubbleModel::kSwapMs), 1.f);
    EXPECT_FALSE(m.Swapping(1400 + ImeBubbleModel::kSwapMs));
    EXPECT_DOUBLE_EQ(m.CloseAt(), 1400 + ImeBubbleModel::kHoldMs) << "the hold counts from the last switch";
}

TEST(ImeBubbleTimeline, ARunOfSwitchesNeverPilesUp)
{
    // Win+Space held, Space tapped six times: one bubble, the glyph following, closing once after the last.
    ImeBubbleModel m;
    for (int i = 0; i < 6; ++i)
        m.Show(1000 + i * 120.0);
    EXPECT_TRUE(m.Shown());
    EXPECT_DOUBLE_EQ(m.CloseAt(), 1600 + ImeBubbleModel::kHoldMs);
    m.Close();
    EXPECT_FALSE(m.Shown());
    m.Show(5000);
    EXPECT_FLOAT_EQ(m.Mix(5000), 1.f) << "after closing, the next switch is a first state again";
}

TEST(ImeBubbleTimeline, TheWholeMomentStaysShort)
{
    // In, read, out: the bubble never stands in front of the next keystroke for long.
    EXPECT_LE(ImeBubbleModel::kSwapMs, 200);
    EXPECT_LE(ImeBubbleModel::kHoldMs + 130, 1200);
}
