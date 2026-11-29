""" [CUSTOM] Right-clicks a point and screenshots the screen, so a context menu can be looked at.

    python right_click_shot.py <x> <y> <output.png>
"""
import ctypes
import sys
import time

from PIL import ImageGrab

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()

MOUSEEVENTF_RIGHTDOWN = 0x0008
MOUSEEVENTF_RIGHTUP = 0x0010


def main():
    x, y, output = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
    user32.SetCursorPos(x, y)
    time.sleep(0.4)
    user32.mouse_event(MOUSEEVENTF_RIGHTDOWN, 0, 0, 0, 0)
    time.sleep(0.06)
    user32.mouse_event(MOUSEEVENTF_RIGHTUP, 0, 0, 0, 0)
    time.sleep(1.4)

    image = ImageGrab.grab(all_screens=True)
    image.save(output)
    print("saved", output, image.size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
