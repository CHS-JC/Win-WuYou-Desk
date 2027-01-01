#include "shell/desk_data.h"
#include "shell/phone_link.h"
#include "shell/work_desk.h"
#include "ui/work_desk_layout.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace wuyou;
namespace fs = std::filesystem;

namespace {

TEST(WorkDeskTest, KindsByName)
{
    EXPECT_EQ(DeskKindOf(L"IMG_0042.HEIC", false), DeskKind::Picture);
    EXPECT_EQ(DeskKindOf(L"a.b.PNG", false), DeskKind::Picture);
    EXPECT_EQ(DeskKindOf(L"note.txt", false), DeskKind::Text);
    EXPECT_EQ(DeskKindOf(L"report.pdf", false), DeskKind::File);
    EXPECT_EQ(DeskKindOf(L"README", false), DeskKind::File);
    EXPECT_EQ(DeskKindOf(L"pictures.png", true), DeskKind::Folder) << "a folder, whatever its name";
}

TEST(WorkDeskTest, NamesFromTexts)
{
    EXPECT_EQ(DeskTextName(L"\r\n  Hello world\nsecond line"), L"Hello world");
    EXPECT_EQ(DeskTextName(L"https://example.com/a?b=c"), L"httpsexample.comab=c");
    EXPECT_EQ(DeskTextName(L"...\\hidden. "), L"hidden") << "no name begins or ends with a dot";
    EXPECT_TRUE(DeskTextName(L"???").empty());
    EXPECT_EQ(DeskTextName(std::wstring(100, L'x')).size(), 40u);
    const std::wstring cut = DeskTextName(std::wstring(39, L'x') + L"\U0001F600");
    EXPECT_EQ(cut, std::wstring(39, L'x')) << "a character of two halves is not cut through";
}

TEST(WorkDeskTest, FreeNames)
{
    const std::vector<std::wstring> there{L"a.png", L"a (2).png", L"b"};
    auto taken = [&](const std::wstring& n) { return std::ranges::find(there, n) != there.end(); };
    EXPECT_EQ(DeskFreeName(L"a.png", taken), L"a (3).png");
    EXPECT_EQ(DeskFreeName(L"b", taken), L"b (2)");
    EXPECT_EQ(DeskFreeName(L"c.txt", taken), L"c.txt");
}

TEST(WorkDeskTest, KnowsTheSameSignIn)
{
    EXPECT_TRUE(SameSignIn(133'000'000'000'000'000, 133'000'000'000'000'000));
    EXPECT_TRUE(SameSignIn(133'000'000'000'000'000, 133'000'000'010'000'000)) << "a second apart: read twice";
    EXPECT_FALSE(SameSignIn(133'000'000'000'000'000, 133'000'000'600'000'000)) << "a minute later: started anew";
    EXPECT_FALSE(SameSignIn(0, 0)) << "no mark yet";
    EXPECT_TRUE(SavedWithShot(99, 100));
    EXPECT_FALSE(SavedWithShot(100, 100 + 100'000'000)) << "a screenshot from ten seconds before stays";
}

TEST(WorkDeskTest, TellsScreenshots)
{
    EXPECT_TRUE(IsScreenshot({.program = L"SnippingTool.exe", .picture = true}));
    EXPECT_TRUE(IsScreenshot({.program = L"ScreenClippingHost.exe", .picture = true}));
    EXPECT_TRUE(IsScreenshot({.picture = true})) << "the Print Screen key: from no program";
    EXPECT_TRUE(IsScreenshot({.program = L"SnippingTool.exe", .picture = true, .files = true})) << "with the file it saved";
    EXPECT_FALSE(IsScreenshot({.program = L"explorer.exe", .picture = true, .files = true})) << "a picture copied as a file";
    EXPECT_FALSE(IsScreenshot({.program = L"chrome.exe", .picture = true, .page = true})) << "a picture copied from a page";
    EXPECT_FALSE(IsScreenshot({.program = L"Photoshop.exe", .picture = true}));
    EXPECT_FALSE(IsScreenshot({.program = L"SnippingTool.exe", .text = true}));
    EXPECT_FALSE(IsScreenshot({.picture = true, .shy = true}));
    EXPECT_FALSE(IsScreenshot({.picture = true, .ours = true})) << "copied out of WorkDesk";
}

TEST(WorkDeskTest, LaysOut)
{
    const DeskLayout empty = LayDesk(0, DeskPhone::Off, false, 900);
    EXPECT_FLOAT_EQ(empty.height, kDeskHead + kDeskEmpty + 4);
    const DeskLayout few = LayDesk(4, DeskPhone::Off, false, 900);
    EXPECT_FLOAT_EQ(few.content, 2 * kDeskRow);
    EXPECT_FLOAT_EQ(few.list.bottom - few.list.top, few.content) << "nothing to scroll";
    EXPECT_LE(few.Tile(2).right, kDeskW - kDeskPad + 0.01f);
    EXPECT_FLOAT_EQ(few.Tile(3).top, few.list.top + kDeskRow);
    for (const DeskPhone p : {DeskPhone::Off, DeskPhone::Starting, DeskPhone::Waiting, DeskPhone::Connected, DeskPhone::Failed})
        for (const bool undo : {false, true})
            for (const size_t n : {size_t(0), size_t(1), size_t(50)}) {
                const DeskLayout l = LayDesk(n, p, undo, 480);
                EXPECT_LE(l.height, 481.f) << int(p) << undo << n;
                EXPECT_GE(l.list.bottom - l.list.top, std::min(l.content, kDeskRow) - 0.01f);
                EXPECT_LE(l.list.bottom, undo ? l.foot.top + 0.01f : l.height);
            }
    for (int i = 0; i < 3; ++i)
        EXPECT_LE(DeskHeadButton(i + 1).right, DeskHeadButton(i).left);
    const D2D1_RECT_F wide = DeskCover(300, 100, 100, 100), tall = DeskCover(100, 300, 100, 100);
    EXPECT_FLOAT_EQ(wide.right - wide.left, 100.f);
    EXPECT_FLOAT_EQ(wide.left, 100.f);
    EXPECT_FLOAT_EQ(tall.bottom - tall.top, 100.f);
}

// A desk of its own in the temporary folder.
struct WorkDeskFolder : testing::Test {
    fs::path root, desk;
    void SetUp() override
    {
        root = fs::temp_directory_path() / (L"wuyou-desk-" + std::to_wstring(GetCurrentProcessId()));
        desk = root / L"desk";
        std::error_code ec;
        fs::remove_all(root, ec);
        fs::create_directories(root / L"from");
    }
    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    static std::wstring Put(const fs::path& p, const char* bytes)
    {
        std::ofstream(p, std::ios::binary) << bytes;
        return p.wstring();
    }
    static std::vector<std::wstring> Names(const WorkDesk& d)
    {
        std::vector<std::wstring> out;
        for (const auto& i : d.Latest())
            out.push_back(i.name);
        std::ranges::sort(out);
        return out;
    }
    using Ns = std::vector<std::wstring>;
};

TEST_F(WorkDeskFolder, TakesCopies)
{
    WorkDesk d(nullptr, 0, desk.wstring());
    d.SetActive(true);
    const std::wstring from = Put(root / L"from" / L"a.pdf", "one");
    d.AddFiles({from});
    d.AddFiles({from});
    d.AddText(L"Call the plumber\nat nine");
    d.AddText(L"  \n ");
    d.Wait();
    EXPECT_EQ(d.Coming(), 0);
    EXPECT_TRUE(fs::exists(from)) << "what it came from stays";
    const auto items = d.Latest();
    ASSERT_EQ(items.size(), 3u) << "twice the same file are two, an empty text none";
    const auto text = std::ranges::find(items, DeskKind::Text, &DeskItem::kind);
    ASSERT_NE(text, items.end());
    EXPECT_EQ(text->name, L"Call the plumber.txt");
    EXPECT_EQ(text->text, L"Call the plumber\nat nine");
    d.AddFiles({items.front().path});
    d.Wait();
    EXPECT_EQ(d.Latest().size(), 3u) << "dropped back onto itself, it is not doubled";
}

TEST_F(WorkDeskFolder, BringsBackWhatWasDeleted)
{
    WorkDesk d(nullptr, 0, desk.wstring());
    d.SetActive(true);
    d.AddBytes(L"a.bin", {1, 2, 3});
    d.AddBytes(L"b.bin", {4});
    d.Wait();
    ASSERT_EQ(Names(d), (Ns{L"a.bin", L"b.bin"}));
    d.Remove((desk / L"a.bin").wstring());
    EXPECT_EQ(Names(d), (Ns{L"b.bin"})) << "out of sight at once";
    EXPECT_TRUE(d.CanUndo());
    d.Undo();
    d.Wait();
    EXPECT_EQ(Names(d), (Ns{L"a.bin", L"b.bin"}));
    EXPECT_EQ(fs::file_size(desk / L"a.bin"), 3u);
    d.Clear();
    d.Forget();
    d.Wait();
    EXPECT_TRUE(d.Latest().empty());
    EXPECT_FALSE(d.CanUndo());
    EXPECT_FALSE(fs::exists(desk.wstring() + L".gone")) << "and nothing of it is left";
}

TEST_F(WorkDeskFolder, KeepsUntilTheNextSignIn)
{
    {
        WorkDesk d(nullptr, 0, desk.wstring());
        d.SetActive(true);
        d.AddBytes(L"a.bin", {1});
        d.Wait();
    }
    {
        WorkDesk d(nullptr, 0, desk.wstring());
        d.SetActive(true);
        d.Wait();
        EXPECT_EQ(Names(d), (Ns{L"a.bin"})) << "WuYou started anew, Windows not";
    }
    Put(desk.wstring() + L".since", "1234");
    Put(root / L"from" / L"stays.txt", "x");
    WorkDesk d(nullptr, 0, desk.wstring());
    d.SetActive(true);
    d.Wait();
    EXPECT_TRUE(d.Latest().empty()) << "Windows was signed in to anew";
    EXPECT_TRUE(fs::exists(root / L"from" / L"stays.txt"));
}

TEST_F(WorkDeskFolder, SeesWhatOthersPutThere)
{
    WorkDesk d(nullptr, 0, desk.wstring());
    d.SetActive(true);
    d.Wait();
    Put(desk / L"photo.jpg.part", "half");
    Put(desk / L"photo2.txt", "whole");
    for (int i = 0; i < 100 && d.Latest().empty(); ++i)
        d.AddText(L""), WaitForSingleObject(GetCurrentThread(), 30);
    EXPECT_EQ(Names(d), (Ns{L"photo2.txt"})) << "one still being written is not shown";
}

TEST(PhoneLinkTest, LinesKeepEveryCharacter)
{
    const std::wstring odd = L"a\tb\nc 100% \u00FC\u4F60 \xD83D\xDE00\\x";
    const std::string line = LinkLine("clip", odd);
    EXPECT_EQ(line.back(), '\n');
    EXPECT_EQ(std::ranges::count(line, '\t'), 1);
    EXPECT_EQ(std::ranges::count(line, '\n'), 1);
    EXPECT_EQ(ReadLinkLine(std::string_view(line).substr(0, line.size() - 1)), (std::vector<std::wstring>{L"clip", odd}));
    EXPECT_EQ(LinkLine("renew"), "renew\n");
    EXPECT_EQ(ReadLinkLine("file\tC:\\a%20b\t%zz%4\r"), (std::vector<std::wstring>{L"file", L"C:\\a b", L"%zz%4"}));
    EXPECT_EQ(ReadLinkLine(""), (std::vector<std::wstring>{L""}));
}

TEST(PhoneLinkTest, AStickIsNoPhone)
{
    EXPECT_TRUE(IsPhoneDevice(L"\\\\?\\usb#vid_05ac&pid_12a8&mi_00#6&1&0&0000#{6ac27878-a6fa-4155-ba85-f98f491d4f33}"));
    EXPECT_FALSE(IsPhoneDevice(L"\\\\?\\SWD#WPDBUSENUM#_??_USBSTOR#DISK&VEN_X#{6ac27878-a6fa-4155-ba85-f98f491d4f33}"));
    EXPECT_FALSE(IsPhoneDevice(L""));
}

} // namespace
