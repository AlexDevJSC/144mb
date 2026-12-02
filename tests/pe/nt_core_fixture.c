/* SPDX-License-Identifier: MIT */
/* A freestanding AMD64 PE validates native ntdll + Win32 ABI and state. */
#include <windows.h>
#include <stdint.h>

#define NT_OK ((LONG)0)
#define NT_INVALID_HANDLE ((LONG)0xc0000008u)
#define NT_INVALID_INFO_CLASS ((LONG)0xc0000003u)
#define NT_INFO_LENGTH_MISMATCH ((LONG)0xc0000004u)
#define NT_INVALID_PARAMETER ((LONG)0xc000000du)
#define NT_NOT_SUPPORTED ((LONG)0xc00000bbu)
#define NT_CONFLICTING_ADDRESSES ((LONG)0xc0000018u)

typedef struct {
    LONG exit_status;
    void *peb;
    uintptr_t affinity;
    LONG base_priority;
    uintptr_t pid, parent;
} PROCESS_BASIC;

typedef struct {
    LONG exit_status;
    void *teb;
    struct { uintptr_t process, thread; } client_id;
    uintptr_t affinity;
    LONG priority, base_priority;
} THREAD_BASIC;

__declspec(dllimport) LONG NTAPI NtQueryInformationProcess(HANDLE, ULONG, void *, ULONG, ULONG *);
__declspec(dllimport) LONG NTAPI NtQueryInformationThread(HANDLE, ULONG, void *, ULONG, ULONG *);
__declspec(dllimport) void *NTAPI RtlGetCurrentPeb(void);
__declspec(dllimport) LONG NTAPI NtAllocateVirtualMemory(HANDLE, void **, uintptr_t,
                                                          SIZE_T *, ULONG, ULONG);
__declspec(dllimport) LONG NTAPI NtFreeVirtualMemory(HANDLE, void **, SIZE_T *, ULONG);
__declspec(dllimport) LONG NTAPI NtProtectVirtualMemory(HANDLE, void **, SIZE_T *, ULONG, ULONG *);
__declspec(dllimport) LONG NTAPI NtQueryVirtualMemory(HANDLE, const void *, ULONG,
                                                       void *, SIZE_T, SIZE_T *);

static uintptr_t gs_pointer(unsigned int offset)
{
    uintptr_t address;
    __asm__ volatile("movq %%gs:(%1), %0" : "=r"(address) : "r"((uintptr_t)offset));
    return address;
}

/* Exact reserve/commit matrix from NT-Windows-Probe 1.0, AMD64
 * Windows build 26300. Each commit starts with a fresh reservation. */
static int test_observed_memory(HANDLE process)
{
    static const SIZE_T requests[]={0,1,4095,4096,4097,8193};
    static const SIZE_T rounded[]={0,4096,4096,4096,8192,12288};
    static const SIZE_T offsets[]={0,1,4095,4096,4097};
    static const SIZE_T lengths[]={1,2,4096,4097};
    MEMORY_BASIC_INFORMATION info={0};
    for(unsigned i=0;i<sizeof(requests)/sizeof(requests[0]);++i){
        void *base=NULL;SIZE_T size=requests[i];
        LONG status=NtAllocateVirtualMemory(process,&base,0,&size,MEM_RESERVE,PAGE_READWRITE);
        if(!requests[i]){
            if(status!=NT_INVALID_PARAMETER||size!=0)return 30;
            continue;
        }
        if(status!=NT_OK||!base||size!=rounded[i]||(uintptr_t)base%65536||
           VirtualQuery(base,&info,sizeof(info))!=sizeof(info)||info.State!=MEM_RESERVE)return 31;
        size=0;
        if(NtFreeVirtualMemory(process,&base,&size,MEM_RELEASE)!=NT_OK)return 32;
    }
    for(unsigned i=0;i<sizeof(offsets)/sizeof(offsets[0]);++i)
        for(unsigned j=0;j<sizeof(lengths)/sizeof(lengths[0]);++j){
            void *base=NULL;SIZE_T size=16384;
            if(NtAllocateVirtualMemory(process,&base,0,&size,MEM_RESERVE,PAGE_READWRITE)!=NT_OK||
               !base||size!=16384)return 33;
            void *portion=(BYTE *)base+offsets[i];SIZE_T length=lengths[j];
            SIZE_T start=offsets[i]&~(SIZE_T)4095;
            SIZE_T span=((offsets[i]-start+lengths[j]+4095)&~(SIZE_T)4095);
            if(NtAllocateVirtualMemory(process,&portion,0,&length,MEM_COMMIT,PAGE_READWRITE)!=NT_OK||
               portion!=(BYTE *)base+start||length!=span||
               VirtualQuery(portion,&info,sizeof(info))!=sizeof(info)||
               info.State!=MEM_COMMIT||info.Protect!=PAGE_READWRITE||info.RegionSize!=span)return 34;
            size=0;
            if(NtFreeVirtualMemory(process,&base,&size,MEM_RELEASE)!=NT_OK)return 35;
        }
    void *base=NULL;SIZE_T size=3*4096;
    if(NtAllocateVirtualMemory(process,&base,0,&size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)!=NT_OK)return 36;
    void *portion=(BYTE *)base+4095;SIZE_T length=2;
    if(NtFreeVirtualMemory(process,&portion,&length,MEM_DECOMMIT)!=NT_OK||portion!=base||length!=8192)return 37;
    for(unsigned i=0;i<3;++i)
        if(VirtualQuery((BYTE *)base+i*4096,&info,sizeof(info))!=sizeof(info)||
           info.State!=(i<2?MEM_RESERVE:MEM_COMMIT))return 38;
    size=0;
    if(NtFreeVirtualMemory(process,&base,&size,MEM_RELEASE)!=NT_OK)return 39;
    return 0;
}

int import_fixture_entry(void)
{
    const HANDLE process = GetCurrentProcess();
    const HANDLE thread = GetCurrentThread();
    PROCESS_BASIC basic = {0};
    THREAD_BASIC thread_basic = {0};
    ULONG returned = 0;
    uintptr_t process_affinity = 0, system_affinity = 0;
    BOOL supported_affinity = GetProcessAffinityMask(process, &process_affinity,
                                                    &system_affinity);
    DWORD affinity_error = supported_affinity ? 0 : GetLastError();
    SetLastError(0x5678);
    LONG process_result = NtQueryInformationProcess(process, 0, &basic,
                                                     sizeof(basic), &returned);
    if (sizeof(basic) != 48 || sizeof(thread_basic) != 48 ||
        returned != sizeof(basic) || GetLastError() != 0x5678)
        return 10;
    if (supported_affinity) {
        if (process_result != NT_OK || process_affinity == 0 ||
            basic.affinity != process_affinity ||
            basic.peb != (void *)gs_pointer(0x60) ||
            basic.peb != RtlGetCurrentPeb() ||
            basic.pid != GetCurrentProcessId() || basic.exit_status != 259)
            return 10;
    } else {
        /* On Linux hosts with CPUs outside group zero, both public and
         * native queries must refuse to invent a 64-bit Windows mask.
         * We can still inspect the independent RtlGetCurrentPeb API. */
        if (affinity_error != ERROR_NOT_SUPPORTED || process_result != NT_NOT_SUPPORTED)
            return 10;
        basic.peb = RtlGetCurrentPeb();
    }

    /* Real Win64 programs discover their module by following PEB->Ldr
     * and the InLoadOrderModuleList from GS. Check that the primary
     * image is linked, its path is a Unicode string and its size
     * corresponds to a mapped PE image. */
    const unsigned char *peb = (const unsigned char *)basic.peb;
    const unsigned char *ldr = *(const unsigned char *const *)(peb + 0x18);
    if (ldr == NULL || *(const ULONG *)(ldr) < 0x40 ||
        *(const BYTE *)(ldr + 4) == 0)
        return 26;
    const unsigned char *entry = *(const unsigned char *const *)(ldr + 0x10);
    if (entry == NULL ||
        *(const unsigned char *const *)(entry + 8) != ldr + 0x10 ||
        *(const uintptr_t *)(entry + 0x30) == 0 ||
        *(const uintptr_t *)(entry + 0x38) <= *(const uintptr_t *)(entry + 0x30) ||
        *(const ULONG *)(entry + 0x40) < 4096 ||
        *(const WCHAR *const *)(entry + 0x50) == NULL ||
        *(const WCHAR *const *)(entry + 0x60) == NULL)
        return 27;

    if (NtQueryInformationThread(thread, 0, &thread_basic, sizeof(thread_basic), &returned) != NT_OK ||
        returned != sizeof(thread_basic) || thread_basic.teb != (void *)gs_pointer(0x30) ||
        thread_basic.client_id.process != GetCurrentProcessId() ||
        thread_basic.client_id.thread != GetCurrentThreadId() ||
        GetLastError() != 0x5678)
        return 11;

    if (NtQueryInformationThread((HANDLE)(uintptr_t)17, 0, &thread_basic,
                                 sizeof(thread_basic), NULL) != NT_INVALID_HANDLE ||
        NtQueryInformationProcess(process, 99, &basic, sizeof(basic), NULL) != NT_INVALID_INFO_CLASS ||
        NtQueryInformationProcess(process, 0, &basic, sizeof(basic) - 1, &returned) != NT_INFO_LENGTH_MISMATCH ||
        returned != sizeof(basic) || GetLastError() != 0x5678)
        return 12;

    uintptr_t wow64 = UINTPTR_MAX;
    if (NtQueryInformationProcess(process, 26, &wow64, sizeof(wow64), &returned) != NT_OK ||
        wow64 != 0 || returned != sizeof(wow64))
        return 13;

    void *base = NULL;
    SIZE_T size = 8192;
    if (NtAllocateVirtualMemory(process, &base, 0, &size, MEM_RESERVE | MEM_COMMIT,
                                PAGE_READWRITE) != NT_OK ||
        base == NULL || size != 8192 || GetLastError() != 0x5678)
        return 14;

    MEMORY_BASIC_INFORMATION info = {0};
    SIZE_T actual = 0;
    if (NtQueryVirtualMemory(process, base, 0, &info, sizeof(info), &actual) != NT_OK ||
        actual != sizeof(info) || info.AllocationBase != base ||
        info.RegionSize != size || info.State != MEM_COMMIT || info.Protect != PAGE_READWRITE)
        return 15;

    void *portion = (unsigned char *)base + 3;
    SIZE_T portion_size = 1024;
    ULONG old = 0;
    if (NtProtectVirtualMemory(process, &portion, &portion_size,
                               PAGE_READONLY, &old) != NT_OK ||
        portion != base || portion_size != 4096 || old != PAGE_READWRITE ||
        GetLastError() != 0x5678)
        return 16;

    if (NtAllocateVirtualMemory(process, &portion, 1, &portion_size,
                                MEM_COMMIT, PAGE_READWRITE) != NT_INVALID_PARAMETER ||
        NtQueryVirtualMemory(process, base, 25, &info, sizeof(info), NULL) != NT_INVALID_INFO_CLASS ||
        GetLastError() != 0x5678)
        return 17;

    portion = (unsigned char *)base + 4095;
    portion_size = 2;
    if (NtFreeVirtualMemory(process, &portion, &portion_size, MEM_DECOMMIT) != NT_OK ||
        portion != base || portion_size != 8192 ||
        NtQueryVirtualMemory(process, base, 0, &info, sizeof(info), NULL) != NT_OK ||
        info.State != MEM_RESERVE || info.RegionSize != 8192 ||
        GetLastError() != 0x5678) return 20;
    portion = (unsigned char *)base + 4095; portion_size = 2;
    if (NtAllocateVirtualMemory(process, &portion, 0, &portion_size, MEM_COMMIT,
                                PAGE_READWRITE) != NT_OK ||
        portion != base || portion_size != 8192 ||
        *(unsigned char *)base != 0 || GetLastError() != 0x5678) return 21;
    portion_size = 0;
    if (NtFreeVirtualMemory(process, &portion, &portion_size, MEM_DECOMMIT) != NT_OK ||
        NtQueryVirtualMemory(process, base, 0, &info, sizeof(info), NULL) != NT_OK ||
        info.State != MEM_RESERVE || GetLastError() != 0x5678) return 22;
    size = 0;
    if (NtFreeVirtualMemory(process, &base, &size, MEM_RELEASE) != NT_OK ||
        size != 0 || GetLastError() != 0x5678)
        return 18;
    if (NtQueryVirtualMemory(process, base, 0, &info, sizeof(info), NULL) != NT_CONFLICTING_ADDRESSES)
        return 19;
    return test_observed_memory(process);
}
