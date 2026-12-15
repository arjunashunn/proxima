"""Windows process guard: start one suspended process in a non-breakaway job.

The job denies all child processes, including short-lived compiler processes.
It does not detect compilation performed inside the guarded process or by an
external service. Callers must also use the Editor's no-compilation flags.
"""
import ctypes
import os
import subprocess
from ctypes import wintypes

if os.name == "nt":
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)

    class IO_COUNTERS(ctypes.Structure):
        _fields_ = [(name, ctypes.c_ulonglong) for name in (
            "ReadOperationCount", "WriteOperationCount", "OtherOperationCount",
            "ReadTransferCount", "WriteTransferCount", "OtherTransferCount")]

    class BASIC_LIMIT(ctypes.Structure):
        _fields_ = [
            ("PerProcessUserTimeLimit", ctypes.c_longlong),
            ("PerJobUserTimeLimit", ctypes.c_longlong), ("LimitFlags", wintypes.DWORD),
            ("MinimumWorkingSetSize", ctypes.c_size_t), ("MaximumWorkingSetSize", ctypes.c_size_t),
            ("ActiveProcessLimit", wintypes.DWORD), ("Affinity", ctypes.c_size_t),
            ("PriorityClass", wintypes.DWORD), ("SchedulingClass", wintypes.DWORD),
        ]

    class EXTENDED_LIMIT(ctypes.Structure):
        _fields_ = [("BasicLimitInformation", BASIC_LIMIT), ("IoInfo", IO_COUNTERS),
                    ("ProcessMemoryLimit", ctypes.c_size_t), ("JobMemoryLimit", ctypes.c_size_t),
                    ("PeakProcessMemoryUsed", ctypes.c_size_t), ("PeakJobMemoryUsed", ctypes.c_size_t)]

    class STARTUPINFO(ctypes.Structure):
        _fields_ = [("cb", wintypes.DWORD), ("lpReserved", wintypes.LPWSTR),
                    ("lpDesktop", wintypes.LPWSTR), ("lpTitle", wintypes.LPWSTR),
                    ("dwX", wintypes.DWORD), ("dwY", wintypes.DWORD),
                    ("dwXSize", wintypes.DWORD), ("dwYSize", wintypes.DWORD),
                    ("dwXCountChars", wintypes.DWORD), ("dwYCountChars", wintypes.DWORD),
                    ("dwFillAttribute", wintypes.DWORD), ("dwFlags", wintypes.DWORD),
                    ("wShowWindow", wintypes.WORD), ("cbReserved2", wintypes.WORD),
                    ("lpReserved2", ctypes.c_void_p), ("hStdInput", wintypes.HANDLE),
                    ("hStdOutput", wintypes.HANDLE), ("hStdError", wintypes.HANDLE)]

    class PROCESS_INFORMATION(ctypes.Structure):
        _fields_ = [("hProcess", wintypes.HANDLE), ("hThread", wintypes.HANDLE),
                    ("dwProcessId", wintypes.DWORD), ("dwThreadId", wintypes.DWORD)]

    def api(name, restype, *args):
        function = getattr(kernel, name)
        function.restype, function.argtypes = restype, args
        return function

    create_job = api("CreateJobObjectW", wintypes.HANDLE, ctypes.c_void_p, wintypes.LPCWSTR)
    set_job = api("SetInformationJobObject", wintypes.BOOL, wintypes.HANDLE, ctypes.c_int,
                  ctypes.c_void_p, wintypes.DWORD)
    assign_job = api("AssignProcessToJobObject", wintypes.BOOL, wintypes.HANDLE, wintypes.HANDLE)
    create_process = api("CreateProcessW", wintypes.BOOL, wintypes.LPCWSTR, wintypes.LPWSTR,
                         ctypes.c_void_p, ctypes.c_void_p, wintypes.BOOL, wintypes.DWORD,
                         ctypes.c_void_p, wintypes.LPCWSTR, ctypes.POINTER(STARTUPINFO),
                         ctypes.POINTER(PROCESS_INFORMATION))
    resume = api("ResumeThread", wintypes.DWORD, wintypes.HANDLE)
    wait = api("WaitForSingleObject", wintypes.DWORD, wintypes.HANDLE, wintypes.DWORD)
    exit_code = api("GetExitCodeProcess", wintypes.BOOL, wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD))
    terminate = api("TerminateProcess", wintypes.BOOL, wintypes.HANDLE, wintypes.UINT)
    close = api("CloseHandle", wintypes.BOOL, wintypes.HANDLE)


def run_restricted(executable, arguments, cwd, environment, timeout_seconds, on_assigned=None):
    if os.name != "nt":
        raise RuntimeError("The no-child process guard requires Windows")
    job = create_job(None, None)
    if not job:
        raise ctypes.WinError(ctypes.get_last_error())
    process = PROCESS_INFORMATION()
    try:
        limits = EXTENDED_LIMIT()
        limits.BasicLimitInformation.LimitFlags = 0x8 | 0x2000  # active-process limit; kill on job close
        limits.BasicLimitInformation.ActiveProcessLimit = 1
        if not set_job(job, 9, ctypes.byref(limits), ctypes.sizeof(limits)):
            raise ctypes.WinError(ctypes.get_last_error())
        startup = STARTUPINFO()
        startup.cb = ctypes.sizeof(startup)
        command = ctypes.create_unicode_buffer(subprocess.list2cmdline([str(executable), *map(str, arguments)]))
        env = ctypes.create_unicode_buffer("\0".join(f"{key}={value}" for key, value in
                                           sorted(environment.items(), key=lambda item: item[0].upper())) + "\0\0")
        if not create_process(str(executable), command, None, None, False,
                              0x4 | 0x400 | 0x08000000, env, str(cwd),
                              ctypes.byref(startup), ctypes.byref(process)):
            raise ctypes.WinError(ctypes.get_last_error())
        if not assign_job(job, process.hProcess):
            raise ctypes.WinError(ctypes.get_last_error())
        if on_assigned is not None:
            on_assigned(process.dwProcessId)
        if resume(process.hThread) == 0xFFFFFFFF:
            raise ctypes.WinError(ctypes.get_last_error())
        result = wait(process.hProcess, int(timeout_seconds * 1000))
        if result == 0x102:
            raise TimeoutError("Guarded process timed out")
        if result != 0:
            raise ctypes.WinError(ctypes.get_last_error())
        code = wintypes.DWORD()
        if not exit_code(process.hProcess, ctypes.byref(code)):
            raise ctypes.WinError(ctypes.get_last_error())
        return code.value
    finally:
        stopped = True
        if process.hProcess:
            terminate(process.hProcess, 1)
            stopped = wait(process.hProcess, 5000) == 0
            close(process.hProcess)
        if process.hThread:
            close(process.hThread)
        close(job)
        if not stopped:
            raise RuntimeError(f"Could not confirm process {process.dwProcessId} stopped")
