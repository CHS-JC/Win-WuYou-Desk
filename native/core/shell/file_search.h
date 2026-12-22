// The search service WuYouSearch.exe (rust/search), kept running beside WuYou (fastSearch), and its answers to the
// start menu: it knows every file's name on the PC's own drives, so an answer takes milliseconds.
#pragma once

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace wuyou {

struct FoundFile {
    std::wstring path;
    bool folder = false;
};

namespace file_search_detail {
// The service's answer: a line for each hit, "D" or "F" and its path (UTF-8), then "# total files state". False: cut off.
bool ParseReply(std::string_view text, std::vector<FoundFile>& found);
} // namespace file_search_detail

// Starts the service and starts it again should it end, less and less often. It ends with WuYou by itself.
class SearchService {
public:
    SearchService();
    ~SearchService();
    SearchService(const SearchService&) = delete;
    SearchService& operator=(const SearchService&) = delete;
    void Leave() { leave_ = true; } // WuYou quits: the service sees it, writes down what it knows and ends by itself
    static bool Installed();

private:
    void Run() const;
    HANDLE stop_ = nullptr;
    std::atomic<bool> leave_{false};
    std::thread thread_;
};

// Asks on a thread of its own; only the last words asked for are answered. Posts `msg` to `notify` when they are.
class FileFinder {
public:
    FileFinder() = default;
    ~FileFinder();
    FileFinder(const FileFinder&) = delete;
    FileFinder& operator=(const FileFinder&) = delete;
    void Ask(HWND notify, UINT msg, const std::wstring& words, int rows = 30); // the best `rows` of them
    // The answer to `words`; false: none (yet).
    bool Take(const std::wstring& words, std::vector<FoundFile>& found);

private:
    void Run();
    std::mutex mutex_;
    std::condition_variable cv_;
    HWND notify_ = nullptr;
    UINT msg_ = 0;
    std::wstring wanted_, answered_;
    int rows_ = 0;
    std::vector<FoundFile> found_;
    bool pending_ = false, stop_ = false;
    std::thread thread_;
};

} // namespace wuyou
