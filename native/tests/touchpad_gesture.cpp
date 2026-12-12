#include "shell/touchpad_gesture.h"

#include <gtest/gtest.h>

using namespace atrium;

namespace {

// `n` fingers side by side around (x, y), ids from `firstId`.
std::vector<PadContact> Fingers(int n, float x, float y, int firstId = 1)
{
    std::vector<PadContact> out;
    for (int i = 0; i < n; ++i)
        out.push_back({firstId + i, x + 12.f * float(i), y});
    return out;
}

} // namespace

TEST(TouchpadGestureTest, ThreeFingersUpBeginMoveAndEnd)
{
    PadRecognizer r;
    double ms = 1000;
    EXPECT_EQ(r.Frame(Fingers(3, 30, 40), ms).kind, PadGesture::Kind::None) << "down: nothing yet";
    float y = 40;
    PadGesture began;
    for (int i = 0; i < 4 && began.kind == PadGesture::Kind::None; ++i) {
        y -= 2;
        ms += 8;
        began = r.Frame(Fingers(3, 30, y), ms);
    }
    ASSERT_EQ(began.kind, PadGesture::Kind::Begin) << "decided once they went kLockMm";
    EXPECT_EQ(began.fingers, 3);
    EXPECT_EQ(began.axis, PadAxis::Vertical);
    EXPECT_NEAR(began.dy, -6, 0.01f) << "the way they went so far counts";
    for (int i = 0; i < 5; ++i) {
        y -= 2;
        ms += 8;
        const PadGesture g = r.Frame(Fingers(3, 30, y), ms);
        EXPECT_EQ(g.kind, PadGesture::Kind::Move);
    }
    const PadGesture moving = r.Frame(Fingers(3, 30, y - 2), ms + 8);
    EXPECT_LT(moving.vy, -150) << "about 250 mm/s upward";
    const PadGesture end = r.Frame({}, ms + 16);
    EXPECT_EQ(end.kind, PadGesture::Kind::End) << "lifted";
    EXPECT_NEAR(end.dy, -18, 0.01f);
    EXPECT_LT(end.vy, -150) << "the speed they had, not the lift's";
}

TEST(TouchpadGestureTest, FourFingersSidewaysLockTheAxis)
{
    PadRecognizer r;
    double ms = 0;
    float x = 20;
    r.Frame(Fingers(4, x, 30), ms += 8);
    PadGesture g;
    for (int i = 0; i < 10; ++i) {
        x += 3;
        g = r.Frame(Fingers(4, x, 30 + 0.5f * float(i)), ms += 8);
    }
    EXPECT_EQ(g.kind, PadGesture::Kind::Move);
    EXPECT_EQ(g.fingers, 4);
    EXPECT_EQ(g.axis, PadAxis::Horizontal) << "sideways: they went more sideways than down";
    EXPECT_NEAR(g.dx, 30, 0.01f);
}

TEST(TouchpadGestureTest, FingersLandingOneByOneCountAsFour)
{
    PadRecognizer r;
    double ms = 0;
    r.Frame(Fingers(3, 20, 30), ms += 8);
    r.Frame(Fingers(4, 20, 30), ms += 8); // the fourth a moment later
    PadGesture g;
    float x = 20;
    for (int i = 0; i < 4; ++i)
        g = r.Frame(Fingers(4, x += 2, 30), ms += 8);
    EXPECT_EQ(g.fingers, 4);
}

TEST(TouchpadGestureTest, AFingerLandingOrLiftingMovesNothing)
{
    PadRecognizer r;
    double ms = 0;
    r.Frame(Fingers(3, 20, 30), ms += 8);
    PadGesture g;
    for (int i = 0; i < 4; ++i)
        g = r.Frame(Fingers(3, 20, 30 + 2 * float(i + 1)), ms += 8);
    ASSERT_TRUE(r.Tracking());
    const float before = g.dy;
    // A fourth finger far away comes down: their middle jumps, the swipe does not.
    auto four = Fingers(3, 20, 38);
    four.push_back({9, 90, 5});
    g = r.Frame(four, ms += 8);
    EXPECT_NEAR(g.dy, before, 0.01f);
}

TEST(TouchpadGestureTest, TwoFingersAreNoSwipe)
{
    PadRecognizer r;
    double ms = 0;
    for (int i = 0; i < 10; ++i)
        EXPECT_EQ(r.Frame(Fingers(2, 20, 30 + 3 * float(i)), ms += 8).kind, PadGesture::Kind::None) << "two: scrolling, Windows'";
}

TEST(TouchpadGestureTest, AFingerLostForAMomentKeepsTheSwipe)
{
    PadRecognizer r;
    double ms = 0;
    float y = 30;
    r.Frame(Fingers(3, 20, y), ms += 8);
    for (int i = 0; i < 4; ++i)
        r.Frame(Fingers(3, 20, y += 2), ms += 8);
    ASSERT_TRUE(r.Tracking());
    EXPECT_EQ(r.Frame(Fingers(2, 20, y += 2), ms += 8).kind, PadGesture::Kind::Move) << "a moment: still on";
    EXPECT_EQ(r.Frame(Fingers(3, 20, y += 2), ms += 8).kind, PadGesture::Kind::Move);
    r.Frame(Fingers(2, 20, y), ms += 8);
    PadGesture g;
    for (int i = 0; i < 10 && g.kind != PadGesture::Kind::End; ++i)
        g = r.Frame(Fingers(2, 20, y), ms += 8);
    EXPECT_EQ(g.kind, PadGesture::Kind::End) << "fewer for kLostMs: lifted";
    EXPECT_FALSE(r.Tracking());
    EXPECT_EQ(r.Frame(Fingers(3, 20, y), ms += 8).kind, PadGesture::Kind::None) << "no second swipe until all are up";
}

TEST(TouchpadGestureTest, NoReportsForAWhileEndsTheSwipe)
{
    PadRecognizer r;
    double ms = 0;
    float x = 20;
    r.Frame(Fingers(3, x, 30), ms += 8);
    for (int i = 0; i < 4; ++i)
        r.Frame(Fingers(3, x += 3, 30), ms += 8);
    ASSERT_TRUE(r.Tracking());
    EXPECT_EQ(r.Idle(ms + 50).kind, PadGesture::Kind::None);
    EXPECT_EQ(r.Idle(ms + 200).kind, PadGesture::Kind::End);
    EXPECT_FALSE(r.Tracking());
}

TEST(TouchpadGestureTest, CommitByDistanceOrFlick)
{
    EXPECT_TRUE(PadCommits(0.6f, 0));
    EXPECT_FALSE(PadCommits(0.4f, 0));
    EXPECT_TRUE(PadCommits(0.2f, 2.f)) << "a flick goes through";
    EXPECT_FALSE(PadCommits(0.8f, -2.f)) << "a flick back cancels";
    EXPECT_TRUE(PadCommits(0.4f, 0.8f)) << "where it would come to rest";
}

TEST(TouchpadGestureTest, RubberBandNeverPassesItsReach)
{
    EXPECT_NEAR(PadRubber(0, 0.1f), 0, 1e-6f);
    EXPECT_LT(PadRubber(5, 0.1f), 0.1f);
    EXPECT_GT(PadRubber(0.05f, 0.1f), 0.02f);
    EXPECT_NEAR(PadRubber(-0.3f, 0.1f), -PadRubber(0.3f, 0.1f), 1e-6f);
    EXPECT_LT(PadRubber(0.05f, 0.1f), PadRubber(0.2f, 0.1f)) << "further, a little more";
}
