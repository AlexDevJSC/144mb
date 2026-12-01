/* SPDX-License-Identifier: MIT */
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <oleauto.h>

static int test_console(void)
{
    if (AttachConsole(0x7fffffffu) || GetLastError() != ERROR_INVALID_PARAMETER)
        return 11;
    if (!AllocConsole())
        return 12;
    HWND console = GetConsoleWindow();
    if (!console || !GetWindowLongPtrA(console, GWLP_WNDPROC) ||
        AllocConsole() || GetLastError() != ERROR_ACCESS_DENIED)
        return 13;
    DWORD done = 0;
    if (!SetConsoleTitleA("PE console") ||
        !WriteConsoleA(GetStdHandle(STD_OUTPUT_HANDLE), "output\n", 7, &done, NULL) || done != 7)
        return 14;
    SendDlgItemMessageA(console, 101, WM_SETTEXT, 0, (LPARAM)"input");
    SendMessageA(console, WM_COMMAND, IDOK, 0);
    WCHAR wide[16];
    if (!ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), wide, 16, &done, NULL) ||
        done != 6 || wide[0] != L'i' || wide[4] != L't' || wide[5] != L'\n')
        return 15;
    if (!FreeConsole() || GetConsoleWindow() || GetWindowLongPtrA(console, GWLP_WNDPROC))
        return 16;
    return 0;
}

static int test_shell(void)
{
    const WCHAR path[] = L"C:\\test-file.txt";
    SECURITY_ATTRIBUTES attributes_file = {sizeof(attributes_file), NULL, TRUE};
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, &attributes_file, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return 21;
    DWORD handle_flags = 0;
    if (!GetHandleInformation(file, &handle_flags) || handle_flags != HANDLE_FLAG_INHERIT)
        return 25;
    CloseHandle(file);
    PIDLIST_ABSOLUTE root = NULL, item = NULL;
    SFGAOF attributes = 0;
    int code = 0;
    if (FAILED(SHParseDisplayName(L"C:\\", NULL, &root, SFGAO_FILESYSTEM | SFGAO_FOLDER, &attributes)) ||
        !root || attributes != (SFGAO_FILESYSTEM | SFGAO_FOLDER))
        code = 22;
    if (!code && (FAILED(SHParseDisplayName(path, NULL, &item, SFGAO_FILESYSTEM | SFGAO_FOLDER, &attributes)) ||
        !item || attributes != SFGAO_FILESYSTEM))
        code = 23;
    PCUITEMID_CHILD child = (PCUITEMID_CHILD)item;
    if (!code && (FAILED(SHOpenFolderAndSelectItems(root, 1, &child, 0)) ||
        (INT_PTR)ShellExecuteW(NULL, L"explore", L"C:\\", NULL, NULL, SW_SHOW) <= 32 ||
        (INT_PTR)ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOW) != SE_ERR_NOASSOC))
        code = 24;
    CoTaskMemFree(item);
    CoTaskMemFree(root);
    DeleteFileW(path);
    return code;
}

static int test_automation(void)
{
    GUID guid, other;
    WCHAR text[39];
    const WCHAR expected[]=L"{01234567-89AB-CDEF-0123-456789ABCDEF}";
    if(CLSIDFromString(expected,&guid)!=S_OK || guid.Data1!=0x01234567 ||
       guid.Data2!=0x89ab || guid.Data3!=0xcdef || guid.Data4[7]!=0xef ||
       StringFromGUID2(&guid,text,38)!=0 || StringFromGUID2(&guid,text,39)!=39)
        return 30;
    for(unsigned i=0;i<39;++i) if(text[i]!=expected[i]) return 31;
    if(IIDFromString(text,&other)!=S_OK || other.Data1!=guid.Data1 ||
       CLSIDFromString(L"{bad}",&other)!=CO_E_CLASSSTRING || CoCreateGuid(&other)!=S_OK ||
       (other.Data3&0xf000)!=0x4000 || (other.Data4[0]&0xc0)!=0x80)
        return 32;
    unsigned char *mem=CoTaskMemAlloc(8);
    if(!mem) return 33;
    mem[0]=42;
    mem=CoTaskMemRealloc(mem,32);
    if(!mem || mem[0]!=42) return 34;
    CoTaskMemFree(mem);
    if(CoInitialize(NULL)!=S_OK || CoInitializeEx(NULL,COINIT_MULTITHREADED)!=RPC_E_CHANGED_MODE ||
       CoInitialize(NULL)!=S_FALSE)
        return 35;
    CoUninitialize(); CoUninitialize();
    const WCHAR embedded[]={L'A',0,L'B'};
    BSTR b=SysAllocStringLen(embedded,3);
    if(!b || SysStringLen(b)!=3 || SysStringByteLen(b)!=6 || b[2]!=L'B' || b[3])
        return 36;
    VARIANT src,dst;
    VariantInit(&src);VariantInit(&dst);
    V_VT(&src)=VT_BSTR;V_BSTR(&src)=b;
    if(VariantCopy(&dst,&src)!=S_OK || V_VT(&dst)!=VT_BSTR ||
       V_BSTR(&dst)==b || SysStringLen(V_BSTR(&dst))!=3 || V_BSTR(&dst)[2]!=L'B')
        return 37;
    if(VariantClear(&src)!=S_OK || V_VT(&src)!=VT_EMPTY ||
       V_BSTR(&dst)[2]!=L'B' || VariantClear(&dst)!=S_OK || V_VT(&dst)!=VT_EMPTY)
        return 38;
    b=SysAllocStringByteLen("xyz",3);
    if(!b || SysStringByteLen(b)!=3 || SysStringLen(b)!=1 ||
       !SysReAllocStringLen(&b,L"new",3) || SysStringLen(b)!=3 || b[0]!=L'n')
        return 39;
    SysFreeString(b);
    SAFEARRAY *array=SafeArrayCreateVector(VT_I4,-2,3);
    if(!array || SafeArrayGetDim(array)!=1 || SafeArrayGetElemsize(array)!=4)
        return 40;
    LONG lower=0,upper=0,index=-1,number=123,out=0;
    VARTYPE type=0;
    if(SafeArrayGetLBound(array,1,&lower)!=S_OK || lower!=-2 ||
       SafeArrayGetUBound(array,1,&upper)!=S_OK || upper!=0 ||
       SafeArrayGetVartype(array,&type)!=S_OK || type!=VT_I4 ||
       SafeArrayPutElement(array,&index,&number)!=S_OK ||
       SafeArrayGetElement(array,&index,&out)!=S_OK || out!=123)
        return 41;
    LONG *values=NULL;
    if(SafeArrayAccessData(array,(void**)&values)!=S_OK || !values ||
       values[1]!=123 || SafeArrayDestroy(array)!=DISP_E_ARRAYISLOCKED ||
       SafeArrayUnaccessData(array)!=S_OK)
        return 42;
    VariantInit(&src);VariantInit(&dst);
    V_VT(&src)=VT_ARRAY|VT_I4;V_ARRAY(&src)=array;
    if(VariantCopy(&dst,&src)!=S_OK || V_ARRAY(&dst)==array ||
       VariantClear(&src)!=S_OK || SafeArrayGetElement(V_ARRAY(&dst),&index,&out)!=S_OK ||
       out!=123 || VariantClear(&dst)!=S_OK) return 43;
    SAFEARRAYBOUND bound={2,5};
    array=SafeArrayCreate(VT_BSTR,1,&bound);
    b=SysAllocString(L"array");
    index=6;
    if(!array || !b || SafeArrayPutElement(array,&index,b)!=S_OK) return 44;
    SysFreeString(b);
    SAFEARRAY *duplicate=NULL;
    if(SafeArrayCopy(array,&duplicate)!=S_OK || SafeArrayDestroy(array)!=S_OK ||
       SafeArrayGetElement(duplicate,&index,&b)!=S_OK || !b ||
       SysStringLen(b)!=5 || b[0]!=L'a') return 45;
    SysFreeString(b);
    if(SafeArrayDestroy(duplicate)!=S_OK) return 46;
    return 0;
}

int import_fixture_entry(void)
{
    int code = test_console();
    if(!code) code=test_shell();
    return code?code:test_automation();
}
