""" [CUSTOM] Scrolls a window down and screenshots it, so a page below the fold can be looked at.

    python scroll_shot.py --pid <pid> <output.png> [notches]
"""
import ctypes
import sys
import time
from ctypes import wintypes

from PIL import ImageGrab

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()

EnumWindowsProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
MOUSEEVENTF_WHEEL = 0x0800
WHEEL_DELTA = 120


def find_by_pid(pid):
    found = []

    def callback(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            own = wintypes.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(own))
            if own.value == pid:
                found.append(hwnd)
        return True

    user32.EnumWindows(EnumWindowsProc(callback), 0)
    best, best_area = None, 0
    for hwnd in found:
        rect = wintypes.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        area = (rect.right - rect.left) * (rect.bottom - rect.top)
        if area > best_area:
            best_area, best = area, hwnd
    return best


def main():
    print("argv:", sys.argv)
    args = sys.argv[1:]
    if args and args[0] == "--pid":
        pid = int(args[1])
        output = args[2]
        notches = int(args[3]) if len(args) > 3 else 15
    else:
        pid = int(args[0])
        output = args[1]
        notches = int(args[2]) if len(args) > 2 else 15

    hwnd = find_by_pid(pid)
    if not hwnd:
        print("window not found")
        return 1

    rect = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    x = (rect.left + rect.right) // 2
    y = (rect.top + rect.bottom) // 2
    user32.SetCursorPos(x, y)
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.5)

    for _ in range(notches):
        user32.mouse_event(MOUSEEVENTF_WHEEL, 0, 0, -WHEEL_DELTA * 3, 0)
        time.sleep(0.08)
    time.sleep(1.2)

    image = ImageGrab.grab(bbox=(rect.left, rect.top, rect.right, rect.bottom), all_screens=True)
    image.save(output)
    print("saved", output, image.size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
