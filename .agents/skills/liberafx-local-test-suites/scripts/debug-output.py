"""Run a command and print what it and its children write with OutputDebugString (Windows).

Godot's --gpu-validation turns the Direct3D 12 debug layer on, but its messages go to the debugger output only, not to
Godot's log (#312). This runs the command as a small debugger and prints them, so the message that explains
"Close failed with error 0x80070057" can be read:

    python debug-output.py --grep D3D12 -- <godot console exe> --gpu-validation --rendering-driver d3d12 <arguments>

--grep shows only messages with that text, each different one once with its count at the end. --stop-at "Removing Device" ends
the command there: after the device is lost Godot can go on for minutes. The command's own output goes through unchanged. The exit code is the command's.
"""
import argparse
import ctypes
import ctypes.wintypes as w
import subprocess
import sys
import time

DEBUG_PROCESS = 0x00000001
DBG_CONTINUE = 0x00010002
DBG_EXCEPTION_NOT_HANDLED = 0x80010001
EXCEPTION, CREATE_PROCESS, EXIT_PROCESS, LOAD_DLL, OUTPUT_STRING = 1, 3, 5, 6, 8
BREAKPOINT = 0x80000003
ACCESS_VIOLATION = 0xC0000005


class StartupInfo(ctypes.Structure):
    _fields_ = [("cb", w.DWORD), ("reserved", w.LPWSTR), ("desktop", w.LPWSTR), ("title", w.LPWSTR)] + [
        (name, w.DWORD) for name in ("x", "y", "xSize", "ySize", "xChars", "yChars", "fill", "flags")] + [
        ("show", w.WORD), ("reserved2Size", w.WORD), ("reserved2", ctypes.c_void_p),
        ("stdin", w.HANDLE), ("stdout", w.HANDLE), ("stderr", w.HANDLE)]


class ProcessInformation(ctypes.Structure):
    _fields_ = [("process", w.HANDLE), ("thread", w.HANDLE), ("processId", w.DWORD), ("threadId", w.DWORD)]


class OutputString(ctypes.Structure):
    _fields_ = [("data", ctypes.c_void_p), ("unicode", w.WORD), ("length", w.WORD)]


class CreateProcessInfo(ctypes.Structure):
    _fields_ = [("file", w.HANDLE), ("process", w.HANDLE), ("thread", w.HANDLE)]


class LoadDll(ctypes.Structure):
    _fields_ = [("file", w.HANDLE)]


class ExceptionRecord(ctypes.Structure):
    _fields_ = [("code", w.DWORD), ("flags", w.DWORD), ("next", ctypes.c_void_p), ("address", ctypes.c_void_p)]


class EventUnion(ctypes.Union):
    _fields_ = [("text", OutputString), ("created", CreateProcessInfo), ("dll", LoadDll), ("exception", ExceptionRecord),
                ("exitCode", w.DWORD), ("space", ctypes.c_byte * 160)]


class DebugEvent(ctypes.Structure):
    _fields_ = [("code", w.DWORD), ("processId", w.DWORD), ("threadId", w.DWORD), ("u", EventUnion)]


def run(command: list[str], grep: str, timeout: float, stop_at: str) -> int:
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.ReadProcessMemory.argtypes = [w.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
    kernel.CloseHandle.argtypes = [w.HANDLE]
    kernel.TerminateProcess.argtypes = [w.HANDLE, w.UINT]
    kernel.SetErrorMode(0x8003)  # no crash dialog, inherited by the child

    startup, info = StartupInfo(), ProcessInformation()
    startup.cb = ctypes.sizeof(startup)
    line = ctypes.create_unicode_buffer(subprocess.list2cmdline(command))
    sys.stdout.flush()
    if not kernel.CreateProcessW(None, line, None, None, True, DEBUG_PROCESS, None, None, ctypes.byref(startup), ctypes.byref(info)):
        raise ctypes.WinError(ctypes.get_last_error())
    processes, seen, exit_code = {}, {}, 1
    deadline = time.monotonic() + timeout
    event = DebugEvent()
    while True:
        if time.monotonic() > deadline:
            print(f"timeout after {timeout:.0f} s", flush=True)
            for handle in processes.values():
                kernel.TerminateProcess(handle, 1)
            deadline = float("inf")
        if not kernel.WaitForDebugEvent(ctypes.byref(event), 500):
            continue
        status = DBG_CONTINUE
        if event.code == CREATE_PROCESS:
            processes[event.processId] = event.u.created.process
            if event.u.created.file:
                kernel.CloseHandle(event.u.created.file)
        elif event.code == LOAD_DLL and event.u.dll.file:
            kernel.CloseHandle(event.u.dll.file)
        elif event.code == OUTPUT_STRING:
            text = event.u.text
            size = text.length * (2 if text.unicode else 1)
            data = ctypes.create_string_buffer(size)
            if kernel.ReadProcessMemory(processes[event.processId], text.data, data, size, None):
                message = data.raw.decode("utf-16-le" if text.unicode else "mbcs", "replace").rstrip("\0\r\n ")
                if message and grep in message:
                    seen[message] = seen.get(message, 0) + 1
                    if seen[message] == 1:
                        print(f"DEBUG {message}", flush=True)
                    if stop_at and stop_at in message:
                        print(f"stopped at: {stop_at}", flush=True)
                        for handle in processes.values():
                            kernel.TerminateProcess(handle, 1)
                        stop_at = ""
        elif event.code == EXCEPTION:
            code = event.u.exception.code
            if code != BREAKPOINT:
                status = DBG_EXCEPTION_NOT_HANDLED
            if code == ACCESS_VIOLATION:
                print(f"DEBUG access violation at 0x{event.u.exception.address or 0:x}", flush=True)
        elif event.code == EXIT_PROCESS:
            processes.pop(event.processId, None)
            if event.processId == info.processId:
                exit_code = event.u.exitCode
        kernel.ContinueDebugEvent(event.processId, event.threadId, status)
        if event.code == EXIT_PROCESS and not processes:
            break
    for message, count in seen.items():
        if count > 1:
            print(f"DEBUG {count} times: {message[:160]}")
    return exit_code


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--grep", default="", help="only messages with this text")
    parser.add_argument("--stop-at", default="", help="end the command at the first message with this text")
    parser.add_argument("--timeout", type=float, default=180, help="seconds")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    options = parser.parse_args()
    if sys.platform != "win32":
        parser.error("the debugger output exists on Windows only")
    command = options.command[1:] if options.command[:1] == ["--"] else options.command
    if not command:
        parser.error("no command")
    code = run(command, options.grep, options.timeout, options.stop_at)
    return code if code < 0x80000000 else 1


if __name__ == "__main__":
    sys.exit(main())
