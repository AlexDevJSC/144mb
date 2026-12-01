/* SPDX-License-Identifier: MIT */
#include "xinput_guest.h"
#include <SDL.h>
#include <pthread.h>
#include <stdbool.h>
#include <string.h>
_Static_assert(sizeof(struct nt_xinput_pad)==12 && sizeof(struct nt_xinput_state)==16 &&
               sizeof(struct nt_xinput_caps)==20,"XInput Win64 layout");
enum { XI_OK=0,XI_BAD=87,XI_DISCONNECTED=1167,XI_UNSUPPORTED=50,XI_EMPTY=4306 };
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static bool started,enabled=true;
enum { KEY_COUNT=26, KEY_QUEUE=64 };
static struct slot {
    SDL_GameController *controller;struct nt_xinput_state last;bool sampled;
    struct nt_xinput_vibration vibration;
    uint32_t keys;uint64_t repeat[KEY_COUNT];
    struct nt_xinput_keystroke queue[KEY_QUEUE];unsigned first,count;
} slots[4];
static const struct {SDL_GameControllerButton button;uint16_t bit;} buttons[]={
    {SDL_CONTROLLER_BUTTON_DPAD_UP,1},{SDL_CONTROLLER_BUTTON_DPAD_DOWN,2},
    {SDL_CONTROLLER_BUTTON_DPAD_LEFT,4},{SDL_CONTROLLER_BUTTON_DPAD_RIGHT,8},
    {SDL_CONTROLLER_BUTTON_START,0x10},{SDL_CONTROLLER_BUTTON_BACK,0x20},
    {SDL_CONTROLLER_BUTTON_LEFTSTICK,0x40},{SDL_CONTROLLER_BUTTON_RIGHTSTICK,0x80},
    {SDL_CONTROLLER_BUTTON_LEFTSHOULDER,0x100},{SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,0x200},
    {SDL_CONTROLLER_BUTTON_A,0x1000},{SDL_CONTROLLER_BUTTON_B,0x2000},
    {SDL_CONTROLLER_BUTTON_X,0x4000},{SDL_CONTROLLER_BUTTON_Y,0x8000}};
/* SDL owns the device database, mappings and HID backend. */
static bool refresh(void)
{
    if(!started) {
        if(SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER)!=0) return false;
        started=true;
    }
    SDL_GameControllerUpdate();
    for(unsigned i=0;i<4;i++) if(slots[i].controller &&
        !SDL_GameControllerGetAttached(slots[i].controller)) {
        SDL_GameControllerClose(slots[i].controller);slots[i]=(struct slot){0};
    }
    int count=SDL_NumJoysticks();
    for(int j=0;j<count;j++) {
        unsigned free_slot=4;bool known=false;
        SDL_JoystickID id=SDL_JoystickGetDeviceInstanceID(j);
        if(id<0 || !SDL_IsGameController(j)) continue;
        for(unsigned i=0;i<4;i++) {
            if(!slots[i].controller) {if(free_slot==4) free_slot=i;}
            else if(SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(slots[i].controller))==id) known=true;
        }
        if(!known && free_slot<4) slots[free_slot].controller=SDL_GameControllerOpen(j);
    }
    return true;
}
static int16_t y_axis(int16_t value)
{return value==INT16_MIN?INT16_MAX:(int16_t)-value;}
static uint8_t trigger(SDL_GameController *c,SDL_GameControllerAxis axis)
{
    int n=SDL_GameControllerGetAxis(c,axis);
    return n<=0?0:(uint8_t)((n*255+16383)/32767);
}
static void sample(unsigned index)
{
    struct slot *s=&slots[index];SDL_GameController *c=s->controller;
    struct nt_xinput_pad pad={0};
    if(enabled) {
        for(unsigned i=0;i<sizeof(buttons)/sizeof(buttons[0]);i++)
            if(SDL_GameControllerGetButton(c,buttons[i].button)) pad.buttons|=buttons[i].bit;
        if(SDL_GameControllerGetButton(c,SDL_CONTROLLER_BUTTON_GUIDE)) pad.buttons|=0x400;
        pad.lt=trigger(c,SDL_CONTROLLER_AXIS_TRIGGERLEFT);pad.rt=trigger(c,SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        pad.lx=SDL_GameControllerGetAxis(c,SDL_CONTROLLER_AXIS_LEFTX);
        pad.ly=y_axis(SDL_GameControllerGetAxis(c,SDL_CONTROLLER_AXIS_LEFTY));
        pad.rx=SDL_GameControllerGetAxis(c,SDL_CONTROLLER_AXIS_RIGHTX);
        pad.ry=y_axis(SDL_GameControllerGetAxis(c,SDL_CONTROLLER_AXIS_RIGHTY));
    }
    if(!s->sampled || memcmp(&pad,&s->last.pad,sizeof(pad))) {s->last.packet++;s->sampled=true;}
    s->last.pad=pad;
    /* Poll-derived keystrokes: SDL remains owner of physical input.
     * Bounded FIFO, key up/down and repeat; no fabricated key on idle.
     * Standard XInput thresholds for cardinal stick directions. */
    static const uint16_t vk[KEY_COUNT]={
        0x5800,0x5801,0x5802,0x5803,0x5804,0x5805,0x5806,0x5807,
        0x5810,0x5811,0x5812,0x5813,0x5814,0x5815,0x5816,0x5817,
        0x5820,0x5821,0x5822,0x5823,0x5830,0x5831,0x5832,0x5833,
        0x5824,0x5834};
    const uint16_t bit[]={0x1000,0x2000,0x4000,0x8000,0x200,0x100,0,0,1,2,4,8,0x10,0x20,0x40,0x80};
    uint32_t keys=0;
    for(unsigned i=0;i<16;i++) if(bit[i] && (pad.buttons&bit[i])) keys|=1u<<i;
    if(pad.lt>30)keys|=1u<<6;
    if(pad.rt>30)keys|=1u<<7;
    /* Cardinal directions only; diagonal-specific VKs are not advertised. */
    if(pad.ly>7849)keys|=1u<<16;
    if(pad.ly< -7849)keys|=1u<<17;
    if(pad.lx>7849)keys|=1u<<18;
    if(pad.lx< -7849)keys|=1u<<19;
    if(pad.ry>8689)keys|=1u<<20;
    if(pad.ry< -8689)keys|=1u<<21;
    if(pad.rx>8689)keys|=1u<<22;
    if(pad.rx< -8689)keys|=1u<<23;
    uint64_t now=SDL_GetTicks64();
    for(unsigned i=0;i<24;i++) {
        const uint32_t mask=1u<<i;uint16_t flags=0;
        if((keys^s->keys)&mask) {
            flags=keys&mask?1:2;s->repeat[i]=now+500;
        } else if((keys&mask) && now>=s->repeat[i]) {
            flags=1|4;s->repeat[i]=now+100;
        }
        if(flags && s->count<KEY_QUEUE) {
            unsigned tail=(s->first+s->count)%KEY_QUEUE;
            s->queue[tail]=(struct nt_xinput_keystroke){.key=vk[i],.flags=flags,.user=(uint8_t)index};
            ++s->count;
        }
    }
    s->keys=keys;
}
static uint32_t get_state(uint32_t index,struct nt_xinput_state *out,bool extended)
{
    if(index>=4 || !out) return XI_BAD;
    pthread_mutex_lock(&lock);
    if(!refresh() || !slots[index].controller) {pthread_mutex_unlock(&lock);return XI_DISCONNECTED;}
    sample(index);*out=slots[index].last;
    if(!extended) out->pad.buttons&=~0x400u;
    pthread_mutex_unlock(&lock);return XI_OK;
}
uint32_t NT_MS_ABI nt_XInputGetState(uint32_t index,struct nt_xinput_state *out)
{return get_state(index,out,false);}
uint32_t NT_MS_ABI nt_XInputGetStateEx(uint32_t index,struct nt_xinput_state *out)
{return get_state(index,out,true);}
uint32_t NT_MS_ABI nt_XInputGetBatteryInformation(uint32_t index,uint8_t type,struct nt_xinput_battery *out)
{
    if(index>=4 || !out || type>1) return XI_BAD;
    pthread_mutex_lock(&lock);
    if(!refresh() || !slots[index].controller){pthread_mutex_unlock(&lock);return XI_DISCONNECTED;}
    if(type==1) *out=(struct nt_xinput_battery){0,0}; /* no headset endpoint */
    else {
        SDL_JoystickPowerLevel power=SDL_JoystickCurrentPowerLevel(SDL_GameControllerGetJoystick(slots[index].controller));
        struct nt_xinput_battery result={255,0}; /* chemistry unknown */
        if(power==SDL_JOYSTICK_POWER_WIRED)result=(struct nt_xinput_battery){1,3};
        else if(power>=SDL_JOYSTICK_POWER_EMPTY && power<=SDL_JOYSTICK_POWER_FULL)
            result.level=(uint8_t)power;
        *out=result;
    }
    pthread_mutex_unlock(&lock);return XI_OK;
}
uint32_t NT_MS_ABI nt_XInputGetKeystroke(uint32_t index,uint32_t reserved,struct nt_xinput_keystroke *out)
{
    if((index>=4 && index!=255) || reserved || !out) return XI_BAD;
    pthread_mutex_lock(&lock);uint32_t result=XI_DISCONNECTED;
    if(refresh()) for(unsigned i=0;i<4;i++) if((index==255 || i==index) && slots[i].controller) {
        sample(i);struct slot *s=&slots[i];result=XI_EMPTY;
        if(s->count){*out=s->queue[s->first];s->first=(s->first+1)%KEY_QUEUE;--s->count;result=XI_OK;break;}
    }
    pthread_mutex_unlock(&lock);return result;
}
uint32_t NT_MS_ABI nt_XInputSetState(uint32_t index,const struct nt_xinput_vibration *v)
{
    if(index>=4 || !v) return XI_BAD;
    pthread_mutex_lock(&lock);uint32_t result=XI_DISCONNECTED;
    if(refresh() && slots[index].controller) {
        slots[index].vibration=*v;
        if(!enabled) result=XI_OK;
        else result=SDL_GameControllerRumble(slots[index].controller,v->left,v->right,
            (v->left||v->right)?UINT32_MAX:0)==0?XI_OK:XI_UNSUPPORTED;
    }
    pthread_mutex_unlock(&lock);return result;
}
uint32_t NT_MS_ABI nt_XInputGetCapabilities(uint32_t index,uint32_t flags,struct nt_xinput_caps *out)
{
    if(index>=4 || !out || (flags&~1u)) return XI_BAD;
    pthread_mutex_lock(&lock);
    if(!refresh() || !slots[index].controller) {pthread_mutex_unlock(&lock);return XI_DISCONNECTED;}
    SDL_GameController *c=slots[index].controller;
    struct nt_xinput_caps caps={.type=1,.subtype=1};
    for(unsigned i=0;i<sizeof(buttons)/sizeof(buttons[0]);i++)
        if(SDL_GameControllerHasButton(c,buttons[i].button)) caps.pad.buttons|=buttons[i].bit;
    if(SDL_GameControllerHasAxis(c,SDL_CONTROLLER_AXIS_TRIGGERLEFT)) caps.pad.lt=255;
    if(SDL_GameControllerHasAxis(c,SDL_CONTROLLER_AXIS_TRIGGERRIGHT)) caps.pad.rt=255;
    if(SDL_GameControllerHasAxis(c,SDL_CONTROLLER_AXIS_LEFTX)) caps.pad.lx=INT16_MAX;
    if(SDL_GameControllerHasAxis(c,SDL_CONTROLLER_AXIS_LEFTY)) caps.pad.ly=INT16_MAX;
    if(SDL_GameControllerHasAxis(c,SDL_CONTROLLER_AXIS_RIGHTX)) caps.pad.rx=INT16_MAX;
    if(SDL_GameControllerHasAxis(c,SDL_CONTROLLER_AXIS_RIGHTY)) caps.pad.ry=INT16_MAX;
#if SDL_VERSION_ATLEAST(2,0,18)
    if(SDL_GameControllerHasRumble(c)) {caps.flags|=1;caps.vibration.left=caps.vibration.right=UINT16_MAX;}
#endif
    *out=caps;pthread_mutex_unlock(&lock);return XI_OK;
}
void NT_MS_ABI nt_XInputEnable(int32_t on)
{
    pthread_mutex_lock(&lock);enabled=on!=0;
    for(unsigned i=0;i<4;i++) if(slots[i].controller) {
        const struct nt_xinput_vibration v=enabled?slots[i].vibration:(struct nt_xinput_vibration){0};
        (void)SDL_GameControllerRumble(slots[i].controller,v.left,v.right,(v.left||v.right)?UINT32_MAX:0);
        sample(i);
    }
    pthread_mutex_unlock(&lock);
}
void nt_runtime_close_xinput(void)
{
    pthread_mutex_lock(&lock);
    for(unsigned i=0;i<4;i++) if(slots[i].controller) {
        (void)SDL_GameControllerRumble(slots[i].controller,0,0,0);
        SDL_GameControllerClose(slots[i].controller);
    }
    memset(slots,0,sizeof(slots));enabled=true;
    if(started) {SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);started=false;}
    pthread_mutex_unlock(&lock);
}
