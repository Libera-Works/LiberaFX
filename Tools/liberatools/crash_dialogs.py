"""Test runs must never stop on a Windows crash dialog ("Debug or Close", WerFault).

When an engine crashes during a test, the dialog keeps the crashed process alive until someone clicks it, so the test waits
for its timeout (or for hours) and the process holds its files. disable_crash_dialogs sets the process's error mode, which
every child inherits (dotnet, Godot, Unity, Unreal): a crash then ends the child at once with its exception code as the exit
code. Nothing outside the process tree changes: no registry, no machine setting. Other systems have no such dialog."""
import ctypes
import signal

from .processes import WINDOWS

_NO_DIALOGS = 0x0001 | 0x0002 | 0x8000   # SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX
_NAMES = {
    0xC0000005: 'access violation', 0xC0000409: 'stack buffer overrun / fast fail', 0xC00000FD: 'stack overflow',
    0xC000001D: 'illegal instruction', 0xC0000094: 'integer divide by zero', 0xC0000374: 'heap corruption',
    0xC0000135: 'DLL not found', 0xC0000139: 'entry point not found'}


def disable_crash_dialogs(pid: int | None = None) -> None:
    """For this process and the children it starts from now on; with pid, for that process instead (the PowerShell script
    that called the bridge, until those scripts are ported)."""
    if not WINDOWS:
        return
    if pid is None:
        kernel32 = ctypes.WinDLL('kernel32')
        kernel32.SetErrorMode(kernel32.GetErrorMode() | _NO_DIALOGS)
    else:
        _disable_for_other_process(pid)


def error_mode() -> int:
    """This process's error mode (Windows)."""
    return ctypes.WinDLL('kernel32').GetErrorMode()


def _disable_for_other_process(pid: int) -> None:
    from ctypes import wintypes
    kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel32.OpenProcess.restype = wintypes.HANDLE
    ntdll = ctypes.WinDLL('ntdll')
    ntdll.NtQueryInformationProcess.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.ULONG, ctypes.c_void_p]
    ntdll.NtSetInformationProcess.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.ULONG]
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    set_information, query_information, default_hard_error_mode = 0x0200, 0x0400, 12
    process = kernel32.OpenProcess(set_information | query_information, False, pid)
    if not process:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        mode = wintypes.ULONG()
        status = ntdll.NtQueryInformationProcess(process, default_hard_error_mode, ctypes.byref(mode), 4, None)
        if status == 0:
            # The kernel keeps SEM_FAILCRITICALERRORS inverted (1 = show the dialog); SetErrorMode turns it round.
            mode.value = (mode.value | _NO_DIALOGS) & ~0x0001
            status = ntdll.NtSetInformationProcess(process, default_hard_error_mode, ctypes.byref(mode), 4)
        if status:
            raise OSError(f'The error mode of process {pid} could not be set (status 0x{status & 0xFFFFFFFF:08X}).')
    finally:
        kernel32.CloseHandle(process)


def crash_note(exit_code: int) -> str:
    """'crashed: ...' when the exit code says that the process crashed, else ''."""
    if not WINDOWS and exit_code < 0:
        try:
            return f'crashed: signal {signal.Signals(-exit_code).name}'
        except ValueError:
            return f'crashed: signal {-exit_code}'
    code = exit_code & 0xFFFFFFFF
    if code & 0xF0000000 != 0xC0000000:
        return ''
    return f'crashed: exception 0x{code:08X}' + (f' ({_NAMES[code]})' if code in _NAMES else '')
