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
    0xC0000135: 'DLL not found', 0xC0000139: 'entry point not found',
    0xC06D007E: 'a DLL that is loaded late was not found', 0xC06D007F: 'a DLL that is loaded late lacks a function'}


def disable_crash_dialogs() -> None:
    """For this process and the children it starts from now on."""
    if WINDOWS:
        kernel32 = ctypes.WinDLL('kernel32')
        kernel32.SetErrorMode(kernel32.GetErrorMode() | _NO_DIALOGS)


def error_mode() -> int:
    """This process's error mode (Windows)."""
    return ctypes.WinDLL('kernel32').GetErrorMode()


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
