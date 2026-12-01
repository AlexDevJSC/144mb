/* SPDX-License-Identifier: MIT */
#include <windows.h>
#include <mmsystem.h>
#include <stdint.h>
static int16_t pcm[800];
int import_fixture_entry(void)
{
    WAVEFORMATEX fmt={.wFormatTag=WAVE_FORMAT_PCM,.nChannels=1,.nSamplesPerSec=8000,
                      .nAvgBytesPerSec=16000,.nBlockAlign=2,.wBitsPerSample=16};
    HWAVEOUT out=NULL;
    if(!waveOutGetNumDevs() || waveOutOpen(NULL,WAVE_MAPPER,&fmt,0,0,WAVE_FORMAT_QUERY) ||
       waveOutOpen(&out,WAVE_MAPPER,&fmt,0,0,CALLBACK_NULL) || !out) return 1;
    WAVEHDR h={.lpData=(char *)pcm,.dwBufferLength=sizeof(pcm)};
    for(unsigned i=0;i<800;i++) pcm[i]=(int16_t)((i%40)*100-2000);
    if(waveOutPause(out) || waveOutWrite(out,&h,sizeof(h))!=WAVERR_UNPREPARED ||
       waveOutPrepareHeader(out,&h,sizeof(h)) || waveOutWrite(out,&h,sizeof(h)) ||
       !(h.dwFlags&WHDR_INQUEUE) || waveOutClose(out)!=WAVERR_STILLPLAYING ||
       waveOutUnprepareHeader(out,&h,sizeof(h))!=WAVERR_STILLPLAYING) return 2;
    if(waveOutRestart(out)) return 3;
    for(unsigned i=0;i<200 && !(__atomic_load_n(&h.dwFlags,__ATOMIC_ACQUIRE)&WHDR_DONE);i++) Sleep(10);
    if(!(h.dwFlags&WHDR_DONE) || (h.dwFlags&WHDR_INQUEUE)) return 4;
    MMTIME pos={.wType=TIME_BYTES};
    if(waveOutGetPosition(out,&pos,sizeof(pos)) || pos.wType!=TIME_BYTES || pos.u.cb!=sizeof(pcm)) return 5;
    if(waveOutPause(out) || waveOutWrite(out,&h,sizeof(h)) || waveOutReset(out) ||
       !(h.dwFlags&WHDR_DONE) || waveOutUnprepareHeader(out,&h,sizeof(h)) ||
       waveOutClose(out) || waveOutClose(out)!=MMSYSERR_INVALHANDLE) return 6;
    /* Local event notification shares the canonical NT waitable even if
     * the original handle closes. Open, buffer completion and close. */
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL),alias=NULL;
    if(!event || !DuplicateHandle(GetCurrentProcess(),event,GetCurrentProcess(),&alias,
                                  0,FALSE,DUPLICATE_SAME_ACCESS)) return 7;
    fmt.wBitsPerSample=8;fmt.nBlockAlign=1;fmt.nAvgBytesPerSec=8000;
    out=NULL;
    if(waveOutOpen(&out,WAVE_MAPPER,&fmt,(DWORD_PTR)event,0,CALLBACK_EVENT) ||
       WaitForSingleObject(alias,1000)!=WAIT_OBJECT_0 || !CloseHandle(event)) return 8;
    h.dwFlags=0;h.dwBufferLength=800;
    if(waveOutPrepareHeader(out,&h,sizeof(h)) || waveOutWrite(out,&h,sizeof(h)) ||
       WaitForSingleObject(alias,3000)!=WAIT_OBJECT_0 || !(h.dwFlags&WHDR_DONE)) return 9;
    if(waveOutUnprepareHeader(out,&h,sizeof(h)) || waveOutClose(out) ||
       WaitForSingleObject(alias,1000)!=WAIT_OBJECT_0 || !CloseHandle(alias)) return 10;
    fmt.wFormatTag=3;fmt.wBitsPerSample=32;fmt.nBlockAlign=4;fmt.nAvgBytesPerSec=32000;
    if(waveOutOpen(NULL,WAVE_MAPPER,&fmt,0,0,WAVE_FORMAT_QUERY)) return 11;
    return 0;
}
