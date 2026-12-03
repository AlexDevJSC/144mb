/* SPDX-License-Identifier: MIT */
#include "differential_emit.h"
#include <sddl.h>
static void observe_hklm(void)
{
    for(unsigned i=0;i<2;++i){
        HKEY k=NULL;DWORD mask=i?KEY_SET_VALUE:KEY_QUERY_VALUE;
        LONG status=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SOFTWARE",0,mask,&k);
        /* The existing trusted host starts with an empty private hive.
         * Do not fabricate an existing HKLM key or write it from the guest. */
        const char *observation=(!i&&status==ERROR_FILE_NOT_FOUND)?"SKIP":"OBSERVED";
        diff_begin("security.hklm_open_only",i,observation);
        diff_field("requested_access",mask);diff_field("api_status",(DWORD)status);diff_end();
        if(!status&&RegCloseKey(k))diff_failed=1;
    }
}
int import_fixture_entry(void)
{
    diff_header();
    HANDLE token=NULL,imp=NULL;
    DWORD needed=0,elev=UINT32_MAX,etype=UINT32_MAX,rid=UINT32_MAX;
    union { uintptr_t align; BYTE bytes[1024]; } buf;
    BOOL opened=OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY|TOKEN_DUPLICATE,&token);
    if(opened&&token){
        if(!GetTokenInformation(token,TokenElevation,&elev,4,&needed))elev=UINT32_MAX;
        if(!GetTokenInformation(token,TokenElevationType,&etype,4,&needed))etype=UINT32_MAX;
        if(GetTokenInformation(token,TokenIntegrityLevel,buf.bytes,sizeof(buf.bytes),&needed)){
            const TOKEN_MANDATORY_LABEL *label=(const TOKEN_MANDATORY_LABEL*)buf.bytes;
            const BYTE *sid=(const BYTE*)label->Label.Sid;
            if(sid&&sid[1]&&sid[1]<=15){
                const BYTE *p=sid+8+4*(sid[1]-1);
                rid=(DWORD)p[0]|((DWORD)p[1]<<8)|((DWORD)p[2]<<16)|((DWORD)p[3]<<24);
            }
        }
    }
    diff_begin("security.token",0,"OBSERVED");diff_field("token_open_ok",token!=NULL);
    diff_field("elevated",elev);diff_field("elevation_type",etype);diff_field("integrity_rid",rid);diff_end();
    static const WCHAR *names[]={L"SeDebugPrivilege",L"SeBackupPrivilege",
        L"SeRestorePrivilege",L"SeSecurityPrivilege",L"SeTakeOwnershipPrivilege",
        L"SeChangeNotifyPrivilege",L"SeImpersonatePrivilege",L"SeCreateGlobalPrivilege"};
    static const char *labels[]={"SeDebugPrivilege","SeBackupPrivilege",
        "SeRestorePrivilege","SeSecurityPrivilege","SeTakeOwnershipPrivilege",
        "SeChangeNotifyPrivilege","SeImpersonatePrivilege","SeCreateGlobalPrivilege"};
    BOOL got=token&&GetTokenInformation(token,TokenPrivileges,buf.bytes,sizeof(buf.bytes),&needed);
    const TOKEN_PRIVILEGES *p=(const TOKEN_PRIVILEGES*)buf.bytes;
    if(got&&(needed<sizeof(DWORD)||p->PrivilegeCount>(sizeof(buf.bytes)-sizeof(DWORD))/sizeof(LUID_AND_ATTRIBUTES)))got=FALSE;
    DWORD privilege_error=got?0:GetLastError();
    for(unsigned i=0;i<8;++i){
        if(!got){diff_problem("security.privilege",i,"ERROR",privilege_error);continue;}
        LUID id={0};BOOL lookup=LookupPrivilegeValueW(NULL,names[i],&id);
        DWORD e=lookup?0:GetLastError(),present=0,attrs=0;
        if(lookup)for(DWORD j=0;j<p->PrivilegeCount;++j){
            if(p->Privileges[j].Luid.LowPart==id.LowPart&&p->Privileges[j].Luid.HighPart==id.HighPart){
                present=1;attrs=p->Privileges[j].Attributes;break;
            }
        }
        diff_begin("security.privilege",i,"OBSERVED");diff_string("privilege",labels[i]);
        diff_field("lookup_ok",lookup!=0);diff_field("lookup_error",e);diff_field("present",present);
        diff_field("attributes",attrs);diff_field("enabled",(attrs&SE_PRIVILEGE_ENABLED)!=0);diff_end();
    }
    BOOL duplicate=token&&DuplicateToken(token,SecurityImpersonation,&imp);
    DWORD duplicate_error=duplicate?0:GetLastError();
    static const WCHAR *texts[]={L"O:SYG:SYD:(A;;0x1;;;WD)",L"O:SYG:SYD:",
        L"O:SYG:SYD:(D;;0x2;;;WD)(A;;0x3;;;WD)"};
    for(unsigned i=0;i<3;++i){
        PSECURITY_DESCRIPTOR sd=NULL;ULONG bytes=0;
        BOOL parsed=duplicate&&ConvertStringSecurityDescriptorToSecurityDescriptorW(texts[i],1,&sd,&bytes);
        DWORD parse_error=duplicate?GetLastError():duplicate_error;
        for(DWORD requested=1;requested<=3;++requested){
            unsigned index=i*3+requested-1;
            if(!parsed||!sd){diff_problem("security.access_check",index,"ERROR",parse_error);continue;}
            DWORD cap=sizeof(buf.bytes),granted=0;BOOL allowed=FALSE;
            GENERIC_MAPPING map={1,2,4,7};SetLastError(0);
            BOOL ok=AccessCheck(sd,imp,requested,&map,(PRIVILEGE_SET*)buf.bytes,&cap,&granted,&allowed);
            DWORD e=ok?0:GetLastError();
            diff_begin("security.access_check",index,"OBSERVED");diff_field("descriptor_case",i);
            diff_field("requested_mask",requested);diff_field("api_ok",ok!=0);diff_field("last_error",e);
            diff_field("access_granted",allowed!=0);diff_field("granted_mask",granted);diff_end();
        }
        if(sd&&LocalFree(sd))diff_failed=1;
    }
    if(imp&&!CloseHandle(imp))diff_failed=1;
    if(token&&!CloseHandle(token))diff_failed=1;
    observe_hklm();
    return diff_finish(20);
}
