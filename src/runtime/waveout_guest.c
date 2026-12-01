/* SPDX-License-Identifier: MIT */
#include "waveout_guest.h"
#include "sync.h"
#include <SDL.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
_Static_assert(sizeof(struct nt_wave_header)==48 && offsetof(struct nt_wave_header,flags)==24,"WAVEHDR Win64");
enum { OK=0,BADDEVICE=2,INVALID=5,NOMEM=7,NOTSUPPORTED=8,BADPARAM=11,BADFORMAT=32,STILLPLAYING=33,UNPREPARED=34,
       DONE=1,PREPARED=2,INQUEUE=16,MAX_HEADERS=16,MAX_DEVICES=4 };
struct queued {struct nt_wave_header *header;const char *data;uint32_t length;};
struct wave {uintptr_t handle;SDL_AudioDeviceID device;uint32_t rate,frame;
    uint64_t consumed;unsigned char silence;struct nt_host_event *event;
    struct nt_wave_header *prepared[MAX_HEADERS];struct queued queue[MAX_HEADERS];
    unsigned count;uint32_t offset;};
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static bool started;
static uintptr_t next=0x79000001;
static struct wave waves[MAX_DEVICES];
static bool audio_init(void)
{
    if(!started) {if(SDL_InitSubSystem(SDL_INIT_AUDIO)!=0) return false;started=true;}
    return true;
}
static struct wave *lookup(uintptr_t h)
{for(unsigned i=0;i<MAX_DEVICES;i++) if(h && waves[i].handle==h) return &waves[i];return NULL;}
static void flags(struct nt_wave_header *h,uint32_t clear,uint32_t set)
{
    uint32_t old=__atomic_load_n(&h->flags,__ATOMIC_RELAXED),desired;
    do {desired=(old&~clear)|set;} while(!__atomic_compare_exchange_n(&h->flags,&old,desired,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED));
}
static void complete(struct wave *w)
{
    flags(w->queue[0].header,INQUEUE,DONE);
    --w->count;memmove(w->queue,w->queue+1,w->count*sizeof(w->queue[0]));w->offset=0;
    nt_runtime_signal_local_event(w->event);
}
static void feed(void *context,Uint8 *stream,int len)
{
    struct wave *w=context;
    /* PCM. No guest code runs on SDL's thread.
     * Like WinMM, the caller retains header and data until DONE. */
    memset(stream,w->silence,(size_t)len);
    while(len>0 && w->count) {
        const struct queued *q=&w->queue[0];uint32_t left=q->length-w->offset;
        uint32_t n=left<(uint32_t)len?left:(uint32_t)len;
        memcpy(stream,q->data+w->offset,n);
        w->offset+=n;w->consumed+=n;stream+=n;len-=(int)n;
        if(w->offset==q->length) complete(w);
    }
}
uint32_t NT_MS_ABI nt_waveOutGetNumDevs(void)
{
    pthread_mutex_lock(&lock);int n=audio_init()?SDL_GetNumAudioDevices(0):0;
    pthread_mutex_unlock(&lock);return n>0?(uint32_t)n:0;
}
uint32_t NT_MS_ABI nt_waveOutOpen(uintptr_t *out,uint32_t device,const void *format,
    uintptr_t callback,uintptr_t instance,uint32_t options)
{
    (void)instance;
    if(!format || (!out && !(options&1))) return BADPARAM;
    const uint32_t mode=options&0x70000u;
    if((options&~0x70001u) || (mode!=0 && mode!=0x50000u)) return NOTSUPPORTED;
    if((mode==0 && callback) || (mode && !callback)) return BADPARAM;
    uint16_t tag,channels,align,bits;uint32_t rate,bytes;
    const unsigned char *p=format;
    memcpy(&tag,p,2);memcpy(&channels,p+2,2);memcpy(&rate,p+4,4);
    memcpy(&bytes,p+8,4);memcpy(&align,p+12,2);memcpy(&bits,p+14,2);
    SDL_AudioFormat encoding=0;
    if(tag==1 && bits==8) encoding=AUDIO_U8;
    if(tag==1 && bits==16) encoding=AUDIO_S16LSB;
    if(tag==1 && bits==32) encoding=AUDIO_S32LSB;
    if(tag==3 && bits==32) encoding=AUDIO_F32LSB;
    if(!encoding || (channels!=1 && channels!=2) || rate<8000 || rate>192000 ||
       align!=channels*(bits/8) || bytes!=rate*align) return BADFORMAT;
    pthread_mutex_lock(&lock);uint32_t result=BADDEVICE;
    struct nt_host_event *event=NULL;
    if(mode && !(options&1)) {
        event=nt_runtime_retain_local_event(callback);
        if(!event){result=BADPARAM;goto done;}
    }
    if(!audio_init()) goto done;
    const char *name=NULL;
    if(device!=UINT32_MAX) {
        int n=SDL_GetNumAudioDevices(0);
        if(n<=0 || device>=(uint32_t)n || !(name=SDL_GetAudioDeviceName((int)device,0))) goto done;
    }
    struct wave *w=NULL;
    for(unsigned i=0;i<MAX_DEVICES;i++) if(!waves[i].handle){w=&waves[i];break;}
    if(!w || next==UINTPTR_MAX){result=NOMEM;goto done;}
    SDL_AudioSpec want={0},have={0};
    want.freq=(int)rate;want.format=encoding;want.channels=(Uint8)channels;
    want.samples=512;want.callback=feed;want.userdata=w;
    SDL_AudioDeviceID dev=SDL_OpenAudioDevice(name,0,&want,&have,0);
    if(!dev){result=BADFORMAT;goto done;}
    if(options&1){SDL_CloseAudioDevice(dev);result=OK;goto done;}
    *w=(struct wave){.handle=next++,.device=dev,.rate=rate,.frame=align,
                     .silence=have.silence,.event=event};
    event=NULL;
    *out=w->handle;SDL_PauseAudioDevice(dev,0);
    nt_runtime_signal_local_event(w->event);result=OK;
done:
    nt_runtime_release_local_event(event);
    pthread_mutex_unlock(&lock);return result;
}
static int find_header(struct wave *w,struct nt_wave_header *h)
{for(int i=0;i<MAX_HEADERS;i++) if(w->prepared[i]==h) return i;return -1;}
static uint32_t header_action(uintptr_t handle,struct nt_wave_header *h,uint32_t size,unsigned action)
{
    if(!h || size!=sizeof(*h)) return BADPARAM;
    pthread_mutex_lock(&lock);struct wave *w=lookup(handle);uint32_t result=INVALID;
    if(!w) goto done;
    SDL_LockAudioDevice(w->device);
    int slot=find_header(w,h);uint32_t hf=__atomic_load_n(&h->flags,__ATOMIC_ACQUIRE);
    if(action==0) {
        if(slot>=0) result=OK;
        else if(!h->data || !h->length || h->length%w->frame || h->length>16u*1024u*1024u ||
                hf&(INQUEUE|PREPARED|4u|8u)) result=BADPARAM;
        else {
            result=NOMEM;
            for(unsigned i=0;i<MAX_HEADERS;i++) if(!w->prepared[i]){
                w->prepared[i]=h;flags(h,DONE,PREPARED);result=OK;break;
            }
        }
    } else if(action==1) {
        if(slot<0) result=OK;
        else if(hf&INQUEUE) result=STILLPLAYING;
        else {w->prepared[slot]=NULL;flags(h,PREPARED,0);result=OK;}
    } else if(slot<0 || !(hf&PREPARED)) result=UNPREPARED;
    else if(hf&INQUEUE) result=STILLPLAYING;
    else if(!h->data || !h->length || h->length%w->frame || h->length>16u*1024u*1024u ||
            hf&(4u|8u)) result=BADPARAM;
    else if(w->count==MAX_HEADERS) result=NOMEM;
    else {w->queue[w->count++]=(struct queued){h,h->data,h->length};flags(h,DONE,INQUEUE);result=OK;}
    SDL_UnlockAudioDevice(w->device);
done:
    pthread_mutex_unlock(&lock);return result;
}
uint32_t NT_MS_ABI nt_waveOutPrepareHeader(uintptr_t h,struct nt_wave_header *p,uint32_t s){return header_action(h,p,s,0);}
uint32_t NT_MS_ABI nt_waveOutUnprepareHeader(uintptr_t h,struct nt_wave_header *p,uint32_t s){return header_action(h,p,s,1);}
uint32_t NT_MS_ABI nt_waveOutWrite(uintptr_t h,struct nt_wave_header *p,uint32_t s){return header_action(h,p,s,2);}
static uint32_t pause_action(uintptr_t h,int paused)
{
    pthread_mutex_lock(&lock);struct wave *w=lookup(h);
    if(w) SDL_PauseAudioDevice(w->device,paused);
    pthread_mutex_unlock(&lock);return w?OK:INVALID;
}
uint32_t NT_MS_ABI nt_waveOutPause(uintptr_t h){return pause_action(h,1);}
uint32_t NT_MS_ABI nt_waveOutRestart(uintptr_t h){return pause_action(h,0);}
uint32_t NT_MS_ABI nt_waveOutReset(uintptr_t h)
{
    pthread_mutex_lock(&lock);struct wave *w=lookup(h);
    if(w){SDL_LockAudioDevice(w->device);while(w->count) complete(w);w->consumed=0;SDL_UnlockAudioDevice(w->device);}
    pthread_mutex_unlock(&lock);return w?OK:INVALID;
}
uint32_t NT_MS_ABI nt_waveOutClose(uintptr_t h)
{
    pthread_mutex_lock(&lock);struct wave *w=lookup(h);uint32_t result=INVALID;
    if(w) {
        SDL_LockAudioDevice(w->device);
        if(w->count){SDL_UnlockAudioDevice(w->device);result=STILLPLAYING;}
        else {
            for(unsigned i=0;i<MAX_HEADERS;i++) if(w->prepared[i]) flags(w->prepared[i],PREPARED,0);
            SDL_UnlockAudioDevice(w->device);SDL_CloseAudioDevice(w->device);
            nt_runtime_signal_local_event(w->event);nt_runtime_release_local_event(w->event);
            *w=(struct wave){0};result=OK;
        }
    }
    pthread_mutex_unlock(&lock);return result;
}
uint32_t NT_MS_ABI nt_waveOutGetPosition(uintptr_t h,void *time,uint32_t size)
{
    if(!time || size<12) return BADPARAM;
    pthread_mutex_lock(&lock);struct wave *w=lookup(h);uint32_t result=INVALID;
    if(w) {
        uint32_t type,value;memcpy(&type,time,4);
        SDL_LockAudioDevice(w->device);
        if(type==2) value=(uint32_t)(w->consumed/w->frame);
        else if(type==4) value=(uint32_t)w->consumed;
        else {type=1;value=(uint32_t)((w->consumed/w->frame)*1000/w->rate);}
        SDL_UnlockAudioDevice(w->device);
        memcpy(time,&type,4);memcpy((unsigned char *)time+4,&value,4);result=OK;
    }
    pthread_mutex_unlock(&lock);return result;
}
void nt_runtime_close_waveout(void)
{
    pthread_mutex_lock(&lock);
    for(unsigned i=0;i<MAX_DEVICES;i++) if(waves[i].handle){
        /* Stop callback before guest image/heap teardown. */
        SDL_CloseAudioDevice(waves[i].device);nt_runtime_release_local_event(waves[i].event);
        waves[i]=(struct wave){0};
    }
    if(started){SDL_QuitSubSystem(SDL_INIT_AUDIO);started=false;}
    pthread_mutex_unlock(&lock);
}
