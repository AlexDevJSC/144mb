/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <stdint.h>
static const GUID cls={0xbcde0395,0xe52f,0x467c,{0x8e,0x3d,0xc4,0x57,0x92,0x91,0x69,0x2e}};
static const GUID enumerator={0xa95664d2,0x9614,0x4f35,{0xa7,0x46,0xde,0x8d,0xb6,0x36,0x17,0xe6}};
static const GUID clientid={0x1cb9ad4c,0xdbfa,0x4c32,{0xb1,0x78,0xc2,0xf5,0x68,0xa7,0x03,0xb2}};
static const GUID renderid={0xf294acfc,0x3146,0x4483,{0xa7,0xbf,0xad,0xdc,0xa7,0xc2,0x60,0xe2}};
static const GUID captureid={0xc8adbd64,0xe71e,0x48a0,{0xa4,0xde,0x18,0x5c,0x39,0x5c,0xd3,0x17}};
static const GUID volumeid={0x87ce5498,0x68d6,0x44e5,{0x92,0x15,0x6d,0xa4,0x7e,0xf8,0x83,0xd8}};
static const GUID sessionid={0xf4b1a599,0x7266,0x4319,{0xa8,0xca,0xe7,0x0a,0xcb,0x11,0xe8,0xcd}};
static int stream(IMMDeviceEnumerator *e,EDataFlow flow)
{
    IMMDevice *d=NULL;IAudioClient *c=NULL;
    if(FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(e,flow,eConsole,&d)))return 1;
    DWORD state=0;WCHAR *id=NULL;
    if(FAILED(IMMDevice_GetState(d,&state))||state!=DEVICE_STATE_ACTIVE||
       FAILED(IMMDevice_GetId(d,&id))||!id)return 2;
    CoTaskMemFree(id);
    if(FAILED(IMMDevice_Activate(d,&clientid,CLSCTX_INPROC_SERVER,NULL,(void **)&c)))return 3;
    WAVEFORMATEX *format=NULL;
    if(FAILED(IAudioClient_GetMixFormat(c,&format))||!format)return 4;
    WAVEFORMATEX *closest=NULL;
    if(IAudioClient_IsFormatSupported(c,AUDCLNT_SHAREMODE_SHARED,format,&closest)!=S_OK || closest)return 5;
    HRESULT hr=IAudioClient_Initialize(c,AUDCLNT_SHAREMODE_SHARED,AUDCLNT_STREAMFLAGS_EVENTCALLBACK,1000000,0,format,NULL);
    UINT32 frame=format->nBlockAlign;CoTaskMemFree(format);
    if(FAILED(hr))return 6;
    UINT32 size=0;
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL);
    if(!event||FAILED(IAudioClient_GetBufferSize(c,&size))||size<512||
       FAILED(IAudioClient_SetEventHandle(c,event)))return 7;
    IAudioSessionControl *control=NULL;AudioSessionState session_state;
    if(FAILED(IAudioClient_GetService(c,&sessionid,(void **)&control))||
       FAILED(IAudioSessionControl_GetState(control,&session_state))||session_state!=AudioSessionStateInactive)return 17;
    if(flow==eRender){
        ISimpleAudioVolume *volume=NULL;float gain=0;BOOL mute=FALSE;
        if(FAILED(IAudioClient_GetService(c,&volumeid,(void **)&volume))||
           FAILED(ISimpleAudioVolume_SetMasterVolume(volume,0.5f,NULL))||
           FAILED(ISimpleAudioVolume_GetMasterVolume(volume,&gain))||gain!=0.5f||
           FAILED(ISimpleAudioVolume_SetMute(volume,TRUE,NULL))||
           FAILED(ISimpleAudioVolume_GetMute(volume,&mute))||!mute)return 18;
        ISimpleAudioVolume_Release(volume);
        IAudioRenderClient *render=NULL;BYTE *data=NULL;
        if(FAILED(IAudioClient_GetService(c,&renderid,(void **)&render))||
           FAILED(IAudioRenderClient_GetBuffer(render,512,&data))||!data)return 8;
        for(UINT32 i=0;i<512*frame;i++)data[i]=0;
        if(FAILED(IAudioRenderClient_ReleaseBuffer(render,512,0)))return 9;
        UINT32 pad=0;
        if(FAILED(IAudioClient_GetCurrentPadding(c,&pad))||pad!=512||
           FAILED(IAudioClient_Start(c)))return 10;
        if(WaitForSingleObject(event,3000)!=WAIT_OBJECT_0)return 11;
        for(unsigned i=0;i<100;i++){if(FAILED(IAudioClient_GetCurrentPadding(c,&pad)))return 12;if(!pad)break;Sleep(10);}
        if(pad)return 13;
        IAudioRenderClient_Release(render);
    }else{
        IAudioCaptureClient *capture=NULL;BYTE *data=NULL;UINT32 frames=0;DWORD flags=0;
        if(FAILED(IAudioClient_GetService(c,&captureid,(void **)&capture))||
           FAILED(IAudioClient_Start(c))||WaitForSingleObject(event,3000)!=WAIT_OBJECT_0)return 14;
        if(FAILED(IAudioCaptureClient_GetNextPacketSize(capture,&frames))||!frames||
           IAudioCaptureClient_GetBuffer(capture,&data,&frames,&flags,NULL,NULL)!=S_OK||
           !data||!frames||FAILED(IAudioCaptureClient_ReleaseBuffer(capture,frames)))return 15;
        IAudioCaptureClient_Release(capture);
    }
    if(FAILED(IAudioClient_Stop(c))||FAILED(IAudioClient_Reset(c)))return 16;
    if(FAILED(IAudioSessionControl_GetState(control,&session_state))||session_state!=AudioSessionStateInactive)return 19;
    IAudioSessionControl_Release(control);IAudioClient_Release(c);IMMDevice_Release(d);CloseHandle(event);return 0;
}
int import_fixture_entry(void)
{
    if(FAILED(CoInitializeEx(NULL,COINIT_MULTITHREADED)))return 1;
    IMMDeviceEnumerator *e=NULL;
    if(FAILED(CoCreateInstance(&cls,NULL,CLSCTX_INPROC_SERVER,&enumerator,(void **)&e)))return 2;
    IMMDeviceCollection *all=NULL;UINT count=0;
    if(FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(e,eAll,DEVICE_STATE_ACTIVE,&all))||
       FAILED(IMMDeviceCollection_GetCount(all,&count))||count!=2)return 3;
    IMMDeviceCollection_Release(all);
    int r=stream(e,eRender);if(r)return 10+r;
    r=stream(e,eCapture);if(r)return 30+r;
    IMMDeviceEnumerator_Release(e);CoUninitialize();return 0;
}
