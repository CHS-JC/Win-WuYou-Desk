// Verifies BuildWindowPictureFromBgra and Smaller match the legacy Shrink+Finish algorithm byte-for-byte.
#include "ui/window_snapshot.h"
#include "ui/draw_device.h"
#include "ui/picture_bare.h"
#include "ui/picture_tone.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace {

using wuyou::BuildWindowPictureFromBgra;
using wuyou::IconImage;
using wuyou::kPicturePad;
using wuyou::Smaller;
using wuyou::SoftShadow;
using wuyou::WindowPicture;

struct NotifyWindowGuard {
    HWND hwnd = nullptr;
    explicit NotifyWindowGuard(HWND w) : hwnd(w) {}
    NotifyWindowGuard(const NotifyWindowGuard&) = delete;
    NotifyWindowGuard& operator=(const NotifyWindowGuard&) = delete;
    ~NotifyWindowGuard()
    {
        if (hwnd)
            DestroyWindow(hwnd);
    }
};

float LegacyRoundedCoverage(int x, int y, int w, int h, float r)
{
    float px = float(x) + 0.5f, py = float(y) + 0.5f;
    float cx = std::clamp(px, r, float(w) - r), cy = std::clamp(py, r, float(h) - r);
    float d = std::hypot(px - cx, py - cy);
    return std::clamp(r + 0.5f - d, 0.f, 1.f);
}

std::vector<uint8_t> LegacyShrink(const uint8_t* src, int sw, int sh, int stride, int tw, int th)
{
    std::vector<uint32_t> sum(size_t(tw) * th * 3, 0), count(size_t(tw) * th, 0);
    std::vector<int> col(static_cast<size_t>(sw));
    for (int x = 0; x < sw; ++x)
        col[size_t(x)] = std::min(tw - 1, int(int64_t(x) * tw / sw));
    for (int y = 0; y < sh; ++y) {
        const int ty = std::min(th - 1, int(int64_t(y) * th / sh));
        const uint8_t* row = src + size_t(y) * stride;
        uint32_t* s = sum.data() + size_t(ty) * tw * 3;
        uint32_t* n = count.data() + size_t(ty) * tw;
        for (int x = 0; x < sw; ++x) {
            const int tx = col[size_t(x)];
            s[tx * 3] += row[x * 4];
            s[tx * 3 + 1] += row[x * 4 + 1];
            s[tx * 3 + 2] += row[x * 4 + 2];
            ++n[tx];
        }
    }
    std::vector<uint8_t> out(size_t(tw) * th * 4);
    for (size_t i = 0; i < size_t(tw) * th; ++i) {
        const uint32_t n = std::max<uint32_t>(1, count[i]);
        out[i * 4] = uint8_t(sum[i * 3] / n);
        out[i * 4 + 1] = uint8_t(sum[i * 3 + 1] / n);
        out[i * 4 + 2] = uint8_t(sum[i * 3 + 2] / n);
        out[i * 4 + 3] = 255;
    }
    return out;
}

WindowPicture LegacyFinish(std::vector<uint8_t> pixels, int w, int h, float radius, bool shadow)
{
    WindowPicture p;
    p.width = w;
    p.height = h;
    const int outW = w + 2 * kPicturePad, outH = h + 2 * kPicturePad;
    std::vector<uint8_t> bgra(size_t(outW) * outH * 4, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float a = LegacyRoundedCoverage(x, y, w, h, radius) * (float(pixels[(size_t(y) * w + x) * 4 + 3]) / 255.f);
            const uint8_t* s = &pixels[(size_t(y) * w + x) * 4];
            uint8_t* d = &bgra[(size_t(y + kPicturePad) * outW + x + kPicturePad) * 4];
            d[0] = uint8_t(std::lround(s[0] * a));
            d[1] = uint8_t(std::lround(s[1] * a));
            d[2] = uint8_t(std::lround(s[2] * a));
            d[3] = uint8_t(std::lround(255 * a));
        }
    p.image = IconImage::FromBgra(outW, outH, std::move(bgra));
    if (shadow)
        p.shadow = SoftShadow(w, h);
    p.ok = true;
    return p;
}

WindowPicture LegacyReference(const uint8_t* src, int sw, int sh, int stride, int tw, int th, float radius, bool shadow)
{
    return LegacyFinish(LegacyShrink(src, sw, sh, stride, tw, th), tw, th, radius, shadow);
}

std::vector<uint8_t> MakePatternBgra(int w, int h, int stride)
{
    // Fill stride padding with distinct non-zero values to catch any out-of-bounds reads.
    std::vector<uint8_t> buf(size_t(h) * stride, 0xA5);
    static constexpr uint8_t kAlphas[3] = {0, 128, 255};
    for (int y = 0; y < h; ++y) {
        uint8_t* row = buf.data() + size_t(y) * stride;
        for (int x = 0; x < w; ++x) {
            row[x * 4 + 0] = uint8_t((x * 13 + y * 7) & 0xFF);
            row[x * 4 + 1] = uint8_t((x * 5 + y * 19 + 41) & 0xFF);
            row[x * 4 + 2] = uint8_t((x * 29 + y * 3 + 97) & 0xFF);
            row[x * 4 + 3] = kAlphas[(x + y) % 3];
        }
    }
    return buf;
}

void ExpectMatch(const WindowPicture& actual, const WindowPicture& ref, const char* label)
{
    EXPECT_TRUE(actual.ok) << label;
    EXPECT_TRUE(ref.ok) << label;
    EXPECT_EQ(actual.width, ref.width) << label;
    EXPECT_EQ(actual.height, ref.height) << label;
    EXPECT_EQ(actual.image.width, ref.image.width) << label;
    EXPECT_EQ(actual.image.height, ref.image.height) << label;
    EXPECT_EQ(actual.image.Bytes(), ref.image.Bytes()) << label;
    EXPECT_EQ(actual.shadow.width, ref.shadow.width) << label;
    EXPECT_EQ(actual.shadow.height, ref.shadow.height) << label;
    EXPECT_EQ(actual.shadow.Bytes(), ref.shadow.Bytes()) << label;
}

bool ExpectPixelRgba(const IconImage& img, int x, int y, uint8_t eb, uint8_t eg, uint8_t er, uint8_t ea, const char* label)
{
    const uint8_t* p = img.Data() + (size_t(y) * img.width + size_t(x)) * 4;
    const bool eq = p[0] == eb && p[1] == eg && p[2] == er && p[3] == ea;
    EXPECT_EQ(p[0], eb) << label << " at (" << x << "," << y << ")";
    EXPECT_EQ(p[1], eg) << label << " at (" << x << "," << y << ")";
    EXPECT_EQ(p[2], er) << label << " at (" << x << "," << y << ")";
    EXPECT_EQ(p[3], ea) << label << " at (" << x << "," << y << ")";
    return eq;
}

std::vector<wuyou::WindowSnapshots::Result> WaitForSnapshotBatch(wuyou::WindowSnapshots& snapshots, HWND notify, UINT msgId, DWORD timeoutMs)
{
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        MSG msg{};
        while (PeekMessageW(&msg, notify, msgId, msgId, PM_REMOVE)) {}
        auto batch = snapshots.Take();
        if (!batch.empty())
            return batch;
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline)
            return {};
        const DWORD waitMs = static_cast<DWORD>(std::min<ULONGLONG>(50, deadline - now));
        MsgWaitForMultipleObjectsEx(0, nullptr, waitMs, QS_POSTMESSAGE | QS_ALLPOSTMESSAGE, 0);
    }
}

TEST(WindowSnapshotTest, SameSizeNonTightStride)
{
    // 1. Same-size fast path with non-tight stride and varying source alpha (0, 128, 255).
    constexpr int kSrcW = 64, kSrcH = 48, kStride = (64 + 7) * 4;
    const auto src = MakePatternBgra(kSrcW, kSrcH, kStride);
    for (bool shadow : {true, false}) {
        const WindowPicture actual = BuildWindowPictureFromBgra(src.data(), kSrcW, kSrcH, kStride, kSrcW, kSrcH, 8.f, shadow);
        const WindowPicture ref = LegacyReference(src.data(), kSrcW, kSrcH, kStride, kSrcW, kSrcH, 8.f, shadow);
        ExpectMatch(actual, ref, shadow ? "same-size non-tight stride shadow=true" : "same-size non-tight stride shadow=false");
    }
}

TEST(WindowSnapshotTest, IntegerAndNonIntegerDownscale)
{
    // 2. Integer downscale (128x96 -> 32x24, radius=6.f).
    {
        constexpr int kSrcW = 128, kSrcH = 96, kStride = kSrcW * 4, kDstW = 32, kDstH = 24;
        const auto src = MakePatternBgra(kSrcW, kSrcH, kStride);
        const WindowPicture actual = BuildWindowPictureFromBgra(src.data(), kSrcW, kSrcH, kStride, kDstW, kDstH, 6.f, true);
        const WindowPicture ref = LegacyReference(src.data(), kSrcW, kSrcH, kStride, kDstW, kDstH, 6.f, true);
        ExpectMatch(actual, ref, "integer downscale 128x96 -> 32x24");
    }

    // 3. Non-integer downscale with non-tight stride (137x93, stride=145*4 -> 53x41, radius=7.5f).
    {
        constexpr int kSrcW = 137, kSrcH = 93, kStride = 145 * 4, kDstW = 53, kDstH = 41;
        const auto src = MakePatternBgra(kSrcW, kSrcH, kStride);
        const WindowPicture actual = BuildWindowPictureFromBgra(src.data(), kSrcW, kSrcH, kStride, kDstW, kDstH, 7.5f, true);
        const WindowPicture ref = LegacyReference(src.data(), kSrcW, kSrcH, kStride, kDstW, kDstH, 7.5f, true);
        ExpectMatch(actual, ref, "non-integer downscale 137x93 -> 53x41");
    }
}

TEST(WindowSnapshotTest, SmallerPaddedRoundTrip)
{
    // 4. Smaller() round-trip on a padded WindowPicture (200x120 -> largeMax=100).
    constexpr int kSrcW = 200, kSrcH = 120, kStride = kSrcW * 4;
    const auto src = MakePatternBgra(kSrcW, kSrcH, kStride);
    WindowPicture large = BuildWindowPictureFromBgra(src.data(), kSrcW, kSrcH, kStride, kSrcW, kSrcH, 12.f, false);
    large.corner = 12.f;

    const WindowPicture smaller = Smaller(large, 100);
    ASSERT_TRUE(smaller.ok) << "Smaller() dimensions mismatch";
    EXPECT_EQ(smaller.width, 100) << "Smaller() dimensions mismatch";
    EXPECT_EQ(smaller.height, 60) << "Smaller() dimensions mismatch";
    EXPECT_LT(std::fabs(smaller.corner - 6.f), 1e-5f) << "Smaller() corner scale mismatch";
    EXPECT_TRUE(smaller.shadow.Empty()) << "Smaller() must not attach a shadow";

    const int padStride = large.image.width * 4;
    const uint8_t* paddedSrc = large.image.Data() + size_t(kPicturePad) * padStride + size_t(kPicturePad) * 4;
    const WindowPicture ref = LegacyReference(paddedSrc, large.width, large.height, padStride, 100, 60, 6.f, false);
    ExpectMatch(smaller, ref, "Smaller() padded round-trip byte equivalence");
}

TEST(WindowSnapshotTest, InvalidInputsReturnNotOk)
{
    // 5. Invalid inputs return an empty/not-ok picture safely.
    const uint8_t px[16] = {};
    EXPECT_FALSE(BuildWindowPictureFromBgra(nullptr, 4, 4, 16, 4, 4, 0.f).ok) << "null src should fail";
    EXPECT_FALSE(BuildWindowPictureFromBgra(px, 0, 4, 16, 4, 4, 0.f).ok) << "zero sw should fail";
    EXPECT_FALSE(BuildWindowPictureFromBgra(px, 4, 4, 12, 4, 4, 0.f).ok) << "undersized stride should fail";
    EXPECT_FALSE(BuildWindowPictureFromBgra(px, 4, 4, 16, 0, 4, 0.f).ok) << "zero tw should fail";
}

TEST(WindowSnapshotTest, AsyncRequestShrink)
{
    constexpr UINT kMsg = WM_APP + 77;
    NotifyWindowGuard notify{CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr)};
    ASSERT_NE(notify.hwnd, nullptr) << "CreateWindowExW message-only window failed";

    wuyou::WindowSnapshots snapshots(notify.hwnd, kMsg);
    constexpr int kSrcW = 200, kSrcH = 120, kStride = kSrcW * 4;
    const auto src = MakePatternBgra(kSrcW, kSrcH, kStride);
    auto large = std::make_shared<WindowPicture>(BuildWindowPictureFromBgra(src.data(), kSrcW, kSrcH, kStride, kSrcW, kSrcH, 12.f, false));
    large->corner = 12.f;

    snapshots.RequestShrink(notify.hwnd, 7, large, 100);
    const auto firstBatch = WaitForSnapshotBatch(snapshots, notify.hwnd, kMsg, 2000);
    ASSERT_EQ(firstBatch.size(), 1u) << "RequestShrink single result count";
    {
        const auto& r = firstBatch[0];
        EXPECT_EQ(r.window, notify.hwnd) << "RequestShrink window mismatch";
        EXPECT_EQ(r.shrinkGen, 7u) << "RequestShrink shrinkGen mismatch";
        EXPECT_FALSE(r.picture.ok) << "RequestShrink picture.ok should be false";
        EXPECT_TRUE(r.large.ok) << "RequestShrink shrunk dimensions mismatch";
        EXPECT_EQ(r.large.width, 100) << "RequestShrink shrunk dimensions mismatch";
        EXPECT_EQ(r.large.height, 60) << "RequestShrink shrunk dimensions mismatch";
        EXPECT_EQ(std::max(r.large.width, r.large.height), 100) << "RequestShrink max dimension mismatch";
    }

    // A card's picture of the same: small, with a shadow of its own.
    snapshots.RequestCard(notify.hwnd, 9, large, 50, 50, 6.f);
    const auto card = WaitForSnapshotBatch(snapshots, notify.hwnd, kMsg, 2000);
    ASSERT_EQ(card.size(), 1u) << "RequestCard single result count";
    EXPECT_EQ(card[0].shrinkGen, 9u);
    EXPECT_FALSE(card[0].large.ok);
    ASSERT_TRUE(card[0].picture.ok);
    EXPECT_EQ(card[0].picture.width, 50);
    EXPECT_EQ(card[0].picture.height, 30);
    EXPECT_FALSE(card[0].picture.shadow.Empty());

    // Verify two RequestShrink calls coalesce (or preserve valid shrinkGen) and never suppress Request() on the same HWND.
    snapshots.RequestShrink(notify.hwnd, 11, large, 100);
    snapshots.RequestShrink(notify.hwnd, 12, large, 100);
    snapshots.Request(notify.hwnd, 64, 48, 4.f, 0, true);

    bool sawCapture = false;
    unsigned lastShrinkGen = 0;
    int shrinkCount = 0;
    const ULONGLONG deadline = GetTickCount64() + 2000;
    while ((!sawCapture || lastShrinkGen != 12) && GetTickCount64() < deadline) {
        const ULONGLONG now = GetTickCount64();
        const DWORD remaining = now < deadline ? static_cast<DWORD>(deadline - now) : 0;
        const auto batch = WaitForSnapshotBatch(snapshots, notify.hwnd, kMsg, remaining);
        if (batch.empty())
            break;
        for (const auto& r : batch) {
            EXPECT_EQ(r.window, notify.hwnd) << "concurrent result window mismatch";
            if (r.shrinkGen == 0) {
                sawCapture = true;
            } else {
                ++shrinkCount;
                EXPECT_TRUE(r.shrinkGen == 11 || r.shrinkGen == 12) << "RequestShrink unexpected shrinkGen";
                EXPECT_FALSE(r.picture.ok) << "RequestShrink coalesced result invalid";
                EXPECT_TRUE(r.large.ok) << "RequestShrink coalesced result invalid";
                EXPECT_EQ(std::max(r.large.width, r.large.height), 100) << "RequestShrink coalesced result invalid";
                lastShrinkGen = r.shrinkGen;
            }
        }
    }
    EXPECT_TRUE(sawCapture) << "Request() on same HWND was suppressed by RequestShrink";
    EXPECT_GE(shrinkCount, 1) << "RequestShrink did not deliver latest gen";
    EXPECT_LE(shrinkCount, 2) << "RequestShrink did not deliver latest gen";
    EXPECT_EQ(lastShrinkGen, 12u) << "RequestShrink did not deliver latest gen";
}

TEST(WindowSnapshotTest, SquareCorners)
{
    for (int srcSize : {16, 32}) {
        const int w = 16, h = 12, sw = srcSize, sh = (srcSize == 16) ? 12 : 24, stride = sw * 4;
        std::vector<uint8_t> white(size_t(sh) * stride, 255);
        WindowPicture pic = BuildWindowPictureFromBgra(white.data(), sw, sh, stride, w, h, 0.f, false);
        ASSERT_TRUE(pic.ok) << "square corner BuildWindowPictureFromBgra failed";
        ASSERT_EQ(pic.width, w) << "square corner BuildWindowPictureFromBgra failed";
        ASSERT_EQ(pic.height, h) << "square corner BuildWindowPictureFromBgra failed";
        for (int y = 0; y < pic.image.height; ++y)
            for (int x = 0; x < pic.image.width; ++x) {
                const bool inside = x >= kPicturePad && x < kPicturePad + w && y >= kPicturePad && y < kPicturePad + h;
                ASSERT_TRUE(ExpectPixelRgba(pic.image, x, y, inside ? 255 : 0, inside ? 255 : 0, inside ? 255 : 0, inside ? 255 : 0, "square r=0"));
            }
        if (srcSize == 16) {
            pic.corner = 0.f;
            const WindowPicture shrunk = Smaller(pic, 8);
            EXPECT_TRUE(shrunk.ok) << "square Smaller() metadata mismatch";
            EXPECT_EQ(shrunk.width, 8) << "square Smaller() metadata mismatch";
            EXPECT_EQ(shrunk.height, 6) << "square Smaller() metadata mismatch";
            EXPECT_EQ(shrunk.corner, 0.f) << "square Smaller() metadata mismatch";
            ExpectPixelRgba(shrunk.image, kPicturePad + 4, kPicturePad + 3, 255, 255, 255, 255, "square Smaller() center");
            ExpectPixelRgba(shrunk.image, kPicturePad, kPicturePad, 255, 255, 255, 255, "square Smaller() corner");
            ExpectPixelRgba(shrunk.image, 0, 0, 0, 0, 0, 0, "square Smaller() pad");
        }
    }
}

TEST(WindowSnapshotTest, CornerBoundsAndStop)
{
    std::vector<uint8_t> white(size_t(12) * 16 * 4, 255);
    const WindowPicture subHalf = BuildWindowPictureFromBgra(white.data(), 16, 12, 16 * 4, 16, 12, 0.25f, false);
    ASSERT_TRUE(subHalf.ok) << "radius=0.25f build failed";
    ExpectPixelRgba(subHalf.image, kPicturePad, kPicturePad, 255, 255, 255, 255, "radius=0.25f corner");
    ExpectPixelRgba(subHalf.image, kPicturePad + 8, kPicturePad + 6, 255, 255, 255, 255, "radius=0.25f center");

    const WindowPicture hugeRadius = BuildWindowPictureFromBgra(white.data(), 16, 12, 16 * 4, 16, 12, 999.f, false);
    ASSERT_TRUE(hugeRadius.ok) << "oversized radius build failed";
    ExpectPixelRgba(hugeRadius.image, kPicturePad + 8, kPicturePad + 6, 255, 255, 255, 255, "oversized radius center");
    ExpectPixelRgba(hugeRadius.image, kPicturePad, kPicturePad, 0, 0, 0, 0, "oversized radius outer corner");

    NotifyWindowGuard notify{CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr)};
    ASSERT_NE(notify.hwnd, nullptr) << "CreateWindowExW for SignalStop failed";
    bool stopped = false;
    {
        wuyou::WindowSnapshots snapshots(notify.hwnd, WM_APP + 78);
        snapshots.Request(notify.hwnd, 64, 48, 0.f, 0, false);
        snapshots.SignalStop();
        stopped = snapshots.WaitStop(1000);
    }
    EXPECT_TRUE(stopped) << "SignalStop + WaitStop timed out";
}

TEST(WindowSnapshotTest, RequestIdPropagationAndUrgentFollowUp)
{
    constexpr UINT kMsg = WM_APP + 79;
    NotifyWindowGuard notify{CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr)};
    ASSERT_NE(notify.hwnd, nullptr) << "CreateWindowExW message-only window failed";

    wuyou::WindowSnapshots snapshots(notify.hwnd, kMsg);
    snapshots.Request(notify.hwnd, 64, 48, 4.f, 0, true, 77);
    const auto firstBatch = WaitForSnapshotBatch(snapshots, notify.hwnd, kMsg, 2000);
    ASSERT_EQ(firstBatch.size(), 1u);
    EXPECT_EQ(firstBatch[0].window, notify.hwnd);
    EXPECT_EQ(firstBatch[0].requestId, 77u);

    // A non-urgent Watch() request followed immediately by an urgent Minimize() request on the same HWND
    // must always deliver a result with requestId == 202 (coalesced in queue or queued behind in-flight capture).
    snapshots.Request(notify.hwnd, 64, 48, 4.f, 0, false, 101);
    snapshots.Request(notify.hwnd, 64, 48, 4.f, 0, true, 202);

    bool saw202 = false;
    const ULONGLONG deadline = GetTickCount64() + 3000;
    while (!saw202 && GetTickCount64() < deadline) {
        const ULONGLONG now = GetTickCount64();
        const DWORD remaining = now < deadline ? static_cast<DWORD>(deadline - now) : 0;
        const auto batch = WaitForSnapshotBatch(snapshots, notify.hwnd, kMsg, remaining);
        if (batch.empty())
            break;
        for (const auto& r : batch) {
            EXPECT_EQ(r.window, notify.hwnd);
            EXPECT_TRUE(r.requestId == 101u || r.requestId == 202u) << "unexpected requestId: " << r.requestId;
            if (r.requestId == 202u)
                saw202 = true;
        }
    }
    EXPECT_TRUE(saw202) << "urgent follow-up requestId 202 was never delivered";
}

// Just made larger, not drawn yet there: black from top to bottom at the right, or from side to side below.
TEST(WindowSnapshotTest, ABareEdgeTakesTheToneBesideIt)
{
    constexpr int w = 160, h = 120;
    const auto make = [](int right, int below, bool title) {
        std::vector<uint8_t> px(size_t(w) * h * 4, 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if ((x < w - right && y < h - below) || (title && y < 20))
                    px[(size_t(y) * w + x) * 4] = 40, px[(size_t(y) * w + x) * 4 + 1] = uint8_t(100 + y);
        return px;
    };
    const auto at = [](const std::vector<uint8_t>& px, int x, int y) { return int(px[(size_t(y) * w + x) * 4 + 1]); };
    auto both = make(30, 25, false);
    EXPECT_TRUE(wuyou::FillBareEdges(both.data(), w, h, w * 4));
    EXPECT_EQ(at(both, w - 1, 50), 100 + (h - 25) / 2); // one tone, not each row's own drawn out
    EXPECT_EQ(at(both, w - 1, 5), at(both, w - 1, 50));
    EXPECT_EQ(at(both, 10, h - 1), 100 + h - 25 - 3);
    EXPECT_EQ(at(both, w - 1, h - 1), 100 + h - 25 - 3);
    EXPECT_EQ(at(both, 10, 50), 150); // the rest is as it was
    auto film = make(30, 0, true); // its title bar goes on over the bar beside it: that is what the app shows
    EXPECT_FALSE(wuyou::FillBareEdges(film.data(), w, h, w * 4));
    auto whole = make(0, 0, false);
    EXPECT_FALSE(wuyou::FillBareEdges(whole.data(), w, h, w * 4));
    std::vector<uint8_t> dark(size_t(w) * h * 4, 0); // a black app with something at its left
    for (int y = 30; y < 90; ++y)
        for (int x = 0; x < 60; ++x)
            dark[(size_t(y) * w + x) * 4 + 1] = 200;
    EXPECT_FALSE(wuyou::FillBareEdges(dark.data(), w, h, w * 4));
}

// A window that grows is plain where it has not drawn itself: in its background's colour, whatever else is in it.
TEST(WindowSnapshotTest, TheToneIsTheBackgrounds)
{
    constexpr int w = 480, h = 300;
    std::vector<uint8_t> px(size_t(w) * h * 4, 255);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &px[(size_t(y) * w + x) * 4];
            const bool side = x < 90, picture = x > 200 && x < 330 && y > 60 && y < 200, text = y % 20 < 3 && x > 340;
            p[0] = side ? 90 : picture ? uint8_t(x) : text ? 230 : 34;
            p[1] = side ? 60 : picture ? uint8_t(y) : text ? 230 : 35;
            p[2] = side ? 160 : picture ? 200 : text ? 230 : 36;
        }
    EXPECT_EQ(wuyou::ToneOf(px.data(), w, h, size_t(w) * 4), (std::array<uint8_t, 3>{34, 35, 36}));
}

// A whole window's picture, each time one sets off: as px by px, and far within a frame or two.
TEST(WindowSnapshotTest, PicturesAreCopiedWholeAndAveragedAsBefore)
{
    constexpr int w = 97, h = 61, tw = 23, th = 17;
    std::vector<uint8_t> px(size_t(w) * h * 4);
    for (size_t i = 0; i < px.size(); ++i)
        px[i] = uint8_t(i * 37 % 251);
    const auto same = wuyou::BuildWindowPictureFromBgra(px.data(), w, h, w * 4, w, h, 9.f, false);
    const auto out = [](const wuyou::WindowPicture& p, int x, int y) {
        return p.image.Data() + (size_t(y + wuyou::kPicturePad) * p.image.width + x + wuyou::kPicturePad) * 4;
    };
    EXPECT_EQ(out(same, 0, 0)[3], 0);
    for (const auto& [x, y] : {std::pair{40, 0}, {0, 30}, {w - 1, 30}, {50, 60}, {12, 12}}) {
        for (int c = 0; c < 3; ++c)
            EXPECT_EQ(out(same, x, y)[c], px[(size_t(y) * w + x) * 4 + c]);
        EXPECT_EQ(out(same, x, y)[3], 255);
    }
    const auto less = wuyou::BuildWindowPictureFromBgra(px.data(), w, h, w * 4, tw, th, 0, false);
    for (int ty = 0; ty < th; ++ty)
        for (int tx = 0; tx < tw; ++tx) {
            unsigned sum = 0, n = 0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    if (std::min(tw - 1, x * tw / w) == tx && std::min(th - 1, y * th / h) == ty)
                        sum += px[(size_t(y) * w + x) * 4 + 1], ++n;
            ASSERT_EQ(out(less, tx, ty)[1], sum / n) << tx << "," << ty;
        }
}

// A driver that takes the card away again and again is not given every surface once more each time.
TEST(DrawDeviceTest, ACardLostOftenInARowIsLeftAlone)
{
    wuyou::GpuTrust trust;
    EXPECT_FALSE(trust.Lost(1'000));
    EXPECT_FALSE(trust.Lost(2'000));
    EXPECT_TRUE(trust.Lost(3'000));
    wuyou::GpuTrust rare; // now and then: a new driver, a night asleep
    for (int i = 0; i < 10; ++i)
        EXPECT_FALSE(rare.Lost(i * 3'600'000.0));
}

} // namespace
