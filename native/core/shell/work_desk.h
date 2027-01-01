// WorkDesk: a place for what is only needed for now - files, pictures, texts, screenshots, and what a phone sends
// (shell/phone_link.h). Everything in it is a copy of its own in one folder, %LOCALAPPDATA%\WuYou\WorkDesk; what it came
// from is never touched. The folder is emptied by the first start after Windows was signed in to anew, so nothing stays
// past a restart; a restart of WuYou alone keeps it. Copying, reading and deleting happen on a thread of its own.
#pragma once

#include "icon_image.h"

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace wuyou {

enum class DeskKind { Picture, Text, Folder, File };

struct DeskItem {
    std::wstring path, name;
    DeskKind kind = DeskKind::File;
    std::wstring text;    // a text's beginning
    uint64_t bytes = 0;   // 0 for a folder
    int64_t added = 0;    // FILETIME ticks: when it came here
    std::shared_ptr<const IconImage> picture; // the picture itself, or the file's icon; null until read
};

// What it is, by its name (pure).
DeskKind DeskKindOf(std::wstring_view name, bool folder);
// A file name from a text's first line: what Windows forbids in names is left out, 40 characters at most (pure).
std::wstring DeskTextName(std::wstring_view text);
// The same name with a number behind it where `taken` says so: "a.png", "a (2).png" (pure but for `taken`).
std::wstring DeskFreeName(const std::wstring& name, const std::function<bool(const std::wstring&)>& taken);
// Of the same sign-in: two readings of its time differ by less than a moment (pure).
constexpr bool SameSignIn(int64_t a, int64_t b) { return a != 0 && b != 0 && (a > b ? a - b : b - a) < 50'000'000; } // 5 s in FILETIME ticks
// A file made then is the one Windows saved of the screenshot taken at `shot`: three seconds before it at most, four after (pure).
constexpr bool SavedWithShot(int64_t made, int64_t shot) { return made > shot - 30'000'000 && made < shot + 40'000'000; }

class WorkDesk {
public:
    // `msg` is posted to `notify` when what Latest() gives has changed; lParam: 1 if something new came.
    WorkDesk(HWND notify, UINT msg, std::wstring folder = {}, int picturePx = 192);
    ~WorkDesk();
    WorkDesk(const WorkDesk&) = delete;
    WorkDesk& operator=(const WorkDesk&) = delete;

    // While on, the folder is watched; the first time it is emptied if it is from an earlier sign-in.
    void SetActive(bool on);
    const std::wstring& Folder() const { return folder_; }

    void AddFiles(std::vector<std::wstring> paths);
    void AddText(std::wstring text);
    // A file as it is, under a free name.
    void AddBytes(std::wstring name, std::vector<uint8_t> bytes);
    // A packed bitmap (CF_DIB, CF_DIBV5), kept as PNG.
    void AddBitmap(std::wstring name, std::vector<uint8_t> dib);

    // The files that Windows saved of a screenshot taken at `at`, in its own folder for them, go to the recycle bin.
    void BinSavedShots(FILETIME at);

    // Out of sight at once; the file goes when Undo() can no longer be asked for (the next removal, or Forget()).
    void Remove(const std::wstring& path);
    void Clear();
    void Undo();
    bool CanUndo() const;
    void Forget();

    std::vector<DeskItem> Latest() const; // the newest first
    int Coming() const;                   // copies still under way
    void Wait();                          // until everything asked for so far is done (tests, the end of WuYou)

private:
    void Run();
    void Do(std::function<void()> job);
    void Read();
    void EmptyIfOld();
    void RemoveAll(const std::vector<std::wstring>& paths);
    bool CopyFileHere(const std::wstring& from);
    std::wstring FreePath(const std::wstring& name) const;
    std::wstring GoneFolder() const { return folder_ + L".gone"; }

    HWND notify_;
    UINT msg_;
    std::wstring folder_;
    int picturePx_;
    mutable std::mutex mutex_;
    std::condition_variable wake_, idle_;
    std::deque<std::function<void()>> jobs_;
    std::atomic<bool> leaving_{false}; // a copy under way is broken off
    bool working_ = false, stop_ = false, active_ = false, undo_ = false;
    int coming_ = 0;
    HANDLE changed_ = nullptr; // a job waits, or the thread ends
    std::vector<DeskItem> items_;
    std::map<std::wstring, std::pair<int64_t, std::shared_ptr<const IconImage>>> pictures_; // the worker's: as of its last write
    std::thread thread_;
};

} // namespace wuyou
