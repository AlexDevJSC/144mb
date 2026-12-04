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

static DWORD WINAPI stopped_thread(void *context)
{
    volatile DWORD *flag = context;
    *flag = 1;
    return 0x144u;
}

static int test_semaphores(void)
{
    static WCHAR local_name[] = L"Local\\NtSemFixture";
    const struct win_unicode_string unicode = {
        sizeof(local_name) - sizeof(WCHAR), sizeof(local_name), local_name
    };
    const struct win_object_attributes attrs = {sizeof(attrs), 0, &unicode, 0x40, NULL, NULL};
    HANDLE sem = CreateSemaphoreW(NULL, 2, 3, local_name);
    if (sem == NULL || GetLastError() != ERROR_SUCCESS)
        return 10;

    struct win_semaphore_basic info = {-1, -1};
    ULONG returned = 0;
    SetLastError(0x744u);
    if (NtQuerySemaphore(sem, 0, &info, sizeof(info), &returned) != ST_OK ||
        returned != sizeof(info) || info.count != 2 || info.maximum != 3 ||
        GetLastError() != 0x744u)
        return 11;
    HANDLE duplicate = CreateSemaphoreW(NULL, 0, 10, L"local\\ntsemfixture");
    if (duplicate == NULL || duplicate == sem || GetLastError() != ERROR_ALREADY_EXISTS)
        return 12;

    if (WaitForSingleObject(sem, 0) != WAIT_OBJECT_0 ||
        WaitForSingleObject(duplicate, 0) != WAIT_OBJECT_0 ||
        WaitForSingleObject(sem, 0) != WAIT_TIMEOUT)
        return 13;

    LONG previous = -1;
    if (NtReleaseSemaphore(duplicate, 3, &previous) != ST_OK ||
        previous != 0 ||
        NtQuerySemaphore(sem, 0, &info, sizeof(info), &returned) != ST_OK ||
        info.count != 3)
        return 14;
    if (NtReleaseSemaphore(sem, 1, &previous) != ST_SEMAPHORE_LIMIT ||
        previous != 0 || NtQuerySemaphore(sem, 0, &info, sizeof(info), NULL) != ST_OK ||
        info.count != 3)
        return 15;

    HANDLE opened = OpenSemaphoreW(SYNCHRONIZE, FALSE, L"LOCAL\\NtSemFixture");
    if (opened == NULL || WaitForSingleObject(opened, 0) != WAIT_OBJECT_0 ||
        NtReleaseSemaphore(opened, 1, NULL) != ST_ACCESS_DENIED ||
        NtQuerySemaphore(opened, 0, &info, sizeof(info), NULL) != ST_ACCESS_DENIED)
        return 16;
    if (NtQuerySemaphore(sem, 0, &info, 4, &returned) != ST_INFO_LENGTH_MISMATCH ||
        returned != 8 || NtQuerySemaphore(sem, 21, &info, sizeof(info), NULL) != ST_INVALID_INFO_CLASS)
        return 17;

    HANDLE native = NULL;
    if (NtOpenSemaphore(&native, SYNCHRONIZE, &attrs) != ST_OK || native == NULL ||
        NtReleaseSemaphore(native, 1, NULL) != ST_ACCESS_DENIED)
        return 18;

    HANDLE wrong = CreateEventW(NULL, TRUE, FALSE, L"Local\\NtSemFixture");
    if (wrong != NULL || GetLastError() != ERROR_INVALID_HANDLE)
        return 19;
    if (!CloseHandle(sem) || !CloseHandle(duplicate) ||
        !CloseHandle(opened) || !CloseHandle(native))
        return 20;

    if (OpenSemaphoreW(SYNCHRONIZE, FALSE, local_name) != NULL ||
        GetLastError() != ERROR_FILE_NOT_FOUND)
        return 21;

    HANDLE one = CreateSemaphoreW(NULL, 1, 2, NULL);
    HANDLE two = CreateSemaphoreW(NULL, 1, 2, NULL);
    HANDLE both[] = {one, two};
    if (one == NULL || two == NULL ||
        WaitForMultipleObjects(2, both, TRUE, 0) != WAIT_OBJECT_0 ||
        WaitForSingleObject(one, 0) != WAIT_TIMEOUT ||
        WaitForSingleObject(two, 0) != WAIT_TIMEOUT)
        return 22;
    if (!CloseHandle(one) || !CloseHandle(two))
        return 23;
    /* Successful Win32 semaphore calls may reset LastError. Native
     * NTSTATUS calls must preserve its value independently of history. */
    SetLastError(0x746u);
    if (NtCreateSemaphore(&native, 0x1f0003, &attrs, -1, 2) != (LONG)0xc000000du ||
        GetLastError() != 0x746u)
        return 24;
    return 0;
}

static int test_thread_handles(void)
{
    DWORD baseline = 0;
    if (!GetProcessHandleCount(GetCurrentProcess(), &baseline))
        return 50;
    volatile DWORD ran = 0;
    DWORD created_id = 0;
    HANDLE original = CreateThread(NULL, 0, stopped_thread, (void *)&ran,
                                   CREATE_SUSPENDED, &created_id);
    if (original == NULL || created_id == 0 || ran != 0 ||
        GetThreadId(original) != created_id ||
        GetProcessId(GetCurrentProcess()) != GetCurrentProcessId() ||
        GetProcessIdOfThread(GetCurrentThread()) != GetCurrentProcessId() ||
        GetProcessIdOfThread(original) != GetCurrentProcessId())
        return 30;
    HANDLE alias = OpenThread(QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
                              FALSE, created_id);
    if (alias == NULL || alias == original || GetThreadId(alias) != created_id ||
        GetProcessIdOfThread(alias) != GetCurrentProcessId())
        return 31;
    DWORD count = 0, flags = 0;
    if (!GetProcessHandleCount(GetCurrentProcess(), &count) ||
        count != baseline + 2 ||
        !GetHandleInformation(original, &flags) || flags != 0 ||
        !SetHandleInformation(original, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) ||
        !GetHandleInformation(original, &flags) || flags != HANDLE_FLAG_INHERIT ||
        !GetHandleInformation(alias, &flags) || flags != 0)
        return 51;

    /* Inherit/protect flags belong to each HANDLE, not to the shared
     * thread object. A protected alias cannot be closed accidentally. */
    if (!SetHandleInformation(alias, HANDLE_FLAG_PROTECT_FROM_CLOSE,
                              HANDLE_FLAG_PROTECT_FROM_CLOSE) ||
        !GetHandleInformation(alias, &flags) ||
        flags != HANDLE_FLAG_PROTECT_FROM_CLOSE)
        return 52;
    SetLastError(0x770u);
    if (CloseHandle(alias) || GetLastError() != ERROR_ACCESS_DENIED ||
        !GetHandleInformation(alias, &flags) ||
        flags != HANDLE_FLAG_PROTECT_FROM_CLOSE)
        return 53;
    if (!SetHandleInformation(alias, HANDLE_FLAG_PROTECT_FROM_CLOSE, 0) ||
        !GetHandleInformation(alias, &flags) || flags != 0)
        return 54;

    HANDLE self_dup = OpenProcess(PROCESS_DUP_HANDLE, FALSE, GetCurrentProcessId());
    HANDLE query_dup = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                  GetCurrentProcessId());
    HANDLE duplicated = NULL;
    if (self_dup == NULL || query_dup == NULL ||
        !DuplicateHandle(self_dup, original, self_dup, &duplicated, 0, FALSE,
                         DUPLICATE_SAME_ACCESS) ||
        duplicated == NULL || duplicated == original ||
        !GetHandleInformation(duplicated, &flags) || flags != 0)
        return 55;
    SetLastError(0);
    HANDLE denied = NULL;
    if (DuplicateHandle(query_dup, original, self_dup, &denied, 0, FALSE,
                        DUPLICATE_SAME_ACCESS) ||
        GetLastError() != ERROR_ACCESS_DENIED || denied != NULL)
        return 56;
    if (!SetHandleInformation(duplicated, HANDLE_FLAG_PROTECT_FROM_CLOSE,
                              HANDLE_FLAG_PROTECT_FROM_CLOSE))
        return 57;
    SetLastError(0);
    if (DuplicateHandle(self_dup, duplicated, self_dup, &denied, 0, FALSE,
                        DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE) ||
        GetLastError() != ERROR_ACCESS_DENIED || denied != NULL ||
        !GetHandleInformation(duplicated, &flags) ||
        flags != HANDLE_FLAG_PROTECT_FROM_CLOSE)
        return 58;
    if (!SetHandleInformation(duplicated, HANDLE_FLAG_PROTECT_FROM_CLOSE, 0) ||
        !CloseHandle(duplicated) ||
        !CloseHandle(self_dup) || !CloseHandle(query_dup))
        return 59;

    const struct win_client_id ids = {GetCurrentProcessId(), created_id};
    const struct win_object_attributes attributes = {sizeof(attributes), 0, NULL, 0, NULL, NULL};
    HANDLE native = NULL;
    SetLastError(0x7abcu);
    if (NtOpenThread(&native, QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
                     &attributes, &ids) != ST_OK || native == NULL ||
        native == original || native == alias || GetThreadId(native) != created_id ||
        GetLastError() != 0x7abcu)
        return 39;
    if (NtOpenThread(NULL, QUERY_LIMITED_INFORMATION, &attributes, &ids) !=
        (LONG)0xc0000005u || GetLastError() != 0x7abcu)
        return 40;
    struct win_client_id remote = {GetCurrentProcessId() + 123u, created_id};
    if (NtOpenThread(&native, QUERY_LIMITED_INFORMATION, &attributes, &remote) !=
        (LONG)0xc00000bbu || GetLastError() != 0x7abcu)
        return 41;
    HANDLE no_query = OpenThread(THREAD_SUSPEND_RESUME_ACCESS, FALSE, created_id);
    SetLastError(0);
    if (no_query == NULL || GetProcessIdOfThread(no_query) != 0 ||
        GetLastError() != ERROR_ACCESS_DENIED || !CloseHandle(no_query))
        return 42;

    typedef HRESULT (WINAPI *set_thread_description_fn)(HANDLE, PCWSTR);
    typedef HRESULT (WINAPI *get_thread_description_fn)(HANDLE, PWSTR *);
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    /* Copy the function pointer representation instead of casting FARPROC
     * across incompatible prototypes (-Wcast-function-type). */
    FARPROC raw_set = GetProcAddress(kernel, "SetThreadDescription");
    FARPROC raw_get = GetProcAddress(kernel, "GetThreadDescription");
    set_thread_description_fn set_description = NULL;
    get_thread_description_fn get_description = NULL;
    __builtin_memcpy(&set_description, &raw_set, sizeof(set_description));
    __builtin_memcpy(&get_description, &raw_get, sizeof(get_description));
    static const WCHAR full_name[] = L"Nombre-ä-01234567890123456789";
    PWSTR name_copy = NULL;
    if (set_description == NULL || get_description == NULL ||
        set_description(alias, full_name) != (HRESULT)0x80070005u ||
        set_description(original, full_name) != S_OK ||
        get_description(alias, &name_copy) != S_OK || name_copy == NULL)
        return 43;
    for (unsigned int i = 0; i < sizeof(full_name) / sizeof(full_name[0]); ++i)
        if (name_copy[i] != full_name[i])
            return 44;
    if (LocalFree(name_copy) != NULL)
        return 45;

    struct win_thread_basic basic = {0};
    ULONG returned = 0;
    SetLastError(0x755);
    if (NtQueryInformationThread(alias, 0, &basic, sizeof(basic), &returned) != ST_OK ||
        returned != sizeof(basic) || basic.teb == NULL ||
        basic.id.thread != created_id || basic.id.process != GetCurrentProcessId() ||
        basic.status != 259 || basic.affinity == 0 ||
        basic.priority != 8 || basic.base_priority != 8 ||
        GetLastError() != 0x755)
        return 32;
    if (!SetThreadPriority(original, THREAD_PRIORITY_BELOW_NORMAL) ||
        NtQueryInformationThread(alias, 0, &basic, sizeof(basic), NULL) != ST_OK ||
        basic.priority != 7 || basic.base_priority != 7 || basic.affinity == 0)
        return 49;

    if (NtQueryInformationThread(alias, 0, &basic, 2, &returned) != ST_INFO_LENGTH_MISMATCH ||
        returned != sizeof(basic) ||
        NtQueryInformationThread(alias, 19, &basic, sizeof(basic), NULL) != ST_INVALID_INFO_CLASS)
        return 33;

    if (ResumeThread(alias) != 0xffffffffu || GetLastError() != ERROR_ACCESS_DENIED)
        return 34;
    if (ResumeThread(original) != 1 ||
        WaitForSingleObject(alias, 5000) != WAIT_OBJECT_0 || ran != 1)
        return 35;
    if (NtQueryInformationThread(alias, 0, &basic, sizeof(basic), NULL) != ST_OK ||
        basic.status != 0x144 || basic.teb != NULL ||
        basic.priority != 7 || basic.base_priority != 7 || basic.affinity == 0)
        return 36;
    name_copy = NULL;
    if (get_description(native, &name_copy) != S_OK || name_copy == NULL)
        return 46;
    for (unsigned int i = 0; i < sizeof(full_name) / sizeof(full_name[0]); ++i)
        if (name_copy[i] != full_name[i])
            return 47;
    if (LocalFree(name_copy) != NULL)
        return 48;
    if (!CloseHandle(original) || !CloseHandle(alias) || !CloseHandle(native))
        return 37;

    if (GetThreadId((HANDLE)(uintptr_t)15) != 0 ||
        GetLastError() != ERROR_INVALID_HANDLE)
        return 38;
    if (!GetProcessHandleCount(GetCurrentProcess(), &count) || count != baseline)
        return 60;
    SetLastError(0);
    if (SetHandleInformation((HANDLE)(uintptr_t)15, HANDLE_FLAG_INHERIT, 0) ||
        GetLastError() != ERROR_INVALID_HANDLE)
        return 61;
    SetLastError(0);
    if (SetHandleInformation(original, 0x40u, 0x40u) ||
        GetLastError() != ERROR_INVALID_PARAMETER)
        return 62;
    SetLastError(0);
    if (GetProcessHandleCount(GetCurrentProcess(), NULL) ||
        GetLastError() != ERROR_INVALID_PARAMETER)
        return 63;
    return 0;
}

static int test_file_handle_flags(void)
{
    DWORD baseline = 0, count = 0, flags = 0;
    if (!GetProcessHandleCount(GetCurrentProcess(), &baseline))
        return 64;
    static const WCHAR filename[] = L"C:\\nt-stage4-handle-flags.bin";
    HANDLE file = CreateFileW(filename, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ,
                              NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE ||
        !GetProcessHandleCount(GetCurrentProcess(), &count) ||
        count != baseline + 1)
        return 65;
    if (!SetHandleInformation(file, HANDLE_FLAG_INHERIT | HANDLE_FLAG_PROTECT_FROM_CLOSE,
                              HANDLE_FLAG_INHERIT | HANDLE_FLAG_PROTECT_FROM_CLOSE) ||
        !GetHandleInformation(file, &flags) ||
        flags != (HANDLE_FLAG_INHERIT | HANDLE_FLAG_PROTECT_FROM_CLOSE))
        return 66;
    HANDLE duplicate = NULL;
    if (!DuplicateHandle(GetCurrentProcess(), file, GetCurrentProcess(), &duplicate,
                         0, FALSE, DUPLICATE_SAME_ACCESS | 4u) ||
        duplicate == NULL || duplicate == file ||
        !GetHandleInformation(duplicate, &flags) ||
        flags != (HANDLE_FLAG_INHERIT | HANDLE_FLAG_PROTECT_FROM_CLOSE))
        return 67;
    SetLastError(0);
    if (CloseHandle(file) || GetLastError() != ERROR_ACCESS_DENIED ||
        !GetProcessHandleCount(GetCurrentProcess(), &count) ||
        count != baseline + 2)
        return 68;
    if (!SetHandleInformation(file, HANDLE_FLAG_INHERIT | HANDLE_FLAG_PROTECT_FROM_CLOSE, 0) ||
        !CloseHandle(file))
        return 69;
    SetLastError(0);
    if (CloseHandle(duplicate) || GetLastError() != ERROR_ACCESS_DENIED ||
        !SetHandleInformation(duplicate, HANDLE_FLAG_PROTECT_FROM_CLOSE, 0) ||
        !CloseHandle(duplicate))
        return 70;
    if (!DeleteFileW(filename) ||
        !GetProcessHandleCount(GetCurrentProcess(), &count) ||
        count != baseline)
        return 71;
    return 0;
}

/* Windows Probe 1.0, build 26300: wait consumption and handle lifetime. */
static int test_observed_waits(void)
{
    for(unsigned manual=0;manual<2;++manual)for(unsigned initial=0;initial<2;++initial){
        HANDLE event=CreateEventW(NULL,manual,initial,NULL);
        if(!event||WaitForSingleObject(event,0)!=(initial?WAIT_OBJECT_0:WAIT_TIMEOUT))return 80;
        if(!SetEvent(event)||WaitForSingleObject(event,0)!=WAIT_OBJECT_0||
           WaitForSingleObject(event,0)!=(manual?WAIT_OBJECT_0:WAIT_TIMEOUT)||
           !ResetEvent(event)||WaitForSingleObject(event,0)!=WAIT_TIMEOUT||
           !CloseHandle(event))return 81;
    }
    HANDLE events[2]={CreateEventW(NULL,FALSE,TRUE,NULL),CreateEventW(NULL,FALSE,FALSE,NULL)};
    if(!events[0]||!events[1]||WaitForMultipleObjects(2,events,TRUE,0)!=WAIT_TIMEOUT||
       WaitForMultipleObjects(2,events,FALSE,0)!=WAIT_OBJECT_0||
       !SetEvent(events[0])||!SetEvent(events[1])||
       WaitForMultipleObjects(2,events,TRUE,0)!=WAIT_OBJECT_0||
       WaitForMultipleObjects(2,events,FALSE,0)!=WAIT_TIMEOUT||
       !CloseHandle(events[0])||!CloseHandle(events[1]))return 82;
    HANDLE sem=CreateSemaphoreW(NULL,1,2,NULL);
    LONG previous=-1;
    if(!sem||WaitForSingleObject(sem,0)!=WAIT_OBJECT_0||WaitForSingleObject(sem,0)!=WAIT_TIMEOUT||
       !ReleaseSemaphore(sem,2,&previous)||previous!=0||
       ReleaseSemaphore(sem,1,NULL)||GetLastError()!=ERROR_TOO_MANY_POSTS||
       WaitForSingleObject(sem,0)!=WAIT_OBJECT_0||WaitForSingleObject(sem,0)!=WAIT_OBJECT_0||
       WaitForSingleObject(sem,0)!=WAIT_TIMEOUT||!CloseHandle(sem))return 83;
    HANDLE mutex=CreateMutexW(NULL,FALSE,NULL);
    if(!mutex||WaitForSingleObject(mutex,0)!=WAIT_OBJECT_0||
       WaitForSingleObject(mutex,0)!=WAIT_OBJECT_0||!ReleaseMutex(mutex)||!ReleaseMutex(mutex)||
       ReleaseMutex(mutex)||GetLastError()!=ERROR_NOT_OWNER||!CloseHandle(mutex))return 84;
    HANDLE event=CreateEventW(NULL,TRUE,TRUE,NULL),copy=NULL;
    if(!event||!DuplicateHandle(GetCurrentProcess(),event,GetCurrentProcess(),&copy,0,FALSE,DUPLICATE_SAME_ACCESS)||
       !copy||copy==event||!CloseHandle(event)||WaitForSingleObject(copy,0)!=WAIT_OBJECT_0||
       !CloseHandle(copy))return 85;
    return 0;
}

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

    /* A/W routes must use the same local named object and ownership. */
    h=CreateMutexA(NULL,TRUE,"Local\\NtMutantAnsiFixture");
    same=OpenMutexW(SYNCHRONIZE,FALSE,L"Local\\NtMutantAnsiFixture");
    if(!h||!same||!mutant_state(h,0,1,0)||WaitForSingleObject(same,0)||
       !mutant_state(h,-1,1,0))return 114;
    opened=OpenMutexA(SYNCHRONIZE,FALSE,"Local\\NtMutantAnsiFixture");
    if(!opened||!ReleaseMutex(opened)||!ReleaseMutex(same)||
       !mutant_state(h,1,0,0)||!CloseHandle(opened)||!CloseHandle(same)||!CloseHandle(h))return 115;
    if(OpenMutexA(SYNCHRONIZE,FALSE,"Local\\NtMutantAnsiFixture")||
       GetLastError()!=ERROR_FILE_NOT_FOUND)return 116;
    h=CreateMutexA(NULL,FALSE,NULL);
    if(!h||!mutant_state(h,1,0,0)||!CloseHandle(h))return 117;
    /* This runtime deliberately rejects global and hierarchical names
     * until a real authenticated session namespace exists. */
    if(CreateMutexW(NULL,FALSE,L"Global\\NtMutantAnsiFixture")||
       CreateMutexA(NULL,FALSE,"Local\\dir\\NtMutantAnsiFixture"))return 118;
    char long_name[129];
    for(unsigned i=0;i<128;i++)long_name[i]='a';
    long_name[128]=0;
    if(CreateMutexA(NULL,FALSE,long_name))return 119;
    return 0;
}

int import_fixture_entry(void)
{
#ifdef NT_MUTANT_ONLY
    /* Keep one source of truth for the independent and full fixtures. */
    if (1) return test_mutants();
#endif
    int result = test_semaphores();
    if (result == 0)
        result = test_thread_handles();
    if (result == 0)
        result = test_file_handle_flags();
    if (result == 0) result = test_observed_waits();
    return result ? result : test_mutants();
}
