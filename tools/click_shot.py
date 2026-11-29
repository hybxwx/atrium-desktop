""" [CUSTOM] Clicks a point and screenshots the screen, so a control can be pressed without a mouse.

    python click_shot.py <x> <y> <output.png> [wait-seconds]
"""
import ctypes
import sys
import time

from PIL import ImageGrab

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()

MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004


def main():
    x, y, output = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
    wait = float(sys.argv[4]) if len(sys.argv) > 4 else 2.0

    user32.SetCursorPos(x, y)
    time.sleep(0.4)
    user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
    time.sleep(0.06)
    user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
    time.sleep(wait)

    image = ImageGrab.grab(all_screens=True)
    image.save(output)
    print("saved", output, image.size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
