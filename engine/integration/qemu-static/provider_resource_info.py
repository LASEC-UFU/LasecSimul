"""Inspect PE resources as data through Windows, without running DllMain.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import sys


def inspect(path):
    if os.name!='nt':raise RuntimeError('Windows resource inspection requires Windows')
    path=str(Path(path).resolve());version=ctypes.WinDLL('version',use_last_error=True)
    version.GetFileVersionInfoSizeW.argtypes=[wintypes.LPCWSTR,ctypes.POINTER(wintypes.DWORD)]
    version.GetFileVersionInfoSizeW.restype=wintypes.DWORD
    version.GetFileVersionInfoW.argtypes=[wintypes.LPCWSTR,wintypes.DWORD,wintypes.DWORD,ctypes.c_void_p]
    version.GetFileVersionInfoW.restype=wintypes.BOOL
    version.VerQueryValueW.argtypes=[ctypes.c_void_p,wintypes.LPCWSTR,ctypes.POINTER(ctypes.c_void_p),ctypes.POINTER(wintypes.UINT)]
    version.VerQueryValueW.restype=wintypes.BOOL
    ignored=wintypes.DWORD();size=version.GetFileVersionInfoSizeW(path,ctypes.byref(ignored))
    if not size:raise ctypes.WinError(ctypes.get_last_error())
    data=ctypes.create_string_buffer(size)
    if not version.GetFileVersionInfoW(path,0,size,data):raise ctypes.WinError(ctypes.get_last_error())
    def query(name):
        pointer=ctypes.c_void_p();length=wintypes.UINT()
        if not version.VerQueryValueW(data,name,ctypes.byref(pointer),ctypes.byref(length)):return None,0
        return pointer.value,length.value
    address,length=query('\\');assert address and length==52
    fixed=list((wintypes.DWORD*13).from_address(address));assert fixed[0]==0xfeef04bd
    address,length=query('\\VarFileInfo\\Translation');assert address and length>=4 and length%4==0
    translations=list((ctypes.c_uint16*(length//2)).from_address(address));strings={}
    for i in range(0,len(translations),2):
        block=f'{translations[i]:04x}{translations[i+1]:04x}';values={}
        for field in ('CompanyName','FileDescription','FileVersion','InternalName','OriginalFilename','ProductName','ProductVersion','Comments'):
            address,length=query('\\StringFileInfo\\'+block+'\\'+field)
            values[field]=ctypes.wstring_at(address,length).rstrip('\0') if address and length else None
        strings[block]=values
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    callback_type=ctypes.WINFUNCTYPE(wintypes.BOOL,ctypes.c_void_p,ctypes.c_void_p,ctypes.c_ssize_t)
    kernel.LoadLibraryExW.argtypes=[wintypes.LPCWSTR,ctypes.c_void_p,wintypes.DWORD];kernel.LoadLibraryExW.restype=ctypes.c_void_p
    kernel.EnumResourceTypesW.argtypes=[ctypes.c_void_p,callback_type,ctypes.c_ssize_t];kernel.EnumResourceTypesW.restype=wintypes.BOOL
    kernel.FreeLibrary.argtypes=[ctypes.c_void_p];kernel.FreeLibrary.restype=wintypes.BOOL
    types=[]
    @callback_type
    def record(module,resource_type,context):
        types.append(resource_type if resource_type<=0xffff else ctypes.wstring_at(resource_type));return True
    module=kernel.LoadLibraryExW(path,None,0x2|0x20) # AS_DATAFILE | AS_IMAGE_RESOURCE
    if not module:raise ctypes.WinError(ctypes.get_last_error())
    try:
        if not kernel.EnumResourceTypesW(module,record,0):raise ctypes.WinError(ctypes.get_last_error())
    finally:
        if not kernel.FreeLibrary(module):raise ctypes.WinError(ctypes.get_last_error())
    return dict(path=path,resourceTypes=sorted(types,key=str),fixedInfo=fixed,translations=translations,strings=strings,
        fileType=fixed[9],fileFlags=fixed[7],fileVersion=[fixed[2]>>16,fixed[2]&65535,fixed[3]>>16,fixed[3]&65535],loadedAsDataOnly=True)


if __name__=='__main__':
    if not __debug__:raise SystemExit('verification requires Python without -O')
    print(json.dumps(inspect(sys.argv[1]),indent=2))
