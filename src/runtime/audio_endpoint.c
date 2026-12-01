/* SPDX-License-Identifier: MIT */
#include "audio_endpoint.h"
#include "sync.h"
#include <SDL.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdatomic.h>
#include <math.h>

/* Win64 IMMDeviceEnumerator / IAudioClient shared-mode subset.
 * SDL owns device negotiation, conversion and host audio transport.
 * Native event retention uses the existing NT object manager.
 * No guest code executes from SDL audio callbacks. */
typedef int32_t hr;
#define H(x) ((hr)UINT32_C(x))
#define BAD H(0x80070057)
#define POINTER H(0x80004003)
#define NOIF H(0x80004002)
#define UNSUP H(0x80004001)
#define NOMEM H(0x8007000e)
#define AC(n) ((hr)(0x88890000u|(n)))
#define METHOD(x) ((nt_guest_proc)(x))
struct guid {uint32_t a;uint16_t b,c;uint8_t d[8];};
static const struct guid cls={0xbcde0395,0xe52f,0x467c,{0x8e,0x3d,0xc4,0x57,0x92,0x91,0x69,0x2e}};
static const struct guid unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
enum {ENUM,DEVICE,COLLECTION,CLIENT,RENDER,CAPTURE,ENDPOINT,VOLUME,SESSION,KIND_COUNT};
static const struct guid ids[KIND_COUNT]={
    [ENUM]={0xa95664d2,0x9614,0x4f35,{0xa7,0x46,0xde,0x8d,0xb6,0x36,0x17,0xe6}},
    [DEVICE]={0xd666063f,0x1587,0x4e43,{0x81,0xf1,0xb9,0x48,0xe8,0x07,0x36,0x3f}},
    [COLLECTION]={0x0bd7a1be,0x7a1a,0x44db,{0x83,0x97,0xcc,0x53,0x92,0x38,0x7b,0x5e}},
    [CLIENT]={0x1cb9ad4c,0xdbfa,0x4c32,{0xb1,0x78,0xc2,0xf5,0x68,0xa7,0x03,0xb2}},
    [RENDER]={0xf294acfc,0x3146,0x4483,{0xa7,0xbf,0xad,0xdc,0xa7,0xc2,0x60,0xe2}},
    [CAPTURE]={0xc8adbd64,0xe71e,0x48a0,{0xa4,0xde,0x18,0x5c,0x39,0x5c,0xd3,0x17}},
    [ENDPOINT]={0x1be09788,0x6894,0x4089,{0x85,0x86,0x9a,0x2a,0x6c,0x26,0x5a,0xc5}},
    [VOLUME]={0x87ce5498,0x68d6,0x44e5,{0x92,0x15,0x6d,0xa4,0x7e,0xf8,0x83,0xd8}},
    [SESSION]={0xf4b1a599,0x7266,0x4319,{0xa8,0xca,0xe7,0x0a,0xcb,0x11,0xe8,0xcd}},
};
struct obj {const nt_guest_proc *vt;unsigned kind,flow,refs;struct obj *owner;};
struct device {struct obj base,endpoint;};
struct session {struct guid id,group;unsigned refs,flow;_Atomic float volume;atomic_bool mute;uint16_t name[256],icon[256];};
static struct session sessions[32];
struct client {struct obj base,service,volume,control;struct session *session;SDL_AudioFormat encoding;struct client *next;SDL_AudioDeviceID dev;
    uint8_t *ring,*staging;uint32_t frames,frame,rate,period,head,used,pending;
    uint32_t stream_flags;uint8_t silence;bool running,discontinuity;
    uint64_t position;struct nt_host_event *event;};
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static bool started;
static struct client *clients;
static const nt_guest_proc enum_vt[8],device_vt[7],collection_vt[5],
    client_vt[15],render_vt[5],capture_vt[6],endpoint_vt[4],volume_vt[7],session_vt[12];
static bool same(const void *a,const void *b){return a&&b&&!memcmp(a,b,16);}
bool nt_audio_endpoint_class(const void *id){return same(id,&cls);}
static bool init_audio(void)
{if(!started){if(SDL_InitSubSystem(SDL_INIT_AUDIO))return false;started=true;}return true;}
static bool available(unsigned flow)
{return flow<2 && init_audio() && SDL_GetNumAudioDevices((int)flow)>0;}
static struct obj *root(struct obj *o){return o->owner?o->owner:o;}
static struct client *as_client(struct obj *o){return (struct client *)root(o);}
static struct session *join_session(unsigned flow,const void *id)
{
    const struct guid zero={0};if(!id)id=&zero;
    struct session *free_slot=NULL;
    for(unsigned i=0;i<32;i++){
        struct session *s=&sessions[i];
        if(s->refs&&s->flow==flow&&same(&s->id,id)){++s->refs;return s;}
        if(!s->refs&&!free_slot)free_slot=s;
    }
    if(!free_slot)return NULL;
    memcpy(&free_slot->id,id,16);free_slot->group=(struct guid){0};free_slot->flow=flow;
    free_slot->refs=1;atomic_store(&free_slot->volume,1.0f);atomic_store(&free_slot->mute,false);
    memset(free_slot->name,0,sizeof(free_slot->name));memset(free_slot->icon,0,sizeof(free_slot->icon));
    return free_slot;
}
static void shutdown_client(struct client *c)
{
    if(c->dev)SDL_CloseAudioDevice(c->dev);
    c->dev=0;c->running=false;
    if(c->session){--c->session->refs;c->session=NULL;}c->head=c->used=c->pending=0;c->position=0;c->discontinuity=false;
    nt_runtime_release_local_event(c->event);c->event=NULL;
    free(c->ring);free(c->staging);c->ring=c->staging=NULL;
}
static uint32_t NT_MS_ABI addref(struct obj *o)
{pthread_mutex_lock(&lock);unsigned n=++root(o)->refs;pthread_mutex_unlock(&lock);return n;}
static uint32_t NT_MS_ABI release(struct obj *o)
{
    pthread_mutex_lock(&lock);struct obj *base=root(o);unsigned n=--base->refs;
    if(!n){
        if(base->kind==CLIENT){
            struct client *c=(struct client *)base,**p=&clients;
            while(*p && *p!=c)p=&(*p)->next;
            if(*p)*p=c->next;
            shutdown_client(c);
        }
        free(base);
    }
    pthread_mutex_unlock(&lock);return n;
}
static hr NT_MS_ABI query(struct obj *o,const void *iid,void **out)
{
    if(!out)return POINTER;
    *out=NULL;if(!iid)return BAD;
    pthread_mutex_lock(&lock);struct obj *base=root(o),*target=NULL;
    if(same(iid,&unknown))target=base->kind==DEVICE?base:o;
    else if(same(iid,&ids[o->kind]))target=o;
    else if(base->kind==DEVICE && same(iid,&ids[DEVICE]))target=base;
    else if(base->kind==DEVICE && same(iid,&ids[ENDPOINT]))target=&((struct device *)base)->endpoint;
    if(target){++base->refs;*out=target;}
    pthread_mutex_unlock(&lock);return target?0:NOIF;
}
int32_t nt_audio_endpoint_create(const void *iid,void **out)
{
    if(!out)return POINTER;
    *out=NULL;if(!same(iid,&unknown)&&!same(iid,&ids[ENUM]))return NOIF;
    struct obj *o=calloc(1,sizeof(*o));if(!o)return NOMEM;
    *o=(struct obj){enum_vt,ENUM,0,1,NULL};*out=o;return 0;
}
static hr make_device(unsigned flow,void **out)
{
    if(!available(flow))return H(0x80070490);
    struct device *d=calloc(1,sizeof(*d));if(!d)return NOMEM;
    d->base=(struct obj){device_vt,DEVICE,flow,1,NULL};
    d->endpoint=(struct obj){endpoint_vt,ENDPOINT,flow,0,&d->base};
    *out=d;return 0;
}
static hr NT_MS_ABI enumerate(struct obj *o,uint32_t flow,uint32_t states,void **out)
{
    (void)o;if(!out)return POINTER;
    *out=NULL;if(flow>2 || !states || (states&~15u))return BAD;
    pthread_mutex_lock(&lock);unsigned mask=0;
    if(states&1)for(unsigned i=0;i<2;i++)if((flow==2||flow==i)&&available(i))mask|=1u<<i;
    struct obj *c=calloc(1,sizeof(*c));
    if(c){*c=(struct obj){collection_vt,COLLECTION,mask,1,NULL};*out=c;}
    pthread_mutex_unlock(&lock);return c?0:NOMEM;
}
static hr NT_MS_ABI get_default(struct obj *o,uint32_t flow,uint32_t role,void **out)
{
    (void)o;if(!out)return POINTER;
    *out=NULL;if(flow>1||role>2)return BAD;
    pthread_mutex_lock(&lock);hr result=make_device(flow,out);pthread_mutex_unlock(&lock);return result;
}
static const uint16_t render_id[]={'N','T','N','a','t','i','v','e',':','S','D','L',':','r','e','n','d','e','r',0};
static const uint16_t capture_id[]={'N','T','N','a','t','i','v','e',':','S','D','L',':','c','a','p','t','u','r','e',0};
static bool equal16(const uint16_t *a,const uint16_t *b)
{if(!a)return false;while(*b){if(*a++!=*b++)return false;}return *a==0;}
static hr NT_MS_ABI get_device(struct obj *o,const uint16_t *id,void **out)
{
    if(!out)return POINTER;
    *out=NULL;if(equal16(id,render_id))return get_default(o,0,0,out);
    if(equal16(id,capture_id))return get_default(o,1,0,out);
    return H(0x80070490);
}
static hr NT_MS_ABI notifications(struct obj *o,void *cb){(void)o;(void)cb;return UNSUP;}
static hr NT_MS_ABI count_devices(struct obj *o,uint32_t *n)
{if(!n)return POINTER;*n=(o->flow&1u)+((o->flow>>1)&1u);return 0;}
static hr NT_MS_ABI item_device(struct obj *o,uint32_t index,void **out)
{
    if(!out)return POINTER;
    *out=NULL;for(unsigned i=0;i<2;i++)if(o->flow&(1u<<i)) {
        if(!index)return get_default(o,i,0,out);
        --index;
    }
    return BAD;
}
static hr NT_MS_ABI activate(struct obj *o,const void *iid,uint32_t context,const void *params,void **out)
{
    if(!out)return POINTER;
    *out=NULL;if(!(context&1)||params)return BAD;
    if(!same(iid,&ids[CLIENT])&&!same(iid,&unknown))return NOIF;
    struct client *c=calloc(1,sizeof(*c));if(!c)return NOMEM;
    c->base=(struct obj){client_vt,CLIENT,o->flow,1,NULL};
    c->service=(struct obj){o->flow?capture_vt:render_vt,o->flow?CAPTURE:RENDER,o->flow,0,&c->base};
    c->volume=(struct obj){volume_vt,VOLUME,o->flow,0,&c->base};
    c->control=(struct obj){session_vt,SESSION,o->flow,0,&c->base};
    pthread_mutex_lock(&lock);c->next=clients;clients=c;pthread_mutex_unlock(&lock);
    *out=c;return 0;
}
static hr NT_MS_ABI properties(struct obj *o,uint32_t mode,void **out)
{(void)o;(void)mode;if(out)*out=NULL;return UNSUP;}
static hr NT_MS_ABI device_id(struct obj *o,uint16_t **out)
{
    if(!out)return POINTER;
    size_t n=o->flow?sizeof(capture_id):sizeof(render_id);
    *out=malloc(n);if(!*out)return NOMEM;
    memcpy(*out,o->flow?capture_id:render_id,n);return 0;
}
static hr NT_MS_ABI device_state(struct obj *o,uint32_t *out)
{
    if(!out)return POINTER;
    pthread_mutex_lock(&lock);*out=available(o->flow)?1u:8u;pthread_mutex_unlock(&lock);return 0;
}
static hr NT_MS_ABI data_flow(struct obj *o,uint32_t *out)
{if(!out)return POINTER;*out=o->flow;return 0;}
/* Packed WAVEFORMATEX, plus optional EXTENSIBLE PCM/float subformat. */
struct waveformat {uint16_t tag,channels;uint32_t rate,bytes;uint16_t align,bits,extra;} __attribute__((packed));
_Static_assert(sizeof(struct waveformat)==18,"WAVEFORMATEX");
static SDL_AudioFormat encoding(const void *format,struct waveformat *w)
{
    if(!format)return 0;
    memcpy(w,format,18);
    unsigned tag=w->tag;
    if(tag==0xfffe){
        static const uint8_t tail[12]={0,0,0x10,0,0x80,0,0,0xaa,0,0x38,0x9b,0x71};
        const uint8_t *p=format;uint16_t valid;uint32_t subtype;
        if(w->extra<22)return 0;
        memcpy(&valid,p+18,2);memcpy(&subtype,p+24,4);
        if(valid!=w->bits||memcmp(p+28,tail,sizeof(tail)))return 0;
        tag=subtype;
    }
    if(!w->channels||w->channels>2||w->rate<8000||w->rate>192000||
       w->align!=w->channels*(w->bits/8)||w->bytes!=w->rate*w->align)return 0;
    if(tag==1&&w->bits==8)return AUDIO_U8;
    if(tag==1&&w->bits==16)return AUDIO_S16LSB;
    if(tag==1&&w->bits==32)return AUDIO_S32LSB;
    if(tag==3&&w->bits==32)return AUDIO_F32LSB;
    return 0;
}
static void ring_copy(struct client *c,uint8_t *buffer,uint32_t at,uint32_t n,bool into_ring)
{
    uint32_t first=n<c->frames-at?n:c->frames-at;
    size_t a=(size_t)first*c->frame,b=(size_t)(n-first)*c->frame;
    uint8_t *p=c->ring+(size_t)at*c->frame;
    if(into_ring){memcpy(p,buffer,a);if(b)memcpy(c->ring,buffer+a,b);}
    else {memcpy(buffer,p,a);if(b)memcpy(buffer+a,c->ring,b);}
}
static void audio_callback(void *context,Uint8 *stream,int len)
{
    struct client *c=context;
    uint32_t n=(uint32_t)len/c->frame;
    if(c->base.flow) {
        uint32_t take=n<c->frames-c->used?n:c->frames-c->used;
        if(take)ring_copy(c,stream,(c->head+c->used)%c->frames,take,true);
        c->used+=take;
        if(take<n)c->discontinuity=true;
    } else {
        memset(stream,c->silence,(size_t)len);
        uint32_t take=n<c->used?n:c->used;
        if(take){
            /* Mix straight from the ring into the silent output buffer.
             * No extra PCM allocation/copy or lock on the mixer thread. */
            float gain=atomic_load(&c->session->volume);
            int volume=atomic_load(&c->session->mute)?0:(int)(gain*SDL_MIX_MAXVOLUME+0.5f);
            uint32_t first=take<c->frames-c->head?take:c->frames-c->head;
            SDL_MixAudioFormat(stream,c->ring+(size_t)c->head*c->frame,c->encoding,first*c->frame,volume);
            if(first<take)SDL_MixAudioFormat(stream+(size_t)first*c->frame,c->ring,c->encoding,(take-first)*c->frame,volume);
        }
        c->head=(c->head+take)%c->frames;c->used-=take;
    }
    c->position+=n;
    nt_runtime_signal_local_event(c->event);
}
static hr NT_MS_ABI initialize(struct obj *o,uint32_t mode,uint32_t flags,int64_t duration,int64_t periodicity,const void *fmt,const void *session)
{
    struct client *c=as_client(o);struct waveformat w;
    SDL_AudioFormat form=encoding(fmt,&w);
    if(!fmt)return POINTER;
    if(mode)return AC(0x0e);
    if(flags&~0x40000u)return AC(0x21);
    if(periodicity || duration<0 || duration>10000000)return BAD;
    if(!form)return AC(8);
    pthread_mutex_lock(&lock);hr result=AC(2);
    if(c->dev)goto done;
    result=AC(0x0f);if(!available(o->flow))goto done;
    if(duration<1000000)duration=1000000;
    uint64_t frames=((uint64_t)duration*w.rate+9999999)/10000000;
    if(frames>192000){result=BAD;goto done;}
    c->session=join_session(o->flow,session);
    if(!c->session){result=NOMEM;goto done;}
    c->frames=(uint32_t)frames;c->frame=w.align;c->rate=w.rate;c->stream_flags=flags;c->encoding=form;
    size_t bytes=(size_t)c->frames*c->frame;
    c->ring=malloc(bytes);c->staging=malloc(bytes);
    if(!c->ring||!c->staging){result=NOMEM;shutdown_client(c);goto done;}
    SDL_AudioSpec want={0},have={0};want.freq=(int)w.rate;want.format=form;want.channels=(Uint8)w.channels;
    want.samples=512;want.callback=audio_callback;want.userdata=c;
    c->dev=SDL_OpenAudioDevice(NULL,(int)o->flow,&want,&have,0);
    if(!c->dev){shutdown_client(c);goto done;}
    c->period=have.samples;c->silence=have.silence;result=0;
done:
    pthread_mutex_unlock(&lock);return result;
}
static hr NT_MS_ABI buffer_size(struct obj *o,uint32_t *out)
{
    if(!out)return POINTER;
    pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=c->dev?0:AC(1);
    if(!r)*out=c->frames;
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI latency(struct obj *o,int64_t *out)
{
    if(!out)return POINTER;
    pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=c->dev?0:AC(1);
    if(!r)*out=(int64_t)c->frames*10000000/c->rate;
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI padding(struct obj *o,uint32_t *out)
{
    if(!out)return POINTER;
    pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=c->dev?0:AC(1);
    if(!r){SDL_LockAudioDevice(c->dev);*out=c->used;SDL_UnlockAudioDevice(c->dev);}
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI format_supported(struct obj *o,uint32_t mode,const void *fmt,void **closest)
{
    (void)o;if(closest)*closest=NULL;
    if(mode)return AC(0x0e);
    if(!fmt||!closest)return POINTER;
    struct waveformat w;return encoding(fmt,&w)?0:AC(8);
}
static hr NT_MS_ABI mix_format(struct obj *o,void **out)
{
    (void)o;if(!out)return POINTER;
    /* This is the runtime's virtual shared mix format, not a claim about
     * the physical device. SDL negotiates/converts on stream open. */
    struct waveformat *w=malloc(sizeof(*w));*out=w;if(!w)return NOMEM;
    *w=(struct waveformat){3,2,48000,384000,8,32,0};return 0;
}
static hr NT_MS_ABI period(struct obj *o,int64_t *def,int64_t *min)
{
    if(!def&&!min)return POINTER;
    pthread_mutex_lock(&lock);struct client *c=as_client(o);
    int64_t p=c->dev?(int64_t)c->period*10000000/c->rate:106666;
    if(def)*def=p;
    if(min)*min=p;
    pthread_mutex_unlock(&lock);return 0;
}
static hr NT_MS_ABI start(struct obj *o)
{
    pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=AC(1);
    if(c->dev){
        if((c->stream_flags&0x40000u)&&!c->event)r=AC(0x14);
        else if(c->running)r=AC(5);
        else {c->running=true;SDL_PauseAudioDevice(c->dev,0);r=0;}
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI stop(struct obj *o)
{
    pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=AC(1);
    if(c->dev){SDL_PauseAudioDevice(c->dev,1);c->running=false;r=0;}
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI reset(struct obj *o)
{
    pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=AC(1);
    if(c->dev){
        if(c->running)r=AC(5);
        else if(c->pending)r=AC(0x0b);
        else {SDL_LockAudioDevice(c->dev);c->head=c->used=0;c->position=0;c->discontinuity=false;SDL_UnlockAudioDevice(c->dev);r=0;}
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI set_event(struct obj *o,uintptr_t handle)
{
    pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=AC(1);
    if(c->dev){
        if(!(c->stream_flags&0x40000u))r=AC(0x11);
        else if(c->running)r=AC(5);
        else {
            struct nt_host_event *event=nt_runtime_retain_local_event(handle);
            if(!event)r=BAD;
            else {SDL_LockAudioDevice(c->dev);struct nt_host_event *old=c->event;c->event=event;SDL_UnlockAudioDevice(c->dev);nt_runtime_release_local_event(old);r=0;}
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI service(struct obj *o,const void *iid,void **out)
{
    if(!out)return POINTER;
    *out=NULL;pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=AC(1);
    if(c->dev){
        if(same(iid,&ids[c->service.kind])){++c->base.refs;*out=&c->service;r=0;}
        else if(same(iid,&ids[VOLUME])&&!c->base.flow){++c->base.refs;*out=&c->volume;r=0;}
        else if(same(iid,&ids[SESSION])){++c->base.refs;*out=&c->control;r=0;}
        else if(same(iid,&ids[RENDER])||same(iid,&ids[CAPTURE]))r=AC(3);
        else r=NOIF;
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI render_get(struct obj *o,uint32_t n,uint8_t **out)
{
    if(!out)return POINTER;
    *out=NULL;pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=AC(1);
    if(c->dev){
        SDL_LockAudioDevice(c->dev);
        if(c->pending)r=AC(7);
        else if(n>c->frames-c->used)r=AC(6);
        else {c->pending=n;*out=n?c->staging:NULL;r=0;}
        SDL_UnlockAudioDevice(c->dev);
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI render_release(struct obj *o,uint32_t n,uint32_t flags)
{
    pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=AC(1);
    if(c->dev){
        SDL_LockAudioDevice(c->dev);
        if(!c->pending && n)r=AC(7);
        else if(n>c->pending || (flags&~2u))r=BAD;
        else {
            if(n){
                if(flags&2)memset(c->staging,c->silence,(size_t)n*c->frame);
                ring_copy(c,c->staging,(c->head+c->used)%c->frames,n,true);c->used+=n;
            }
            c->pending=0;r=0;
        }
        SDL_UnlockAudioDevice(c->dev);
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI capture_get(struct obj *o,uint8_t **data,uint32_t *n,uint32_t *flags,uint64_t *position,uint64_t *qpc)
{
    if(!data||!n||!flags)return POINTER;
    *data=NULL;*n=*flags=0;pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=AC(1);
    if(c->dev){
        SDL_LockAudioDevice(c->dev);
        if(c->pending)r=AC(7);
        else if(!c->used)r=H(0x08890001);
        else {
            c->pending=c->used<c->period?c->used:c->period;
            ring_copy(c,c->staging,c->head,c->pending,false);
            *data=c->staging;*n=c->pending;
            /* No reliable hardware timestamp from SDL callback. */
            *flags=4u|(c->discontinuity?1u:0u);c->discontinuity=false;
            if(position)*position=0;
            if(qpc)*qpc=0;
            r=0;
        }
        SDL_UnlockAudioDevice(c->dev);
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI capture_release(struct obj *o,uint32_t n)
{
    pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=AC(1);
    if(c->dev){
        SDL_LockAudioDevice(c->dev);
        if(!c->pending && n)r=AC(7);
        else if(n&&n!=c->pending)r=AC(9);
        else {c->head=(c->head+n)%c->frames;c->used-=n;c->pending=0;r=0;}
        SDL_UnlockAudioDevice(c->dev);
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI capture_next(struct obj *o,uint32_t *out)
{
    if(!out)return POINTER;
    pthread_mutex_lock(&lock);struct client *c=as_client(o);hr r=c->dev?0:AC(1);
    if(!r){SDL_LockAudioDevice(c->dev);*out=c->used<c->period?c->used:c->period;SDL_UnlockAudioDevice(c->dev);}
    pthread_mutex_unlock(&lock);return r;
}
/* Session state and metadata are shared among clients with the same
 * process-local GUID and flow. No cross-process policy or notifications. */
static hr NT_MS_ABI volume_set(struct obj *o,float value,const void *ctx)
{
    (void)ctx;if(!isfinite(value)||value<0||value>1)return BAD;
    pthread_mutex_lock(&lock);struct session *s=as_client(o)->session;hr r=s?0:AC(1);
    if(s)atomic_store(&s->volume,value);
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI volume_get(struct obj *o,float *out)
{
    if(!out)return POINTER;
    pthread_mutex_lock(&lock);struct session *s=as_client(o)->session;hr r=s?0:AC(1);
    if(s)*out=atomic_load(&s->volume);
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI mute_set(struct obj *o,int32_t value,const void *ctx)
{
    (void)ctx;pthread_mutex_lock(&lock);struct session *s=as_client(o)->session;hr r=s?0:AC(1);
    if(s)atomic_store(&s->mute,value!=0);
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI mute_get(struct obj *o,int32_t *out)
{
    if(!out)return POINTER;
    pthread_mutex_lock(&lock);struct session *s=as_client(o)->session;hr r=s?0:AC(1);
    if(s)*out=atomic_load(&s->mute);
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI session_state(struct obj *o,uint32_t *out)
{
    if(!out)return POINTER;
    pthread_mutex_lock(&lock);struct session *s=as_client(o)->session;
    *out=s?0:2;
    if(s)for(struct client *c=clients;c;c=c->next)if(c->session==s&&c->running){*out=1;break;}
    pthread_mutex_unlock(&lock);return 0;
}
static hr session_string(struct obj *o,uint16_t **out,bool icon)
{
    if(!out)return POINTER;
    *out=NULL;pthread_mutex_lock(&lock);struct session *s=as_client(o)->session;hr r=AC(1);
    if(s){
        const uint16_t *value=icon?s->icon:s->name;size_t n=0;while(value[n])++n;
        *out=malloc((n+1)*2);r=*out?0:NOMEM;if(*out)memcpy(*out,value,(n+1)*2);
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr set_session_string(struct obj *o,const uint16_t *value,bool icon)
{
    if(!value)return POINTER;
    size_t n=0;while(n<256&&value[n])++n;if(n==256)return BAD;
    pthread_mutex_lock(&lock);struct session *s=as_client(o)->session;hr r=s?0:AC(1);
    if(s)memcpy(icon?s->icon:s->name,value,(n+1)*2);
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI name_get(struct obj *o,uint16_t **p){return session_string(o,p,false);}
static hr NT_MS_ABI name_set(struct obj *o,const uint16_t *p,const void *ctx){(void)ctx;return set_session_string(o,p,false);}
static hr NT_MS_ABI icon_get(struct obj *o,uint16_t **p){return session_string(o,p,true);}
static hr NT_MS_ABI icon_set(struct obj *o,const uint16_t *p,const void *ctx){(void)ctx;return set_session_string(o,p,true);}
static hr NT_MS_ABI grouping_get(struct obj *o,void *out)
{
    if(!out)return POINTER;
    pthread_mutex_lock(&lock);struct session *s=as_client(o)->session;hr r=s?0:AC(1);
    if(s)memcpy(out,&s->group,16);
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI grouping_set(struct obj *o,const void *in,const void *ctx)
{
    (void)ctx;if(!in)return POINTER;
    pthread_mutex_lock(&lock);struct session *s=as_client(o)->session;hr r=s?0:AC(1);
    if(s)memcpy(&s->group,in,16);
    pthread_mutex_unlock(&lock);return r;
}
#define UNKNOWN METHOD(query),METHOD(addref),METHOD(release)
static const nt_guest_proc enum_vt[8]={UNKNOWN,METHOD(enumerate),METHOD(get_default),METHOD(get_device),METHOD(notifications),METHOD(notifications)};
static const nt_guest_proc device_vt[7]={UNKNOWN,METHOD(activate),METHOD(properties),METHOD(device_id),METHOD(device_state)};
static const nt_guest_proc collection_vt[5]={UNKNOWN,METHOD(count_devices),METHOD(item_device)};
static const nt_guest_proc endpoint_vt[4]={UNKNOWN,METHOD(data_flow)};
static const nt_guest_proc client_vt[15]={UNKNOWN,METHOD(initialize),METHOD(buffer_size),METHOD(latency),METHOD(padding),METHOD(format_supported),METHOD(mix_format),METHOD(period),METHOD(start),METHOD(stop),METHOD(reset),METHOD(set_event),METHOD(service)};
static const nt_guest_proc render_vt[5]={UNKNOWN,METHOD(render_get),METHOD(render_release)};
static const nt_guest_proc capture_vt[6]={UNKNOWN,METHOD(capture_get),METHOD(capture_release),METHOD(capture_next)};
static const nt_guest_proc volume_vt[7]={UNKNOWN,METHOD(volume_set),METHOD(volume_get),METHOD(mute_set),METHOD(mute_get)};
static const nt_guest_proc session_vt[12]={UNKNOWN,METHOD(session_state),METHOD(name_get),METHOD(name_set),METHOD(icon_get),METHOD(icon_set),METHOD(grouping_get),METHOD(grouping_set),METHOD(notifications),METHOD(notifications)};
void nt_runtime_close_audio_endpoints(void)
{
    pthread_mutex_lock(&lock);
    for(struct client *c=clients;c;c=c->next)shutdown_client(c);
    if(started){SDL_QuitSubSystem(SDL_INIT_AUDIO);started=false;}
    pthread_mutex_unlock(&lock);
}
