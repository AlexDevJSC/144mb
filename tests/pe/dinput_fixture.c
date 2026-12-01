/* SPDX-License-Identifier: MIT */
#define DIRECTINPUT_VERSION 0x0800
#define COBJMACROS
#include <windows.h>
#include <dinput.h>
#include <stdint.h>
static const GUID iid={0xbf798030,0x483a,0x4da2,{0xaa,0x99,0x5d,0x64,0xed,0x36,0x97,0}};
static const GUID keyboard={0x6f1d2b61,0xd5a0,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0,0}};
static const GUID key={0x55728220,0xd33c,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0,0}};
static BOOL CALLBACK enumerate(const DIDEVICEINSTANCEA *info,void *context)
{
    unsigned *count=context;
    if(info->dwSize==sizeof(*info)&&(info->dwDevType&255)==DI8DEVTYPE_KEYBOARD)++*count;
    return DIENUM_CONTINUE;
}
int import_fixture_entry(void)
{
    IDirectInput8A *root=NULL;IDirectInputDevice8A *dev=NULL;
    if(FAILED(DirectInput8Create(GetModuleHandleA(NULL),0x800,&iid,(void **)&root,NULL))||!root)return 1;
    unsigned count=0;
    if(FAILED(IDirectInput8_EnumDevices(root,DI8DEVCLASS_KEYBOARD,enumerate,&count,DIEDFL_ATTACHEDONLY))||count!=1)return 2;
    if(FAILED(IDirectInput8_CreateDevice(root,&keyboard,&dev,NULL))||!dev)return 3;
    DIDEVCAPS caps={.dwSize=sizeof(caps)};
    if(FAILED(IDirectInputDevice8_GetCapabilities(dev,&caps))||caps.dwButtons!=256)return 4;
    DIOBJECTDATAFORMAT obj={.pguid=&key,.dwOfs=DIK_A,.dwType=DIDFT_BUTTON|DIDFT_MAKEINSTANCE(DIK_A)};
    DIDATAFORMAT fmt={.dwSize=sizeof(fmt),.dwObjSize=sizeof(obj),.dwFlags=DIDF_RELAXIS,.dwDataSize=256,.dwNumObjs=1,.rgodf=&obj};
    BYTE data[256];
    if(FAILED(IDirectInputDevice8_SetDataFormat(dev,&fmt))||
       IDirectInputDevice8_GetDeviceState(dev,sizeof(data),data)!=DIERR_NOTACQUIRED)return 5;
    obj.dwOfs=256;
    if(SUCCEEDED(IDirectInputDevice8_SetDataFormat(dev,&fmt)))return 6;
    if(IDirectInputDevice8_Release(dev)||IDirectInput8_Release(root))return 7;
    return 0;
}
