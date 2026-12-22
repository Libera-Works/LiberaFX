"""Who uses a file or a folder, for the error text when it cannot be deleted or read. Windows only; elsewhere an open file can be deleted."""
import contextlib
import ctypes
import os
from pathlib import Path

from . import processes


def holders(path: str | Path) -> list[str]:
    """The processes that Windows names: those that have the file open, and those whose working folder is the folder or lies in it. A
    process of another user may stay unnamed, and so does one that has a folder open in another way. Never an error."""
    if not processes.WINDOWS:
        return []
    plain = os.path.abspath(str(path).removeprefix('\\\\?\\'))
    found: set[int] = set()
    with contextlib.suppress(OSError):
        found |= _with_file_open(plain) if os.path.isfile(plain) else set()
    if not os.path.isfile(plain):
        inside = os.path.normcase(plain) + os.sep
        for pid in processes.names():
            with contextlib.suppress(OSError):
                if (os.path.normcase(_working_folder(pid)).rstrip(os.sep) + os.sep).startswith(inside):
                    found.add(pid)
    called = processes.names()
    return [f"{called.get(pid, 'ended meanwhile')} (process {pid}, started {processes.started_at(pid)}): {processes.command_line(pid)[:200]}" for pid in sorted(found)]


def _with_file_open(path: str) -> set[int]:
    """What Windows' Restart Manager says; an installer asks it the same."""
    from ctypes import wintypes

    class Process(ctypes.Structure):   # RM_PROCESS_INFO
        _fields_ = [('pid', wintypes.DWORD), ('started', wintypes.FILETIME), ('name', wintypes.WCHAR * 256), ('service', wintypes.WCHAR * 64),
                    ('kind', wintypes.DWORD), ('status', wintypes.DWORD), ('session', wintypes.DWORD), ('restartable', wintypes.BOOL)]
    api = ctypes.WinDLL('rstrtmgr')
    session, key = wintypes.DWORD(), ctypes.create_unicode_buffer(33)
    if api.RmStartSession(ctypes.byref(session), 0, key):
        return set()
    try:
        if api.RmRegisterResources(session, 1, (wintypes.LPCWSTR * 1)(path), 0, None, 0, None):
            return set()
        needed, count, reason, table = wintypes.UINT(), wintypes.UINT(64), wintypes.DWORD(), (Process * 64)()
        if api.RmGetList(session, ctypes.byref(needed), ctypes.byref(count), table, ctypes.byref(reason)):
            return set()
        return {one.pid for one in table[:count.value]}
    finally:
        api.RmEndSession(session)


def _working_folder(pid: int) -> str:
    """Read from the process itself: Windows has no call for it. '' when it may not be read (64-bit processes of this user may)."""
    from ctypes import wintypes
    api, native = processes._kernel32(), ctypes.WinDLL('ntdll')
    api.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
    native.NtQueryInformationProcess.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.ULONG, ctypes.c_void_p]
    handle = api.OpenProcess(0x1000 | 0x10, False, pid)   # query limited information, read
    if not handle:
        return ''

    def read(address: int, size: int) -> bytes:
        buffer = ctypes.create_string_buffer(size)
        return buffer.raw if address and api.ReadProcessMemory(handle, address, buffer, size, None) else b''
    try:
        basic = (ctypes.c_void_p * 6)()   # PROCESS_BASIC_INFORMATION; the second is the address of the PEB
        if ctypes.sizeof(ctypes.c_void_p) != 8 or native.NtQueryInformationProcess(handle, 0, basic, ctypes.sizeof(basic), None) or not basic[1]:
            return ''
        parameters = int.from_bytes(read(basic[1] + 0x20, 8), 'little')
        text = read(parameters + 0x38, 16) if parameters else b''   # CurrentDirectory, a UNICODE_STRING
        return read(int.from_bytes(text[8:], 'little'), int.from_bytes(text[:2], 'little')).decode('utf-16-le', errors='replace')
    finally:
        api.CloseHandle(handle)
