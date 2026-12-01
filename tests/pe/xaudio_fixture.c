/* SPDX-License-Identifier: MIT */
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
/* Independent Win64 SDK method ordering, no dependence on host FAudio
 * headers or MinGW shipping a particular XAudio2 SDK version. */
typedef struct iface {void **vt;} iface;
typedef HRESULT (WINAPI *create_fn)(iface **,UINT32,UINT32);
typedef HRESULT (WINAPI *master_fn)(iface *,iface **,UINT32,UINT32,UINT32,const WCHAR *,void *,UINT32);
typedef HRESULT (WINAPI *source_fn)(iface *,iface **,const void *,UINT32,float,void *,void *,void *);
typedef HRESULT (WINAPI *start_fn)(iface *,UINT32,UINT32);
typedef HRESULT (WINAPI *engine_start_fn)(iface *);
typedef ULONG (WINAPI *release_fn)(iface *);
typedef void (WINAPI *destroy_fn)(iface *);
typedef HRESULT (WINAPI *volume_set_fn)(iface *,float,UINT32);
typedef void (WINAPI *volume_get_fn)(iface *,float *);
struct buffer {uint32_t flags,bytes;const uint8_t *data;uint32_t play_begin,play_length,loop_begin,loop_length,loop_count;void *context;};
struct state {void *context;uint32_t queued;uint64_t samples;};
typedef HRESULT (WINAPI *submit_fn)(iface *,const struct buffer *,void *);
typedef void (WINAPI *state_fn)(iface *,struct state *,UINT32);
_Static_assert(sizeof(struct buffer)==48 && offsetof(struct buffer,context)==40,"XAUDIO2_BUFFER");
_Static_assert(sizeof(struct state)==24 && offsetof(struct state,samples)==16,"XAUDIO2_VOICE_STATE");
static int16_t pcm[800];
#define METHOD(obj,index,type,name) type name;__builtin_memcpy(&name,&(obj)->vt[index],sizeof(name))
static int run(const char *dll)
{
    HMODULE module=LoadLibraryA(dll);if(!module)return 1;
    FARPROC f=GetProcAddress(module,"XAudio2Create");
    if(!f || f!=GetProcAddress(module,(LPCSTR)(uintptr_t)1))return 2;
    create_fn create;__builtin_memcpy(&create,&f,sizeof(create));
    iface *engine=NULL,*master=NULL,*source=NULL;
    if(create(&engine,0,UINT32_MAX) || !engine)return 3;
    METHOD(engine,7,master_fn,make_master);
    METHOD(engine,5,source_fn,make_source);
    METHOD(engine,8,engine_start_fn,start_engine);
    METHOD(engine,2,release_fn,release);
    if(make_master(engine,&master,2,48000,0,NULL,NULL,6) || !master)return 4;
    struct {uint16_t tag,channels;uint32_t rate,bytes;uint16_t align,bits,extra;} format={1,1,8000,16000,2,16,0};
    if(make_source(engine,&source,&format,0,2.0f,(void *)(uintptr_t)1,NULL,NULL)==0 || source)return 5;
    if(make_source(engine,&source,&format,0,2.0f,NULL,NULL,NULL) || !source)return 6;
    METHOD(source,12,volume_set_fn,set_volume);
    METHOD(source,13,volume_get_fn,get_volume);
    METHOD(source,19,start_fn,start);
    METHOD(source,21,submit_fn,submit);
    METHOD(source,25,state_fn,get_state);
    METHOD(source,18,destroy_fn,destroy_source);
    METHOD(master,18,destroy_fn,destroy_master);
    float volume=0;
    if(set_volume(source,0.5f,0))return 7;
    get_volume(source,&volume);if(volume!=0.5f)return 8;
    for(unsigned i=0;i<800;i++)pcm[i]=(int16_t)((i%40)*100-2000);
    struct buffer b={.flags=0x40,.bytes=sizeof(pcm),.data=(const uint8_t *)pcm,.context=(void *)(uintptr_t)123};
    if(submit(source,&b,NULL))return 9;
    struct state s={0};
    get_state(source,&s,0);if(s.queued!=1)return 10;
    if(start_engine(engine) || start(source,0,0))return 11;
    for(unsigned i=0;i<400;i++){get_state(source,&s,0);if(!s.queued)break;Sleep(10);}
    if(s.queued || s.samples<800)return 12;
    destroy_source(source);destroy_master(master);
    if(release(engine)!=0 || !FreeLibrary(module))return 13;
    return 0;
}
int import_fixture_entry(void)
{
    int r=run("xaudio2_8.dll");if(r)return r;
    r=run("xaudio2_9.dll");return r?20+r:0;
}
