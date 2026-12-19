"""Checks Tools/liberatools/crash_dialogs.py: after disable_crash_dialogs a crashing child process ends at once with its
exception code, instead of waiting on the Windows crash dialog ("Debug or Close"), also when the mode was set for the parent
from outside (as Tools/LiberaToolsBridge.py does for a PowerShell script), and crash_note names the code."""
import subprocess
import sys
from pathlib import Path

from liberatools import crash_dialogs, processes

TOOLS = Path(__file__).resolve().parent
# memset at address 16 through the raw library function: an access violation in native code. ctypes would turn it into a Python
# exception, so it runs on a thread that Python does not know.
CRASH = '''
import ctypes, time
kernel32 = ctypes.WinDLL('kernel32')
kernel32.GetProcAddress.restype = ctypes.c_void_p
kernel32.GetProcAddress.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
kernel32.GetModuleHandleW.restype = ctypes.c_void_p
kernel32.CreateThread.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong, ctypes.c_void_p]
ctypes.CDLL('msvcrt')
memset = kernel32.GetProcAddress(kernel32.GetModuleHandleW('msvcrt.dll'), b'memset')
kernel32.CreateThread(None, 0, memset, 16, 0, None)
time.sleep(600)
'''
MODE = 'import ctypes, sys; sys.exit(ctypes.WinDLL("kernel32").GetErrorMode())'
# A parent that did nothing itself: the bridge sets the mode for it, then it starts a child.
PARENT = f'''
import ctypes, os, subprocess, sys
ctypes.WinDLL('kernel32').SetErrorMode(0)   # it may have inherited the mode from the test run
before = ctypes.WinDLL('kernel32').GetErrorMode()
code = subprocess.run([sys.executable, sys.argv[1], 'no-crash-dialogs', '--pid', str(os.getpid())]).returncode
print(before, code, ctypes.WinDLL('kernel32').GetErrorMode(), subprocess.run([sys.executable, '-c', {MODE!r}]).returncode)
'''


def check(condition: bool, message: str) -> None:
    if not condition:
        raise SystemExit(f'Test-CrashDialogs: {message}')


def main() -> None:
    note = crash_dialogs.crash_note
    access_violation = 'crashed: exception 0xC0000005 (access violation)'
    if not processes.WINDOWS:
        crash_dialogs.disable_crash_dialogs()
        child = subprocess.run([sys.executable, '-c', 'import os, signal; os.kill(os.getpid(), signal.SIGSEGV)'])
        check(note(child.returncode) == 'crashed: signal SIGSEGV', f'a signal is named: {note(child.returncode)}')
        check(note(0) == '' and note(1) == '', 'exits 0 and 1 are no crash')
        print('Test-CrashDialogs: OK (no crash dialogs on this system; a signal is named)')
        return
    check(note(-1073741819) == access_violation and note(0xC0000005) == access_violation, 'access violation name, signed and unsigned')
    check(note(0) == '' and note(1) == '' and note(-1) == '', 'exits 0, 1 and -1 are no crash')

    # Through the bridge, for another process.
    parent = subprocess.run([sys.executable, '-c', PARENT, str(TOOLS / 'LiberaToolsBridge.py')], capture_output=True, text=True)
    values = [int(value) for value in parent.stdout.split()]
    check(len(values) == 4 and values[1] == 0, f'the bridge sets the mode of its caller: {parent.stdout} {parent.stderr}')
    check(values[0] & 0x8003 != 0x8003, f'the test needs a parent that still has the dialogs (mode {values[0]:#x})')
    check(values[2] & 0x8003 == 0x8003, f'the caller has the mode (it has {values[2]:#x})')
    check(values[3] & 0x8003 == 0x8003, f'children of the caller inherit it (they have {values[3]:#x})')

    crash_dialogs.disable_crash_dialogs()
    check(crash_dialogs.error_mode() & 0x8003 == 0x8003, 'this process has the mode')
    child = subprocess.Popen([sys.executable, '-c', CRASH], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        child.wait(60)
    except subprocess.TimeoutExpired:
        processes.stop(child.pid)
        raise SystemExit('Test-CrashDialogs: the crashing child did not exit within 60 s (crash dialog shown?)') from None
    check(note(child.returncode) == access_violation, f'the child should crash, got exit {child.returncode}')
    print(f'Test-CrashDialogs: OK (child {note(child.returncode)})')


if __name__ == '__main__':
    main()
