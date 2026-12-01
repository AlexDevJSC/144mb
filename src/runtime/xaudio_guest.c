/* SPDX-License-Identifier: MIT */
#include "xaudio_guest.h"
#include <FAudio.h>
#include <FAudioFX.h>
#include <FAPO.h>
#include <stdlib.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>

/* Win64 XAudio2 2.8/2.9 contracts, backed by FAudio's native mixer.
 * Layouts and method order follow Wine 11.0 include/xaudio2.idl.
 * FAudio uses packed public structures: never cast pointer-bearing
 * XAUDIO2_BUFFER/VOICE_STATE/SENDS to the FAudio types. */
typedef int32_t hr;
#define HRESULT(x) ((hr)UINT32_C(x))
#define BAD HRESULT(0x80070057)
#define INVALID HRESULT(0x88960001)
#define UNSUPPORTED HRESULT(0x80004001)
#define NOMEM HRESULT(0x8007000e)
#define METHOD(f) ((nt_guest_proc)(f))
enum { ENGINE_MAX=4,VOICE_MAX=32,MASTER=1,SOURCE=2,SUBMIX=3,EFFECT_MAX=32,METER=1,REVERB=2 };
struct effect {const nt_guest_proc *vt;FAPO *native;unsigned refs,kind,attached;};
static struct effect *effect_objects[EFFECT_MAX];
struct engine {const nt_guest_proc *vt;FAudio *native;unsigned refs,version;};
struct voice {const nt_guest_proc *vt;FAudioVoice *native;struct engine *owner;
    unsigned kind,channels,frame,rate;float max_ratio;uint32_t flags;struct effect *effect;};
struct guest_buffer {uint32_t flags,bytes;const uint8_t *data;
    uint32_t play_begin,play_length,loop_begin,loop_length,loop_count;void *context;};
struct guest_state {void *context;uint32_t queued;uint64_t samples;};
_Static_assert(sizeof(struct guest_buffer)==48 && offsetof(struct guest_buffer,context)==40,"Win64 XAUDIO2_BUFFER");
_Static_assert(sizeof(struct guest_state)==24 && offsetof(struct guest_state,samples)==16,"Win64 XAUDIO2_VOICE_STATE");
_Static_assert(sizeof(FAudioWaveFormatEx)==18,"WAVEFORMATEX");
_Static_assert(sizeof(FAudioVoiceDetails)==16,"XAUDIO2_VOICE_DETAILS");
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static struct engine engines[ENGINE_MAX];
static struct voice voices[VOICE_MAX];
static const nt_guest_proc engine_vt[13],source_vt[29],master_vt[20],submix_vt[19];
static struct engine *engine_find(const void *p)
{for(unsigned i=0;i<ENGINE_MAX;i++) if(p==&engines[i] && engines[i].native) return &engines[i];return NULL;}
static struct voice *voice_find(const void *p)
{for(unsigned i=0;i<VOICE_MAX;i++) if(p==&voices[i] && voices[i].native) return &voices[i];return NULL;}
static struct voice *voice_free(void)
{for(unsigned i=0;i<VOICE_MAX;i++) if(!voices[i].native) return &voices[i];return NULL;}
static struct voice *master_find(const struct engine *e)
{for(unsigned i=0;i<VOICE_MAX;i++) if(voices[i].native && voices[i].owner==e && voices[i].kind==MASTER) return &voices[i];return NULL;}
static struct effect *effect_find(const void *p)
{for(unsigned i=0;i<EFFECT_MAX;i++)if(effect_objects[i]&&p==effect_objects[i])return effect_objects[i];return NULL;}
static void effect_unref(struct effect *e)
{
    if(!e||--e->refs)return;
    for(unsigned i=0;i<EFFECT_MAX;i++)if(effect_objects[i]==e)effect_objects[i]=NULL;
    e->native->Release(e->native);free(e);
}
static uint32_t NT_MS_ABI fx_addref(void *self)
{
    pthread_mutex_lock(&lock);struct effect *e=effect_find(self);uint32_t n=e?++e->refs:0;
    pthread_mutex_unlock(&lock);return n;
}
static uint32_t NT_MS_ABI fx_release(void *self)
{
    pthread_mutex_lock(&lock);struct effect *e=effect_find(self);uint32_t n=e?e->refs-1:0;
    if(e)effect_unref(e);
    pthread_mutex_unlock(&lock);return n;
}
static hr NT_MS_ABI fx_query(void *self,const void *iid,void **out)
{
    static const unsigned char unknown[16]={0,0,0,0,0,0,0,0,0xc0,0,0,0,0,0,0,0x46};
    if(!out)return HRESULT(0x80004003);
    *out=NULL;if(!iid)return BAD;
    pthread_mutex_lock(&lock);struct effect *e=effect_find(self);hr r=HRESULT(0x80004002);
    if(e&&!memcmp(iid,unknown,16)){++e->refs;*out=e;r=0;}
    pthread_mutex_unlock(&lock);return r;
}
static const nt_guest_proc fx_vt[]={METHOD(fx_query),METHOD(fx_addref),METHOD(fx_release)};
static hr create_effect(void **out,unsigned kind)
{
    if(!out)return BAD;
    *out=NULL;pthread_mutex_lock(&lock);hr result=NOMEM;
    for(unsigned i=0;i<EFFECT_MAX;i++)if(!effect_objects[i]){
        struct effect *e=calloc(1,sizeof(*e));
        if(!e)break;
        FAPO *apo=NULL;
        result=(hr)(kind==METER?FAudioCreateVolumeMeter(&apo,0):FAudioCreateReverb(&apo,0));
        if(!result&&apo){*e=(struct effect){fx_vt,apo,1,kind,0};effect_objects[i]=e;*out=e;}
        else{free(e);if(!result)result=INVALID;}
        break;
    }
    pthread_mutex_unlock(&lock);return result;
}
hr NT_MS_ABI nt_CreateAudioVolumeMeter(void **out){return create_effect(out,METER);}
hr NT_MS_ABI nt_CreateAudioReverb(void **out){return create_effect(out,REVERB);}
static void detach_effect(struct voice *v)
{
    if(v->effect){--v->effect->attached;effect_unref(v->effect);v->effect=NULL;}
}
static void drop_voice(struct voice *v)
{FAudioVoice_DestroyVoice(v->native);detach_effect(v);*v=(struct voice){0};}
static void drop_engine(struct engine *e)
{
    /* Only default routing is admitted; all non-master voices precede
     * master destruction. No guest callbacks run on mixer threads. */
    FAudio_StopEngine(e->native);
    for(unsigned i=0;i<VOICE_MAX;i++) if(voices[i].native && voices[i].owner==e && voices[i].kind!=MASTER)drop_voice(&voices[i]);
    struct voice *m=master_find(e);if(m)drop_voice(m);
    FAudio_Release(e->native);*e=(struct engine){0};
}
static uint32_t NT_MS_ABI addref(void *self)
{
    pthread_mutex_lock(&lock);struct engine *e=engine_find(self);
    uint32_t n=e && e->refs<UINT32_MAX?++e->refs:0;
    pthread_mutex_unlock(&lock);return n;
}
static uint32_t NT_MS_ABI release(void *self)
{
    pthread_mutex_lock(&lock);struct engine *e=engine_find(self);
    uint32_t n=e?--e->refs:0;if(e && !n)drop_engine(e);
    pthread_mutex_unlock(&lock);return n;
}
static hr NT_MS_ABI query(void *self,const void *iid,void **out)
{
    static const unsigned char unknown[16]={0,0,0,0,0,0,0,0,0xc0,0,0,0,0,0,0,0x46};
    static const unsigned char iid8[16]={0xc8,0xda,0xd8,0x60,0xa1,0x5a,0x8e,0x4e,0xb5,0x97,0x2f,0x5e,0x28,0x83,0xd4,0x84};
    static const unsigned char iid9[16]={0xcf,0xe3,0x02,0x2b,0x0b,0x2e,0xc3,0x4e,0xbe,0x45,0x1b,0x2a,0x3f,0xe7,0x21,0x0d};
    if(!out)return HRESULT(0x80004003);
    *out=NULL;if(!iid)return BAD;
    pthread_mutex_lock(&lock);struct engine *e=engine_find(self);hr result=HRESULT(0x80004002);
    if(e && (!memcmp(iid,unknown,16) || !memcmp(iid,e->version==8?iid8:iid9,16)) && e->refs<UINT32_MAX) {
        ++e->refs;*out=e;result=0;
    }
    pthread_mutex_unlock(&lock);return result;
}
static hr NT_MS_ABI register_callbacks(void *self,void *cb)
{(void)self;(void)cb;return UNSUPPORTED;}
static void NT_MS_ABI unregister_callbacks(void *self,void *cb)
{(void)self;(void)cb;}
static hr create(unsigned version,void **out,uint32_t flags,uint32_t processor)
{
    if(!out)return BAD;
    *out=NULL;
    if(flags || processor!=UINT32_MAX)return UNSUPPORTED;
    pthread_mutex_lock(&lock);hr result=NOMEM;
    for(unsigned i=0;i<ENGINE_MAX;i++)if(!engines[i].native) {
        FAudio *audio=NULL;result=(hr)FAudioCreate(&audio,0,FAUDIO_DEFAULT_PROCESSOR);
        if(!result && audio){engines[i]=(struct engine){engine_vt,audio,1,version};*out=&engines[i];}
        else if(!result)result=HRESULT(0x80004005);
        break;
    }
    pthread_mutex_unlock(&lock);return result;
}
hr NT_MS_ABI nt_XAudio28Create(void **o,uint32_t f,uint32_t p){return create(8,o,f,p);}
hr NT_MS_ABI nt_XAudio29Create(void **o,uint32_t f,uint32_t p){return create(9,o,f,p);}
hr NT_MS_ABI nt_XAudio28CreateWithVersionInfo(void **o,uint32_t f,uint32_t p,uint32_t v)
{(void)v;return create(8,o,f,p);}
hr NT_MS_ABI nt_XAudio29CreateWithVersionInfo(void **o,uint32_t f,uint32_t p,uint32_t v)
{(void)v;return create(9,o,f,p);}
static hr NT_MS_ABI master_create(void *self,void **out,uint32_t channels,uint32_t rate,
    uint32_t flags,const uint16_t *device,const void *effects,uint32_t category)
{
    if(!out)return BAD;
    *out=NULL;
    if(flags || device || effects || channels>8 || (rate && (rate<8000 || rate>192000)) || category>11)return UNSUPPORTED;
    pthread_mutex_lock(&lock);struct engine *e=engine_find(self);struct voice *v=voice_free();hr result=INVALID;
    if(e && !master_find(e) && v) {
        FAudioMasteringVoice *native=NULL;
        result=(hr)FAudio_CreateMasteringVoice8(e->native,&native,channels,rate,0,NULL,NULL,(FAudioStreamCategory)category);
        if(!result && native) {
            FAudioVoiceDetails d;FAudioVoice_GetVoiceDetails(native,&d);
            *v=(struct voice){master_vt,native,e,MASTER,d.InputChannels,0,d.InputSampleRate,0,0,NULL};*out=v;
        } else if(!result)result=INVALID;
    }
    pthread_mutex_unlock(&lock);return result;
}
static hr NT_MS_ABI source_create(void *self,void **out,const void *format,uint32_t flags,
    float ratio,void *callback,const void *sends,const void *effects)
{
    if(!out || !format)return BAD;
    *out=NULL;
    if((flags&~8u) || callback || sends || effects)return UNSUPPORTED;
    FAudioWaveFormatEx fmt={0};memcpy(&fmt,format,16); /* PCM fields, no read beyond PCMWAVEFORMAT */
    if((fmt.wFormatTag!=1 && fmt.wFormatTag!=3) ||
       (fmt.wFormatTag==3 && fmt.wBitsPerSample!=32) ||
       (fmt.wFormatTag==1 && fmt.wBitsPerSample!=8 && fmt.wBitsPerSample!=16 && fmt.wBitsPerSample!=32) ||
       !fmt.nChannels || fmt.nChannels>8 || fmt.nSamplesPerSec<8000 || fmt.nSamplesPerSec>192000 ||
       fmt.nBlockAlign!=fmt.nChannels*(fmt.wBitsPerSample/8) ||
       fmt.nAvgBytesPerSec!=fmt.nSamplesPerSec*fmt.nBlockAlign ||
       !isfinite(ratio) || ratio<1.0f/1024 || ratio>1024)return BAD;
    pthread_mutex_lock(&lock);struct engine *e=engine_find(self);struct voice *v=voice_free();hr result=INVALID;
    if(e && master_find(e) && v) {
        FAudioSourceVoice *native=NULL;
        result=(hr)FAudio_CreateSourceVoice(e->native,&native,&fmt,flags,ratio,NULL,NULL,NULL);
        if(!result && native) {
            *v=(struct voice){source_vt,native,e,SOURCE,fmt.nChannels,fmt.nBlockAlign,fmt.nSamplesPerSec,ratio,flags,NULL};*out=v;
        } else if(!result)result=INVALID;
    }
    pthread_mutex_unlock(&lock);return result;
}
static hr NT_MS_ABI submix_create(void *self,void **out,uint32_t channels,uint32_t rate,
    uint32_t flags,uint32_t stage,const void *sends,const void *effects)
{
    if(!out)return BAD;
    *out=NULL;
    if((flags&~8u) || sends || effects || !channels || channels>8 || rate<8000 || rate>192000)return UNSUPPORTED;
    pthread_mutex_lock(&lock);struct engine *e=engine_find(self);struct voice *v=voice_free();hr result=INVALID;
    if(e && master_find(e) && v) {
        FAudioSubmixVoice *native=NULL;
        result=(hr)FAudio_CreateSubmixVoice(e->native,&native,channels,rate,flags,stage,NULL,NULL);
        if(!result && native){*v=(struct voice){submix_vt,native,e,SUBMIX,channels,0,rate,0,flags,NULL};*out=v;}
        else if(!result)result=INVALID;
    }
    pthread_mutex_unlock(&lock);return result;
}
static hr NT_MS_ABI start_engine(void *self)
{pthread_mutex_lock(&lock);struct engine *e=engine_find(self);hr r=e?(hr)FAudio_StartEngine(e->native):INVALID;pthread_mutex_unlock(&lock);return r;}
static void NT_MS_ABI stop_engine(void *self)
{pthread_mutex_lock(&lock);struct engine *e=engine_find(self);if(e)FAudio_StopEngine(e->native);pthread_mutex_unlock(&lock);}
static hr NT_MS_ABI commit(void *self,uint32_t op)
{pthread_mutex_lock(&lock);struct engine *e=engine_find(self);hr r=e && op!=UINT32_MAX?(hr)FAudio_CommitOperationSet(e->native,op):INVALID;pthread_mutex_unlock(&lock);return r;}
static void NT_MS_ABI performance(void *self,void *out)
{pthread_mutex_lock(&lock);struct engine *e=engine_find(self);if(e && out){FAudioPerformanceData data;FAudio_GetPerformanceData(e->native,&data);memcpy(out,&data,sizeof(data));}pthread_mutex_unlock(&lock);}
static void NT_MS_ABI debug(void *self,const void *cfg,void *reserved)
{pthread_mutex_lock(&lock);struct engine *e=engine_find(self);if(e && cfg && !reserved){FAudioDebugConfiguration d;memcpy(&d,cfg,sizeof(d));FAudio_SetDebugConfiguration(e->native,&d,NULL);}pthread_mutex_unlock(&lock);}
static void NT_MS_ABI details(void *self,void *out)
{pthread_mutex_lock(&lock);struct voice *v=voice_find(self);if(v && out){FAudioVoiceDetails d;FAudioVoice_GetVoiceDetails(v->native,&d);memcpy(out,&d,sizeof(d));}pthread_mutex_unlock(&lock);}
static hr NT_MS_ABI outputs(void *self,const void *sends)
{pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=v && v->kind!=MASTER && !sends?(hr)FAudioVoice_SetOutputVoices(v->native,NULL):UNSUPPORTED;pthread_mutex_unlock(&lock);return r;}
struct guest_effect_desc {void *effect;int32_t enabled;uint32_t channels;};
struct guest_effect_chain {uint32_t count;const struct guest_effect_desc *desc;};
_Static_assert(sizeof(struct guest_effect_desc)==16&&sizeof(struct guest_effect_chain)==16,"Win64 effect chain");
/* Native factories only, one effect and unchanged channel count. FAudio
 * owns DSP and processing; never call a guest XAPO on its mixer thread. */
static hr set_effect(struct voice *v,const struct guest_effect_chain *chain)
{
    struct effect *e=NULL;FAudioEffectDescriptor desc={0};FAudioEffectChain native={0};
    if(chain&&chain->count){
        if(chain->count!=1||!chain->desc)return UNSUPPORTED;
        e=effect_find(chain->desc->effect);
        if(!e||e->attached||chain->desc->channels!=v->channels)return UNSUPPORTED;
        if(e->kind==REVERB&&(v->channels!=1&&v->channels!=2))return UNSUPPORTED;
        if(e->kind==REVERB&&(v->rate<20000||v->rate>48000))return UNSUPPORTED;
        desc=(FAudioEffectDescriptor){e->native,chain->desc->enabled!=0,v->channels};
        native=(FAudioEffectChain){1,&desc};
    }
    hr r=(hr)FAudioVoice_SetEffectChain(v->native,e?&native:NULL);
    if(!r){
        detach_effect(v);
        if(e){++e->refs;++e->attached;v->effect=e;}
    }
    return r;
}
static hr NT_MS_ABI effects(void *self,const void *chain)
{pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=v?set_effect(v,chain):INVALID;pthread_mutex_unlock(&lock);return r;}
static hr effect_switch(void *s,uint32_t i,uint32_t o,bool enabled)
{
    pthread_mutex_lock(&lock);struct voice *v=voice_find(s);hr r=INVALID;
    if(v&&v->effect&&!i&&o!=UINT32_MAX)
        r=(hr)(enabled?FAudioVoice_EnableEffect(v->native,i,o):FAudioVoice_DisableEffect(v->native,i,o));
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI effect_enable(void *s,uint32_t i,uint32_t o){return effect_switch(s,i,o,true);}
static hr NT_MS_ABI effect_disable(void *s,uint32_t i,uint32_t o){return effect_switch(s,i,o,false);}
static void NT_MS_ABI effect_state(void *s,uint32_t i,int32_t *out)
{
    if(!out)return;
    pthread_mutex_lock(&lock);struct voice *v=voice_find(s);*out=0;
    if(v&&v->effect&&!i)FAudioVoice_GetEffectState(v->native,i,out);
    pthread_mutex_unlock(&lock);
}
/* Reverb uses FAudio's native default parameters. Full XAPO parameter
 * validation and arbitrary guest XAPO implementations are not admitted. */
static hr NT_MS_ABI effect_set(void *s,uint32_t i,const void *p,uint32_t n,uint32_t o)
{(void)s;(void)i;(void)p;(void)n;(void)o;return UNSUPPORTED;}
struct guest_meter {float *peak,*rms;uint32_t channels;};
static hr NT_MS_ABI effect_get(void *s,uint32_t i,void *p,uint32_t n)
{
    if(!p||n!=sizeof(struct guest_meter))return BAD;
    pthread_mutex_lock(&lock);struct voice *v=voice_find(s);hr r=INVALID;
    const struct guest_meter *m=p;
    if(v&&v->effect&&v->effect->kind==METER&&!i&&m->channels==v->channels&&m->peak&&m->rms){
        FAudioFXVolumeMeterLevels levels={m->peak,m->rms,m->channels};
        r=(hr)FAudioVoice_GetEffectParameters(v->native,0,&levels,sizeof(levels));
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI filter_set(void *s,const void *p,uint32_t o)
{
    if(!p || o==UINT32_MAX)return BAD;
    FAudioFilterParameters d;memcpy(&d,p,sizeof(d));
    if((unsigned)d.Type>3 || !isfinite(d.Frequency) || d.Frequency<0 || d.Frequency>1 ||
       !isfinite(d.OneOverQ) || d.OneOverQ<=0 || d.OneOverQ>1.5f)return BAD;
    pthread_mutex_lock(&lock);struct voice *v=voice_find(s);
    hr result=v && (v->flags&8u)?(hr)FAudioVoice_SetFilterParameters(v->native,&d,o):INVALID;
    pthread_mutex_unlock(&lock);return result;
}
static void NT_MS_ABI filter_get(void *s,void *p)
{
    if(!p)return;
    pthread_mutex_lock(&lock);struct voice *v=voice_find(s);
    if(v && (v->flags&8u)){FAudioFilterParameters d;FAudioVoice_GetFilterParameters(v->native,&d);memcpy(p,&d,sizeof(d));}
    pthread_mutex_unlock(&lock);
}
static hr NT_MS_ABI output_filter_set(void *s,void *d,const void *p,uint32_t o)
{(void)s;(void)d;(void)p;(void)o;return UNSUPPORTED;}
static void NT_MS_ABI output_filter_get(void *s,void *d,void *p){(void)s;(void)d;(void)p;}
static hr NT_MS_ABI volume_set(void *self,float value,uint32_t op)
{
    if(!isfinite(value) || fabsf(value)>16777216.0f || op==UINT32_MAX)return BAD;
    pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=v?(hr)FAudioVoice_SetVolume(v->native,value,op):INVALID;pthread_mutex_unlock(&lock);return r;
}
static void NT_MS_ABI volume_get(void *self,float *out)
{pthread_mutex_lock(&lock);struct voice *v=voice_find(self);if(v && out)FAudioVoice_GetVolume(v->native,out);pthread_mutex_unlock(&lock);}
static bool finite_array(const float *p,uint32_t n)
{if(!p || n>64)return false;for(uint32_t i=0;i<n;i++)if(!isfinite(p[i]) || fabsf(p[i])>16777216.0f)return false;return true;}
static hr NT_MS_ABI channels_set(void *self,uint32_t n,const float *p,uint32_t op)
{
    if(!finite_array(p,n) || op==UINT32_MAX)return BAD;
    pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=v && v->kind!=MASTER && n==v->channels?(hr)FAudioVoice_SetChannelVolumes(v->native,n,p,op):INVALID;pthread_mutex_unlock(&lock);return r;
}
static void NT_MS_ABI channels_get(void *self,uint32_t n,float *p)
{pthread_mutex_lock(&lock);struct voice *v=voice_find(self);if(v && v->kind!=MASTER && p && n==v->channels)FAudioVoice_GetChannelVolumes(v->native,n,p);pthread_mutex_unlock(&lock);}
static struct voice *destination(struct voice *v,void *dest)
{struct voice *m=master_find(v->owner);return m && (!dest || dest==m)?m:NULL;}
static hr NT_MS_ABI matrix_set(void *self,void *dest,uint32_t a,uint32_t b,const float *p,uint32_t op)
{
    if(!a || !b || a>8 || b>8 || !finite_array(p,a*b) || op==UINT32_MAX)return BAD;
    pthread_mutex_lock(&lock);struct voice *v=voice_find(self),*d=v?destination(v,dest):NULL;
    hr r=d && v->kind!=MASTER && a==v->channels && b==d->channels?(hr)FAudioVoice_SetOutputMatrix(v->native,d->native,a,b,p,op):INVALID;
    pthread_mutex_unlock(&lock);return r;
}
static void NT_MS_ABI matrix_get(void *self,void *dest,uint32_t a,uint32_t b,float *p)
{
    pthread_mutex_lock(&lock);struct voice *v=voice_find(self),*d=v?destination(v,dest):NULL;
    if(d && p && v->kind!=MASTER && a==v->channels && b==d->channels)FAudioVoice_GetOutputMatrix(v->native,d->native,a,b,p);
    pthread_mutex_unlock(&lock);
}
static void NT_MS_ABI destroy(void *self)
{
    pthread_mutex_lock(&lock);struct voice *v=voice_find(self);bool busy=false;
    if(v && v->kind==MASTER)for(unsigned i=0;i<VOICE_MAX;i++)
        if(voices[i].native && voices[i].owner==v->owner && &voices[i]!=v)busy=true;
    if(v && !busy)drop_voice(v);
    pthread_mutex_unlock(&lock);
}
static hr NT_MS_ABI start(void *self,uint32_t flags,uint32_t op)
{pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=v && v->kind==SOURCE && !flags && op!=UINT32_MAX?(hr)FAudioSourceVoice_Start(v->native,0,op):INVALID;pthread_mutex_unlock(&lock);return r;}
static hr NT_MS_ABI stop(void *self,uint32_t flags,uint32_t op)
{pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=v && v->kind==SOURCE && !flags && op!=UINT32_MAX?(hr)FAudioSourceVoice_Stop(v->native,0,op):INVALID;pthread_mutex_unlock(&lock);return r;}
static hr NT_MS_ABI submit(void *self,const struct guest_buffer *p,const void *wma)
{
    if(!p || wma || !p->data || !p->bytes || p->bytes>64u*1024u*1024u || (p->flags&~0x40u) || p->loop_count>255)return BAD;
    pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=INVALID;
    if(v && v->kind==SOURCE && p->bytes%v->frame==0) {
        uint32_t frames=p->bytes/v->frame;
        uint64_t end=p->play_length?(uint64_t)p->play_begin+p->play_length:frames;
        uint64_t loop_end=p->loop_length?(uint64_t)p->loop_begin+p->loop_length:end;
        if(p->play_begin<frames && end<=frames && end>p->play_begin &&
           (!p->loop_count || (p->loop_begin<end && loop_end<=end && loop_end>p->loop_begin && loop_end>p->play_begin))) {
            FAudioBuffer b={.Flags=p->flags,.AudioBytes=p->bytes,.pAudioData=p->data,.PlayBegin=p->play_begin,
               .PlayLength=p->play_length,.LoopBegin=p->loop_begin,.LoopLength=p->loop_length,.LoopCount=p->loop_count,.pContext=p->context};
            FAudioVoiceState state;FAudioSourceVoice_GetState(v->native,&state,0);
            if(state.BuffersQueued<64)r=(hr)FAudioSourceVoice_SubmitSourceBuffer(v->native,&b,NULL);
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
#define SOURCE_METHOD(name,fn) static hr NT_MS_ABI name(void *self){pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=v && v->kind==SOURCE?(hr)fn(v->native):INVALID;pthread_mutex_unlock(&lock);return r;}
SOURCE_METHOD(flush,FAudioSourceVoice_FlushSourceBuffers)
SOURCE_METHOD(discontinuity,FAudioSourceVoice_Discontinuity)
static hr NT_MS_ABI exit_loop(void *self,uint32_t op)
{pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=v && v->kind==SOURCE && op!=UINT32_MAX?(hr)FAudioSourceVoice_ExitLoop(v->native,op):INVALID;pthread_mutex_unlock(&lock);return r;}
static void NT_MS_ABI state(void *self,struct guest_state *out,uint32_t flags)
{
    pthread_mutex_lock(&lock);struct voice *v=voice_find(self);
    if(v && v->kind==SOURCE && out && !(flags&~0x100u)){
        FAudioVoiceState s={0};FAudioSourceVoice_GetState(v->native,&s,flags);
        *out=(struct guest_state){s.pCurrentBufferContext,s.BuffersQueued,s.SamplesPlayed};
    }
    pthread_mutex_unlock(&lock);
}
static hr NT_MS_ABI ratio_set(void *self,float ratio,uint32_t op)
{
    pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=INVALID;
    if(v && v->kind==SOURCE && isfinite(ratio) && ratio>=1.0f/1024 && ratio<=v->max_ratio && op!=UINT32_MAX)
        r=(hr)FAudioSourceVoice_SetFrequencyRatio(v->native,ratio,op);
    pthread_mutex_unlock(&lock);return r;
}
static void NT_MS_ABI ratio_get(void *self,float *out)
{pthread_mutex_lock(&lock);struct voice *v=voice_find(self);if(v && v->kind==SOURCE && out)FAudioSourceVoice_GetFrequencyRatio(v->native,out);pthread_mutex_unlock(&lock);}
static hr NT_MS_ABI rate_set(void *self,uint32_t rate)
{
    pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=INVALID;
    if(v && v->kind==SOURCE && rate>=8000 && rate<=192000){
        FAudioVoiceState s;FAudioSourceVoice_GetState(v->native,&s,0);
        if(!s.BuffersQueued){r=(hr)FAudioSourceVoice_SetSourceSampleRate(v->native,rate);if(!r)v->rate=rate;}
    }
    pthread_mutex_unlock(&lock);return r;
}
static hr NT_MS_ABI channel_mask(void *self,uint32_t *out)
{pthread_mutex_lock(&lock);struct voice *v=voice_find(self);hr r=v && v->kind==MASTER && out?(hr)FAudioMasteringVoice_GetChannelMask(v->native,out):INVALID;pthread_mutex_unlock(&lock);return r;}
#define VOICE_BASE METHOD(details),METHOD(outputs),METHOD(effects),METHOD(effect_enable),METHOD(effect_disable),METHOD(effect_state),METHOD(effect_set),METHOD(effect_get),METHOD(filter_set),METHOD(filter_get),METHOD(output_filter_set),METHOD(output_filter_get),METHOD(volume_set),METHOD(volume_get),METHOD(channels_set),METHOD(channels_get),METHOD(matrix_set),METHOD(matrix_get),METHOD(destroy)
static const nt_guest_proc engine_vt[13]={METHOD(query),METHOD(addref),METHOD(release),METHOD(register_callbacks),METHOD(unregister_callbacks),METHOD(source_create),METHOD(submix_create),METHOD(master_create),METHOD(start_engine),METHOD(stop_engine),METHOD(commit),METHOD(performance),METHOD(debug)};
static const nt_guest_proc source_vt[29]={VOICE_BASE,METHOD(start),METHOD(stop),METHOD(submit),METHOD(flush),METHOD(discontinuity),METHOD(exit_loop),METHOD(state),METHOD(ratio_set),METHOD(ratio_get),METHOD(rate_set)};
static const nt_guest_proc master_vt[20]={VOICE_BASE,METHOD(channel_mask)};
static const nt_guest_proc submix_vt[19]={VOICE_BASE};
void nt_runtime_close_xaudio(void)
{pthread_mutex_lock(&lock);for(unsigned i=0;i<ENGINE_MAX;i++)if(engines[i].native)drop_engine(&engines[i]);for(unsigned i=0;i<EFFECT_MAX;i++)if(effect_objects[i]){effect_objects[i]->refs=1;effect_unref(effect_objects[i]);}pthread_mutex_unlock(&lock);}
