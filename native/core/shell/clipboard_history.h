// Clipboard history: a hidden window listens for WM_CLIPBOARDUPDATE and keeps the last N
// plain-text snippets in memory and in %LOCALAPPDATA%\Atrium\clipboard.json. The dock's clipboard
// button opens a panel over them; picking one puts it back on the clipboard and pastes it into
// whatever window was in front. The history is local and never leaves the machine.
#pragma once

#include <windows.h>

#include <cstddef>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace atrium {

class ClipboardHistory {
public:
    explicit ClipboardHistory(HINSTANCE instance);
    ~ClipboardHistory();

    ClipboardHistory(const ClipboardHistory&) = delete;
    ClipboardHistory& operator=(const ClipboardHistory&) = delete;

    void SetLimit(int n);
    int Limit() const { return limit_; }
    // The newest entry is first.
    std::vector<std::wstring> Entries() const;
    size_t Count() const;
    bool Empty() const;

    // Put entry `index` back on the clipboard and paste it into the window in front. Returns false
    // when there is no such entry or the clipboard could not be opened.
    bool Paste(size_t index);
    void Clear();

    // The history changed (a new snippet, or a clear): the open panel refreshes.
    std::function<void()> onChanged;

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
    void OnClipboardUpdate();
    void Add(const std::wstring& text);
    void Save() const;
    void Load();

    HWND hwnd_ = nullptr;
    HINSTANCE instance_ = nullptr;
    int limit_ = 10;
    std::deque<std::wstring> entries_;
};

// Writes text to the clipboard (empty clears it). Retries briefly because another app may hold it.
bool SetClipboardText(const std::wstring& text);

} // namespace atrium
