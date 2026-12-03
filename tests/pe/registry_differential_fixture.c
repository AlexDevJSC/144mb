/* SPDX-License-Identifier: MIT */
/* Same inputs as NT-Windows-Probe 1.1, real outputs from guest imports. */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <stdint.h>
static char line[1024];
static unsigned used, cases;
static int failed;
static void character(char c){if(used==sizeof(line))failed=1;else line[used++]=c;}
static void append(const char *s){while(*s)character(*s++);}
static void number(uint64_t value){char b[20];unsigned i=0;do{b[i++]=(char)('0'+value%10);value/=10;}while(value);while(i)character(b[--i]);}
static void field(const char *name,uint64_t value){append(",\"");append(name);append("\":");number(value);}
static void emit(void){character('\n');DWORD n=0;if(failed||!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),line,used,&n,NULL)||n!=used)failed=1;used=0;}
static void begin(const char *id,unsigned occurrence){append("{\"kind\":\"case\",\"id\":\"");append(id);append("\",\"status\":\"OBSERVED\"");field("occurrence",occurrence);}
static void end(void){append("}");emit();++cases;}
static void hexbytes(const BYTE *b,unsigned n){static const char hex[]="0123456789abcdef";append(",\"full_buffer_hex\":\"");for(unsigned i=0;i<n;++i){character(hex[b[i]>>4]);character(hex[b[i]&15]);}character('"');}
static uint64_t hash(const BYTE *b,unsigned n){uint64_t h=UINT64_C(14695981039346656037);for(unsigned i=0;i<n;++i){h^=b[i];h*=UINT64_C(1099511628211);}return h;}
static void fill(BYTE *b,unsigned n){for(unsigned i=0;i<n;++i)b[i]=0xa5;}
static void result(LONG status,DWORD type,DWORD size){field("api_status",(DWORD)status);field("type",type);field("returned_size",size);}
static int matrices(HKEY k)
{
    DWORD number_value=42;
    if(RegSetValueExW(k,L"Number",0,REG_DWORD,(const BYTE *)&number_value,4))return 1;
    const DWORD masks[]={16,2,0x20000002,65535},caps[]={0,1,3,4,8};
    unsigned index=0;
    for(DWORD ansi=0;ansi<2;++ansi)for(unsigned i=0;i<4;++i)for(unsigned j=0;j<5;++j){
        BYTE b[12];fill(b,sizeof(b));DWORD size=caps[j],type=0;
        LONG status=ansi?RegGetValueA(k,NULL,"Number",masks[i],&type,b,&size):RegGetValueW(k,NULL,L"Number",masks[i],&type,b,&size);
        begin("registry.mask_matrix",index++);field("ansi",ansi);field("flags",masks[i]);field("input_capacity",caps[j]);result(status,type,size);hexbytes(b,sizeof(b));end();
    }
    const BYTE payload[]={1,2,3,4,5,6,7,8};
    const DWORD lengths[]={3,4,8},types[]={24,72,8,2};index=0;
    for(unsigned i=0;i<3;++i){
        if(RegSetValueExW(k,L"Binary",0,REG_BINARY,payload,lengths[i]))return 2;
        for(unsigned j=0;j<4;++j){
            BYTE b[12];fill(b,sizeof(b));DWORD size=8,type=0;
            LONG status=RegGetValueW(k,NULL,L"Binary",types[j],&type,b,&size);
            begin("registry.binary_mask",index++);field("written_bytes",lengths[i]);field("flags",types[j]);result(status,type,size);hexbytes(b,sizeof(b));end();
        }
    }
    if(RegDeleteValueW(k,L"Binary"))return 3;
    const WCHAR *wn[]={L"TermW",L"BareW"};const char *an[]={"TermA","BareA"};
    const WCHAR w[]=L"NTProbe";const BYTE a[]="NTProbe";
    unsigned size_index=0, matrix_index=0;
    for(DWORD ansi=0;ansi<2;++ansi)for(DWORD terminated=0;terminated<2;++terminated){
        unsigned idx=terminated?0:1;DWORD input=ansi?(terminated?sizeof(a):sizeof(a)-1):(terminated?sizeof(w):sizeof(w)-2);
        LONG status=ansi?RegSetValueExA(k,an[idx],0,REG_SZ,a,input):RegSetValueExW(k,wn[idx],0,REG_SZ,(const BYTE *)w,input);
        if(status)return 4;
        for(DWORD api=0;api<2;++api){
            DWORD size=0,type=0;
            status=ansi?(api?RegGetValueA(k,NULL,an[idx],2,&type,NULL,&size):RegQueryValueExA(k,an[idx],NULL,&type,NULL,&size)):(api?RegGetValueW(k,NULL,wn[idx],2,&type,NULL,&size):RegQueryValueExW(k,wn[idx],NULL,&type,NULL,&size));
            begin("registry.string_size",size_index++);field("ansi",ansi);field("terminated",terminated);field("get_value",api);field("written_bytes",input);result(status,type,size);end();
            for(DWORD cap=0;cap<=(ansi?10u:20u);++cap){
                BYTE b[24];fill(b,sizeof(b));size=cap;type=0;
                status=ansi?(api?RegGetValueA(k,NULL,an[idx],2,&type,b,&size):RegQueryValueExA(k,an[idx],NULL,&type,b,&size)):(api?RegGetValueW(k,NULL,wn[idx],2,&type,b,&size):RegQueryValueExW(k,wn[idx],NULL,&type,b,&size));
                begin("registry.string_matrix",matrix_index++);field("ansi",ansi);field("terminated",terminated);field("get_value",api);field("written_bytes",input);field("input_capacity",cap);result(status,type,size);field("first_byte",b[0]);field("last_capacity_byte",b[cap?cap-1:0]);field("first_guard_byte",b[cap]);field("full_buffer_fnv1a64",hash(b,sizeof(b)));hexbytes(b,sizeof(b));end();
            }
        }
        if(RegDeleteValueW(k,ansi?(idx?L"BareA":L"TermA"):wn[idx]))return 5;
    }
    return RegDeleteValueW(k,L"Number")?6:0;
}
int import_fixture_entry(void)
{
    append("{\"kind\":\"header\",\"schema\":2,\"tool\":\"NT-Native-Differential\",\"reference_version\":\"1.1\",\"architecture\":\"AMD64\",\"reference_windows_build\":26300,\"reference_token_elevated\":0}");emit();
    const WCHAR sub[]=L"Software\\M73RegistryDifferential";HKEY k=NULL;DWORD disposition=0;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,sub,0,NULL,0,KEY_READ|KEY_WRITE,NULL,&k,&disposition))return 10;
    if(disposition!=REG_CREATED_NEW_KEY){RegCloseKey(k);return 11;}
    int rc=matrices(k);
    LONG close_status=RegCloseKey(k),delete_status=RegDeleteKeyW(HKEY_CURRENT_USER,sub);
    if(rc||close_status||delete_status||failed||cases!=188)return 12+rc;
    /* This fixture runs only in the build-generated host's empty C:
     * sandbox. RegDeleteKey removed the leaf; remove test-only parents
     * so the host can verify its entire disposable root is empty. */
    if(RegDeleteKeyA(HKEY_CURRENT_USER,"Software")||
       !RemoveDirectoryW(L"C:\\Registry\\HKCU")||
       !RemoveDirectoryW(L"C:\\Registry"))return 29;
    append("{\"kind\":\"summary\"");field("cases",cases);field("observed",cases);field("errors",0);field("skips",0);field("missing",0);append("}");emit();return failed?30:0;
}
