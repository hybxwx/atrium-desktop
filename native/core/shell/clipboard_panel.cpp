#include "shell/clipboard_panel.h"

#include "shell/clipboard_history.h"
#include "localization.h"

#include <windowsx.h>

#include <algorithm>
#include <cstdlib>

namespace atrium {

namespace {
D2D1_COLOR_F WithAlpha(D2D1_COLOR_F c, float a) { return D2D1::ColorF(c.r, c.g, c.b, c.a * a); }
} // namespace

ClipboardPanel::ClipboardPanel(HINSTANCE instance, ClipboardHistory& history)
    : surface_(instance, L"Atrium Clipboard", true), history_(history)
{
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    surface_.onDismiss = [this] { Close(); };
}

ClipboardPanel::~ClipboardPanel() = default;

void ClipboardPanel::Refresh()
{
    entries_ = history_.Entries();
    surface_.Invalidate();
}

void ClipboardPanel::Open(RECT anchor, RECT bar)
{
    previous_ = GetForegroundWindow();
    anchor_ = anchor;
    bar_ = bar;
    hover_.clear();
    pressed_.clear();
    Refresh();
    Place();
}

void ClipboardPanel::Close()
{
    if (surface_.Visible())
        surface_.Hide();
}

void ClipboardPanel::Place()
{
    RECT r = PopupRect(bar_, Size(), PopupAlign::Right);
    if (surface_.Visible())
        surface_.Move(r);
    else
        surface_.Show(r, true, PopupOrigin(bar_, r, anchor_));
}

D2D1_SIZE_F ClipboardPanel::Size() const
{
    const float rows = float(std::min<size_t>(10, entries_.size()));
    const float h = kTop + kHeaderH + kGap + std::max<float>(rows * kRowH, 44) + kTop;
    return D2D1::SizeF(kW, h);
}

float ClipboardPanel::Hover(Canvas& c, const std::wstring& id, bool on)
{
    float& v = hoverAnim_[id];
    const float before = v;
    static constexpr float kStep = 0.18f;
    v = on ? std::min(1.f, v + kStep) : std::max(0.f, v - kStep);
    if (v != before)
        c.Continue();
    return v;
}

void ClipboardPanel::Paint(Canvas& c)
{
    const Theme& t = c.theme;
    hits_.clear();
    const RECT rr = surface_.Rect();
    const float winH = float(rr.bottom - rr.top) / c.scale;
    D2D1_RECT_F card = D2D1::RectF(0, 0, kW, winH);
    if (c.panel)
        c.Fill(card, radius_, t.panel);
    surface_.SetShapes({ShapeDip{card, radius_}});

    const float headerY = kTop;
    c.Text(Tr(L"Clipboard"), D2D1::RectF(16, headerY, kW - 70, headerY + kHeaderH), 15, t.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
    // Clear button (top right).
    D2D1_RECT_F clear = D2D1::RectF(kW - 58, headerY + 2, kW - 16, headerY + kHeaderH - 2);
    const float ch = Hover(c, L"clear", hover_ == L"clear" || pressed_ == L"clear");
    c.Fill(clear, 8, WithAlpha(t.hover, std::max(0.5f, ch)));
    c.Glyph(L"\uE74D", clear, 13, t.text); // delete
    hits_.push_back({clear, L"clear"});

    const float listTop = kTop + kHeaderH + kGap;
    if (entries_.empty()) {
        c.Text(Tr(L"Nothing copied yet"), D2D1::RectF(16, listTop, kW - 16, listTop + 44), 13, t.subtext, DWRITE_FONT_WEIGHT_NORMAL, 1);
        return;
    }
    for (size_t i = 0; i < entries_.size(); ++i) {
        const float y = listTop + float(i) * kRowH;
        D2D1_RECT_F row = D2D1::RectF(10, y, kW - 10, y + kRowH - 4);
        const std::wstring id = L"entry:" + std::to_wstring(i);
        const float hv = Hover(c, id, hover_ == id || pressed_ == id);
        if (hv > 0.001f)
            c.Fill(row, 10, WithAlpha(t.hover, hv));
        // One line, ellipsised by the canvas width.
        std::wstring shown = entries_[i];
        std::erase(shown, L'\r');
        const size_t nl = shown.find(L'\n');
        if (nl != std::wstring::npos) {
            shown = shown.substr(0, nl);
            if (!shown.empty() && shown.back() == L' ')
                shown.pop_back();
            shown += L" ...";
        }
        c.Text(shown, D2D1::RectF(22, y + 4, row.right - 14, y + kRowH - 8), 13, t.text, DWRITE_FONT_WEIGHT_NORMAL, 1);
        hits_.push_back({row, id});
    }
}

std::wstring ClipboardPanel::HitAt(POINT pt) const
{
    const float s = surface_.Scale(), x = float(pt.x) / s, y = float(pt.y) / s;
    for (const auto& h : hits_)
        if (x >= h.rect.left && x < h.rect.right && y >= h.rect.top && y < h.rect.bottom)
            return h.id;
    return {};
}

void ClipboardPanel::Activate(const std::wstring& id)
{
    if (id == L"clear") {
        history_.Clear();
        Refresh();
        return;
    }
    if (!id.starts_with(L"entry:"))
        return;
    const size_t index = size_t(std::wcstoul(id.c_str() + 6, nullptr, 10));
    Close(); // let the window in front take the paste
    if (previous_ && IsWindow(previous_)) {
        SetForegroundWindow(previous_);
        AllowSetForegroundWindow(ASFW_ANY);
    }
    history_.Paste(index);
    previous_ = nullptr;
}

bool ClipboardPanel::Message(UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    (void)result;
    const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && surface_.Visible())
            Close();
        return false;
    case WM_MOUSEMOVE: {
        if (!tracking_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, surface_.Hwnd(), 0};
            tracking_ = TrackMouseEvent(&tme) != FALSE;
        }
        const std::wstring h = HitAt(pt);
        if (h != hover_) {
            hover_ = h;
            surface_.Invalidate();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        hover_.clear();
        pressed_.clear();
        surface_.Invalidate();
        return true;
    case WM_LBUTTONDOWN:
        pressed_ = HitAt(pt);
        surface_.Invalidate();
        return true;
    case WM_LBUTTONUP: {
        const std::wstring h = HitAt(pt);
        const bool same = !h.empty() && h == pressed_;
        pressed_.clear();
        surface_.Invalidate();
        if (same)
            Activate(h);
        return true;
    }
    default:
        return false;
    }
}

} // namespace atrium
