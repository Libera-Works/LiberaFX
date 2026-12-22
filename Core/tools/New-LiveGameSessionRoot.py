"""Makes the private folder that a live game session needs (docs/design/live-game-sessions.md): only the user who runs this can open it.

  python New-LiveGameSessionRoot.py <new folder, absolute, inside a folder for throw-away files>

Never an existing project or data folder. Needs Python 3.12 and nothing else."""
import ctypes
import os
import sys
from pathlib import Path


def make_private_windows(folder: Path) -> None:
    """The folder is made with its rights, so nobody can open it in between: full control for the user, nothing inherited."""
    from ctypes import wintypes
    advapi, kernel = ctypes.WinDLL('advapi32', use_last_error=True), ctypes.WinDLL('kernel32', use_last_error=True)

    class Attributes(ctypes.Structure):
        _fields_ = [('length', wintypes.DWORD), ('descriptor', ctypes.c_void_p), ('inherit', wintypes.BOOL)]
    convert = advapi.ConvertStringSecurityDescriptorToSecurityDescriptorW
    convert.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, ctypes.POINTER(ctypes.c_void_p), ctypes.c_void_p]
    kernel.CreateDirectoryW.argtypes = [wintypes.LPCWSTR, ctypes.POINTER(Attributes)]
    kernel.LocalFree.argtypes = [ctypes.c_void_p]
    user, descriptor = user_sid(), ctypes.c_void_p()
    if not convert(f'O:{user}D:P(A;OICI;FA;;;{user})', 1, ctypes.byref(descriptor), None):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        if not kernel.CreateDirectoryW(str(folder), ctypes.byref(Attributes(ctypes.sizeof(Attributes), descriptor, False))):
            raise ctypes.WinError(ctypes.get_last_error())
    finally:
        kernel.LocalFree(descriptor)


def user_sid() -> str:
    """The identity this process runs as; no credential is read or made."""
    from ctypes import wintypes
    advapi, kernel = ctypes.WinDLL('advapi32', use_last_error=True), ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.GetCurrentProcess.restype = wintypes.HANDLE
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel.LocalFree.argtypes = [ctypes.c_void_p]
    advapi.OpenProcessToken.argtypes = [wintypes.HANDLE, wintypes.DWORD, ctypes.POINTER(wintypes.HANDLE)]
    advapi.GetTokenInformation.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD)]
    advapi.ConvertSidToStringSidW.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p)]
    token, size, text = wintypes.HANDLE(), wintypes.DWORD(), ctypes.c_void_p()
    token_query, token_user = 8, 1
    if not advapi.OpenProcessToken(kernel.GetCurrentProcess(), token_query, ctypes.byref(token)):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        advapi.GetTokenInformation(token, token_user, None, 0, ctypes.byref(size))
        buffer = ctypes.create_string_buffer(size.value)
        if not advapi.GetTokenInformation(token, token_user, buffer, size, ctypes.byref(size)):
            raise ctypes.WinError(ctypes.get_last_error())
        sid = ctypes.cast(buffer, ctypes.POINTER(ctypes.c_void_p))[0]   # TOKEN_USER starts with the pointer to the SID
        if not advapi.ConvertSidToStringSidW(sid, ctypes.byref(text)):
            raise ctypes.WinError(ctypes.get_last_error())
    finally:
        kernel.CloseHandle(token)
    try:
        return ctypes.wstring_at(text.value)
    finally:
        kernel.LocalFree(text)


def main() -> int:
    if len(sys.argv) != 2 or sys.argv[1].startswith('-'):
        print(__doc__, file=sys.stderr)
        return 2
    folder = Path(sys.argv[1])
    parent = folder.parent
    if not folder.is_absolute() or os.path.lexists(folder):
        print('Name a NEW absolute folder among isolated session files, never an existing project or data folder.', file=sys.stderr)
        return 1
    if not parent.is_dir() or parent.is_symlink() or parent.is_junction():
        print('The parent must be an existing folder for isolated files, and not a link.', file=sys.stderr)
        return 1
    try:
        if os.name == 'nt':
            make_private_windows(folder)
        else:
            folder.mkdir(mode=0o700)   # the folders above it must be private too
    except OSError as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return 1
    print(folder)
    return 0


if __name__ == '__main__':
    sys.exit(main())
