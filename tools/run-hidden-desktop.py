#!/usr/bin/env python3
"""Run a GUI test executable inside an isolated hidden Windows desktop (HDESK).

The child process (and its descendants such as QtWebEngineProcess) gets real Win32
windows, DWM/GPU rendering, and screenshots without displaying windows or stealing
focus on the user's active desktop. Set MUSE_VISIBLE_TESTS=1 to bypass isolation.
"""

from __future__ import annotations

import ctypes
from ctypes import wintypes
import os
import subprocess
import sys

DESKTOP_ALL_ACCESS = 0x000F01FF
CREATE_UNICODE_ENVIRONMENT = 0x00000400
STARTF_USESTDHANDLES = 0x00000100
STD_INPUT_HANDLE = -10
STD_OUTPUT_HANDLE = -11
STD_ERROR_HANDLE = -12
INFINITE = 0xFFFFFFFF


class STARTUPINFOW(ctypes.Structure):
    _fields_ = [
        ("cb", wintypes.DWORD),
        ("lpReserved", wintypes.LPWSTR),
        ("lpDesktop", wintypes.LPWSTR),
        ("lpTitle", wintypes.LPWSTR),
        ("dwX", wintypes.DWORD),
        ("dwY", wintypes.DWORD),
        ("dwXSize", wintypes.DWORD),
        ("dwYSize", wintypes.DWORD),
        ("dwXCountChars", wintypes.DWORD),
        ("dwYCountChars", wintypes.DWORD),
        ("dwFillAttribute", wintypes.DWORD),
        ("dwFlags", wintypes.DWORD),
        ("wShowWindow", wintypes.WORD),
        ("cbReserved2", wintypes.WORD),
        ("lpReserved2", ctypes.POINTER(wintypes.BYTE)),
        ("hStdInput", wintypes.HANDLE),
        ("hStdOutput", wintypes.HANDLE),
        ("hStdError", wintypes.HANDLE),
    ]


class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [
        ("hProcess", wintypes.HANDLE),
        ("hThread", wintypes.HANDLE),
        ("dwProcessId", wintypes.DWORD),
        ("dwThreadId", wintypes.DWORD),
    ]


def run_in_hidden_desktop(argv: list[str]) -> int:
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

    user32.CreateDesktopW.argtypes = [
        wintypes.LPCWSTR,
        wintypes.LPCWSTR,
        ctypes.c_void_p,
        wintypes.DWORD,
        wintypes.DWORD,
        ctypes.c_void_p,
    ]
    user32.CreateDesktopW.restype = wintypes.HANDLE
    user32.CloseDesktop.argtypes = [wintypes.HANDLE]
    user32.CloseDesktop.restype = wintypes.BOOL

    kernel32.GetStdHandle.argtypes = [wintypes.DWORD]
    kernel32.GetStdHandle.restype = wintypes.HANDLE
    kernel32.CreateProcessW.argtypes = [
        wintypes.LPCWSTR,
        wintypes.LPWSTR,
        ctypes.c_void_p,
        ctypes.c_void_p,
        wintypes.BOOL,
        wintypes.DWORD,
        ctypes.c_void_p,
        wintypes.LPCWSTR,
        ctypes.POINTER(STARTUPINFOW),
        ctypes.POINTER(PROCESS_INFORMATION),
    ]
    kernel32.CreateProcessW.restype = wintypes.BOOL
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    kernel32.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    kernel32.GetExitCodeProcess.restype = wintypes.BOOL
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel32.CloseHandle.restype = wintypes.BOOL

    desktop_name = f"muse-ctest-{os.getpid()}"
    hdesk = user32.CreateDesktopW(desktop_name, None, None, 0, DESKTOP_ALL_ACCESS, None)
    if not hdesk:
        return subprocess.call(argv)

    try:
        si = STARTUPINFOW()
        si.cb = ctypes.sizeof(STARTUPINFOW)
        si.lpDesktop = f"WinSta0\\{desktop_name}"
        si.dwFlags = STARTF_USESTDHANDLES
        si.hStdInput = kernel32.GetStdHandle(STD_INPUT_HANDLE)
        si.hStdOutput = kernel32.GetStdHandle(STD_OUTPUT_HANDLE)
        si.hStdError = kernel32.GetStdHandle(STD_ERROR_HANDLE)

        pi = PROCESS_INFORMATION()
        cmdline = subprocess.list2cmdline(argv)
        cmd_buf = ctypes.create_unicode_buffer(cmdline)
        env = os.environ.copy()
        env.setdefault("MUSE_TEST_QUIET", "1")
        env_block = "\0".join(f"{k}={v}" for k, v in env.items()) + "\0\0"
        env_buf = ctypes.create_unicode_buffer(env_block)

        ok = kernel32.CreateProcessW(
            None,
            cmd_buf,
            None,
            None,
            True,
            CREATE_UNICODE_ENVIRONMENT,
            env_buf,
            None,
            ctypes.byref(si),
            ctypes.byref(pi),
        )
        if not ok:
            err = ctypes.get_last_error()
            print(f"CreateProcessW failed with Win32 error {err}", file=sys.stderr)
            return 1

        try:
            kernel32.WaitForSingleObject(pi.hProcess, INFINITE)
            exit_code = wintypes.DWORD(1)
            kernel32.GetExitCodeProcess(pi.hProcess, ctypes.byref(exit_code))
            return int(exit_code.value)
        finally:
            kernel32.CloseHandle(pi.hThread)
            kernel32.CloseHandle(pi.hProcess)
    finally:
        user32.CloseDesktop(hdesk)


def main() -> int:
    args = sys.argv[1:]
    if args and args[0] == "--":
        args = args[1:]
    if not args:
        print("Usage: run-hidden-desktop.py [--] <command> [args...]", file=sys.stderr)
        return 2
    if os.name != "nt" or os.environ.get("MUSE_VISIBLE_TESTS") == "1":
        return subprocess.call(args)
    return run_in_hidden_desktop(args)


if __name__ == "__main__":
    raise SystemExit(main())
