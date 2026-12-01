/* SPDX-License-Identifier: MIT */
#include "directinput_guest.h"
#include "directinput_haptic.h"
#include "sync.h"
#include "windesktop.h"
#include <SDL.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct iface {const nt_guest_proc *vt;};
struct guid {uint32_t a;uint16_t b,c;uint8_t d[8];};
static const struct guid iid={0xbf798030,0x483a,0x4da2,{0xaa,0x99,0x5d,0x64,0xed,0x36,0x97,0}};
struct object_format {const struct guid *guid;uint32_t offset,type,flags;};
struct data_format {uint32_t size,obj_size,flags,data_size,n;const struct object_format *objects;};
typedef int32_t (NT_MS_ABI *cb)(const void *,void *);
static int32_t NT_MS_ABI pick(const void *info,void *out)
{memcpy(out,(const uint8_t *)info+4,16);return 0;}
typedef int32_t (NT_MS_ABI *enum_fn)(struct iface *,uint32_t,cb,void *,uint32_t);
typedef int32_t (NT_MS_ABI *create_fn)(struct iface *,const void *,void **,void *);
typedef int32_t (NT_MS_ABI *format_fn)(struct iface *,const struct data_format *);
typedef int32_t (NT_MS_ABI *coop_fn)(struct iface *,uintptr_t,uint32_t);
typedef int32_t (NT_MS_ABI *one_fn)(struct iface *);
typedef int32_t (NT_MS_ABI *state_fn)(struct iface *,uint32_t,void *);
typedef int32_t (NT_MS_ABI *prop_fn)(struct iface *,const void *,const void *);
typedef int32_t (NT_MS_ABI *data_fn)(struct iface *,uint32_t,void *,uint32_t *,uint32_t);
typedef uint32_t (NT_MS_ABI *release_fn)(struct iface *);
#define BIND(o,i,t,n) t n;memcpy(&n,&(o)->vt[i],sizeof(n))
static void check_constant_translation(void)
{
    uint32_t axes[]={2,258};int32_t direction[]={10000,-5000},magnitude=-10000;
    struct guest_effect p={.size=sizeof(p),.flags=0x11,.duration=1000001,.gain=5000,
        .trigger=UINT32_MAX,.axes=2,.axis_ids=axes,.direction=direction,
        .bytes=4,.params=&magnitude,.delay=1001};
    SDL_HapticEffect v;
    assert(constant_parameters(&p,&v));
    assert(v.type==SDL_HAPTIC_CONSTANT&&v.constant.direction.type==SDL_HAPTIC_CARTESIAN);
    assert(v.constant.direction.dir[0]==10000&&v.constant.direction.dir[1]==-5000);
    assert(v.constant.length==1001&&v.constant.delay==2&&v.constant.level==-16383);
    p.duration=UINT32_MAX;p.gain=10000;magnitude=10000;
    assert(constant_parameters(&p,&v)&&v.constant.length==SDL_HAPTIC_INFINITY&&v.constant.level==32767);
    p.gain=10001;assert(!constant_parameters(&p,&v));p.gain=10000;
    magnitude=10001;assert(!constant_parameters(&p,&v));magnitude=10000;
    p.axes=3;assert(!constant_parameters(&p,&v));p.axes=2;
    p.trigger=0;assert(!constant_parameters(&p,&v));p.trigger=UINT32_MAX;
    p.delay=65535001;assert(!constant_parameters(&p,&v));p.delay=0;
    p.flags=0x12;assert(!constant_parameters(&p,&v));p.flags=0x11;
    axes[1]=2;assert(!constant_parameters(&p,&v));axes[1]=258;
    direction[0]=direction[1]=0;assert(!constant_parameters(&p,&v));
    assert(!constant_parameters(NULL,&v)&&!constant_parameters(&p,NULL));
    puts("PASS constant-force Win64 to SDL descriptor conversion and rejection (no physical haptic claim)");
}
int main(void)
{
    check_constant_translation();
    assert(nt_runtime_open_desktop());
    assert(SDL_InitSubSystem(SDL_INIT_JOYSTICK)==0);
    int index=SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_UNKNOWN,2,2,1);
    assert(index>=0);
    SDL_Joystick *joy=SDL_JoystickOpen(index);assert(joy);
    struct iface *root=NULL,*dev=NULL;
    assert(nt_DirectInput8Create(0,0x800,&iid,(void **)&root,NULL)==0);
    BIND(root,4,enum_fn,enumerate);BIND(root,3,create_fn,create);
    struct guid id={0};
    assert(enumerate(root,4,pick,&id,1)==0);
    assert(create(root,&id,(void **)&dev,NULL)==0);
    typedef int32_t (NT_MS_ABI *caps_fn)(struct iface *,void *);
    typedef int32_t (NT_MS_ABI *effect_fn)(struct iface *,const void *,const void *,void **,void *);
    BIND(dev,3,caps_fn,get_caps);BIND(dev,18,effect_fn,create_effect);
    uint32_t caps[11]={44};
    assert(get_caps(dev,caps)==0 && !(caps[1]&0x100u));
    const struct guid constant={0x13541c20,0x8e33,0x11d0,{0x9a,0xd0,0,0xa0,0xc9,0xa0,0x6e,0x35}};
    void *effect=(void *)(uintptr_t)1;
    assert(create_effect(dev,&constant,NULL,&effect,NULL)==(int32_t)0x80004001 && !effect);
    BIND(dev,11,format_fn,set_format);BIND(dev,13,coop_fn,coop);
    BIND(dev,7,one_fn,acquire);BIND(dev,9,state_fn,get_state);
    BIND(dev,8,one_fn,unacquire);BIND(dev,2,release_fn,release_dev);
    BIND(root,2,release_fn,release_root);
    struct object_format fields[]={{NULL,0,2,0},{NULL,4,2|(1u<<8),0},
                                   {NULL,8,4,0},{NULL,12,16,0}};
    struct data_format fmt={32,24,1,16,4,fields};
    BIND(dev,6,prop_fn,set_prop);BIND(dev,10,data_fn,get_data);
    typedef int32_t (NT_MS_ABI *notify_fn)(struct iface *,uintptr_t);
    BIND(dev,12,notify_fn,notify);
    uintptr_t event=nt_CreateEventW(NULL,0,0,NULL);
    assert(event&&notify(dev,event)==0);
    uint32_t prop[]={20,16,0,0,8};
    assert(set_prop(dev,(void *)(uintptr_t)1,prop)==0);
    assert(set_format(dev,&fmt)==0 && coop(dev,0,10)==0 && acquire(dev)==0);
    assert(SDL_JoystickSetVirtualAxis(joy,0,INT16_MIN)==0);
    assert(SDL_JoystickSetVirtualAxis(joy,1,INT16_MAX)==0);
    assert(SDL_JoystickSetVirtualButton(joy,0,1)==0);
    assert(SDL_JoystickSetVirtualHat(joy,0,SDL_HAT_RIGHTUP)==0);
    uint32_t state[4]={0};
    assert(get_state(dev,sizeof(state),state)==0 && state[0]==0 && state[1]==65535 &&
           state[2]==0x80 && state[3]==4500);
    struct {uint32_t offset,data,time,sequence;uintptr_t appdata;} events[8];
    uint32_t n=8;
    assert(get_data(dev,24,events,&n,1)==0 && n>=3);
    bool button=false,hat=false;
    for(unsigned i=0;i<n;i++){if(events[i].offset==8&&events[i].data==0x80)button=true;if(events[i].offset==12&&events[i].data==4500)hat=true;}
    assert(button&&hat);
    unsigned peeked=n;n=8;assert(get_data(dev,24,events,&n,0)==0&&n==peeked);
    n=8;assert(get_data(dev,24,events,&n,0)==0&&!n);
    assert(nt_WaitForSingleObject(event,0)==0);
    assert(nt_WaitForSingleObject(event,0)==258);
    /* Generate twelve actual virtual-device transitions into an eight-entry
     * ring. Verify retained records, legacy layout and overflow clearing. */
    for(unsigned i=0;i<12;i++){
        assert(SDL_JoystickSetVirtualButton(joy,0,i&1u)==0);
        assert(get_state(dev,sizeof(state),state)==0);
        assert(state[2]==((i&1u)?0x80u:0));
    }
    assert(nt_WaitForSingleObject(event,0)==0);
    n=8;assert(get_data(dev,24,events,&n,1)==1&&n==8);
    for(unsigned i=0;i<n;i++){
        assert(events[i].offset==8&&events[i].data==((i&1u)?0x80u:0));
        if(i)assert(events[i].sequence==events[i-1].sequence+1);
    }
    uint32_t legacy[8][4];n=8;
    assert(get_data(dev,16,legacy,&n,0)==1&&n==8);
    for(unsigned i=0;i<n;i++)assert(legacy[i][0]==8&&legacy[i][1]==events[i].data&&legacy[i][3]==events[i].sequence);
    n=8;assert(get_data(dev,24,events,&n,0)==0&&!n);
    assert(nt_WaitForSingleObject(event,0)==258);
    puts("PASS DirectInput8 retained event, buffer overflow, legacy 16-byte ABI and peek");
    assert(unacquire(dev)==0 && get_state(dev,sizeof(state),state)==(int32_t)0x8007000c);
    assert(acquire(dev)==0);
    SDL_JoystickClose(joy);assert(SDL_JoystickDetachVirtual(index)==0);
    assert(get_state(dev,sizeof(state),state)==(int32_t)0x8007001e);
    assert(release_dev(dev)==0 && release_root(root)==0);
    assert(nt_CloseHandle(event));
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK);nt_runtime_close_desktop();
    puts("PASS DirectInput8 real SDL virtual joystick axes, button, POV, acquisition and unplug");
    return 0;
}
