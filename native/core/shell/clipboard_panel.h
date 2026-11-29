// The dock's clipboard button: a glass panel of the most recent text snippets. Click one to put it
// back on the clipboard and paste it into the window in front; a cross clears the whole history.
#pragma once

#include "ui/surface.h"

#include <windows.h>

#include <cstddef>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace atrium {

class ClipboardHistory;

class ClipboardPanel {
public:
    ClipboardPanel(HINSTANCE instance, ClipboardHistory& history);
    ~ClipboardPanel();

    ClipboardPanel(const ClipboardPanel&) = delete;
    ClipboardPanel& operator=(const ClipboardPanel&) = delete;

    void Open(RECT anchor, RECT bar);
    void Close();
    bool Visible() const { return surface_.Visible(); }
    void SetRadius(float dip) { radius_ = dip; surface_.SetRadius(dip); }
    void SetBarHeight(float dip) { barH_ = dip; }
    void Refresh();

private:
    struct Hit {
        D2D1_RECT_F rect;
        std::wstring id;
    };
    void Paint(Canvas& c);
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    std::wstring HitAt(POINT pt) const;
    void Activate(const std::wstring& id);
    void Place();
    float Hover(Canvas& c, const std::wstring& id, bool on);
    D2D1_SIZE_F Size() const;

    static constexpr float kW = 340;
    static constexpr float kRowH = 42, kTop = 12, kHeaderH = 30, kGap = 10;

    Surface surface_;
    ClipboardHistory& history_;
    std::vector<std::wstring> entries_;
    std::vector<Hit> hits_;
    std::wstring hover_, pressed_;
    std::unordered_map<std::wstring, float> hoverAnim_;
    float radius_ = 16, barH_ = 48;
    bool tracking_ = false;
    RECT anchor_{}, bar_{};
    HWND previous_ = nullptr; // the window in front before the panel opened; gets the paste back
};

} // namespace atrium
