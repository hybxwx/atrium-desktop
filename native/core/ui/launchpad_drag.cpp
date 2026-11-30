// Launchpad's arranging & folder management: cross-page drag, drag-to-merge folders, drag out of
// custom folders, inline folder rename, and remove/restore (shell/launchpad_order.h).
#include "ui/launchpad.h"

#include "clock.h"
#include "localization.h"
#include "log.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <initializer_list>
#include <unordered_map>

namespace atrium {

namespace {

constexpr float kEdge = 40;      // DIP from the sheet's side where a lifted app turns the page
constexpr UINT kEdgeMs = 450;    // ... after waiting there this long
constexpr double kRestMs = 120;  // rest before neighbours slide aside
constexpr float kGlideRate = 16; // the tiles' approach to their places, per second
constexpr float kLiftScale = 1.12f;

void EraseFolderApp(LaunchpadLayout& layout, std::wstring_view folderId, std::wstring_view appId)
{
    for (size_t fi = 0; fi < layout.folders.size(); ++fi) {
        if (layout.folders[fi].id != folderId)
            continue;
        std::erase(layout.folders[fi].apps, appId);
        if (layout.folders[fi].apps.size() == 1) {
            const std::wstring survivor = layout.folders[fi].apps.front();
            auto at = std::ranges::find(layout.order, folderId);
            if (at != layout.order.end())
                *at = survivor;
            else
                layout.order.push_back(survivor);
            layout.folders.erase(layout.folders.begin() + ptrdiff_t(fi));
        } else if (layout.folders[fi].apps.empty()) {
            std::erase(layout.order, folderId);
            layout.folders.erase(layout.folders.begin() + ptrdiff_t(fi));
        }
        return;
    }
}

void CommitMerge(LaunchpadLayout& layout, const std::wstring& movedId, const std::wstring& targetId, bool targetIsCustomFolder, std::wstring& openedFolderId)
{
    std::erase(layout.order, movedId);
    for (LaunchpadFolder& f : layout.folders) {
        if (f.id == targetId && targetIsCustomFolder) {
            if (std::ranges::find(f.apps, movedId) == f.apps.end())
                f.apps.push_back(movedId);
            openedFolderId = f.id;
            return;
        }
    }
    LaunchpadFolder created{layout.NewFolderId(), Tr(L"New folder"), {targetId, movedId}};
    openedFolderId = created.id;
    layout.folders.push_back(std::move(created));
    auto at = std::ranges::find(layout.order, targetId);
    if (at != layout.order.end())
        *at = openedFolderId;
    else
        layout.order.push_back(openedFolderId);
}

} // namespace

void Launchpad::ApplyOrder()
{
    if (layout_.order.empty())
        return;
    std::unordered_map<std::wstring, size_t> rank;
    for (size_t i = 0; i < layout_.order.size(); ++i)
        rank.try_emplace(layout_.order[i], i);
    // Those the user placed, as placed; new ones after them, as they came.
    std::ranges::stable_sort(tiles_, {}, [&](const CatalogApp& a) {
        const auto it = rank.find(a.id);
        return it == rank.end() ? layout_.order.size() : it->second;
    });
}

std::vector<int> Launchpad::DragOrder() const
{
    const auto* folder = dragInFolder_ ? FolderApps(dragFolderId_) : nullptr;
    const std::vector<CatalogApp>& source = folder ? *folder : tiles_;
    const bool sameList = dragInFolder_ == liftedFromFolder_;
    const int n = int(source.size());
    const int itemCount = std::max(0, n - (sameList && lifted_ >= 0 && lifted_ < n ? 1 : 0));
    std::vector<int> out;
    out.reserve(size_t(itemCount) + 1);
    for (int i = 0; i < n; ++i)
        if (!sameList || i != lifted_)
            out.push_back(i);
    const int hole = std::clamp(dragInsert_, 0, int(out.size()));
    out.insert(out.begin() + hole, -1);
    return out;
}

void Launchpad::Lift()
{
    const auto& source = Shown();
    if (!down_ || dragging_ || pressed_ < 0 || !Arranging() || pressed_ >= int(source.size()))
        return;
    lifted_ = pressed_;
    liftedFromFolder_ = dragInFolder_ = IsCustomFolder(openFolder_);
    dragFolderId_ = openFolder_;
    liftedApp_ = source[size_t(lifted_)];
    liftedId_ = liftedApp_.id;
    dragInsert_ = lifted_;
    dragPendingSlot_ = mergeTarget_ = -1;
    dragEdge_ = 0;
    pressed_ = hover_ = -1;
    POINT p{};
    GetCursorPos(&p);
    p = surface_.ScreenToContent(p);
    liftAt_ = D2D1::Point2F(float(p.x) / surface_.Scale(), float(p.y) / surface_.Scale());
    SetTimer(surface_.Hwnd(), kDragTimer, 50, nullptr);
    surface_.Invalidate();
}

void Launchpad::MoveLifted(POINT pt)
{
    const float s = surface_.Scale();
    liftAt_ = D2D1::Point2F(float(pt.x) / s, float(pt.y) / s);
    UpdateDragTarget();
    surface_.Invalidate();
}

void Launchpad::UpdateDragTarget()
{
    const double now = ClockMs();
    if (dragInFolder_) {
        const float gridRight = grid_.gridLeft + float(grid_.cols) * grid_.cellW;
        const float gridBottom = grid_.gridTop + float(grid_.rows) * grid_.cellH;
        const bool out = liftAt_.x < grid_.gridLeft - 24 || liftAt_.x > gridRight + 24 || liftAt_.y < grid_.gridTop - 24 || liftAt_.y > gridBottom + 24;
        if (out) {
            dragInFolder_ = false;
            openFolder_.clear();
            auto it = std::ranges::find(tiles_, dragFolderId_, &CatalogApp::id);
            const int idx = it != tiles_.end() ? int(it - tiles_.begin()) : int(tiles_.size()) - 1;
            page_ = std::clamp(idx / std::max(1, grid_.perPage), 0, std::max(0, Pages() - 1));
            pageShown_ = float(page_);
            pageSpeed_ = 0;
            dragInsert_ = int(tiles_.size());
            dragPendingSlot_ = mergeTarget_ = -1;
            dragEdge_ = 0;
        }
    }
    const std::vector<int> order = DragOrder();
    const int itemCount = std::max(0, int(order.size()) - 1);
    const int col = std::clamp(int(std::floor((liftAt_.x - grid_.gridLeft) / grid_.cellW)), 0, grid_.cols - 1);
    const int row = std::clamp(int(std::floor((liftAt_.y - grid_.gridTop) / grid_.cellH)), 0, grid_.rows - 1);
    const int slot = page_ * grid_.perPage + row * grid_.cols + col;
    const float cx = grid_.gridLeft + float(col) * grid_.cellW + grid_.cellW * 0.5f;
    const float cy = grid_.gridTop + float(row) * grid_.cellH + grid_.cellH * 0.5f;
    const bool overIcon = std::fabs(liftAt_.x - cx) < grid_.iconDip * 0.55f && std::fabs(liftAt_.y - cy) < grid_.iconDip * 0.75f;
    const int occupant = slot >= 0 && slot < int(order.size()) ? order[size_t(slot)] : -1;
    const bool carriesFolder = FolderApps(liftedId_) != nullptr;
    const bool targetBuiltIn =
        occupant >= 0 && !dragInFolder_ && (tiles_[size_t(occupant)].id == kFolderId || tiles_[size_t(occupant)].id == kMicrosoftFolderId);
    const bool canMerge = !dragInFolder_ && !carriesFolder && overIcon && occupant >= 0 && !targetBuiltIn;
    mergeTarget_ = canMerge ? occupant : -1;
    if (canMerge) {
        dragPendingSlot_ = -1;
    } else {
        const int target = std::min(std::max(0, slot), itemCount);
        if (target == dragInsert_) {
            dragPendingSlot_ = -1;
        } else if (target != dragPendingSlot_) {
            dragPendingSlot_ = target;
            dragPendingMs_ = now;
        }
    }
    const float leftEdge = std::max(kEdge, grid_.gridLeft - 4.f);
    const float rightEdge = std::min(w_ - kEdge, grid_.gridLeft + float(grid_.cols) * grid_.cellW + 4.f);
    const int edge = liftAt_.x < leftEdge ? -1 : liftAt_.x > rightEdge ? 1 : 0;
    if (edge != dragEdge_) {
        dragEdge_ = edge;
        dragEdgeMs_ = now;
    }
}

void Launchpad::DragTick()
{
    if (lifted_ < 0)
        return;
    const double now = ClockMs();
    bool changed = false;
    if (dragPendingSlot_ >= 0 && now - dragPendingMs_ >= kRestMs) {
        dragInsert_ = dragPendingSlot_;
        dragPendingSlot_ = -1;
        changed = true;
    }
    if (dragEdge_ != 0 && now - dragEdgeMs_ >= kEdgeMs) {
        dragEdgeMs_ = now;
        const int next = std::clamp(page_ + dragEdge_, 0, Pages() - 1);
        if (next != page_) {
            SetPage(next);
            UpdateDragTarget();
            changed = true;
        }
    }
    if (changed)
        surface_.Invalidate();
}

void Launchpad::DropLifted()
{
    KillTimer(surface_.Hwnd(), kDragTimer);
    if (lifted_ < 0)
        return;
    const std::vector<int> order = DragOrder();
    const int mergeIdx = mergeTarget_;
    const bool inFolder = dragInFolder_, fromFolder = liftedFromFolder_;
    const std::wstring movedId = liftedId_, folderId = dragFolderId_;
    const D2D1_POINT_2F dropAt{liftAt_.x - grid_.cellW / 2 + float(page_) * w_, liftAt_.y - grid_.cellH / 2};
    lifted_ = -1;
    liftedFromFolder_ = dragInFolder_ = false;
    mergeTarget_ = dragPendingSlot_ = -1;
    dragEdge_ = 0;

    if (mergeIdx >= 0 && mergeIdx < int(tiles_.size())) {
        const std::wstring targetId = tiles_[size_t(mergeIdx)].id;
        const bool targetIsFolder = IsCustomFolder(targetId);
        if (layout_.order.empty())
            for (const CatalogApp& a : tiles_)
                layout_.order.push_back(a.id);
        if (fromFolder)
            EraseFolderApp(layout_, folderId, movedId);
        std::wstring createdOrTarget;
        CommitMerge(layout_, movedId, targetId, targetIsFolder, createdOrTarget);
        layout_.Clamp();
        SaveLaunchpadLayout(layout_);
        Split();
        if (!targetIsFolder && !createdOrTarget.empty()) {
            // [CUSTOM] Stay on this page after grouping two apps. Diving straight into the new
            // folder was the single most annoying bit: the user just wanted the two together.
            // The folder lands in place; double-click to open it, F2 / the toolbar to rename.
            tilePos_[createdOrTarget] = dropAt;
        }
        Log(L"launchpad: merged %s into %s", movedId.c_str(), createdOrTarget.c_str());
    } else if (inFolder) {
        for (LaunchpadFolder& f : layout_.folders) {
            if (f.id != folderId)
                continue;
            const auto* cur = FolderApps(folderId);
            if (!cur)
                break;
            std::vector<std::wstring> next;
            next.reserve(order.size());
            for (int idx : order)
                next.push_back(idx < 0 ? movedId : (*cur)[size_t(idx)].id);
            f.apps = std::move(next);
            break;
        }
        SaveLaunchpadLayout(layout_);
        Split();
        tilePos_[movedId] = dropAt;
    } else {
        std::vector<std::wstring> nextOrder;
        nextOrder.reserve(order.size());
        // [CUSTOM] Edit mode: move every selected tile together as one block.
        std::vector<std::wstring> moving;
        if (editMode_ && selected_.size() > 1) {
            for (int s : selected_)
                if (s >= 0 && size_t(s) < tiles_.size() && !IsCustomFolder(tiles_[size_t(s)].id) &&
                    tiles_[size_t(s)].id != kFolderId && tiles_[size_t(s)].id != kMicrosoftFolderId &&
                    std::ranges::find(moving, tiles_[size_t(s)].id) == moving.end())
                    moving.push_back(tiles_[size_t(s)].id);
        }
        if (moving.empty())
            moving.push_back(movedId);
        for (int idx : order) {
            if (idx < 0) {
                for (const std::wstring& id : moving)
                    nextOrder.push_back(id);
                continue;
            }
            const std::wstring& id = tiles_[size_t(idx)].id;
            if (std::ranges::find(moving, id) == moving.end())
                nextOrder.push_back(id);
        }
        if (fromFolder)
            EraseFolderApp(layout_, folderId, movedId);
        layout_.order = std::move(nextOrder);
        layout_.Clamp();
        SaveLaunchpadLayout(layout_);
        Split();
        tilePos_[movedId] = dropAt;
        Log(L"launchpad: arranged (%zu root tiles)", layout_.order.size());
    }
    if (stale_) {
        stale_ = false;
        Refresh();
    } else {
        UpdatePageTargets(true);
        surface_.Invalidate();
    }
}

void Launchpad::HideApp(const CatalogApp& app)
{
    if (Hidden(app.id))
        return;
    if (layout_.order.empty())
        for (const CatalogApp& t : tiles_)
            layout_.order.push_back(t.id);
    if (IsCustomFolder(openFolder_))
        EraseFolderApp(layout_, openFolder_, app.id);
    std::erase(layout_.order, app.id);
    layout_.hidden.push_back(app.id);
    layout_.Clamp();
    SaveLaunchpadLayout(layout_);
    Split();
    if (!openFolder_.empty() && (!FolderApps(openFolder_) || FolderApps(openFolder_)->empty()))
        openFolder_.clear();
    if (!query_.empty())
        Filter();
    page_ = std::clamp(page_, 0, Pages() - 1);
    pageShown_ = float(page_);
    UpdatePageTargets(true);
    surface_.Invalidate();
    Log(L"launchpad: %s removed", app.name.c_str());
}

void Launchpad::RestoreApp(const std::wstring& id)
{
    std::erase(layout_.hidden, id);
    layout_.Clamp();
    SaveLaunchpadLayout(layout_);
    Split();
    if (!query_.empty())
        Filter();
    UpdatePageTargets(true);
    surface_.Invalidate();
    Log(L"launchpad: restored %s", id.c_str());
}

void Launchpad::RestoreAllHidden()
{
    if (layout_.hidden.empty())
        return;
    layout_.hidden.clear();
    SaveLaunchpadLayout(layout_);
    Split();
    if (!query_.empty())
        Filter();
    UpdatePageTargets(true);
    surface_.Invalidate();
    Log(L"launchpad: restored all removed apps");
}

void Launchpad::RemoveAppFromFolder(const std::wstring& folderId, const std::wstring& appId)
{
    if (!IsCustomFolder(folderId))
        return;
    if (layout_.order.empty())
        for (const CatalogApp& t : tiles_)
            layout_.order.push_back(t.id);
    EraseFolderApp(layout_, folderId, appId);
    auto at = std::ranges::find(layout_.order, folderId);
    if (at != layout_.order.end())
        layout_.order.insert(at + 1, appId);
    else if (std::ranges::find(layout_.order, appId) == layout_.order.end())
        layout_.order.push_back(appId);
    layout_.Clamp();
    SaveLaunchpadLayout(layout_);
    Split();
    if (!FolderApps(folderId) || FolderApps(folderId)->empty())
        openFolder_.clear();
    page_ = std::clamp(page_, 0, Pages() - 1);
    pageShown_ = float(page_);
    UpdatePageTargets(true);
    surface_.Invalidate();
}

void Launchpad::UngroupFolder(const std::wstring& folderId)
{
    if (!IsCustomFolder(folderId))
        return;
    if (layout_.order.empty())
        for (const CatalogApp& t : tiles_)
            layout_.order.push_back(t.id);
    std::vector<std::wstring> freed;
    for (size_t i = 0; i < layout_.folders.size(); ++i) {
        if (layout_.folders[i].id != folderId)
            continue;
        freed = std::move(layout_.folders[i].apps);
        layout_.folders.erase(layout_.folders.begin() + ptrdiff_t(i));
        break;
    }
    auto at = std::ranges::find(layout_.order, folderId);
    if (at != layout_.order.end()) {
        at = layout_.order.erase(at);
        layout_.order.insert(at, freed.begin(), freed.end());
    } else {
        layout_.order.insert(layout_.order.end(), freed.begin(), freed.end());
    }
    if (openFolder_ == folderId)
        openFolder_.clear(), namingFolder_ = false;
    layout_.Clamp();
    SaveLaunchpadLayout(layout_);
    Split();
    page_ = std::clamp(page_, 0, Pages() - 1);
    pageShown_ = float(page_);
    UpdatePageTargets(true);
    surface_.Invalidate();
    Log(L"launchpad: folder %s ungrouped", folderId.c_str());
}

void Launchpad::StartFolderNaming()
{
    if (!IsCustomFolder(openFolder_) || !query_.empty())
        return;
    namingFolder_ = true;
    searchFocused_ = false;
    nameDraft_ = FolderTitle(openFolder_);
    composition_.clear();
    if (const UINT blink = GetCaretBlinkTime(); blink != INFINITE)
        SetTimer(surface_.Hwnd(), kCaretTimer, std::max(1u, blink), nullptr);
    PlaceIme();
    surface_.Invalidate();
}

void Launchpad::FinishFolderNaming(bool commit)
{
    if (!namingFolder_)
        return;
    namingFolder_ = false;
    composition_.clear();
    if (commit && IsCustomFolder(openFolder_)) {
        const size_t a = nameDraft_.find_first_not_of(L" \t\r\n");
        const size_t b = nameDraft_.find_last_not_of(L" \t\r\n");
        const std::wstring clean = a == std::wstring::npos ? std::wstring{} : nameDraft_.substr(a, b - a + 1);
        for (LaunchpadFolder& f : layout_.folders)
            if (f.id == openFolder_) {
                f.name = clean;
                break;
            }
        SaveLaunchpadLayout(layout_);
        Split();
    }
    nameDraft_.clear();
    surface_.Invalidate();
}

// The tile's place on the sheet glides to its cell's; drawn where it is now on this page.
D2D1_RECT_F Launchpad::Glide(const std::wstring& id, D2D1_RECT_F cell, int page, float dx)
{
    const D2D1_POINT_2F goal = D2D1::Point2F(cell.left + float(page) * w_, cell.top);
    auto [it, added] = tilePos_.try_emplace(id, goal);
    D2D1_POINT_2F& p = it->second;
    if (!added && (std::abs(p.x - goal.x) > 0.3f || std::abs(p.y - goal.y) > 0.3f)) {
        p.x = motion::Approach(p.x, goal.x, glideMs_, kGlideRate);
        p.y = motion::Approach(p.y, goal.y, glideMs_, kGlideRate);
        gliding_ = true;
    } else {
        p = goal;
    }
    const float x = p.x - float(page) * w_ + dx;
    return D2D1::RectF(x, p.y, x + (cell.right - cell.left), p.y + (cell.bottom - cell.top));
}

// [CUSTOM] ---- Apple-like editing: multi-select and app categories ----

void Launchpad::ClearSelection()
{
    selected_.clear();
    surface_.Invalidate();
}

void Launchpad::ToggleSelection(int index)
{
    if (index < 0 || size_t(index) >= Shown().size())
        return;
    auto it = selected_.find(index);
    if (it != selected_.end())
        selected_.erase(it);
    else
        selected_.insert(index);
    sel_ = index;
}

void Launchpad::ToggleEdit()
{
    editMode_ = !editMode_;
    if (!editMode_)
        selected_.clear();
    surface_.Invalidate();
}

// Group apps that share a leading word (e.g. every "SOLIDWORKS ..." tile) into folders. Only
// plain tiles are considered: existing folders and the built-in groups are left alone. Folders
// with a single member are not created — there must be at least two to be worth grouping.
namespace {

// [CUSTOM] Five preset app categories plus a catch-all "Other", so every icon ends up in a
// category. Each rule has a stable folder id (so re-running is idempotent), a localisation key,
// and keywords matched against the app's display name and its exe's file name (never the whole
// path or AUMID). The first matching rule wins: put the more specific ones first. Generic words
// that match unrelated apps ("player", "microsoft", "netease", "word") are deliberately absent.
struct ClassifyRule {
    const wchar_t* folderId; // stable id, e.g. L"folder:cat-game"
    const wchar_t* label;    // literal, safe to pass to Tr() (which may return the pointer itself)
    std::initializer_list<const wchar_t*> words;
};
// A word matches only on a token boundary: start/end, a non-alphanumeric neighbour, or either side
// of a CJK character (Chinese has no word separators). This stops "word" hitting unrelated names.
bool WordMatches(const std::wstring& hay, const std::wstring& word)
{
    if (word.empty())
        return false;
    for (size_t at = hay.find(word); at != std::wstring::npos; at = hay.find(word, at + 1)) {
        const wchar_t before = at ? hay[at - 1] : 0;
        const wchar_t after = at + word.size() < hay.size() ? hay[at + word.size()] : 0;
        const bool cjkBefore = before > 0x7f, cjkAfter = after > 0x7f;
        if (!std::iswalnum(before) && !std::iswalnum(after))
            return true;
        if (cjkBefore || cjkAfter)
            return true;
    }
    return false;
}
// The exe's file name is the most reliable signal: display names can be generic ("Composer") and
// AUMIDs/paths contain arbitrary directories that match keywords by accident.
std::wstring TargetFileName(const std::wstring& target)
{
    const size_t slash = target.find_last_of(L"\\/");
    return slash == std::wstring::npos ? target : target.substr(slash + 1);
}
const ClassifyRule kClassifyRules[] = {
    // Games: launchers and known game exe names. "game" was dropped as a bare word: it swept in
    // every tool with "game" in its install folder. The MuMu/LDPlayer emulators belong here too.
    {L"folder:cat-game", L"Games", {
        L"steam", L"epic", L"wegame", L"battle.net", L"blizzard", L"riot", L"origin", L"ubisoft",
        L"xbox", L"playstation", L"nintendo", L"\u6e38\u620f", L"\u6e38\u620f\u5e73\u53f0", L"\u6e38\u620f\u4e2d\u5fc3",
        L"dnplayer", L"dnmulti", L"ldplayer", L"ldmulti", L"mumu", L"game cheats manager",
        L"minecraft", L"roblox", L"league of legends", L"dota", L"counter-strike", L"overwatch", L"valorant",
        L"gta", L"pubg", L"fortnite", L"assassin", L"call of duty", L"battlefield", L"cyberpunk",
        L"\u82f1\u96c4\u8054\u76df", L"\u738b\u8005\u5149\u8363", L"\u539f\u795e", L"\u6211\u7684\u4e16\u754c",
        L"\u7a7f\u8d8a\u706b\u7ebf", L"\u5730\u4e0b\u57ce\u4e0e\u52c7\u8005", L"\u9b54\u517d", L"\u7089\u77f3", L"\u66b4\u96ea",
        L"\u5e7b\u65b9", L"\u4f5c\u6218\u5ba4", L"\u4e09\u56fd",
    }},
    // Video: exact products. "player" is deliberately NOT a keyword: it matched SOLIDWORKS
    // Composer's composerplayer.exe and every "setup player" installer.
    {L"folder:cat-video", L"Videos", {
        L"vlc", L"potplayer", L"mpv", L"kodi", L"plex", L"emby", L"netflix", L"youtube", L"bilibili",
        L"iqiyi", L"youku", L"mgtv", L"\u64ad\u653e\u5668", L"\u89c6\u9891", L"\u5f71\u89c6", L"\u7535\u5f71",
        L"\u7231\u5947\u827a", L"\u4f18\u9177", L"\u817e\u8baf\u89c6\u9891", L"\u8292\u679c", L"\u5494\u54e9\u54e9\u54e9",
        L"\u6f2b\u7535\u89c6", L"\u5c0f\u7535\u89c6", L"\u7206\u98ce", L"\u5feb\u624b", L"douyin", L"tiktok",
        L"kuaishou", L"kwai", L"capcut", L"\u526a\u6620", L"\u5fc5\u524d", L"clipchamp",
    }},
    // Music: "netease" removed (it swept in NetEase's MuMu emulator); cloudmusic.exe is precise.
    {L"folder:cat-music", L"Music", {
        L"spotify", L"itunes", L"music", L"cloudmusic", L"qqmusic", L"kugou", L"kuwo", L"foobar",
        L"musicbee", L"soundcloud", L"\u97f3\u4e50", L"\u7f51\u6613\u4e91", L"\u9177\u72ac",
        L"\u9177\u6211", L"qq\u97f3\u4e50", L"\u5168\u6c11k\u6b4c", L"\u5531\u5427", L"\u6b4c\u53f0", L"\u963f\u91cc\u6b4c\u4e50",
    }},
    {L"folder:cat-fun", L"Entertainment", {
        L"weibo", L"xiaohongshu", L"discord", L"telegram", L"twitter", L"facebook", L"instagram",
        L"twitch", L"wechat", L"weixin", L"\u5fae\u4fe1", L"\u5fae\u535a", L"\u5c0f\u7ea2\u4e66",
        L"\u6296\u97f3", L"\u8d34\u5427", L"\u76f4\u64ad", L"\u6597\u9c7c", L"\u864e\u7259", L"\u5a31\u4e50",
        L"\u7d20\u6750", L"\u52a8\u6f2b", L"\u5c0f\u8bf4", L"\u9605\u8bfb",
    }},
    // Office: real productivity + browsers. "microsoft"/"word"/"tools" removed — they dragged in
    // SQL Server, SOLIDWORKS, Kaspersky and every generic utility.
    {L"folder:cat-office", L"Office", {
        L"office", L"excel", L"powerpoint", L"outlook", L"onedrive", L"teams", L"wps",
        L"photoshop", L"illustrator", L"acrobat", L"notepad", L"pdf",
        L"zoom", L"dingtalk", L"feishu", L"chrome", L"firefox", L"msedge", L"brave", L"opera",
        L"\u529e\u516c", L"\u9489\u9489", L"\u98de\u4e66", L"\u817e\u8baf\u4f1a\u8bae", L"\u4f01\u4e1a\u5fae\u4fe1",
        L"\u6d4f\u89c8\u5668", L"\u6587\u5b57", L"\u8868\u683c", L"\u6f14\u793a", L"\u7b14\u8bb0",
        L"quark", L"\u5938\u514b", L"deepseek", L"\u5343\u95ee", L"workbuddy", L"kprometheus",
    }},
    // [CUSTOM] Utilities: system tools, downloaders, monitors, launchers. Matched by exe/name so
    // they no longer pile up in "Other". Runs after Office so real productivity keeps priority.
    {L"folder:cat-tools", L"Tools", {
        L"7z", L"7-zip", L"rtss", L"rivatuner", L"overlayhost", L"memreduct", L"mem reduct",
        L"wise", L"care 365", L"corepin", L"liteosd", L"xsengine", L"pavise", L"zcode", L"z-code",
        L"marvis", L"i4", L"i4tools", L"aisi", L"\u7231\u601d", L"thunder", L"\u8fc5\u96f7",
        L"misterdownload", L"download manager", L"\u4e0b\u8f7d\u5668", L"\u56fe\u5427", L"toolbox",
        L"taskbar", L"\u4efb\u52a1\u680f", L"powertoys", L" Everything", L"everything",
    }},
};
// Suites: one product installed as many small components (SOLIDWORKS Composer, Inspection,
// SQL Server tools, Kaspersky helpers...). They belong together in ONE folder named after the
// suite, never scattered by feature and never mixed with unrelated apps. Suite rules run BEFORE
// the feature rules and are matched against the full install path — a component's exe name says
// nothing about its suite, but its folder does.
const ClassifyRule kSuiteRules[] = {
    {L"folder:suite-solidworks", L"SOLIDWORKS", {L"solidworks"}},
    {L"folder:suite-autocad", L"AutoCAD", {L"autocad", L"autodesk", L"\u6e2d\u8bba"}},
    {L"folder:suite-sqlserver", L"SQL Server", {L"microsoft sql server", L"sql server"}},
    {L"folder:suite-kaspersky", L"Kaspersky", {L"kaspersky"}},
    {L"folder:suite-adobe", L"Adobe", {L"adobe"}},
    {L"folder:suite-nvidia", L"NVIDIA", {L"nvidia corporation"}},
};
const std::wstring kOtherFolderId = L"folder:cat-other";

std::wstring LowerCopy(std::wstring s)
{
    for (wchar_t& ch : s)
        ch = std::towlower(ch);
    return s;
}

bool IsCategoryFolder(std::wstring_view id) { return id.starts_with(L"folder:cat-") || id.starts_with(L"folder:suite-"); }

} // namespace

void Launchpad::ClassifyByPrefix()
{
    if (!openFolder_.empty())
        ShowFolder({}); // classify works on the root sheet
    if (!query_.empty()) {
        query_.clear();
        Filter();
    }

    // Only user-installed apps take part: Windows' own and Microsoft's built-in groups stay as
    // they are. Every other launchable, non-hidden app is placed into exactly one category.
    std::vector<const CatalogApp*> pool;
    for (const CatalogApp& a : apps_)
        if (!Hidden(a.id) && !a.system && !a.microsoft && AppCatalog::IsLaunchable(a))
            pool.push_back(&a);

    // Lower-case the keywords once, not for every app × word.
    auto lowerRules = [](const ClassifyRule& rule) {
        std::vector<std::wstring> lower;
        for (const wchar_t* word : rule.words)
            lower.push_back(LowerCopy(word));
        return lower;
    };
    std::vector<std::vector<std::wstring>> suiteWords, featureWords;
    for (const ClassifyRule& rule : kSuiteRules) suiteWords.push_back(lowerRules(rule));
    for (const ClassifyRule& rule : kClassifyRules) featureWords.push_back(lowerRules(rule));

    // Decide the folder for each app. Suites FIRST: a SOLIDWORKS/SQL/Kaspersky component goes into
    // its product's own folder no matter what its exe is called, so the whole suite stays together.
    // Only apps without a suite go through the feature rules; anything left goes to "Other".
    std::map<std::wstring, std::vector<std::wstring>> wanted;
    for (const ClassifyRule& rule : kSuiteRules) wanted[rule.folderId];
    for (const ClassifyRule& rule : kClassifyRules) wanted[rule.folderId];
    wanted[kOtherFolderId];
    for (const CatalogApp* a : pool) {
        const std::wstring nameExe = LowerCopy(a->name + L" " + TargetFileName(a->target));
        const std::wstring fullPath = LowerCopy(a->target + L" " + a->name + L" " + a->id);
        std::wstring dest = kOtherFolderId;
        bool placed = false;
        // Suites match on the full path (the install folder names the product).
        for (size_t s = 0; s < std::size(kSuiteRules) && !placed; ++s)
            for (const std::wstring& word : suiteWords[s])
                if (WordMatches(fullPath, word)) { dest = kSuiteRules[s].folderId; placed = true; break; }
        // Features match on display name + exe file name only; paths caused false hits before.
        if (!placed)
            for (size_t r = 0; r < std::size(kClassifyRules) && !placed; ++r)
                for (const std::wstring& word : featureWords[r])
                    if (WordMatches(nameExe, word)) { dest = kClassifyRules[r].folderId; placed = true; break; }
        Log(L"launchpad: %s -> %s", a->name.c_str(), dest.c_str());
        wanted[dest].push_back(a->id);
    }

    // Take every participating app out of ALL folders first, so re-running never duplicates an
    // app and manual regrouping is replaced by the chosen categories.
    for (const CatalogApp* a : pool)
        for (LaunchpadFolder& f : layout_.folders)
            std::erase(f.apps, a->id);

    // Add each app to its category folder, creating the folder when it is not there yet (even a
    // single app is worth a folder, so the categories always show up).
    auto place = [&](const std::wstring& folderId, const wchar_t* label, const std::vector<std::wstring>& ids) {
        if (ids.empty())
            return;
        auto it = std::ranges::find(layout_.folders, folderId, &LaunchpadFolder::id);
        if (it == layout_.folders.end()) {
            layout_.folders.push_back(LaunchpadFolder{folderId, Tr(label), ids});
            layout_.order.push_back(folderId);
        } else {
            it->apps.insert(it->apps.end(), ids.begin(), ids.end());
        }
    };
    for (const ClassifyRule& rule : kSuiteRules)
        place(rule.folderId, rule.label, wanted[rule.folderId]);
    for (const ClassifyRule& rule : kClassifyRules)
        place(rule.folderId, rule.label, wanted[rule.folderId]);
    place(kOtherFolderId, L"Other", wanted[kOtherFolderId]);
    // A grouped app no longer has its own tile: drop its id from the root order so launchpad.json
    // does not accumulate stale entries that skew ordering on later saves.
    for (const CatalogApp* a : pool)
        std::erase(layout_.order, a->id);

    layout_.Clamp();
    // Drop order entries of folders that Clamp() removed (now empty).
    std::erase_if(layout_.order, [&](const std::wstring& id) {
        return IsCategoryFolder(id) && std::ranges::find(layout_.folders, id, &LaunchpadFolder::id) == layout_.folders.end();
    });
    SaveLaunchpadLayout(layout_);
    Split();
    // [CUSTOM] The folders were rebuilt: a previously selected category may no longer exist.
    // Reset to "All apps" so the sidebar and the right pane stay in sync (no stale selection).
    openFolder_.clear();
    editMode_ = false;
    selected_.clear();
    page_ = 0;
    pageShown_ = 0;
    pageSpeed_ = 0;
    surface_.Invalidate();
}

// [CUSTOM] Jump the grid to the first app under a letter (the A-Z strip on the right).
void Launchpad::JumpToLetter(wchar_t letter)
{
    const auto& apps = Shown();
    for (size_t i = 0; i < apps.size(); ++i)
        if (AppIndexLetter(apps[i]) == letter) {
            SetPage(int(i / size_t(std::max(1, grid_.perPage))));
            return;
        }
}

void Launchpad::AutoClassify()
{
    ClassifyByPrefix();
}

void Launchpad::PaintLifted(Canvas& c, const Theme& t)
{
    if (lifted_ < 0 || !Arranging())
        return;
    const float w = grid_.cellW, h = grid_.cellH;
    const D2D1_RECT_F cell = D2D1::RectF(liftAt_.x - w / 2, liftAt_.y - h / 2, liftAt_.x + w / 2, liftAt_.y + h / 2);
    c.BeginGroup(0.92f, kLiftScale, liftAt_.x, liftAt_.y);
    PaintTile(c, t, liftedApp_, -1, cell);
    c.EndGroup();
    tilePos_.erase(liftedId_);
}

} // namespace atrium
