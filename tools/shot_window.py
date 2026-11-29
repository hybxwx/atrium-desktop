""" [CUSTOM] Screenshots one window, found by title fragment or by owning process.

    python shot_window.py <title-fragment> <output.png>
    python shot_window.py --pid <pid> <output.png>
"""
import ctypes
import sys
from ctypes import wintypes

from PIL import ImageGrab

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()

EnumWindowsProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)


def owner_pid(hwnd):
    pid = wintypes.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value


def find(fragment):
    found = []

    def callback(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        length = user32.GetWindowTextLengthW(hwnd)
        if length == 0:
            return True
        buffer = ctypes.create_unicode_buffer(length + 1)
        user32.GetWindowTextW(hwnd, buffer, length + 1)
        if fragment in buffer.value:
            found.append(hwnd)
        return True

    user32.EnumWindows(EnumWindowsProc(callback), 0)
    return found[0] if found else None


def find_by_pid(pid):
    found = []

    def callback(hwnd, _):
        if user32.IsWindowVisible(hwnd) and owner_pid(hwnd) == pid:
            found.append(hwnd)
        return True

    user32.EnumWindows(EnumWindowsProc(callback), 0)
    # The largest visible window of the process is the one worth looking at.
    best = None
    best_area = 0
    for hwnd in found:
        rect = wintypes.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        area = (rect.right - rect.left) * (rect.bottom - rect.top)
        if area > best_area:
            best_area = area
            best = hwnd
    return best


def main():
    args = sys.argv[1:]
    if args and args[0] == "--pid":
        hwnd = find_by_pid(int(args[1]))
        output = args[2]
    else:
        hwnd = find(args[0])
        output = args[1]
    if not hwnd:
        print("window not found")
        return 1

    rect = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    box = (rect.left, rect.top, rect.right, rect.bottom)
    image = ImageGrab.grab(bbox=box, all_screens=True)
    image.save(output)
    print("saved", output, box, image.size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
