""" [CUSTOM] Sends files and folders to the Recycle Bin through the shell itself.

The .NET helpers for this need runtime code compilation, which the sandbox does not allow, so the
shell API is called directly instead: SHFileOperationW with FOF_ALLOWUNDO puts the entry in the
Recycle Bin, where it can still be brought back, instead of deleting it for good.

    python recycle.py <path> [<path> ...]
"""
import ctypes
import os
import sys
from ctypes import wintypes

FO_DELETE = 0x0003
FOF_SILENT = 0x0004
FOF_NOCONFIRMATION = 0x0010
FOF_ALLOWUNDO = 0x0040
FOF_NOERRORUI = 0x0400


class SHFILEOPSTRUCTW(ctypes.Structure):
    _fields_ = [
        ("hwnd", wintypes.HWND),
        ("wFunc", wintypes.UINT),
        ("pFrom", wintypes.LPCWSTR),
        ("pTo", wintypes.LPCWSTR),
        ("fFlags", wintypes.UINT),
        ("fAnyOperationsAborted", wintypes.BOOL),
        ("hNameMappings", ctypes.c_void_p),
        ("lpszProgressTitle", wintypes.LPCWSTR),
    ]


def recycle(paths):
    shell32 = ctypes.WinDLL("shell32", use_last_error=True)
    shell32.SHFileOperationW.argtypes = [ctypes.POINTER(SHFILEOPSTRUCTW)]
    shell32.SHFileOperationW.restype = ctypes.c_int

    failed = []
    for path in paths:
        full = os.path.abspath(path)
        if not os.path.exists(full):
            print("absent: " + full)
            continue
        # pFrom is a list of paths, each terminated by a null, and the list by a second one.
        source = full + "\0\0"
        op = SHFILEOPSTRUCTW()
        op.wFunc = FO_DELETE
        op.pFrom = ctypes.cast(ctypes.create_unicode_buffer(source), wintypes.LPCWSTR)
        op.pTo = None
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT
        code = shell32.SHFileOperationW(ctypes.byref(op))
        gone = not os.path.exists(full)
        print(
            "%-8s code=%d exists=%s  %s"
            % ("recycled" if gone else "FAILED", code, os.path.exists(full), full)
        )
        if not gone:
            failed.append(full)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(recycle(sys.argv[1:]))
