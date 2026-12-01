/* SPDX-License-Identifier: MIT */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <stdint.h>
int import_fixture_entry(void)
{
    const WCHAR sub[]=L"Software\\M73Fixture";
    const WCHAR value[]=L"%M73_PE_ENV%/literal";
    if(!SetEnvironmentVariableW(L"M73_PE_ENV",L"guest"))return 1;
    if(RegSetKeyValueW(HKEY_CURRENT_USER,sub,L"Env",REG_EXPAND_SZ,value,sizeof(value)))return 2;
    DWORD size=0,type=0;
    if(RegGetValueA(HKEY_CURRENT_USER,"Software\\M73Fixture","Env",RRF_RT_REG_SZ,&type,NULL,&size)||
       type!=REG_SZ||size!=sizeof("guest/literal"))return 3;
    char data[32]={0};
    size=sizeof(data);
    if(RegGetValueA(HKEY_CURRENT_USER,"Software\\M73Fixture","Env",RRF_RT_REG_SZ,&type,data,&size)||
       data[0]!='g'||data[5]!='/'||data[12]!='l'||data[13]!=0)return 4;
    WCHAR wide[32];
    size=sizeof(wide);
    if(RegGetValueW(HKEY_CURRENT_USER,sub,L"Env",RRF_RT_REG_EXPAND_SZ|RRF_NOEXPAND,&type,wide,&size)||
       type!=REG_EXPAND_SZ||size!=sizeof(value)||wide[0]!='%')return 5;
    data[0]='x';data[1]='x';data[2]='x';size=2;
    if(RegGetValueA(HKEY_CURRENT_USER,"Software\\M73Fixture","Env",RRF_RT_REG_SZ|RRF_ZEROONFAILURE,&type,data,&size)!=ERROR_MORE_DATA||
       data[0]||data[1]||data[2]!='x'||size!=sizeof("guest/literal"))return 6;
    DWORD number=42;
    if(RegSetKeyValueA(HKEY_CURRENT_USER,"Software\\M73Fixture","Number",REG_DWORD,&number,4))return 7;
    number=0;size=4;
    if(RegGetValueW(HKEY_CURRENT_USER,sub,L"Number",RRF_RT_REG_DWORD,&type,&number,&size)||number!=42||type!=REG_DWORD)return 8;
    HKEY read_only=NULL;
    if(RegOpenKeyExW(HKEY_CURRENT_USER,sub,0,KEY_QUERY_VALUE,&read_only))return 9;
    if(RegDeleteKeyValueW(read_only,NULL,L"Number")!=ERROR_ACCESS_DENIED||RegCloseKey(read_only))return 10;
    if(RegDeleteKeyValueA(HKEY_CURRENT_USER,"Software\\M73Fixture","Number")||
       RegGetValueW(HKEY_CURRENT_USER,sub,L"Number",RRF_RT_ANY,NULL,NULL,NULL)!=ERROR_FILE_NOT_FOUND)return 11;
    if(RegDeleteKeyValueW(HKEY_CURRENT_USER,sub,L"Env")||!SetEnvironmentVariableW(L"M73_PE_ENV",NULL))return 12;
    /* The controlled PE host requires its disposable drive to be empty.
     * Remove only the test directories we created, through the guest file
     * API. This is fixture cleanup, not RegDeleteKey implementation. */
    if(!RemoveDirectoryW(L"C:\\Registry\\HKCU\\Software\\M73Fixture")||
       !RemoveDirectoryW(L"C:\\Registry\\HKCU\\Software")||
       !RemoveDirectoryW(L"C:\\Registry\\HKCU")||
       !RemoveDirectoryW(L"C:\\Registry"))return 13;
    return 0;
}
