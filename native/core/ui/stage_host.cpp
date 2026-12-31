#include "ui/stage_host.h"

#include "log.h"
#include "shell/window_snap.h"

#include <algorithm>
#include <utility>

namespace wuyou {

namespace {

StageHost* g_stageHost = nullptr;

std::wstring HostStatePath()
{
    std::wstring path = SettingsPath();
    return path.substr(0, path.find_last_of(L'\\')) + L"\\stage.json";
}

void CALLBACK OnStageWinEvent(HWINEVENTHOOK, DWORD event, HWND h, LONG object, LONG, DWORD, DWORD)
{
    if (object != OBJID_WINDOW || !h || !g_stageHost)
        return;
    if (event == EVENT_SYSTEM_MINIMIZESTART)
        g_stageHost->OnMinimized(h);
    else
        g_stageHost->OnMoveSize(h, event == EVENT_SYSTEM_MOVESIZESTART);
}

void CALLBACK OnDeferredSyncTimer(HWND, UINT, UINT_PTR id, DWORD)
{
    KillTimer(nullptr, id);
    if (g_stageHost)
        g_stageHost->RunDeferredSync();
}

} // namespace

StageHost::StageHost(HINSTANCE instance, TaskModel& tasks) : instance_(instance), tasks_(tasks)
{
    g_stageHost = this;
    window_snap::UndoLeftover();
    LoadFromDisk();
}

StageHost::~StageHost()
{
    if (g_stageHost == this)
        g_stageHost = nullptr;
    if (deferredTimer_)
        KillTimer(nullptr, deferredTimer_);
    if (minimizeHook_)
        UnhookWinEvent(minimizeHook_);
    if (moveHook_)
        UnhookWinEvent(moveHook_);
}

int StageHost::OwnerStageForMinimize(HWND window, HMONITOR monitor) const
{
    if (!Active() || !window)
        return -1;
    std::vector<StageMinimizeCandidate> candidates;
    candidates.reserve(stages_.size());
    for (const auto& stage : stages_)
        candidates.push_back(stage->MinimizeCandidate(window));
    return SelectStageMinimizeOwner(candidates, monitor);
}

void StageHost::OnMinimized(HWND window)
{
    if (!Active())
        return;
    const StageManager::BusyScope busy;
    if (dockedDown && GetPropW(window, detail::kDockedMark))
        dockedDown(window);
    const HMONITOR mon = WindowDisplayMonitor(window);
    const int owner = OwnerStageForMinimize(window, mon);
    for (const auto& stage : stages_)
        if (mon && stage->Monitor() != mon)
            stage->ReleaseWindow(window);
    if (owner >= 0)
        stages_[static_cast<size_t>(owner)]->Minimized(window);
}

void StageHost::OnMoveSize(HWND window, bool start)
{
    if (!Active())
        return;
    window_snap::Drag(window, start);
    const StageManager::BusyScope busy;
    if (dragged && dragged(window, start)) { // docked at the edge: no stage's any more
        for (const auto& stage : stages_)
            stage->LetGo(window);
        return;
    }
    bool merged = false;
    for (const auto& stage : stages_)
        merged |= stage->MoveSize(window, start);
    if (start || merged || stages_.size() <= 1 || !IsWindow(window) || !IsWindowVisible(window) || IsIconic(window))
        return;
    if (const HMONITOR mon = WindowDisplayMonitor(window)) {
        for (const auto& stage : stages_)
            if (stage->Monitor() != mon)
                stage->ReleaseWindow(window);
        if (auto it = std::ranges::find_if(stages_, [mon](const auto& s) { return s->Monitor() == mon; }); it != stages_.end())
            (*it)->Update(tasks_.Snapshot(true));
    }
}

void StageHost::SyncHooks()
{
    const bool wantMin = Active() && minimizeToStrip_;
    const bool wantMove = Active() && (dragged || dragMerge_ || (arrange_ && adjust_) || stages_.size() > 1);
    if (wantMin && !minimizeHook_) {
        g_stageHost = this;
        minimizeHook_ = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZESTART, nullptr, OnStageWinEvent, 0, 0,
                                        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    } else if (!wantMin && minimizeHook_) {
        UnhookWinEvent(minimizeHook_);
        minimizeHook_ = nullptr;
    }
    if (wantMove && !moveHook_) {
        g_stageHost = this;
        moveHook_ = SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, nullptr, OnStageWinEvent, 0, 0,
                                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    } else if (!wantMove && moveHook_) {
        UnhookWinEvent(moveHook_);
        moveHook_ = nullptr;
    }
}

void StageHost::LoadFromDisk()
{
    const std::wstring text = ReadTextFile(HostStatePath());
    StageHostSavedState parsed;
    if (!ParseStageHostStateJson(text, parsed))
        return;
    savedJson_ = text;
    savedByDisplay_ = std::move(parsed.byDisplay);
    legacyState_ = std::move(parsed.legacy);
}

void StageHost::SaveToDisk()
{
    for (const auto& stage : stages_) {
        const std::wstring& id = stage->DisplayId();
        if (id.empty())
            continue;
        StageDisplaySavedState state = stage->ExportState();
        if (state.Empty())
            savedByDisplay_.erase(id);
        else
            savedByDisplay_[id] = std::move(state);
    }
    const std::wstring path = HostStatePath();
    if (!SaveStageState(SerializeStageHostStateJson(savedByDisplay_), savedJson_, [&](const std::wstring& text) { return WriteTextFile(path, text); }))
        Log(L"stage: could not write %s", path.c_str());
}

void StageHost::ApplyParamsToStage(StageManager& stage, bool onRight) const
{
    stage.SetOnRight(onRight);
    stage.SetBarEdge(barEdge_);
    stage.SetAutoHide(autoHide_);
    stage.SetReserve(reserve_);
    stage.SetMinimizeToStrip(minimizeToStrip_);
    stage.SetDragMerge(dragMerge_);
    stage.SetExcluded(excluded_);
    stage.SetCloseButton(closeButton_);
    stage.SetScrollWrap(scrollWrap_);
    stage.SetNotFullscreen(notFullscreen_);
    stage.SetAvoid(avoid_);
    stage.SetArrange(arrange_);
    stage.SetAdjust(adjust_);
    stage.SetLive(live_);
    stage.dockedAway = dockedAway;
    stage.SetPace(inPace_, outPace_);
}

void StageHost::ConfigureStage(StageManager& stage, const StageDisplayTarget& target, HMONITOR legacyMonitor)
{
    stage.onCoverSoon = [this](HMONITOR monitor) {
        if (onCoverSoon)
            onCoverSoon(monitor);
    };
    stage.underBars = [this] { return underBars ? underBars() : HWND_TOPMOST; };
    stage.freeArea = [this](HMONITOR monitor) { return freeArea ? freeArea(monitor) : RECT{}; };
    stage.bringDown = [this](HWND window, std::function<void()> minimize) { bringDown ? bringDown(window, std::move(minimize)) : minimize(); };
    stage.keptElsewhere = [this](HWND window, ULONGLONG than, SIZE& full) { return keptElsewhere ? keptElsewhere(window, than, full) : nullptr; };
    stage.docking = [this](HWND window) { return docking && docking(window); };
    stage.onStateChanged = [this] {
        if (!suppressSave_)
            SaveToDisk();
    };
    stage.onWindowClaimed = [this, owner = &stage](HWND window) {
        for (const auto& other : stages_)
            if (other.get() != owner)
                other->ReleaseWindow(window);
    };
    if (auto it = savedByDisplay_.find(target.id); it != savedByDisplay_.end()) {
        stage.LoadState(it->second);
        savedByDisplay_.erase(it);
    } else if (legacyState_ && (displayMode_ == L"desktop" || target.monitor == legacyMonitor)) {
        stage.LoadState(*legacyState_);
        legacyState_.reset();
    }
    stage.SetMonitor(target.monitor);
    ApplyParamsToStage(stage, target.onRight);
    stage.SetSuspended(suspended_);
    stage.SetEnabled(enabled_);
}

void StageHost::RetireStages(std::vector<std::unique_ptr<StageManager>>& retired)
{
    if (retired.empty())
        return;
    const bool prevSuppress = suppressSave_;
    suppressSave_ = true;
    for (const auto& stage : retired) {
        savedByDisplay_.erase(stage->DisplayId());
        stage->RestoreAll();
        stage->SignalSnapshotStop();
    }
    for (const auto& stage : retired)
        static_cast<void>(stage->WaitSnapshotStop(300));
    retired.clear();
    suppressSave_ = prevSuppress;
    SaveToDisk();
}

void StageHost::ApplySettings(const Settings& s, const std::vector<DisplayInfo>& displays, bool suspended)
{
    displayMode_ = s.stageDisplayMode;
    desktopDisplay_ = s.desktopDisplay;
    onRight_ = s.stageOnRight;
    outerEdge_ = s.stageOuterEdge;
    autoHide_ = s.stageAutoHide;
    minimizeToStrip_ = s.stageMinimize;
    dragMerge_ = s.stageDragMerge;
    avoid_ = s.stageAvoid;
    arrange_ = s.stageArrange;
    adjust_ = s.stageAdjust;
    live_ = s.stageLive;
    inPace_ = motion::SpeedPace(s.stageInSpeed);
    outPace_ = motion::SpeedPace(s.stageOutSpeed);
    reserve_ = s.stageReserve;
    closeButton_ = s.stageCloseButton;
    scrollWrap_ = s.stageScrollWrap;
    notFullscreen_ = s.stageNotFullscreen;
    excluded_ = s.stageExcluded;
    const bool enabledChanged = !applied_ || (s.stageManager != enabled_);
    applied_ = true;
    enabled_ = s.stageManager;
    suspended_ = suspended;
    SyncHooks();
    window_snap::Hold(Active());
    if (suspended_) {
        const StageManager::BusyScope busy;
        for (const auto& stage : stages_) {
            ApplyParamsToStage(*stage, stage->OnRight());
            stage->SetSuspended(true);
            stage->SetEnabled(enabled_);
        }
        if (!enabled_ && enabledChanged) {
            savedByDisplay_.clear();
            legacyState_.reset();
            SaveToDisk();
        }
        return;
    }
    SyncDisplays(displays, false);
    if (!enabled_ && enabledChanged) {
        savedByDisplay_.clear();
        legacyState_.reset();
        SaveToDisk();
    }
}

void StageHost::SyncDisplays(const std::vector<DisplayInfo>& displays, bool refresh)
{
    if (suspended_)
        return;
    if (StageManager::BusyScope::Any()) { // a stage's call is on the stack: its stage must outlive it
        deferredSync_ = DeferredSync{displays, refresh || (deferredSync_ && deferredSync_->refresh)};
        if (!deferredTimer_)
            deferredTimer_ = SetTimer(nullptr, 0, 0, OnDeferredSyncTimer);
        return;
    }
    const StageManager::BusyScope busy;
    const std::vector<StageDisplayTarget> targets = ResolveStageDisplayTargets(displays, displayMode_, desktopDisplay_, onRight_, outerEdge_);
    const HMONITOR legacyMonitor = ResolveDisplay(displays, desktopDisplay_);
    // stages_ stays whole until the swap below: SetMonitor and a new stage's setup pump messages, and a
    // minimize seen meanwhile (OwnsMinimize, from the genie's hook) walks it.
    std::vector<StageManager*> order; // the stages in the targets' order, kept or created
    std::vector<std::unique_ptr<StageManager>> created;
    order.reserve(targets.size());
    bool topologyChanged = false;

    for (const StageDisplayTarget& target : targets) {
        auto found = std::ranges::find_if(stages_, [&](const auto& s) { return s->DisplayId() == target.id; });
        if (found != stages_.end()) {
            StageManager& existing = **found;
            ApplyParamsToStage(existing, target.onRight);
            existing.SetMonitor(target.monitor, refresh);
            existing.SetEnabled(enabled_);
            existing.SetSuspended(false);
            order.push_back(&existing);
        } else {
            auto stage = std::make_unique<StageManager>(instance_, tasks_, target.id);
            ConfigureStage(*stage, target, legacyMonitor);
            order.push_back(stage.get());
            created.push_back(std::move(stage));
            topologyChanged = true;
        }
    }
    std::vector<std::unique_ptr<StageManager>> next;
    std::vector<std::unique_ptr<StageManager>> retired;
    next.reserve(order.size());
    for (StageManager* stage : order) {
        auto own = [stage](const auto& s) { return s.get() == stage; };
        if (auto kept = std::ranges::find_if(stages_, own); kept != stages_.end())
            next.push_back(std::move(*kept));
        else
            next.push_back(std::move(*std::ranges::find_if(created, own)));
    }
    for (auto& old : stages_) {
        if (old) {
            retired.push_back(std::move(old));
            topologyChanged = true;
        }
    }
    stages_ = std::move(next);
    RetireStages(retired);
    SyncHooks();
    if (topologyChanged && enabled_)
        Log(L"stage: managing %zu display(s) (%s)", stages_.size(), displayMode_.c_str());
}

void StageHost::RunDeferredSync()
{
    deferredTimer_ = 0;
    if (!deferredSync_)
        return;
    const DeferredSync sync = std::move(*deferredSync_);
    deferredSync_.reset();
    SyncDisplays(sync.displays, sync.refresh);
}

void StageHost::SetBarEdge(BarEdge edge)
{
    barEdge_ = edge;
    const StageManager::BusyScope busy;
    for (const auto& stage : stages_)
        stage->SetBarEdge(edge);
}

void StageHost::OnTaskbarCreated()
{
    for (const auto& stage : stages_)
        stage->OnTaskbarCreated();
}

bool StageHost::OwnsMinimize(HWND window) const { return OwnerStageForMinimize(window, WindowDisplayMonitor(window)) >= 0; }

bool StageHost::CoverMinimize(HWND window, std::function<void()> release)
{
    const int owner = OwnerStageForMinimize(window, WindowDisplayMonitor(window));
    return owner >= 0 && stages_[static_cast<size_t>(owner)]->CoverMinimize(window, std::move(release));
}

bool StageHost::CoverZoom(HWND window, std::function<void()> release, bool guess)
{
    if (GetPropW(window, detail::kDockedMark)) {
        StageManager* stage = StageAt(window);
        return stage && stage->CoverZoom(window, std::move(release), guess);
    }
    const int owner = OwnerStageForMinimize(window, WindowDisplayMonitor(window));
    return owner >= 0 && stages_[static_cast<size_t>(owner)]->CoverZoom(window, std::move(release), guess);
}

void StageHost::LiveSoon(HWND window)
{
    const int owner = GetPropW(window, detail::kDockedMark) ? -1 : OwnerStageForMinimize(window, WindowDisplayMonitor(window));
    if (StageManager* stage = owner >= 0 ? stages_[static_cast<size_t>(owner)].get() : GetPropW(window, detail::kDockedMark) ? StageAt(window) : nullptr)
        stage->LiveSoon(window);
}

bool StageHost::ToSide(HWND window, const RECT& half)
{
    return std::ranges::any_of(stages_, [&](const auto& stage) { return stage->ToSide(window, half); });
}

bool StageHost::Grow(HWND window, const RECT& to)
{
    return std::ranges::any_of(stages_, [&](const auto& stage) { return stage->Grow(window, to); });
}

bool StageHost::ToDesktop(std::vector<HWND>& open)
{
    bool any = false;
    for (const auto& stage : stages_)
        any |= stage->ToDesktop(open);
    return any;
}

bool StageHost::FromDesktop()
{
    bool any = false;
    for (const auto& stage : stages_)
        any |= stage->FromDesktop();
    return any;
}

StageManager* StageHost::StageAt(HWND window) const
{
    const HMONITOR monitor = Active() ? WindowDisplayMonitor(window) : nullptr;
    const auto it = std::ranges::find_if(stages_, [monitor](const auto& s) { return monitor && s->Monitor() == monitor; });
    return it != stages_.end() ? it->get() : nullptr;
}

bool StageHost::SlideAway(HWND window, const RECT& docked, const RECT& away, std::function<void()>& release)
{
    StageManager* stage = StageAt(window);
    return stage && stage->SlideAway(window, docked, away, release);
}

RECT StageHost::StopAway(HWND window)
{
    for (const auto& stage : stages_)
        if (stage->Sliding(window))
            return stage->StopAway(window);
    return RECT{};
}

bool StageHost::Sliding(HWND window) const
{
    return std::ranges::any_of(stages_, [&](const auto& stage) { return stage->Sliding(window); });
}

bool StageHost::Welcome(HWND window, POINT at)
{
    bool any = false;
    for (const auto& stage : stages_)
        any |= stage->Welcome(window, at);
    return any;
}

void StageHost::Join(HWND window, POINT at)
{
    if (StageManager* stage = StageAt(window))
        stage->Join(window, at);
}

bool StageHost::SlideGone(HWND window, const RECT& from, const RECT& docked, const RECT& away)
{
    const HMONITOR monitor = MonitorFromRect(&from, MONITOR_DEFAULTTONEAREST);
    return Active() && std::ranges::any_of(stages_, [&](const auto& s) { return s->Monitor() == monitor && s->SlideGone(window, from, docked, away); });
}

void StageHost::PictureDocked(HWND window)
{
    if (StageManager* stage = StageAt(window))
        stage->PictureDocked(window);
}

bool StageHost::CoverRefit(const std::function<void()>& release)
{
    if (!Active())
        return false;
    const auto waiting = std::make_shared<int>(0); // the last one covered lets the bars go
    for (const auto& stage : stages_) {
        ++*waiting;
        if (!stage->CoverRefit([waiting, release] {
                if (--*waiting == 0)
                    release();
            }))
            --*waiting;
    }
    return *waiting > 0;
}

namespace {

// Asked of every stage; the last one lets Windows know.
void OnEach(const auto& stages, const std::function<void()>& release, const auto& ask)
{
    const auto waiting = std::make_shared<size_t>(stages.size() + 1);
    const auto one = [waiting, release] {
        if (--*waiting == 0)
            release();
    };
    for (const auto& stage : stages)
        ask(*stage, one);
    one();
}

} // namespace

void StageHost::RefitAhead(const std::function<void()>& release)
{
    OnEach(stages_, release, [](StageManager& stage, const auto& one) { stage.RefitAhead(one); });
}

void StageHost::AreaAfter(const std::function<void()>& release)
{
    OnEach(stages_, release, [](StageManager& stage, const auto& one) { stage.AreaAfter(one); });
}

void StageHost::ZoomedAhead()
{
    for (const auto& stage : stages_)
        stage->ZoomedAhead();
}

bool StageHost::OnTheWay() const
{
    return std::ranges::any_of(stages_, [](const auto& stage) { return stage->OnTheWay(); });
}

void StageHost::AreaSoon()
{
    for (const auto& stage : stages_)
        stage->AreaSoon();
}

void StageHost::Refit()
{
    for (const auto& stage : stages_)
        stage->Refit(true);
}

void StageHost::PrimeCover(HWND window)
{
    if (!Active())
        return;
    const int owner = OwnerStageForMinimize(window, WindowDisplayMonitor(window));
    for (size_t i = 0; i < stages_.size(); ++i)
        stages_[i]->PrimeCover(static_cast<int>(i) == owner ? window : nullptr);
}

std::shared_ptr<const WindowPicture> StageHost::KeptPicture(HWND window) const
{
    for (const auto& stage : stages_)
        if (auto picture = stage->KeptPicture(window))
            return picture;
    return nullptr;
}

bool StageHost::BringBack(HWND window)
{
    const int owner = OwnerStageForMinimize(window, WindowDisplayMonitor(window));
    return owner >= 0 && stages_[static_cast<size_t>(owner)]->BringBack(window);
}

RECT StageHost::Release(HWND window)
{
    const StageManager::BusyScope busy;
    RECT own{};
    for (const auto& stage : stages_) {
        if (IsRectEmpty(&own))
            own = stage->OwnPlace(window);
        stage->ReleaseWindow(window);
    }
    return own;
}

void StageHost::Update(const std::vector<TaskItem>& items)
{
    if (!Active())
        return;
    const StageManager::BusyScope busy;
    for (const auto& stage : stages_)
        stage->Update(items);
}

void StageHost::OpenInCurrentGroup(const std::wstring& app, const std::function<void()>& launch, HMONITOR targetMonitor)
{
    if (!Active() || app.empty() || Excluded(app))
        return;
    const StageManager::BusyScope busy;
    StageManager* picked = nullptr;
    if (targetMonitor) {
        for (const auto& stage : stages_) {
            if (stage->Monitor() == targetMonitor) {
                picked = stage.get();
                break;
            }
        }
    }
    if (!picked && !stages_.empty())
        picked = stages_.front().get();
    if (picked)
        picked->OpenInCurrentGroup(app, launch);
    else if (launch)
        launch();
    else
        tasks_.Launch(app);
}

void StageHost::ToggleGroup()
{
    HWND front = GetForegroundWindow();
    if (!Active() || !front)
        return;
    const HMONITOR monitor = WindowDisplayMonitor(front);
    for (const auto& stage : stages_)
        if (stage->Monitor() == monitor) {
            stage->ToggleGroup(front);
            return;
        }
}

int StageHost::StageSideOnMonitor(HMONITOR monitor) const
{
    if (!Active() || !monitor)
        return 0;
    for (const auto& stage : stages_)
        if (stage->Monitor() == monitor)
            return stage->Reserved() ? 0 : stage->OnRight() ? 1 : -1;
    return 0;
}

bool StageHost::StripOnRight(HMONITOR monitor) const
{
    const auto it = std::ranges::find_if(stages_, [monitor](const auto& s) { return s->Monitor() == monitor; });
    return Active() && it != stages_.end() ? (*it)->OnRight() : onRight_;
}

void StageHost::RestoreAll()
{
    window_snap::Hold(false);
    const StageManager::BusyScope busy;
    suppressSave_ = true;
    for (const auto& stage : stages_)
        stage->RestoreAll();
    suppressSave_ = false;
    savedByDisplay_.clear();
    legacyState_.reset();
    SaveToDisk();
}

void StageHost::SignalSnapshotStop()
{
    for (const auto& stage : stages_)
        stage->SignalSnapshotStop();
}

bool StageHost::WaitSnapshotStop(DWORD timeoutMs) const
{
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    return std::ranges::all_of(stages_, [deadline](const std::unique_ptr<StageManager>& stage) {
        const ULONGLONG now = GetTickCount64();
        const DWORD rem = now < deadline ? static_cast<DWORD>(deadline - now) : 0;
        return stage->WaitSnapshotStop(rem);
    });
}

} // namespace wuyou
