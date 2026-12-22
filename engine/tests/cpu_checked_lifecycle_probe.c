/* Measure current native-provider session limits through the public ABI.
 * A successful probe of refusal is NOT support for reusable sessions.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define wmain checked_baseline_main
#include "cpu_checked_dll_client.c"
#undef wmain

static void probe_close(LqCpu **slot)
{
    ULONGLONG deadline=GetTickCount64()+5000;
    int status;
    do {
        status=api->close(slot);
        if(!status)break;
        CHECK(*slot && (status==-EAGAIN || status==-EBUSY));
        CHECK(GetTickCount64()<deadline);Sleep(1);
    }while(1);
    CHECK(!*slot && !api->close(slot));
}

int wmain(int argc,wchar_t **argv)
{
    CHECK(argc==4 || argc==5);
    bool sequential=!wcscmp(argv[3],L"sequential");
    CHECK(sequential || !wcscmp(argv[3],L"concurrent"));
    size_t image_size;uint8_t *image=read_image(argv[2],&image_size);
    if(sequential){
        CHECK(checked_baseline_main(3,argv)==0);
    }else{
        SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
        HMODULE module=LoadLibraryExW(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        CHECK(module);
        typedef const LqCpuEngineChecked *(*Lookup)(const char *,uint32_t);
        Lookup lookup=(Lookup)GetProcAddress(module,"lq_cpu_engine_checked");CHECK(lookup);
        api=lookup("tcg-arm",LQ_CPU_CHECKED_API_VERSION);CHECK(api);
        LqCpuHost host={NULL,read_mmio,write_mmio};
        LqCpuCreateInfo info={LQ_CPU_CHECKED_API_VERSION,"cortex-m4f",image,image_size};
        CHECK(!api->create(&info,&host,&cpu) && !api->start(cpu));
        if(argc==5){
            HANDLE gate=OpenEventW(SYNCHRONIZE,FALSE,argv[4]);CHECK(gate);
            printf("Lifecycle ready: pid=%lu nativeActive=1\n",GetCurrentProcessId());fflush(stdout);
            CHECK(WaitForSingleObject(gate,20000)==WAIT_OBJECT_0);CloseHandle(gate);
        }
    }
    LqCpuHost host={NULL,read_mmio,write_mmio};
    LqCpuCreateInfo info={LQ_CPU_CHECKED_API_VERSION,"cortex-m4f",image,image_size};
    LqCpu *second=(LqCpu *)(uintptr_t)1;int created=api->create(&info,&host,&second);
    if(created){
        CHECK(sequential && created==-EBUSY && second==(LqCpu *)(uintptr_t)1);
        free(image);
        printf("Lifecycle probe: pid=%lu mode=sequential secondCreate=%d secondStart=skipped outputPreserved=1 firstIntact=1 reusable=0\n",GetCurrentProcessId(),created);
        return 0;
    }
    CHECK(!created && second);
    int started=api->start(second);
    CHECK(started==-EBUSY); /* Baseline limitation, not a desired final state. */
    probe_close(&second);
    if(!sequential){
        uint8_t *flash=calloc(1,4096),*ram=calloc(1,128*1024);CHECK(flash && ram);
        put32(flash,0x2001f000);put32(flash+4,0x101);
        flash[0x100]=7;flash[0x101]=0x20;flash[0x102]=0xfe;flash[0x103]=0xe7;
        CHECK(!api->map(cpu,0,4096,flash,5) && !api->map(cpu,0x20000000,128*1024,ram,7));
        CHECK(!api->reset(cpu,LQ_RESET_POWER));run_to(2,LQ_STOP_BUDGET,2);CHECK(reg_value(0)==7);
        probe_close(&cpu);free(ram);free(flash);
    }
    free(image);
    printf("Lifecycle probe: pid=%lu mode=%s secondCreate=%d secondStart=%d secondClosed=1 firstIntact=1 reusable=0\n",
           GetCurrentProcessId(),sequential?"sequential":"concurrent",created,started);
    return 0;
}
