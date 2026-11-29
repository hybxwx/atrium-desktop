#include "shell/clipboard_history.h"

#include "log.h"
#include "settings.h"

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>

namespace json = winrt::Windows::Data::Json;

namespace atrium {

namespace {

constexpr const wchar_t* kClass = L"AtriumClipboardHistory";
constexpr size_t kMaxChars = 20000; // keep the file small: a pasted novel is enough

std::wstring Path() { return DataDirectory() + L"\\clipboard.json"; }

// Escapes are handled by the JSON writer; this only reads.
std::wstring ReadJsonString(const json::JsonObject& o, const wchar_t* key)
{
    if (!o.HasKey(key) || o.GetNamedValue(key).ValueType() != json::JsonValueType::String)
        return {};
    return std::wstring(o.GetNamedString(key));
}

} // namespace

bool SetClipboardText(const std::wstring& text)
{
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (OpenClipboard(nullptr)) {
            BOOL ok = EmptyClipboard();
            if (ok && !text.empty()) {
                const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
                if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                    if (wchar_t* p = static_cast<wchar_t*>(GlobalLock(mem))) {
                        memcpy(p, text.c_str(), bytes);
                        GlobalUnlock(mem);
                        if (SetClipboardData(CF_UNICODETEXT, mem))
                            mem = nullptr; // the system owns it now
                        else
                            ok = FALSE;
                    } else {
                        ok = FALSE;
                    }
                    if (mem)
                        GlobalFree(mem);
                } else {
                    ok = FALSE;
                }
            }
            CloseClipboard();
            if (ok)
                return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    return false;
}

ClipboardHistory::ClipboardHistory(HINSTANCE instance) : instance_(instance)
{
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance_;
    wc.lpszClassName = kClass;
    RegisterClassW(&wc);
    hwnd_ = CreateWindowExW(0, kClass, L"Atrium Clipboard", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance_, this);
    Load();
    if (hwnd_)
        AddClipboardFormatListener(hwnd_);
}

ClipboardHistory::~ClipboardHistory()
{
    if (hwnd_) {
        RemoveClipboardFormatListener(hwnd_);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    UnregisterClassW(kClass, instance_);
}

LRESULT CALLBACK ClipboardHistory::WndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<ClipboardHistory*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && msg == WM_CLIPBOARDUPDATE) {
        self->OnClipboardUpdate();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

void ClipboardHistory::SetLimit(int n)
{
    n = std::clamp(n, 1, 50);
    if (n == limit_)
        return;
    limit_ = n;
    while (int(entries_.size()) > limit_)
        entries_.pop_back();
    Save();
}

void ClipboardHistory::OnClipboardUpdate()
{
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT))
        return;
    std::wstring text;
    if (!OpenClipboard(nullptr))
        return;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(data))) {
            text.assign(p);
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    if (!text.empty())
        Add(text);
}

void ClipboardHistory::Add(const std::wstring& text)
{
    if (text.size() > kMaxChars)
        return;
    // Our own Paste writes the clipboard too; do not record the entry we just restored twice.
    if (!entries_.empty() && entries_.front() == text)
        return;
    std::erase(entries_, text); // move a repeated snippet to the front
    entries_.push_front(text);
    while (int(entries_.size()) > limit_)
        entries_.pop_back();
    Save();
    if (onChanged)
        onChanged();
}

std::vector<std::wstring> ClipboardHistory::Entries() const
{
    return {entries_.begin(), entries_.end()};
}

size_t ClipboardHistory::Count() const { return entries_.size(); }
bool ClipboardHistory::Empty() const { return entries_.empty(); }

bool ClipboardHistory::Paste(size_t index)
{
    if (index >= entries_.size())
        return false;
    const std::wstring text = entries_[index];
    if (!SetClipboardText(text))
        return false;
    // Send Ctrl+V to the window in front. The caller hides its own panel first.
    HWND fg = GetForegroundWindow();
    if (fg && GetWindowThreadProcessId(fg, nullptr) != GetCurrentThreadId()) {
        INPUT inputs[4]{};
        inputs[0].type = inputs[1].type = inputs[2].type = inputs[3].type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = VK_CONTROL;
        inputs[1].ki.wVk = 'V';
        inputs[2].ki.wVk = 'V'; inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
        inputs[3].ki.wVk = VK_CONTROL; inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, inputs, sizeof(INPUT));
    }
    return true;
}

void ClipboardHistory::Clear()
{
    entries_.clear();
    Save();
    if (onChanged)
        onChanged();
}

void ClipboardHistory::Save() const
{
    try {
        json::JsonArray arr;
        for (const std::wstring& s : entries_)
            arr.Append(json::JsonValue::CreateStringValue(s));
        json::JsonObject root;
        root.Insert(L"version", json::JsonValue::CreateNumberValue(1));
        root.Insert(L"entries", arr);
        // A private file: write through a temp then replace so a crash never leaves it half-written.
        const std::wstring path = Path(), tmp = path + L".tmp";
        (void)WriteTextFile(tmp, std::wstring(root.Stringify()));
        (void)MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    } catch (...) {
        Log(L"clipboard: could not save history");
    }
}

void ClipboardHistory::Load()
{
    try {
        const std::wstring path = Path();
        const std::wstring text = ReadTextFile(path);
        if (text.empty())
            return;
        json::JsonObject root = json::JsonObject::Parse(text);
        if (root.HasKey(L"entries") && root.GetNamedValue(L"entries").ValueType() == json::JsonValueType::Array) {
            auto arr = root.GetNamedArray(L"entries");
            for (uint32_t i = 0; i < arr.Size() && int(entries_.size()) < limit_; ++i) {
                const auto v = arr.GetAt(i);
                if (v.ValueType() == json::JsonValueType::String) {
                    std::wstring s(v.GetString());
                    if (!s.empty() && s.size() <= kMaxChars && std::ranges::find(entries_, s) == entries_.end())
                        entries_.push_back(std::move(s));
                }
            }
        }
    } catch (...) {
        Log(L"clipboard: could not read history");
    }
}

} // namespace atrium
