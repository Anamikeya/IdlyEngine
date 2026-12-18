"""Runs one program and reports its wall time, exit code and peak working set (Milestone 12 limits; copied from render-physics/tools for network-player-android).

Used as a module by the other scripts here. The peak working set is read with K32GetProcessMemoryInfo on a handle
opened right after the start and kept until after the exit, so it is the process's whole-life peak. A run over
`timeout` seconds, or over `max_bytes` of working set, is killed and reported as such. No window is created
(CREATE_NO_WINDOW); programs that make their own hidden windows still do.
"""
import ctypes
import ctypes.wintypes as wt
import subprocess
import threading
import time

NO_WINDOW = 0x08000000
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
SYNCHRONIZE = 0x00100000


class PMC(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("PageFaultCount", wt.DWORD), ("PeakWorkingSetSize", ctypes.c_size_t),
                ("WorkingSetSize", ctypes.c_size_t), ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPagedPoolUsage", ctypes.c_size_t), ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
                ("QuotaNonPagedPoolUsage", ctypes.c_size_t), ("PagefileUsage", ctypes.c_size_t),
                ("PeakPagefileUsage", ctypes.c_size_t)]


k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.OpenProcess.restype = wt.HANDLE
k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.K32GetProcessMemoryInfo.argtypes = [wt.HANDLE, ctypes.POINTER(PMC), wt.DWORD]
k32.CloseHandle.argtypes = [wt.HANDLE]


def memory(handle):
    pmc = PMC()
    pmc.cb = ctypes.sizeof(PMC)
    if not k32.K32GetProcessMemoryInfo(handle, ctypes.byref(pmc), pmc.cb):
        return 0, 0, 0
    return pmc.PeakWorkingSetSize, pmc.WorkingSetSize, pmc.PeakPagefileUsage


def start(cmd, cwd, stdout=None, stderr=None, stdin=None, text=False):
    p = subprocess.Popen(cmd, cwd=cwd, stdout=stdout, stderr=stderr, stdin=stdin, creationflags=NO_WINDOW, text=text,
                         encoding="utf-8" if text else None, errors="replace" if text else None)
    p.mem_handle = k32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, False, p.pid)
    return p


def peak(p):
    return memory(p.mem_handle)[0]


def run(cmd, cwd, timeout=600, max_bytes=16 << 30):
    """Runs cmd to its end; returns a dict: wall_ms, exit, peak_ws, stdout, stderr, killed (None, 'timeout' or 'memory')."""
    t0 = time.perf_counter()
    p = start(cmd, cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    out, err = [], []
    readers = [threading.Thread(target=lambda: out.append(p.stdout.read())),
               threading.Thread(target=lambda: err.append(p.stderr.read()))]
    for r in readers:
        r.start()
    killed = None
    while p.poll() is None:
        if time.perf_counter() - t0 > timeout:
            killed = "timeout"
        elif memory(p.mem_handle)[1] > max_bytes:
            killed = "memory"
        if killed:
            p.kill()
            break
        time.sleep(0.05)
    p.wait()
    wall = 1000 * (time.perf_counter() - t0)
    for r in readers:
        r.join()
    pk = peak(p)
    k32.CloseHandle(p.mem_handle)
    return {"wall_ms": wall, "exit": p.returncode, "peak_ws": pk, "killed": killed,
            "stdout": (out[0] if out else b"").decode("utf-8", "replace"),
            "stderr": (err[0] if err else b"").decode("utf-8", "replace")}


def mib(n):
    return f"{n / (1 << 20):.0f} MiB"
