# SPDX-License-Identifier: GPL-3.0-or-later
"""Private Windows resource samples for one Core and its GHDL descendants only."""
import argparse
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import time


class ProcessEntry(c.Structure):
    _fields_ = [('size', w.DWORD), ('usage', w.DWORD), ('pid', w.DWORD), ('heap', c.c_size_t),
                ('module', w.DWORD), ('threads', w.DWORD), ('parent', w.DWORD), ('priority', w.LONG),
                ('flags', w.DWORD), ('exe', w.WCHAR * 260)]


class Memory(c.Structure):
    _fields_ = [('size', w.DWORD), ('faults', w.DWORD)] + [(name, c.c_size_t) for name in
                ('peakWorkingSet', 'workingSet', 'peakPaged', 'paged', 'peakNonpaged', 'nonpaged', 'pagefile', 'peakPagefile', 'privateBytes')]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid', type=int, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--stop-file', type=Path, required=True)
    parser.add_argument('--max-seconds', type=int, required=True)
    args = parser.parse_args()
    if args.pid <= 0 or not 20 <= args.max_seconds <= 4000: raise ValueError('Invalid monitor bounds')
    args.output.mkdir(parents=True, exist_ok=False)
    kernel = c.WinDLL('kernel32', use_last_error=True); psapi = c.WinDLL('psapi', use_last_error=True)
    kernel.CreateToolhelp32Snapshot.argtypes = [w.DWORD, w.DWORD]; kernel.CreateToolhelp32Snapshot.restype = w.HANDLE
    kernel.Process32FirstW.argtypes = kernel.Process32NextW.argtypes = [w.HANDLE, c.POINTER(ProcessEntry)]
    kernel.Process32FirstW.restype = kernel.Process32NextW.restype = w.BOOL
    kernel.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]; kernel.OpenProcess.restype = w.HANDLE
    kernel.CloseHandle.argtypes = [w.HANDLE]; kernel.CloseHandle.restype = w.BOOL
    kernel.GetProcessTimes.argtypes = [w.HANDLE] + [c.POINTER(w.FILETIME)] * 4; kernel.GetProcessTimes.restype = w.BOOL
    psapi.GetProcessMemoryInfo.argtypes = [w.HANDLE, c.POINTER(Memory), w.DWORD]; psapi.GetProcessMemoryInfo.restype = w.BOOL
    samples, identities = [], {}
    def snapshot():
        handle = kernel.CreateToolhelp32Snapshot(2, 0)
        if handle == c.c_void_p(-1).value: raise c.WinError(c.get_last_error())
        processes = {}; entry = ProcessEntry(); entry.size = c.sizeof(entry)
        try:
            present = kernel.Process32FirstW(handle, c.byref(entry))
            while present:
                processes[entry.pid] = (entry.parent, entry.exe)
                present = kernel.Process32NextW(handle, c.byref(entry))
        finally: kernel.CloseHandle(handle)
        if args.pid not in processes: raise RuntimeError('Core exited before monitor stop')
        descendants = {args.pid}
        while True:
            found = {pid for pid, (parent, _) in processes.items() if parent in descendants}
            if found <= descendants: break
            descendants |= found
        selected = [(args.pid, 'core')] + [(pid, 'ghdl') for pid in descendants - {args.pid} if processes[pid][1].lower().startswith('ghdl')]
        if not any(role == 'ghdl' for _, role in selected): raise RuntimeError('No GHDL descendant of this Core')
        rows = []
        for pid, role in selected:
            handle = kernel.OpenProcess(0x400 | 0x10, False, pid)
            if not handle: raise c.WinError(c.get_last_error())
            try:
                memory = Memory(); memory.size = c.sizeof(memory)
                if not psapi.GetProcessMemoryInfo(handle, c.byref(memory), c.sizeof(memory)): raise c.WinError(c.get_last_error())
                created, ended, system, user = (w.FILETIME() for _ in range(4))
                if not kernel.GetProcessTimes(handle, c.byref(created), c.byref(ended), c.byref(system), c.byref(user)): raise c.WinError(c.get_last_error())
                ticks = lambda value: (value.dwHighDateTime << 32) | value.dwLowDateTime
                identity = ticks(created)
                if pid in identities and identities[pid] != identity: raise RuntimeError('PID identity changed')
                identities[pid] = identity
                rows.append(dict(pid=pid, role=role, creationTicks=identity, workingSetBytes=memory.workingSet,
                                 privateBytes=memory.privateBytes, cpuNs=(ticks(system) + ticks(user)) * 100))
            finally: kernel.CloseHandle(handle)
        return rows
    started = time.monotonic()
    with (args.output / 'samples.jsonl').open('xb') as journal:
        while not args.stop_file.exists():
            if time.monotonic() - started > args.max_seconds: raise TimeoutError('Monitor maximum duration reached')
            rows = snapshot(); samples.append(dict(elapsedSeconds=time.monotonic() - started, processes=rows))
            journal.write((json.dumps(samples[-1]) + '\n').encode('utf-8'))
            journal.flush(); os.fsync(journal.fileno())
            (args.output / 'ready').write_text('ready\n', encoding='utf-8')
            for _ in range(20):
                if args.stop_file.exists(): break
                time.sleep(.1)
    (args.output / 'report.json').write_text(json.dumps(dict(passed=True, rootPid=args.pid, samples=samples,
         scope='Core and its GHDL descendants only; not host health, temperature or global memory.'), indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__': main()
