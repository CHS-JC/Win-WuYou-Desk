// Coordinates per-display StageManager instances, WinEvent hooks, and multi-monitor stage.json state.
#pragma once

#include "bar_edge.h"
#include "settings.h"
#include "shell/displays.h"
#include "shell/task_model.h"
#include "stage_excluded.h"
#include "ui/stage_displays.h"
#include "ui/stage_manager.h"

#include <windows.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace wuyou {

class StageHost {
public:
    StageHost(HINSTANCE instance, TaskModel& tasks);
    ~StageHost();
    StageHost(const StageHost&) = delete;
    StageHost& operator=(const StageHost&) = delete;

    void ApplySettings(const Settings& s, const std::vector<DisplayInfo>& displays, bool suspended = false);
    void SyncDisplays(const std::vector<DisplayInfo>& displays, bool refresh = false);
    void SetBarEdge(BarEdge edge);
    void OnTaskbarCreated(); // Explorer started anew: the strips' places at the screen's edge are asked for again
    bool Enabled() const { return Active(); }
    bool Suspended() const { return suspended_; }
    bool Excluded(const std::wstring& app) const { return StageAppExcluded(excluded_, app); }
    bool OwnsMinimize(HWND window) const;
    // The user minimizes a window of a stage (its minimize button, the bar's click): its picture over it first,
    // then `release` lets the minimize go (StageManager::CoverMinimize). False: it goes at once.
    bool CoverMinimize(HWND window, std::function<void()> release);
    // The pointer near `window`'s minimize button (null: near none): its cover drawn ahead (PrimeCover).
    void PrimeCover(HWND window);
    // The user maximizes a window of a stage or restores it (StageManager::CoverZoom). False: it does so at once.
    bool CoverZoom(HWND window, std::function<void()> release, bool guess = false);
    void LiveSoon(HWND window); // the button for that is pressed (StageManager::LiveSoon)
    // The bars are about to leave another work area (StageManager::CoverRefit), on every screen: `release` runs once.
    bool CoverRefit(const std::function<void()>& release);
    void Refit(); // they left it: the windows of the stages go along (StageManager::Refit)
    // They are to leave it, and freeArea knows it already: the windows go along now, and `release` runs once, as soon as
    // Windows may know it, too (StageManager::RefitAhead).
    void RefitAhead(const std::function<void()>& release);
    void AreaAfter(const std::function<void()>& release); // Windows is told once those are there (StageManager::AreaAfter)
    void ZoomedAhead(); // the maximized ones under their pictures set off, before Windows knows (StageManager::ZoomedAhead)
    bool OnTheWay() const; // a window of a stage is just going, coming or changing
    void AreaSoon(); // they may leave it any moment (StageManager::AreaSoon)
    // A window of a stage, just undocked, gets as large as that under its picture (StageManager::Grow). False: not one.
    bool Grow(HWND window, const RECT& to);
    bool ToSide(HWND window, const RECT& half);
    // Win+D, Win+M (StageManager::ToDesktop): true if a stage had windows up; `open` keeps those that no stage looks after.
    bool ToDesktop(std::vector<HWND>& open);
    bool FromDesktop();
    // A window docked at the screen's edge (StageManager::SlideAway, StopAway, Sliding, PictureDocked).
    bool SlideAway(HWND window, const RECT& docked, const RECT& away, std::function<void()>& release);
    RECT StopAway(HWND window);
    bool Sliding(HWND window) const;
    bool Welcome(HWND window, POINT at); // StageManager::Welcome, Join
    void Join(HWND window, POINT at);
    bool SlideGone(HWND window, const RECT& from, const RECT& docked, const RECT& away);
    std::function<void(HWND)> dockedDown; // one of them was just minimized
    void PictureDocked(HWND window);
    // The bar's click on a window waiting in a strip: its set comes back, flying out of its card. False: not one.
    bool BringBack(HWND window);
    // The picture a stage keeps of `window`, if any (StageManager::KeptPicture).
    std::shared_ptr<const WindowPicture> KeptPicture(HWND window) const;
    void Update(const std::vector<TaskItem>& items);
    RECT Release(HWND window); // it is docked at the screen's edge now (ui/edge_dock.h). OwnPlace
    void OpenInCurrentGroup(const std::wstring& app, const std::function<void()>& launch = nullptr, HMONITOR targetMonitor = nullptr);
    void ToggleGroup(); // the shortcut: the window in front alone on its stage, or grouped again (StageManager::ToggleGroup)
    int StageSideOnMonitor(HMONITOR monitor) const;
    bool StripOnRight(HMONITOR monitor) const; // or would be there, were it on
    void RestoreAll();
    void SignalSnapshotStop();
    bool WaitSnapshotStop(DWORD timeoutMs) const;

    void OnMinimized(HWND window);
    void OnMoveSize(HWND window, bool start);
    void RunDeferredSync(); // a SyncDisplays that came while a stage was busy (its thread timer)

    std::function<void(HWND, std::function<void()> minimize)> bringDown; // StageManager::bringDown
    std::function<std::shared_ptr<const WindowPicture>(HWND, ULONGLONG than, SIZE& full)> keptElsewhere; // StageManager::keptElsewhere
    std::function<void(HMONITOR)> onCoverSoon;
    // The window Work&Flow's flight layer goes right under (the lowest bar): see StageManager::underBars.
    std::function<HWND()> underBars;
    std::function<RECT(HMONITOR)> freeArea; // what the bars leave of a screen (StageManager::freeArea)
    // The user takes hold of a window, or lets go of it. True: it was let go at the edge it is docked at.
    std::function<bool(HWND window, bool start)> dragged;
    std::function<bool(HWND, RECT& docked, RECT& away)> dockedAway; // StageManager::dockedAway
    std::function<bool(HWND)> docking; // let go now, it would be docked: StageManager::docking

private:
    bool Active() const { return enabled_ && !suspended_; }
    int OwnerStageForMinimize(HWND window, HMONITOR monitor) const;
    void SyncHooks();
    void LoadFromDisk();
    void SaveToDisk();
    void ConfigureStage(StageManager& stage, const StageDisplayTarget& target, HMONITOR legacyMonitor);
    void ApplyParamsToStage(StageManager& stage, bool onRight) const;
    StageManager* StageAt(HWND window) const; // of the screen it is on
    void RetireStages(std::vector<std::unique_ptr<StageManager>>& retired);

    HINSTANCE instance_ = nullptr;
    TaskModel& tasks_;
    std::vector<std::unique_ptr<StageManager>> stages_;
    HWINEVENTHOOK minimizeHook_ = nullptr;
    HWINEVENTHOOK moveHook_ = nullptr;
    bool enabled_ = false;
    bool suspended_ = false;
    bool applied_ = false;
    bool onRight_ = false;
    bool outerEdge_ = false;
    bool autoHide_ = false;
    bool minimizeToStrip_ = false;
    bool dragMerge_ = true;
    bool avoid_ = true;
    bool arrange_ = true, adjust_ = true, live_ = true;
    float inPace_ = 1, outPace_ = 1;
    bool reserve_ = true;
    bool closeButton_ = true;
    bool scrollWrap_ = true;
    bool notFullscreen_ = true;
    BarEdge barEdge_ = BarEdge::Bottom;
    std::wstring displayMode_ = L"all";
    std::wstring desktopDisplay_;
    std::vector<std::wstring> excluded_ = DefaultStageExcluded();
    std::unordered_map<std::wstring, StageDisplaySavedState> savedByDisplay_;
    std::optional<StageDisplaySavedState> legacyState_;
    std::wstring savedJson_;
    bool suppressSave_ = false;
    struct DeferredSync {
        std::vector<DisplayInfo> displays;
        bool refresh = false;
    };
    std::optional<DeferredSync> deferredSync_;
    UINT_PTR deferredTimer_ = 0;
};

} // namespace wuyou
