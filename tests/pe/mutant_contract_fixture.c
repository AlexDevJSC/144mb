/* SPDX-License-Identifier: MIT */
/* Freestanding PE32+ regression for local NT semaphore and thread objects. */
#include <windows.h>
#include <stdint.h>

#define ST_OK ((LONG)0)
#define ST_OBJECT_EXISTS ((LONG)0x40000000u)
#define ST_TYPE_MISMATCH ((LONG)0xc0000024u)
#define ST_ACCESS_DENIED ((LONG)0xc0000022u)
#define ST_INFO_LENGTH_MISMATCH ((LONG)0xc0000004u)
#define ST_INVALID_INFO_CLASS ((LONG)0xc0000003u)
#define ST_SEMAPHORE_LIMIT ((LONG)0xc0000047u)
#define ST_INVALID_HANDLE ((LONG)0xc0000008u)
#define QUERY_LIMITED_INFORMATION 0x800u
#define QUERY_INFORMATION 0x40u
#define THREAD_SUSPEND_RESUME_ACCESS 2u

struct win_unicode_string {
    USHORT length, maximum;
    WCHAR *buffer;
};
struct win_object_attributes {
    ULONG length;
    uintptr_t root;
    const struct win_unicode_string *name;
    ULONG flags;
    const void *security, *qos;
};
struct win_thread_basic {
    LONG status;
    void *teb;
    struct { uintptr_t process, thread; } id;
    uintptr_t affinity;
    LONG priority, base_priority;
};
struct win_semaphore_basic { LONG count, maximum; };
__declspec(dllimport) LONG NTAPI NtCreateSemaphore(HANDLE *, ACCESS_MASK,
    const struct win_object_attributes *, LONG, LONG);
__declspec(dllimport) LONG NTAPI NtOpenSemaphore(HANDLE *, ACCESS_MASK,
    const struct win_object_attributes *);
__declspec(dllimport) LONG NTAPI NtReleaseSemaphore(HANDLE, LONG, LONG *);
__declspec(dllimport) LONG NTAPI NtQuerySemaphore(HANDLE, ULONG, void *, ULONG, ULONG *);
__declspec(dllimport) LONG NTAPI NtQueryInformationThread(HANDLE, ULONG, void *, ULONG, ULONG *);
struct win_client_id { uintptr_t process, thread; };
__declspec(dllimport) LONG NTAPI NtOpenThread(HANDLE *, ACCESS_MASK,
    const struct win_object_attributes *, const struct win_client_id *);

/* NT Core Diagnostic 1.2 / build 26300. Query padding and failure
 * outputs are observable contracts, not merely struct field values. */
__declspec(dllimport) LONG NTAPI NtCreateMutant(HANDLE *,ACCESS_MASK,
    const struct win_object_attributes *,BOOLEAN);
__declspec(dllimport) LONG NTAPI NtOpenMutant(HANDLE *,ACCESS_MASK,
    const struct win_object_attributes *);
__declspec(dllimport) LONG NTAPI NtQueryMutant(HANDLE,ULONG,void *,ULONG,ULONG *);
__declspec(dllimport) LONG NTAPI NtReleaseMutant(HANDLE,LONG *);
static int mutant_state(HANDLE h,LONG count,BYTE owned,BYTE abandoned)
{
    union { LONG align; BYTE bytes[8]; } b;
    for(unsigned i=0;i<8;++i)b.bytes[i]=0xa5;
    ULONG returned=0xa5a5a5a5u;SetLastError(0x744u);
    LONG status=NtQueryMutant(h,0,b.bytes,8,&returned);
    LONG got=0;__builtin_memcpy(&got,b.bytes,4);
    return status==0&&returned==8&&GetLastError()==0x744u&&got==count&&
           b.bytes[4]==owned&&b.bytes[5]==abandoned&&b.bytes[6]==0xa5&&b.bytes[7]==0xa5;
}
static DWORD WINAPI mutant_abandon(void *arg)
{
    return WaitForSingleObject((HANDLE)arg,0);
}
struct mutant_other_result { HANDLE h; DWORD wait,error; BOOL release; };
static DWORD WINAPI mutant_other(void *arg)
{
    struct mutant_other_result *r=arg;
    r->wait=WaitForSingleObject(r->h,0);
    r->release=ReleaseMutex(r->h);r->error=GetLastError();
    return 0;
}
static int test_mutants(void)
{
    const LONG not_owner=(LONG)0xc0000046u;
    for(unsigned initial=0;initial<2;++initial){
        HANDLE h=CreateMutexW(NULL,initial,NULL);
        LONG prev=0xa5a5a5a5u;
        if(!h||GetLastError()!=0||!mutant_state(h,1-(LONG)initial,(BYTE)initial,0))return 86;
        if(WaitForSingleObject(h,0)!=0||!mutant_state(h,-(LONG)initial,1,0)||
           WaitForSingleObject(h,0)!=0||!mutant_state(h,-1-(LONG)initial,1,0))return 87;
        if(NtReleaseMutant(h,&prev)||prev!=-1-(LONG)initial||
           !mutant_state(h,-(LONG)initial,1,0)||!ReleaseMutex(h)||
           !mutant_state(h,1-(LONG)initial,(BYTE)initial,0))return 88;
        if(initial&&(!ReleaseMutex(h)||!mutant_state(h,1,0,0)))return 89;
        prev=0x5a5a5a5a;SetLastError(0x744u);
        if(NtReleaseMutant(h,&prev)!=not_owner||prev!=0x5a5a5a5a||
           GetLastError()!=0x744u||ReleaseMutex(h)||GetLastError()!=288||
           !CloseHandle(h))return 90;
    }
    HANDLE h=NULL;
    if(NtCreateMutant(&h,0x1f0001u,NULL,FALSE)||!h)return 91;
    for(unsigned len=0;len<=8;++len){
        BYTE b[8];for(unsigned i=0;i<8;++i)b[i]=0xa5;
        ULONG ret=0xa5a5a5a5u;SetLastError(0x744u);
        LONG s=NtQueryMutant(h,0,b,len,&ret);
        if(len==8){if(s||ret!=8||!mutant_state(h,1,0,0))return 92;}
        else {
            if(s!=ST_INFO_LENGTH_MISMATCH||ret!=0xa5a5a5a5u)return 93;
            for(unsigned i=0;i<8;++i)if(b[i]!=0xa5)return 94;
        }
        if(GetLastError()!=0x744u)return 95;
    }
    HANDLE alias=NULL;
    if(!DuplicateHandle(GetCurrentProcess(),h,GetCurrentProcess(),&alias,SYNCHRONIZE,FALSE,0))return 96;
    BYTE b[8];for(unsigned i=0;i<8;++i)b[i]=0xa5;
    ULONG ret=0xa5a5a5a5u;
    if(NtQueryMutant(h,21,b,8,&ret)!=ST_INVALID_INFO_CLASS||ret!=0xa5a5a5a5u)return 110;
    for(unsigned i=0;i<8;++i)if(b[i]!=0xa5)return 111;
    if(NtQueryMutant(alias,0,b,8,&ret)!=ST_ACCESS_DENIED||ret!=0xa5a5a5a5u)return 97;
    for(unsigned i=0;i<8;++i)if(b[i]!=0xa5)return 98;
    LONG prev=99;
    if(WaitForSingleObject(alias,0)||NtReleaseMutant(alias,&prev)||prev!=0||
       NtReleaseMutant(h,NULL)!=not_owner||!CloseHandle(alias)||!CloseHandle(h))return 99;
    if(NtQueryMutant(h,0,b,8,&ret)!=ST_INVALID_HANDLE||ret!=0xa5a5a5a5u)return 100;
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL);
    if(!event||NtQueryMutant(event,0,b,8,&ret)!=ST_TYPE_MISMATCH||
       NtReleaseMutant(event,NULL)!=ST_TYPE_MISMATCH||!CloseHandle(event))return 101;
    h=CreateMutexW(NULL,TRUE,NULL);
    struct mutant_other_result other={.h=h};
    HANDLE worker=CreateThread(NULL,0,mutant_other,&other,0,NULL);
    if(!h||!worker||WaitForSingleObject(worker,5000)||other.wait!=258||
       other.release||other.error!=288||!CloseHandle(worker)||!ReleaseMutex(h))return 102;
    worker=CreateThread(NULL,0,mutant_abandon,h,0,NULL);
    DWORD code=99;
    if(!worker||WaitForSingleObject(worker,5000)||!GetExitCodeThread(worker,&code)||code||
       !mutant_state(h,1,0,1)||WaitForSingleObject(h,0)!=WAIT_ABANDONED_0||
       !mutant_state(h,0,1,0)||!ReleaseMutex(h)||WaitForSingleObject(h,0)||
       !ReleaseMutex(h)||!CloseHandle(worker))return 103;
    event=CreateEventW(NULL,FALSE,FALSE,NULL);HANDLE both[]={h,event};
    if(!event||WaitForMultipleObjects(2,both,TRUE,0)!=258||!mutant_state(h,1,0,0)||
       !SetEvent(event)||WaitForMultipleObjects(2,both,TRUE,0)||
       !mutant_state(h,0,1,0)||WaitForSingleObject(event,0)!=258||
       !ReleaseMutex(h)||!CloseHandle(event)||!CloseHandle(h))return 104;
    /* Existing PE fixture runs in a local namespace, not broker mode. */
    h=CreateMutexW(NULL,FALSE,L"Local\\NtMutantFixture");
    HANDLE same=CreateMutexW(NULL,TRUE,L"Local\\NtMutantFixture");
    if(!h||!same||GetLastError()!=183||!mutant_state(same,1,0,0))return 105;
    HANDLE different=CreateMutexW(NULL,FALSE,L"Local\\ntmutantfixture");
    if(!different||GetLastError()!=0||WaitForSingleObject(h,0)||
       !mutant_state(same,0,1,0)||!mutant_state(different,1,0,0))return 106;
    if(CreateEventW(NULL,FALSE,FALSE,L"Local\\NtMutantFixture")||
       GetLastError()!=ERROR_INVALID_HANDLE)return 107;
    HANDLE opened=OpenMutexW(SYNCHRONIZE,FALSE,L"Local\\NtMutantFixture");
    if(!opened||!ReleaseMutex(opened)||!CloseHandle(opened))return 108;
    static WCHAR native_name[]=L"\\BaseNamedObjects\\NtMutantFixture";
    const struct win_unicode_string native_string={
        sizeof(native_name)-sizeof(WCHAR),sizeof(native_name),native_name};
    const struct win_object_attributes attrs={sizeof(attrs),0,&native_string,0,NULL,NULL};
    HANDLE native=NULL;
    if(NtOpenMutant(&native,SYNCHRONIZE,&attrs)||!native||
       WaitForSingleObject(native,0)||NtReleaseMutant(native,&prev)||prev!=0||
       !CloseHandle(native))return 112;
    static WCHAR win_name[]=L"Local\\NtMutantFixture";
    const struct win_unicode_string win_string={sizeof(win_name)-sizeof(WCHAR),sizeof(win_name),win_name};
    const struct win_object_attributes invalid={sizeof(invalid),0,&win_string,0,NULL,NULL};
    if(NtOpenMutant(&native,SYNCHRONIZE,&invalid)!=(LONG)0xc000003bu||native)return 113;
    if(!CloseHandle(h)||!CloseHandle(same)||!CloseHandle(different))return 109;
    return 0;
}

int import_fixture_entry(void) { return test_mutants(); }
