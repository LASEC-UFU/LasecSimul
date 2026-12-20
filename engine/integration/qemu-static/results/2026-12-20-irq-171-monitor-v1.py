"""Read counters of the benchmark's existing Windows owner thread.
Optional affinity applies only to that thread of that child Core process and
is restored at exit. JSON lines over stdio; no target code or DLL changes.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import ctypes as C
from ctypes import wintypes as W
import json
import os
import sys
import time


class GroupAffinity(C.Structure):
    _fields_ = [('Mask', C.c_size_t), ('Group', W.WORD), ('Reserved', W.WORD * 3)]


class ProcessorNumber(C.Structure):
    _fields_ = [('Group', W.WORD), ('Number', W.BYTE), ('Reserved', W.BYTE)]


class ProcessorTimes(C.Structure):
    _fields_ = [('idle', C.c_int64), ('kernel', C.c_int64), ('user', C.c_int64),
                ('reserved', C.c_int64 * 2), ('reserved2', W.ULONG)]


class ProcessorTopology(C.Structure):
    _fields_ = [('mask', C.c_size_t), ('relationship', W.DWORD), ('reserved', C.c_uint64 * 2)]


class MemoryCounters(C.Structure):
    _fields_ = [('cb', W.DWORD), ('faults', W.DWORD), ('sizes', C.c_size_t * 8)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid', type=int, required=True)
    parser.add_argument('--tid', type=int, required=True)
    parser.add_argument('--cpu', type=int)
    args = parser.parse_args()
    if sys.platform != 'win32':raise ValueError('Windows monitor required')
    k = C.WinDLL('kernel32', use_last_error=True)
    n = C.WinDLL('ntdll')
    def api(name, restype, argtypes):
        f = getattr(k, name);f.restype = restype;f.argtypes = argtypes;return f
    open_thread = api('OpenThread', W.HANDLE, [W.DWORD, W.BOOL, W.DWORD])
    open_process = api('OpenProcess', W.HANDLE, [W.DWORD, W.BOOL, W.DWORD])
    close = api('CloseHandle', W.BOOL, [W.HANDLE])
    times = api('GetThreadTimes', W.BOOL, [W.HANDLE] + [C.POINTER(W.FILETIME)] * 4)
    process_times = api('GetProcessTimes', W.BOOL, [W.HANDLE] + [C.POINTER(W.FILETIME)] * 4)
    cycles = api('QueryThreadCycleTime', W.BOOL, [W.HANDLE, C.POINTER(C.c_uint64)])
    group = api('GetThreadGroupAffinity', W.BOOL, [W.HANDLE, C.POINTER(GroupAffinity)])
    ideal = api('GetThreadIdealProcessorEx', W.BOOL, [W.HANDLE, C.POINTER(ProcessorNumber)])
    set_affinity = api('SetThreadAffinityMask', C.c_size_t, [W.HANDLE, C.c_size_t])
    thread_pid = api('GetProcessIdOfThread', W.DWORD, [W.HANDLE])
    priority = api('GetThreadPriority', C.c_int, [W.HANDLE])
    memory = api('K32GetProcessMemoryInfo', W.BOOL, [W.HANDLE, C.POINTER(MemoryCounters), W.DWORD])
    topology = api('GetLogicalProcessorInformation', W.BOOL, [C.POINTER(ProcessorTopology), C.POINTER(W.DWORD)])
    n.NtQuerySystemInformation.restype = C.c_long
    n.NtQuerySystemInformation.argtypes = [W.ULONG, C.c_void_p, W.ULONG, C.POINTER(W.ULONG)]
    th = open_thread(0x40 | 0x800 | (0x20 if args.cpu is not None else 0), False, args.tid)
    ph = open_process(0x1000, False, args.pid)
    if not th or not ph:raise C.WinError(C.get_last_error())
    previous = 0
    def check(ok):
        if not ok:raise C.WinError(C.get_last_error())
    def ft(value):return (value.dwHighDateTime << 32) | value.dwLowDateTime
    def get_times(function, handle):
        fields = [W.FILETIME() for _ in range(4)]
        check(function(handle, *(C.byref(f) for f in fields)))
        return dict(kernel100ns=ft(fields[2]), user100ns=ft(fields[3]))
    def sample():
        before = time.perf_counter_ns()
        tick = C.c_uint64();check(cycles(th, C.byref(tick)))
        length = W.ULONG();cpu = (ProcessorTimes * os.cpu_count())()
        status = n.NtQuerySystemInformation(8, cpu, C.sizeof(cpu), C.byref(length))
        if status < 0 or length.value != C.sizeof(cpu):raise ValueError('processor-time query layout differs')
        result = dict(thread=get_times(times, th), process=get_times(process_times, ph),
                      threadCycles=tick.value,
                      processors=[dict(idle100ns=x.idle, kernel100ns=x.kernel, user100ns=x.user) for x in cpu])
        mem = MemoryCounters();mem.cb = C.sizeof(mem);check(memory(ph, C.byref(mem), mem.cb))
        result.update(pageFaults=mem.faults, workingSetBytes=mem.sizes[1])
        result.update(hostWallMs=(before + time.perf_counter_ns()) / 2e6,
                      queryMs=(time.perf_counter_ns() - before) / 1e6)
        return result
    def emit(value):print(json.dumps(value), flush=True)
    try:
        if thread_pid(th) != args.pid:raise ValueError('thread does not belong to the benchmark Core')
        affinity = GroupAffinity();check(group(th, C.byref(affinity)))
        if args.cpu is not None:
            if affinity.Group or args.cpu < 0 or args.cpu >= 64 or not (affinity.Mask & (1 << args.cpu)):
                raise ValueError('requested processor is outside the owner group/affinity')
            previous = set_affinity(th, 1 << args.cpu);check(previous)
        selected = ProcessorNumber();check(ideal(th, C.byref(selected)))
        current = GroupAffinity();check(group(th, C.byref(current)))
        size = W.DWORD();topology(None, C.byref(size))
        items = (ProcessorTopology * (size.value // C.sizeof(ProcessorTopology)))()
        check(topology(items, C.byref(size)))
        emit(dict(ready=True, pid=args.pid, tid=args.tid, pinnedCpu=args.cpu,
                  affinityMask=hex(current.Mask), originalAffinityMask=hex(affinity.Mask),
                  processorGroup=current.Group, idealProcessor=selected.Number,
                  threadPriority=priority(th), physicalCoreMasks=[hex(x.mask) for x in items if x.relationship == 0]))
        for line in sys.stdin:
            command = json.loads(line)
            if command['op'] == 'stop':break
            if command['op'] != 'sample':raise ValueError('unknown monitor command')
            emit(sample())
    finally:
        if previous:check(set_affinity(th, previous))
        close(th);close(ph)
    emit(dict(stopped=True, affinityRestored=bool(previous)))


if __name__ == '__main__':
    try:main()
    except Exception as error:
        print(json.dumps(dict(error=str(error))), flush=True);raise SystemExit(1)
