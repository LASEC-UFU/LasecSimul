"""Probe named objects without retaining a handle across firmware shutdown.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import ctypes
from ctypes import wintypes
import json
import sys

if __name__ == '__main__':
    if sys.platform != 'win32': raise SystemExit('Windows object probe required')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('mapping', 'core-event', 'artifact-event'): parser.add_argument('--'+name, required=True)
    args = parser.parse_args()
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.OpenFileMappingW.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
    kernel.OpenFileMappingW.restype = wintypes.HANDLE
    kernel.OpenEventW.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
    kernel.OpenEventW.restype = wintypes.HANDLE
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel.CloseHandle.restype = wintypes.BOOL
    results = {}
    for label, name, function, access in [('mapping',args.mapping,kernel.OpenFileMappingW,4),
        ('coreEvent',args.core_event,kernel.OpenEventW,0x100000),
        ('artifactEvent',args.artifact_event,kernel.OpenEventW,0x100000)]:
        ctypes.set_last_error(0)
        handle = function(access, False, name)
        error = ctypes.get_last_error()
        if handle:
            if not kernel.CloseHandle(handle): raise ctypes.WinError(ctypes.get_last_error())
            results[label] = {'exists': True, 'error': 0}
        else:
            if error != 2: raise ctypes.WinError(error)
            results[label] = {'exists': False, 'error': error}
    print(json.dumps(results))
