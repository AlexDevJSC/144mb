/* SPDX-License-Identifier: MIT */
/* Reproduce Probe 1.1 security observations through real Win32 imports.
 * Deliberately test the guest's standalone non-elevated token policy. */
#include <windows.h>
#include <sddl.h>
#include <stdint.h>
static int check_privileges(HANDLE token)
{
    static const WCHAR *names[]={L"SeDebugPrivilege",L"SeBackupPrivilege",
        L"SeRestorePrivilege",L"SeSecurityPrivilege",L"SeTakeOwnershipPrivilege",
        L"SeChangeNotifyPrivilege",L"SeImpersonatePrivilege",L"SeCreateGlobalPrivilege"};
    union { uintptr_t align; BYTE bytes[128]; } buf;
    DWORD needed=0;
    if(GetTokenInformation(token,TokenPrivileges,NULL,0,&needed)||
       GetLastError()!=ERROR_INSUFFICIENT_BUFFER||needed<sizeof(DWORD)||needed>sizeof(buf.bytes))return 10;
    if(!GetTokenInformation(token,TokenPrivileges,buf.bytes,sizeof(buf.bytes),&needed))return 11;
    TOKEN_PRIVILEGES *p=(TOKEN_PRIVILEGES *)buf.bytes;
    if(p->PrivilegeCount!=1)return 12;
    for(unsigned i=0;i<8;i++){
        LUID id={0};
        if(!LookupPrivilegeValueW(NULL,names[i],&id))return 13;
        BOOL present=id.LowPart==p->Privileges[0].Luid.LowPart&&id.HighPart==p->Privileges[0].Luid.HighPart;
        if(present!=(i==5))return 14;
    }
    LUID ansi={0};
    if(p->Privileges[0].Attributes!=3||
       !LookupPrivilegeValueA(NULL,"sechangenotifyprivilege",&ansi)||
       ansi.LowPart!=p->Privileges[0].Luid.LowPart||ansi.HighPart!=0)return 15;
    if(LookupPrivilegeValueW(NULL,L"SeNotARealPrivilege",&ansi)||GetLastError()!=1313)return 16;
    return 0;
}
static int check_elevation(HANDLE token)
{
    DWORD value=0xdeadbeef,needed=0;
    if(GetTokenInformation(token,TokenElevationType,&value,3,&needed)||
       GetLastError()!=ERROR_INSUFFICIENT_BUFFER||needed!=4||value!=0xdeadbeef)return 30;
    if(!GetTokenInformation(token,TokenElevationType,&value,4,&needed)||
       needed!=4||value!=TokenElevationTypeDefault)return 31;
    if(!GetTokenInformation(token,TokenElevation,&value,4,&needed)||needed!=4||value!=0)return 32;
    /* Standalone runtime contract, not an asserted Windows error code.
     * An unsupported linked-token query must not invent a handle or
     * change the caller's output or the live handle count. */
    TOKEN_LINKED_TOKEN linked={.LinkedToken=(HANDLE)(uintptr_t)0xdeadbeef};
    DWORD count=0,after=0;
    needed=0x12345678;
    if(!GetProcessHandleCount(GetCurrentProcess(),&count)||
       GetTokenInformation(token,TokenLinkedToken,&linked,sizeof(linked),&needed)||
       GetLastError()!=ERROR_NOT_SUPPORTED||
       linked.LinkedToken!=(HANDLE)(uintptr_t)0xdeadbeef||needed!=0x12345678||
       !GetProcessHandleCount(GetCurrentProcess(),&after)||after!=count)return 33;
    return 0;
}
static int check_access(HANDLE token)
{
    static const WCHAR *texts[]={L"O:SYG:SYD:(A;;0x1;;;WD)",L"O:SYG:SYD:",
        L"O:SYG:SYD:(D;;0x2;;;WD)(A;;0x3;;;WD)"};
    HANDLE imp=NULL;
    if(!DuplicateToken(token,SecurityImpersonation,&imp)||!imp||imp==token)return 20;
    DWORD value=0,needed=0;
    if(!GetTokenInformation(imp,TokenType,&value,4,&needed)||value!=TokenImpersonation||
       !GetTokenInformation(imp,TokenImpersonationLevel,&value,4,&needed)||value!=SecurityImpersonation)return 21;
    int elevation=check_elevation(imp);if(elevation)return elevation;
    for(unsigned i=0;i<3;i++){
        PSECURITY_DESCRIPTOR sd=NULL;ULONG bytes=0;
        if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(texts[i],1,&sd,&bytes)||!sd||bytes<28)return 22;
        for(DWORD requested=1;requested<=3;requested++){
            union { uintptr_t align; BYTE bytes[128]; } privileges;
            DWORD cap=sizeof(privileges.bytes),granted=0xdeadbeef;
            BOOL allowed=FALSE;
            GENERIC_MAPPING map={1,2,4,7};
            const BOOL expected=(i!=1&&requested==1);
            SetLastError(0);
            if(!AccessCheck(sd,imp,requested,&map,(PRIVILEGE_SET *)privileges.bytes,&cap,&granted,&allowed)||
               GetLastError()!=0||allowed!=expected||granted!=(expected?1u:0u))return 23;
            cap=0;
            if(AccessCheck(sd,imp,requested,&map,NULL,&cap,&granted,&allowed)||
               GetLastError()!=ERROR_INSUFFICIENT_BUFFER||cap==0)return 24;
            cap=sizeof(privileges.bytes);
            if(AccessCheck(sd,token,requested,&map,(PRIVILEGE_SET *)privileges.bytes,&cap,&granted,&allowed)||
               GetLastError()!=1347)return 25;
        }
        if(LocalFree(sd))return 26;
    }
    PSECURITY_DESCRIPTOR invalid=NULL;
    if(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:SYG:SYD:(X;;0x1;;;WD)",1,&invalid,NULL)||invalid)return 27;
    if(!CloseHandle(imp)||CloseHandle(imp)||GetLastError()!=ERROR_INVALID_HANDLE)return 28;
    return 0;
}
int import_fixture_entry(void)
{
    DWORD baseline=0,after=0;
    if(!GetProcessHandleCount(GetCurrentProcess(),&baseline))return 1;
    HANDLE token=NULL,read_only=NULL,denied=NULL;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY|TOKEN_DUPLICATE,&token)||!token||
       !OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&read_only)||!read_only||read_only==token)return 2;
    if(OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES,&denied)||
       GetLastError()!=ERROR_ACCESS_DENIED||denied)return 3;
    if(DuplicateToken(read_only,SecurityImpersonation,&denied)||GetLastError()!=ERROR_ACCESS_DENIED||denied)return 4;
    DWORD value=99,needed=0,flags=99;
    if(!GetHandleInformation(token,&flags)||flags||
       !GetTokenInformation(token,TokenElevation,&value,4,&needed)||value||needed!=4||
       !GetTokenInformation(token,TokenElevationType,&value,4,&needed)||value!=TokenElevationTypeDefault||
       !GetTokenInformation(token,TokenType,&value,4,&needed)||value!=TokenPrimary)return 5;
    union { uintptr_t align; BYTE bytes[128]; } label;
    if(!GetTokenInformation(token,TokenIntegrityLevel,label.bytes,sizeof(label.bytes),&needed))return 6;
    const TOKEN_MANDATORY_LABEL *integrity=(const TOKEN_MANDATORY_LABEL *)label.bytes;
    const BYTE *sid=(const BYTE *)integrity->Label.Sid;
    if(!sid||sid[0]!=1||sid[1]!=1||sid[7]!=16||sid[8]||sid[9]!=32||sid[10]||sid[11])return 7;
    int result=check_elevation(token);if(result)return result;
    result=check_elevation(read_only);if(result)return result;
    result=check_privileges(token);if(result)return result;
    result=check_access(token);if(result)return result;
    if(!CloseHandle(read_only)||!CloseHandle(token)||CloseHandle(token)||
       GetLastError()!=ERROR_INVALID_HANDLE||!GetProcessHandleCount(GetCurrentProcess(),&after)||after!=baseline)return 8;
    if(GetTokenInformation(token,TokenType,&value,4,&needed)||GetLastError()!=ERROR_INVALID_HANDLE)return 9;
    return 0;
}
