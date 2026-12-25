"""Compile and execute an owned GLib/pixman/resource probe with restored SDK.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
from native_packet_sdk import packet,sdk_files,sha,save,environment,child

C_SOURCE='''/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <glib.h>
#include <pixman.h>
#include <slirp/libslirp.h>
#include <windows.h>
__declspec(dllexport) int lqemu_sdk_package_probe(void) {
    char *text = g_strdup("LQEMU");
    pixman_region32_t region;
    pixman_region32_init_rect(&region, 1, 2, 3, 4);
    const pixman_box32_t *box = pixman_region32_extents(&region);
    int ok = g_str_has_prefix(text, "LQ") && box->x2 == 4 && box->y2 == 6;
    pixman_region32_fini(&region);
    g_free(text);
    return ok ? 0 : 1;
}
'''
RC_SOURCE='''/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <winver.h>
1 VERSIONINFO
FILEVERSION 1,0,0,0
PRODUCTVERSION 1,0,0,0
FILEOS VOS_NT_WINDOWS32
FILETYPE VFT_DLL
BEGIN
END
'''


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','sdk-root','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    recipe=packet(args.packet.resolve())
    sdk=args.sdk_root.resolve()
    before=sdk_files(recipe,sdk)
    output=args.output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    env=environment(sdk)
    assert Path(shutil.which('cc.exe',path=env['PATH'])).resolve()==sdk/'bin/cc.exe'
    (output/'probe.c').write_text(C_SOURCE,encoding='utf-8',newline='\n')
    (output/'probe.rc').write_text(RC_SOURCE,encoding='utf-8',newline='\n')
    commands=[]
    def run(label,command):
        done=subprocess.run(list(map(str,command)),cwd=output,env=env,capture_output=True)
        (output/(label+'.stdout')).write_bytes(done.stdout)
        (output/(label+'.stderr')).write_bytes(done.stderr)
        commands.append(dict(name=label,command=list(map(str,command)),returncode=done.returncode,
            stdoutSha256=sha(output/(label+'.stdout')),stderrSha256=sha(output/(label+'.stderr'))))
        save(output/'commands.json',commands)
        assert done.returncode==0,('smoke command failed; private stderr',label)
        return done.stdout
    cc=sdk/'bin/cc.exe'
    observations={}
    for helper,row in recipe['sdkToolObservations'].items():
        actual=Path(run('helper-'+helper,[cc,'-print-prog-name='+helper]).decode().strip()).resolve()
        assert actual==child(sdk,row['path']),'compiler helper escaped restored SDK'
        observations[helper]=str(actual)
    run('resource',[sdk/'bin/windres.exe','--input-format=rc','--output-format=coff','--target=pe-x86-64',
        '--preprocessor=cc.exe','--preprocessor-arg=-E','--preprocessor-arg=-xc','--preprocessor-arg=-DRC_INVOKED',
        '--preprocessor-arg=--sysroot='+sdk.as_posix(),'-i',output/'probe.rc','-o',output/'resource.obj'])
    archives=[value.replace('@@SDK@@',sdk.as_posix()) for value in recipe['link'] if value.startswith('@@SDK@@') and value.endswith('.a')]
    system_flags=[value for value in recipe['link'] if value.startswith('-l')]
    executable=output/'probe.dll'
    run('compile-link',[cc,'--sysroot='+sdk.as_posix(),'-std=c11','-static','-shared','-Wl,--no-undefined',
        '-DWIN32_LEAN_AND_MEAN','-DGLIB_STATIC_COMPILATION','-DLIBSLIRP_STATIC',
        '-I'+(sdk/'include/glib-2.0').as_posix(),'-I'+(sdk/'lib/glib-2.0/include').as_posix(),
        '-I'+(sdk/'include/pixman-1').as_posix(),output/'probe.c',output/'resource.obj',
        '-o',executable,'-Wl,--start-group',*archives,*system_flags,'-Wl,--end-group'])
    loader='import ctypes,os,sys; directory=os.add_dll_directory(sys.argv[2]); dll=ctypes.CDLL(sys.argv[1]); dll.lqemu_sdk_package_probe.restype=ctypes.c_int; assert dll.lqemu_sdk_package_probe()==0; print("SDK_PACKAGE_SMOKE passed")'
    assert run('execute',[sys.executable,'-I','-S','-B','-c',loader,executable,sdk/'bin'])==b'SDK_PACKAGE_SMOKE passed\r\n'
    sections=run('sections',[sdk/'bin/objdump.exe','-h',executable])
    assert b'.rsrc' in sections,'linked Windows resource absent'
    for name,digest in before.items():assert sha(name)==digest,name
    save(output/'report.json',dict(passed=True,nativeRecipeSha256=sha(args.packet/'recipe.json'),
        sdkFilesVerified=len(before),sdkUnchanged=True,compilerHelperObservations=observations,commands=commands,
        sourceSha256=sha(output/'probe.c'),resourceSourceSha256=sha(output/'probe.rc'),
        probeDllSha256=sha(executable),windowsResourceLinked=True,glibAndPixmanCallsExecuted=True,
        slirpHeaderCompiled=True,compilerJobsLimit=1,fullNativeProviderRebuilt=False,
        fullConfigurationSdkProvisioned=False,systemCallClosureProved=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,sdkFiles=len(before),ownedProbeExecuted=True)))


if __name__=='__main__':main()
