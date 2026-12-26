"""Checks Tools/liberatools/crash_dialogs.py: after disable_crash_dialogs a crashing child process ends at once with its
exception code, instead of waiting on the Windows crash dialog ("Debug or Close"), and crash_note names the code."""
import subprocess
import sys

from liberatools import crash_dialogs, processes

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
    check('0xC06D007F (a DLL that is loaded late lacks a function)' in note(-1066598273), '#569: a function that a late DLL lacks')

    crash_dialogs.disable_crash_dialogs()
    check(crash_dialogs.error_mode() & 0x8003 == 0x8003, 'this process has the mode')
    child = subprocess.Popen([sys.executable, '-c', CRASH], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        child.wait(60)
    except subprocess.TimeoutExpired:
        child.kill()
        raise SystemExit('Test-CrashDialogs: the crashing child did not exit within 60 s (crash dialog shown?)') from None
    check(note(child.returncode) == access_violation, f'the child should crash, got exit {child.returncode}')
    print(f'Test-CrashDialogs: OK (child {note(child.returncode)})')


if __name__ == '__main__':
    main()
