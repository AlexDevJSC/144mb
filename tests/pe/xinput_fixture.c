/* SPDX-License-Identifier: MIT */
#include <windows.h>
#include <xinput.h>
#include <stdint.h>
int import_fixture_entry(void)
{
    XINPUT_STATE state;
    XINPUT_CAPABILITIES caps;
    if(XInputGetState(4,&state)!=ERROR_BAD_ARGUMENTS && XInputGetState(4,&state)!=ERROR_INVALID_PARAMETER) return 1;
    DWORD result=XInputGetState(0,&state);
    if(result!=ERROR_DEVICE_NOT_CONNECTED && result!=ERROR_SUCCESS) return 2;
    if(XInputGetCapabilities(4,0,&caps)!=ERROR_INVALID_PARAMETER) return 3;
    HMODULE h=LoadLibraryA("xinput9_1_0.dll");
    if(!h || !GetProcAddress(h,"XInputGetState") || GetProcAddress(h,"XInputEnable") || !FreeLibrary(h)) return 4;
    h=LoadLibraryA("xinput1_3.dll");
    if(!h || !GetProcAddress(h,"XInputGetBatteryInformation") ||
       !GetProcAddress(h,"XInputGetKeystroke") ||
       !GetProcAddress(h,(LPCSTR)(uintptr_t)100) ||
       GetProcAddress(h,"XInputGetStateEx") || !FreeLibrary(h)) return 5;
    return 0;
}
