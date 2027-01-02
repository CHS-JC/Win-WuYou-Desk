// WuYouLink.exe beside WuYou.exe (rust/link): a phone's way to WorkDesk, by Wi-Fi with a page in the phone's own browser,
// by cable for what its camera adds. It runs only while it is asked for and ends by itself when no phone is left; both
// sides talk in lines over its stdin and stdout, a word and its values with tabs between them, escaped as in an address.
#pragma once

#include <windows.h>

#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace wuyou {

// One line of it, and back (pure).
std::string LinkLine(std::string_view word, std::wstring_view value = {});
std::vector<std::wstring> ReadLinkLine(std::string_view line);

// A phone, or something else whose files Windows shows without a drive letter: its device's name as Windows gives it (pure).
bool IsPhoneDevice(std::wstring_view id);
bool PhonePluggedIn();
// A window of ours is told of each device that Windows can show files of (WM_DEVICECHANGE).
HDEVNOTIFY WatchPhones(HWND window);

class PhoneLink {
public:
    // `msg` is posted to `notify` when Take() has something.
    PhoneLink(HWND notify, UINT msg) : notify_(notify), msg_(msg) {}
    ~PhoneLink() { Stop(); }
    PhoneLink(const PhoneLink&) = delete;
    PhoneLink& operator=(const PhoneLink&) = delete;

    bool Running() const { return process_ != nullptr; }
    // Starts it if it is not there. False: it is missing, or does not start.
    bool Ask(std::string_view word, std::wstring_view value = {});
    // Only if it is there.
    void Tell(std::string_view word, std::wstring_view value = {});
    // What it has said since; a line of nothing but "ended" is the last.
    std::vector<std::vector<std::wstring>> Take();
    void Stop();

private:
    struct Said {
        std::mutex mutex;
        std::vector<std::vector<std::wstring>> lines;
    };
    bool Start();

    HWND notify_;
    UINT msg_;
    HANDLE process_ = nullptr, in_ = nullptr, out_ = nullptr;
    std::shared_ptr<Said> said_ = std::make_shared<Said>();
    std::thread reader_;
};

} // namespace wuyou
