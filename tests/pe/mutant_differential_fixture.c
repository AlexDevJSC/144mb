/* SPDX-License-Identifier: MIT */
/* Controlled AMD64 PE: emit actual NtQueryMutant observations, not expected values. */
#include <windows.h>
#include <stdint.h>
__declspec(dllimport) LONG NTAPI NtQueryMutant(HANDLE,ULONG,void *,ULONG,ULONG *);
__declspec(dllimport) LONG NTAPI NtCreateMutant(HANDLE *,ACCESS_MASK,const void *,BOOLEAN);
static char line[1024];
static unsigned used;
static int failed;
static void append(const char *s)
{
    while(*s){
        if(used==sizeof(line)){failed=1;return;}
        line[used++]=*s++;
    }
}
static void number(uint32_t value)
{
    char digits[10];unsigned n=0;
    do{digits[n++]=(char)('0'+value%10);value/=10;}while(value);
    while(n){if(used==sizeof(line)){failed=1;return;}line[used++]=digits[--n];}
}
static void field(const char *name,uint32_t value)
{
    append(",\"");append(name);append("\":");number(value);
}
static void emit(void)
{
    append("\n");DWORD bytes=0;
    if(failed||!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),line,used,&bytes,NULL)||bytes!=used)failed=1;
    used=0;
}
static void query(const char *id,unsigned occurrence,HANDLE handle,ULONG cls,ULONG cap)
{
    union { ULONG align; BYTE raw[8]; } b;
    for(unsigned i=0;i<8;i++)b.raw[i]=0xa5;
    ULONG returned=0xa5a5a5a5u;
    SetLastError(0x744u);
    LONG status=NtQueryMutant(handle,cls,b.raw,cap,&returned);
    DWORD error=GetLastError();
    uint32_t count=(uint32_t)b.raw[0]|((uint32_t)b.raw[1]<<8)|((uint32_t)b.raw[2]<<16)|((uint32_t)b.raw[3]<<24);
    append("{\"kind\":\"case\",\"id\":\"");append(id);append("\",\"status\":\"OBSERVED\"");
    field("occurrence",occurrence);field("class",cls);field("capacity",cap);
    field("ntstatus",(uint32_t)status);field("last_error",error);field("returned",returned);
    field("current_count",count);field("owned_by_caller",b.raw[4]);field("abandoned",b.raw[5]);
    append(",\"raw\":\"");
    static const char hex[]="0123456789abcdef";
    for(unsigned i=0;i<8;i++){if(used+2>sizeof(line)){failed=1;break;}line[used++]=hex[b.raw[i]>>4];line[used++]=hex[b.raw[i]&15];}
    append("\"}");emit();
}
int import_fixture_entry(void)
{
    append("{\"kind\":\"header\",\"schema\":2,\"tool\":\"NT-Native-Differential\","
           "\"reference_version\":\"1.2-core\",\"architecture\":\"AMD64\","
           "\"reference_windows_build\":26300,\"reference_token_elevated\":0}");
    emit();
    HANDLE h=NULL,alias=NULL,event=NULL;
    if(NtCreateMutant(&h,0x1f0001u,NULL,FALSE)||!h)return 1;
    for(unsigned i=0;i<=8;i++)query("mutant.query.length",i,h,0,i);
    query("mutant.query.invalid_class",0,h,21,8);
    if(!DuplicateHandle(GetCurrentProcess(),h,GetCurrentProcess(),&alias,SYNCHRONIZE,FALSE,0))return 2;
    query("mutant.query.sync_only",0,alias,0,8);
    if(!CloseHandle(alias)||!CloseHandle(h))return 3;
    query("mutant.query.closed",0,h,0,8);
    event=CreateEventW(NULL,FALSE,FALSE,NULL);
    if(!event)return 4;
    query("mutant.query.event",0,event,0,8);
    if(!CloseHandle(event))return 5;
    append("{\"kind\":\"summary\",\"cases\":13,\"observed\":13,\"errors\":0,\"skips\":0,\"missing\":0}");emit();
    return failed?6:0;
}
