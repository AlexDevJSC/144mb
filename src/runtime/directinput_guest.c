/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "directinput_guest.h"
#include "winbase.h"
#include "sync.h"
#include "windesktop.h"
#include <SDL.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>

/* DirectInput8 A/W object layout and data format contracts from Wine
 * include/dinput.h and dlls/dinput/data_formats.c. SDL remains the input
 * provider. All operations are confined to the existing desktop owner
 * thread; no second event pump and no global keyboard hooks. */
typedef int32_t hr;
#define H(x) ((hr)UINT32_C(x))
#define BAD H(0x80070057)
#define NOMEM H(0x8007000e)
#define UNSUP H(0x80004001)
#define NOIF H(0x80004002)
#define NOTACQUIRED H(0x8007000c)
#define INPUTLOST H(0x8007001e)
#define ACQUIRED H(0x800700aa)
#define NOACCESS H(0x80070005)
#define METHOD(x) ((nt_guest_proc)(x))
enum { KEYBOARD=1,MOUSE=2,JOYSTICK=3,MAX_FIELDS=512,MAX_DEVICES=32,MAX_JOYS=16 };
struct guid {uint32_t a;uint16_t b,c;uint8_t d[8];};
#define GUID(a,b,c) {a,b,c,{0xbf,0xc7,0x44,0x45,0x53,0x54,0,0}}
static const struct guid syskey=GUID(0x6f1d2b61,0xd5a0,0x11cf),sysmouse=GUID(0x6f1d2b60,0xd5a0,0x11cf);
static const struct guid axis_guids[]={GUID(0xa36d02e0,0xc9f3,0x11cf),GUID(0xa36d02e1,0xc9f3,0x11cf),
    GUID(0xa36d02e2,0xc9f3,0x11cf),GUID(0xa36d02f4,0xc9f3,0x11cf),GUID(0xa36d02f5,0xc9f3,0x11cf),
    GUID(0xa36d02e3,0xc9f3,0x11cf),GUID(0xa36d02e4,0xc9f3,0x11cf),GUID(0xa36d02e4,0xc9f3,0x11cf)};
static const struct guid key_guid=GUID(0x55728220,0xd33c,0x11cf),button_guid=GUID(0xa36d02f0,0xc9f3,0x11cf),pov_guid=GUID(0xa36d02f2,0xc9f3,0x11cf);
static const struct guid iid8[2]={{0xbf798030,0x483a,0x4da2,{0xaa,0x99,0x5d,0x64,0xed,0x36,0x97,0}},
    {0xbf798031,0x483a,0x4da2,{0xaa,0x99,0x5d,0x64,0xed,0x36,0x97,0}}};
static const struct guid iiddev[2]={{0x54d41080,0xdc15,0x4833,{0xa4,0x1b,0x74,0x8f,0x73,0xa3,0x81,0x79}},
    {0x54d41081,0xdc15,0x4833,{0xa4,0x1b,0x74,0x8f,0x73,0xa3,0x81,0x79}}};
static const struct guid unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static bool same(const void *a,const void *b){return a&&b&&!memcmp(a,b,16);}
struct object {const nt_guest_proc *vt;unsigned refs,kind,wide;};
struct field {uint32_t offset,type;uint16_t index;uint8_t bytes,present;};
struct buffered_event {uint32_t offset,data,timestamp,sequence;uintptr_t appdata;};
_Static_assert(sizeof(struct buffered_event)==24,"DIDEVICEOBJECTDATA");
struct dev {struct object o;struct guid id;SDL_Joystick *joy;unsigned axes,buttons,povs;
    uintptr_t hwnd;uint32_t coop,size,n;bool acquired;uint64_t last[3];
    int32_t min,max;struct field fields[MAX_FIELDS];
    struct buffered_event *queue;uint32_t capacity,first,count,sequence;
    bool overflow;uint32_t sampled[MAX_FIELDS];struct nt_host_event *event;
    SDL_Haptic *haptic;struct ff_effect *effects;};
struct object_format {const struct guid *guid;uint32_t offset,type,flags;};
struct data_format {uint32_t size,obj_size,flags,data_size,n;const struct object_format *objects;};
_Static_assert(sizeof(struct data_format)==32 && sizeof(struct object_format)==24,"DirectInput Win64 format layout");
static const nt_guest_proc root_vt[11],dev_vt[32];
static struct dev *devices[MAX_DEVICES];
static bool joystick_started,haptic_started;
struct ff_effect;
static void ff_stop_device(struct dev *d);
static void ff_close_device(struct dev *d);
static uint8_t keys[256],mouse[8];
static uint64_t motion[3];
/* SDL HID scancodes -> Windows DIK (set-1 with extended bit).
 * Deliberately explicit: SDL scancode numbers are NOT DIK values. */
static const uint8_t scanmap[SDL_NUM_SCANCODES]={
    [SDL_SCANCODE_ESCAPE]=1,[SDL_SCANCODE_1]=2,[SDL_SCANCODE_2]=3,[SDL_SCANCODE_3]=4,[SDL_SCANCODE_4]=5,
    [SDL_SCANCODE_5]=6,[SDL_SCANCODE_6]=7,[SDL_SCANCODE_7]=8,[SDL_SCANCODE_8]=9,[SDL_SCANCODE_9]=10,[SDL_SCANCODE_0]=11,
    [SDL_SCANCODE_MINUS]=12,[SDL_SCANCODE_EQUALS]=13,[SDL_SCANCODE_BACKSPACE]=14,[SDL_SCANCODE_TAB]=15,
    [SDL_SCANCODE_Q]=16,[SDL_SCANCODE_W]=17,[SDL_SCANCODE_E]=18,[SDL_SCANCODE_R]=19,[SDL_SCANCODE_T]=20,[SDL_SCANCODE_Y]=21,
    [SDL_SCANCODE_U]=22,[SDL_SCANCODE_I]=23,[SDL_SCANCODE_O]=24,[SDL_SCANCODE_P]=25,[SDL_SCANCODE_LEFTBRACKET]=26,
    [SDL_SCANCODE_RIGHTBRACKET]=27,[SDL_SCANCODE_RETURN]=28,[SDL_SCANCODE_LCTRL]=29,[SDL_SCANCODE_A]=30,
    [SDL_SCANCODE_S]=31,[SDL_SCANCODE_D]=32,[SDL_SCANCODE_F]=33,[SDL_SCANCODE_G]=34,[SDL_SCANCODE_H]=35,
    [SDL_SCANCODE_J]=36,[SDL_SCANCODE_K]=37,[SDL_SCANCODE_L]=38,[SDL_SCANCODE_SEMICOLON]=39,[SDL_SCANCODE_APOSTROPHE]=40,
    [SDL_SCANCODE_GRAVE]=41,[SDL_SCANCODE_LSHIFT]=42,[SDL_SCANCODE_BACKSLASH]=43,[SDL_SCANCODE_Z]=44,
    [SDL_SCANCODE_X]=45,[SDL_SCANCODE_C]=46,[SDL_SCANCODE_V]=47,[SDL_SCANCODE_B]=48,[SDL_SCANCODE_N]=49,[SDL_SCANCODE_M]=50,
    [SDL_SCANCODE_COMMA]=51,[SDL_SCANCODE_PERIOD]=52,[SDL_SCANCODE_SLASH]=53,[SDL_SCANCODE_RSHIFT]=54,[SDL_SCANCODE_KP_MULTIPLY]=55,
    [SDL_SCANCODE_LALT]=56,[SDL_SCANCODE_SPACE]=57,[SDL_SCANCODE_CAPSLOCK]=58,[SDL_SCANCODE_F1]=59,[SDL_SCANCODE_F2]=60,
    [SDL_SCANCODE_F3]=61,[SDL_SCANCODE_F4]=62,[SDL_SCANCODE_F5]=63,[SDL_SCANCODE_F6]=64,[SDL_SCANCODE_F7]=65,
    [SDL_SCANCODE_F8]=66,[SDL_SCANCODE_F9]=67,[SDL_SCANCODE_F10]=68,[SDL_SCANCODE_NUMLOCKCLEAR]=69,[SDL_SCANCODE_SCROLLLOCK]=70,
    [SDL_SCANCODE_KP_7]=71,[SDL_SCANCODE_KP_8]=72,[SDL_SCANCODE_KP_9]=73,[SDL_SCANCODE_KP_MINUS]=74,[SDL_SCANCODE_KP_4]=75,
    [SDL_SCANCODE_KP_5]=76,[SDL_SCANCODE_KP_6]=77,[SDL_SCANCODE_KP_PLUS]=78,[SDL_SCANCODE_KP_1]=79,[SDL_SCANCODE_KP_2]=80,
    [SDL_SCANCODE_KP_3]=81,[SDL_SCANCODE_KP_0]=82,[SDL_SCANCODE_KP_PERIOD]=83,[SDL_SCANCODE_NONUSBACKSLASH]=86,
    [SDL_SCANCODE_F11]=87,[SDL_SCANCODE_F12]=88,[SDL_SCANCODE_F13]=100,[SDL_SCANCODE_F14]=101,[SDL_SCANCODE_F15]=102,
    [SDL_SCANCODE_KP_ENTER]=0x9c,[SDL_SCANCODE_RCTRL]=0x9d,[SDL_SCANCODE_KP_DIVIDE]=0xb5,[SDL_SCANCODE_PRINTSCREEN]=0xb7,
    [SDL_SCANCODE_RALT]=0xb8,[SDL_SCANCODE_PAUSE]=0xc5,[SDL_SCANCODE_HOME]=0xc7,[SDL_SCANCODE_UP]=0xc8,[SDL_SCANCODE_PAGEUP]=0xc9,
    [SDL_SCANCODE_LEFT]=0xcb,[SDL_SCANCODE_RIGHT]=0xcd,[SDL_SCANCODE_END]=0xcf,[SDL_SCANCODE_DOWN]=0xd0,
    [SDL_SCANCODE_PAGEDOWN]=0xd1,[SDL_SCANCODE_INSERT]=0xd2,[SDL_SCANCODE_DELETE]=0xd3,[SDL_SCANCODE_LGUI]=0xdb,
    [SDL_SCANCODE_RGUI]=0xdc,[SDL_SCANCODE_APPLICATION]=0xdd
};
static void push_event(struct dev *d,unsigned field,uint32_t value)
{
    if(!d->acquired || !d->capacity)return;
    if(d->count==d->capacity){
        d->first=(d->first+1)%d->capacity;--d->count;d->overflow=true;
    }
    unsigned tail=(d->first+d->count)%d->capacity;
    d->queue[tail]=(struct buffered_event){d->fields[field].offset,value,SDL_GetTicks(),++d->sequence,0};
    ++d->count;
    nt_runtime_signal_local_event(d->event);
}
static void input_change(unsigned kind,unsigned type,unsigned index,uint32_t value)
{
    for(unsigned i=0;i<MAX_DEVICES;i++){
        struct dev *d=devices[i];
        if(!d||!d->acquired||d->o.kind!=kind)continue;
        for(unsigned j=0;j<d->n;j++)if(d->fields[j].present&&d->fields[j].type==type&&d->fields[j].index==index)
            push_event(d,j,value);
    }
}
unsigned nt_runtime_input_scan(unsigned scan)
{return scan<sizeof(scanmap)?scanmap[scan]:0;}
void nt_runtime_dinput_key(unsigned scan,bool down)
{
    if(scan<sizeof(scanmap)&&scanmap[scan]){
        unsigned key=scanmap[scan];uint8_t value=down?0x80:0;
        if(keys[key]!=value){keys[key]=value;input_change(KEYBOARD,2,key,value);}
    }
}
void nt_runtime_dinput_motion(int32_t x,int32_t y,int32_t z)
{int32_t delta[]={x,y,z};for(unsigned i=0;i<3;i++)if(delta[i]){motion[i]+=(uint64_t)(int64_t)delta[i];input_change(MOUSE,1,i,(uint32_t)delta[i]);}}
void nt_runtime_dinput_button(unsigned b,bool down)
{
    unsigned index=b==SDL_BUTTON_LEFT?0:b==SDL_BUTTON_RIGHT?1:b==SDL_BUTTON_MIDDLE?2:b==SDL_BUTTON_X1?3:b==SDL_BUTTON_X2?4:8;
    if(index<8 && mouse[index]!=(down?0x80:0)){mouse[index]=down?0x80:0;input_change(MOUSE,2,index,mouse[index]);}
}
void nt_runtime_dinput_clear(void)
{
    memset(keys,0,sizeof(keys));memset(mouse,0,sizeof(mouse));
    for(unsigned i=0;i<MAX_DEVICES;i++)if(devices[i]&&(devices[i]->coop&4)){ff_stop_device(devices[i]);devices[i]->acquired=false;}
}
static bool init_joystick(void)
{if(!joystick_started){if(SDL_InitSubSystem(SDL_INIT_JOYSTICK))return false;joystick_started=true;}return true;}
static struct guid joy_id(SDL_JoystickID id)
{return (struct guid){(uint32_t)id,0x4e54,0x4449,{0x8a,0x44,0x53,0x44,0x4c,0x4a,0x4f,0x59}};}
static int joy_index(const void *guid)
{
    if(!init_joystick())return -1;
    int n=SDL_NumJoysticks();
    for(int i=0;i<n&&i<MAX_JOYS;i++){struct guid id=joy_id(SDL_JoystickGetDeviceInstanceID(i));if(same(guid,&id))return i;}
    return -1;
}
static uint32_t NT_MS_ABI addref(struct object *o)
{return ++o->refs;}
static void drop_device(struct dev *d)
{
    for(unsigned i=0;i<MAX_DEVICES;i++)if(devices[i]==d)devices[i]=NULL;
    ff_close_device(d);
    if(d->joy)SDL_JoystickClose(d->joy);
    nt_runtime_release_local_event(d->event);free(d->queue);
    free(d);
}
static uint32_t NT_MS_ABI release(struct object *o)
{unsigned n=--o->refs;if(!n){if(o->kind)drop_device((struct dev *)o);else free(o);}return n;}
static hr NT_MS_ABI query(struct object *o,const void *iid,void **out)
{
    if(!out)return BAD;
    *out=NULL;if(!same(iid,&unknown)&&!same(iid,o->kind?&iiddev[o->wide]:&iid8[o->wide]))return NOIF;
    addref(o);*out=o;return 0;
}
int32_t NT_MS_ABI nt_DirectInput8Create(uintptr_t instance,uint32_t version,const void *iid,void **out,void *outer)
{
    (void)instance;
    if(!out)return BAD;
    *out=NULL;
    if(outer)return H(0x80040110);
    if(version!=0x800||!nt_runtime_desktop_active())return BAD;
    unsigned wide=same(iid,&iid8[1]);if(!wide&&!same(iid,&iid8[0]))return NOIF;
    struct object *o=calloc(1,sizeof(*o));if(!o)return NOMEM;
    *o=(struct object){root_vt,1,0,wide};*out=o;return 0;
}
static hr NT_MS_ABI create_device(struct object *o,const void *guid,void **out,void *outer)
{
    if(!out)return BAD;
    *out=NULL;if(outer||!guid||!nt_runtime_desktop_active())return BAD;
    unsigned kind=same(guid,&syskey)?KEYBOARD:same(guid,&sysmouse)?MOUSE:JOYSTICK;
    int j=kind==JOYSTICK?joy_index(guid):-1;
    if(kind==JOYSTICK&&j<0)return H(0x80040154);
    unsigned slot=0;while(slot<MAX_DEVICES&&devices[slot])++slot;
    if(slot==MAX_DEVICES)return NOMEM;
    struct dev *d=calloc(1,sizeof(*d));if(!d)return NOMEM;
    d->o=(struct object){dev_vt,1,kind,o->wide};memcpy(&d->id,guid,16);d->min=0;d->max=65535;
    if(kind==KEYBOARD)d->buttons=256;
    else if(kind==MOUSE){d->axes=3;d->buttons=5;}
    else {
        d->joy=SDL_JoystickOpen(j);if(!d->joy){free(d);return H(0x80040154);}
        int a=SDL_JoystickNumAxes(d->joy),b=SDL_JoystickNumButtons(d->joy),p=SDL_JoystickNumHats(d->joy);
        d->axes=a<0?0:a>8?8:(unsigned)a;d->buttons=b<0?0:b>128?128:(unsigned)b;d->povs=p<0?0:p>4?4:(unsigned)p;
        if(!haptic_started && SDL_InitSubSystem(SDL_INIT_HAPTIC)==0)haptic_started=true;
        if(haptic_started && SDL_JoystickIsHaptic(d->joy)>0){
            d->haptic=SDL_HapticOpenFromJoystick(d->joy);
            if(d->haptic && !(SDL_HapticQuery(d->haptic)&SDL_HAPTIC_CONSTANT)){SDL_HapticClose(d->haptic);d->haptic=NULL;}
        }
    }
    devices[slot]=d;*out=d;return 0;
}
static uint32_t dtype(unsigned kind){return 0x11+ (kind==KEYBOARD?2:kind==MOUSE?1:3);}
static void text_field(uint8_t *p,bool wide,const char *s)
{
    /* SDL device names can contain UTF-8. Use the existing Win32 converter
     * for wide names; ASCII fallback is bounded for ANSI. */
    if(wide){uint16_t w[260]={0};nt_MultiByteToWideChar(65001,0,s,-1,w,260);memcpy(p,w,sizeof(w));}
    else {size_t n=strnlen(s,259);memcpy(p,s,n);}
}
static const char *devname(unsigned kind,SDL_Joystick *joy)
{
    if(kind==KEYBOARD)return "System Keyboard";
    if(kind==MOUSE)return "System Mouse";
    const char *name=joy?SDL_JoystickName(joy):NULL;return name?name:"SDL Joystick";
}
static unsigned instance_size(bool wide){return wide?1100:580;}
static void fill_instance(void *out,bool wide,unsigned kind,const struct guid *id,const char *name,unsigned size)
{
    uint8_t *p=out;memset(p,0,size);uint32_t n=size,type=dtype(kind);
    memcpy(p,&n,4);memcpy(p+4,id,16);memcpy(p+20,id,16);memcpy(p+36,&type,4);
    text_field(p+40,wide,name);text_field(p+40+(wide?520:260),wide,name);
}
typedef int32_t (NT_MS_ABI *enum_cb)(const void *,void *);
static bool type_matches(unsigned type,unsigned kind)
{return type==0||type==dtype(kind)||(type==2&&kind==MOUSE)||(type==3&&kind==KEYBOARD)||(type==4&&kind==JOYSTICK);}
static hr NT_MS_ABI enumerate(struct object *o,uint32_t type,enum_cb cb,void *context,uint32_t flags)
{
    if(!cb||(flags&~1u)||!nt_runtime_desktop_active())return BAD;
    uint8_t data[1100];
    for(unsigned kind=KEYBOARD;kind<=MOUSE;kind++)if(type_matches(type,kind)){
        fill_instance(data,o->wide,kind,kind==KEYBOARD?&syskey:&sysmouse,devname(kind,NULL),instance_size(o->wide));
        if(!cb(data,context))return 0;
    }
    if(type_matches(type,JOYSTICK)&&init_joystick()){
        int n=SDL_NumJoysticks();
        for(int i=0;i<n&&i<MAX_JOYS;i++){
            SDL_JoystickID jid=SDL_JoystickGetDeviceInstanceID(i);if(jid<0)continue;
            struct guid id=joy_id(jid);const char *name=SDL_JoystickNameForIndex(i);
            fill_instance(data,o->wide,JOYSTICK,&id,name?name:"SDL Joystick",instance_size(o->wide));
            if(!cb(data,context))break;
        }
    }
    return 0;
}
static hr NT_MS_ABI status(struct object *o,const void *guid)
{(void)o;return same(guid,&syskey)||same(guid,&sysmouse)||joy_index(guid)>=0?0:H(0x80040154);}
static hr NT_MS_ABI panel(struct object *o,uintptr_t hwnd,uint32_t flags){(void)o;(void)hwnd;(void)flags;return UNSUP;}
static hr NT_MS_ABI root_init(struct object *o,uintptr_t h,uint32_t v){(void)o;(void)h;return v==0x800?0:BAD;}
static hr NT_MS_ABI find_device(struct object *o,const void *g,const void *name,void *out){(void)o;(void)g;(void)name;(void)out;return UNSUP;}
static hr NT_MS_ABI semantics(struct object *o,const void *n,void *a,void *b,void *c,uint32_t f){(void)o;(void)n;(void)a;(void)b;(void)c;(void)f;return UNSUP;}
static hr NT_MS_ABI configure(struct object *o,void *a,void *b,uint32_t f,void *c){(void)o;(void)a;(void)b;(void)c;(void)f;return UNSUP;}
static hr NT_MS_ABI caps(struct dev *d,uint32_t *p)
{
    if(!p||(p[0]!=24&&p[0]!=44))return BAD;
    uint32_t size=p[0];memset(p,0,size);
    p[0]=size;p[1]=1|(d->haptic?0x100u:0);p[2]=dtype(d->o.kind);p[3]=d->axes;p[4]=d->buttons;p[5]=d->povs;return 0;
}
static bool supported_key(unsigned k)
{for(unsigned i=0;i<sizeof(scanmap);i++)if(scanmap[i]&&scanmap[i]==k)return true;return false;}
static const struct guid *field_guid(struct dev *d,unsigned type,unsigned i)
{
    if(type==1)return &axis_guids[i];
    if(type==2)return d->o.kind==KEYBOARD?&key_guid:&button_guid;
    return &pov_guid;
}
static unsigned field_count(struct dev *d,unsigned type)
{return type==1?d->axes:type==2?d->buttons:d->povs;}
static bool valid_field(struct dev *d,unsigned type,unsigned i)
{return i<field_count(d,type)&&(d->o.kind!=KEYBOARD||supported_key(i));}
static uint32_t field_type(struct dev *d,unsigned type,unsigned i)
{return (i<<8)|(type==1?(d->o.kind==MOUSE?1:2):type==2?4:16);}
static void object_info(struct dev *d,void *out,unsigned type,unsigned index,unsigned offset,uint32_t size)
{
    uint8_t *p=out;memset(p,0,size);uint32_t t=field_type(d,type,index);
    memcpy(p,&size,4);memcpy(p+4,field_guid(d,type,index),16);memcpy(p+20,&offset,4);memcpy(p+24,&t,4);
    char name[64];snprintf(name,sizeof(name),"%s %u",type==1?"Axis":type==2?(d->o.kind==KEYBOARD?"Key":"Button"):"POV",index);
    text_field(p+32,d->o.wide,name);
}
static unsigned object_size(bool wide){return wide?576:316;}
static hr NT_MS_ABI enum_objects(struct dev *d,enum_cb cb,void *context,uint32_t flags)
{
    if(!cb||!nt_runtime_desktop_active())return BAD;
    uint8_t data[576];
    for(unsigned type=1;type<=3;type++)for(unsigned i=0;i<field_count(d,type);i++){
        if(!valid_field(d,type,i)||(flags&&!(flags&field_type(d,type,i)&0xff)))continue;
        unsigned offset=type==1?i*4:type==2?i:0;
        for(unsigned j=0;j<d->n;j++)if(d->fields[j].present&&d->fields[j].type==type&&d->fields[j].index==i)offset=d->fields[j].offset;
        object_info(d,data,type,i,offset,object_size(d->o.wide));
        if(!cb(data,context))return 0;
    }
    return 0;
}
struct prop {uint32_t size,header,obj,how;};
static hr NT_MS_ABI property_get(struct dev *d,const void *id,struct prop *p)
{
    if(!p||p->header!=16||p->how!=0)return BAD;
    if((uintptr_t)id==1&&p->size==20){memcpy((uint8_t *)p+16,&d->capacity,4);return 0;}
    if((uintptr_t)id==4&&p->size==24&&d->o.kind==JOYSTICK){memcpy((uint8_t *)p+16,&d->min,4);memcpy((uint8_t *)p+20,&d->max,4);return 0;}
    return UNSUP;
}
static hr NT_MS_ABI property_set(struct dev *d,const void *id,const struct prop *p)
{
    if(!p||p->header!=16||p->how!=0)return BAD;
    if(d->acquired)return ACQUIRED;
    if((uintptr_t)id==1&&p->size==20){
        uint32_t n;memcpy(&n,(const uint8_t *)p+16,4);if(n>4096)return BAD;
        struct buffered_event *q=n?calloc(n,sizeof(*q)):NULL;
        if(n&&!q)return NOMEM;
        free(d->queue);d->queue=q;d->capacity=n;d->first=d->count=0;d->overflow=false;return 0;
    }
    if((uintptr_t)id==4&&p->size==24&&d->o.kind==JOYSTICK){
        int32_t min,max;memcpy(&min,(const uint8_t *)p+16,4);memcpy(&max,(const uint8_t *)p+20,4);
        if(min>=max)return BAD;
        d->min=min;d->max=max;return 0;
    }
    return UNSUP;
}
static hr NT_MS_ABI data_format(struct dev *d,const struct data_format *fmt)
{
    if(d->acquired)return ACQUIRED;
    if(!fmt||fmt->size!=32||fmt->obj_size!=24||!fmt->data_size||fmt->data_size>4096||
       fmt->n>MAX_FIELDS||(fmt->n&&!fmt->objects)||fmt->flags!=(d->o.kind==JOYSTICK?1u:2u))return BAD;
    struct field fields[MAX_FIELDS]={0};bool used[4][256]={{0}};bool occupied[4096]={0};
    for(unsigned i=0;i<fmt->n;i++){
        const struct object_format *o=&fmt->objects[i];unsigned t=o->type&0xff;
        unsigned type=(t&3)?1:(t&12)?2:(t&16)?3:0;
        if(!type)return BAD;
        uint8_t bytes=type==2?1:4;
        if(o->offset>fmt->data_size||bytes>fmt->data_size-o->offset)return BAD;
        for(unsigned b=0;b<bytes;b++)if(occupied[o->offset+b])return BAD;else occupied[o->offset+b]=true;
        unsigned index=(o->type>>8)&0xffff;
        bool any=index==0xffff;
        bool present=false;
        for(unsigned j=0;j<field_count(d,type);j++){
            if(!any&&index!=j)continue;
            if(used[type][j]||!valid_field(d,type,j))continue;
            if(o->guid&&!same(o->guid,field_guid(d,type,j)))continue;
            if(o->flags&&o->flags!=0x100u)continue;
            index=j;present=true;break;
        }
        if(!present&&!(o->type&0x80000000u))return BAD;
        if(present)used[type][index]=true;
        fields[i]=(struct field){o->offset,type,present?(uint16_t)index:0,bytes,present};
    }
    memcpy(d->fields,fields,fmt->n*sizeof(fields[0]));d->n=fmt->n;d->size=fmt->data_size;return 0;
}
static hr NT_MS_ABI cooperative(struct dev *d,uintptr_t hwnd,uint32_t flags)
{
    if(d->acquired)return ACQUIRED;
    /* Never acquire global keyboard/mouse or exclusive compositor rights. */
    if(flags!=6 && !(flags==10&&d->o.kind==JOYSTICK) && !(flags==5&&d->haptic))return UNSUP;
    if((flags&4)&&!nt_runtime_window_id(hwnd))return BAD;
    d->hwnd=hwnd;d->coop=flags;return 0;
}
static bool ready(struct dev *d)
{
    if(!nt_runtime_desktop_active())return false;
    if(d->o.kind==JOYSTICK&&!SDL_JoystickGetAttached(d->joy))return false;
    return !(d->coop&4)||nt_GetForegroundWindow()==d->hwnd;
}
static uint32_t joystick_value(struct dev *d,const struct field *f);
static hr NT_MS_ABI acquire(struct dev *d)
{
    if(!d->size||!d->coop)return H(0x80070015);
    if(d->acquired)return 1;
    nt_runtime_dinput_pump();
    if(!ready(d))return NOACCESS;
    if(d->joy)for(unsigned i=0;i<MAX_DEVICES;i++){
        struct dev *other=devices[i];
        if(other&&other!=d&&other->joy&&other->acquired&&
           SDL_JoystickInstanceID(other->joy)==SDL_JoystickInstanceID(d->joy)&&((other->coop|d->coop)&1u))return NOACCESS;
    }
    memcpy(d->last,motion,sizeof(motion));d->first=d->count=0;d->overflow=false;
    if(d->joy){SDL_JoystickUpdate();for(unsigned i=0;i<d->n;i++)if(d->fields[i].present)d->sampled[i]=joystick_value(d,&d->fields[i]);}
    d->acquired=true;return 0;
}
static hr NT_MS_ABI unacquire(struct dev *d)
{bool was=d->acquired;ff_stop_device(d);d->acquired=false;return was?0:1;}
static hr NT_MS_ABI poll(struct dev *d)
{
    nt_runtime_dinput_pump();
    if(!d->acquired)return NOTACQUIRED;
    if(!ready(d)){ff_stop_device(d);d->acquired=false;return INPUTLOST;}
    if(d->joy){SDL_JoystickUpdate();for(unsigned i=0;i<d->n;i++)if(d->fields[i].present){
        uint32_t value=joystick_value(d,&d->fields[i]);
        if(value!=d->sampled[i]){d->sampled[i]=value;push_event(d,i,value);}
    }}
    return 0;
}
static uint32_t hat_angle(uint8_t h)
{
    switch(h){case SDL_HAT_UP:return 0;case SDL_HAT_RIGHTUP:return 4500;case SDL_HAT_RIGHT:return 9000;
    case SDL_HAT_RIGHTDOWN:return 13500;case SDL_HAT_DOWN:return 18000;case SDL_HAT_LEFTDOWN:return 22500;
    case SDL_HAT_LEFT:return 27000;case SDL_HAT_LEFTUP:return 31500;default:return UINT32_MAX;}
}
static uint32_t joystick_value(struct dev *d,const struct field *f)
{
    if(f->type==1){
        int64_t raw=(int64_t)SDL_JoystickGetAxis(d->joy,f->index)+32768;
        return (uint32_t)(d->min+raw*((int64_t)d->max-d->min)/65535);
    }
    if(f->type==2)return SDL_JoystickGetButton(d->joy,f->index)?0x80:0;
    return hat_angle(SDL_JoystickGetHat(d->joy,f->index));
}
static hr NT_MS_ABI state(struct dev *d,uint32_t size,void *out)
{
    if(!out||size!=d->size)return BAD;
    hr r=poll(d);if(r)return r;
    memset(out,0,size);
    for(unsigned i=0;i<d->n;i++){
        struct field *f=&d->fields[i];uint32_t value=f->type==3?UINT32_MAX:0;
        if(f->present){
            if(d->o.kind==KEYBOARD)value=keys[f->index];
            else if(d->o.kind==MOUSE){
                if(f->type==1)value=(uint32_t)(motion[f->index]-d->last[f->index]);
                else value=mouse[f->index];
            }else value=joystick_value(d,f);
        }
        memcpy((uint8_t *)out+f->offset,&value,f->bytes);
    }
    memcpy(d->last,motion,sizeof(motion));return 0;
}
static hr NT_MS_ABI data(struct dev *d,uint32_t size,void *p,uint32_t *n,uint32_t flags)
{
    if(!n||(size!=16&&size!=24)||(flags&~1u))return BAD;
    hr result=poll(d);if(result)return result;
    if(!d->capacity)return H(0x80040207);
    uint32_t count=*n<d->count?*n:d->count;
    result=d->overflow?1:0; /* DI_BUFFEROVERFLOW */
    if(p)for(uint32_t i=0;i<count;i++)memcpy((uint8_t *)p+(size_t)i*size,&d->queue[(d->first+i)%d->capacity],size);
    if(!(flags&1u)){d->first=(d->first+count)%d->capacity;d->count-=count;d->overflow=false;}
    *n=count;return result;
}
static hr NT_MS_ABI notification(struct dev *d,uintptr_t event)
{
    if(d->acquired)return ACQUIRED;
    struct nt_host_event *retained=event?nt_runtime_retain_local_event(event):NULL;
    if(event&&!retained)return BAD;
    nt_runtime_release_local_event(d->event);d->event=retained;return 0;
}
static hr NT_MS_ABI info(struct dev *d,void *out,uint32_t object,uint32_t how)
{
    if(!out)return BAD;
    uint32_t size;memcpy(&size,out,4);if(size!=object_size(d->o.wide))return BAD;
    for(unsigned i=0;i<d->n;i++){
        struct field *f=&d->fields[i];
        if(f->present&&((how==1&&f->offset==object)||(how==2&&field_type(d,f->type,f->index)==object))){
            object_info(d,out,f->type,f->index,f->offset,size);return 0;
        }
    }
    return H(0x80070002);
}
static hr NT_MS_ABI device_info(struct dev *d,void *out)
{
    if(!out)return BAD;
    uint32_t size;memcpy(&size,out,4);if(size!=instance_size(d->o.wide))return BAD;
    fill_instance(out,d->o.wide,d->o.kind,&d->id,devname(d->o.kind,d->joy),size);return 0;
}
static hr NT_MS_ABI dev_init(struct dev *d,uintptr_t h,uint32_t v,const void *g)
{(void)h;return v==0x800&&same(g,&d->id)?0:BAD;}
/* Constant-force subset. SDL owns haptic device operations; never map
 * arbitrary HID reports or claim exclusive access outside this runtime. */
static const struct guid constant_guid={0x13541c20,0x8e33,0x11d0,{0x9a,0xd0,0,0xa0,0xc9,0xa0,0x6e,0x35}};
static const struct guid effect_iid={0xe7e1f7c0,0x88d2,0x11d0,{0x9a,0xd0,0,0xa0,0xc9,0xa0,0x6e,0x35}};
struct guest_effect {uint32_t size,flags,duration,sample,gain,trigger,repeat,axes;
    const uint32_t *axis_ids;const int32_t *direction;const void *envelope;
    uint32_t bytes;const void *params;uint32_t delay;};
_Static_assert(sizeof(struct guest_effect)==80,"DIEFFECT Win64");
struct ff_effect {const nt_guest_proc *vt;unsigned refs;struct dev *dev;struct ff_effect *next;SDL_HapticEffect native;int slot;};
static const nt_guest_proc ff_vt[13];
static void ff_stop_device(struct dev *d)
{if(d->haptic)(void)SDL_HapticStopAll(d->haptic);}
static void ff_close_device(struct dev *d)
{
    if(!d->haptic)return;
    ff_stop_device(d);
    for(struct ff_effect *e=d->effects;e;e=e->next){
        if(e->slot>=0)SDL_HapticDestroyEffect(d->haptic,e->slot);
        e->slot=-1;e->dev=NULL;
    }
    SDL_HapticClose(d->haptic);d->haptic=NULL;d->effects=NULL;
}
static bool constant_parameters(const struct guest_effect *p,SDL_HapticEffect *out)
{
    if(!p||p->size!=sizeof(*p)||p->flags!=0x11u||!p->duration||p->gain>10000||
       p->sample||p->trigger!=UINT32_MAX||p->repeat||p->axes<1||p->axes>2||
       !p->axis_ids||!p->direction||p->envelope||p->bytes!=4||!p->params||p->delay>65535000u)return false;
    int32_t magnitude;memcpy(&magnitude,p->params,4);
    if(magnitude< -10000||magnitude>10000)return false;
    memset(out,0,sizeof(*out));out->type=SDL_HAPTIC_CONSTANT;
    out->constant.direction.type=SDL_HAPTIC_CARTESIAN;
    for(unsigned i=0;i<p->axes;i++){
        /* DIPH_BYID: absolute axis instances 0 and 1 only. */
        if(p->axis_ids[i]!=(2u|(i<<8))||p->direction[i]< -10000||p->direction[i]>10000)return false;
        out->constant.direction.dir[i]=p->direction[i];
    }
    if(!out->constant.direction.dir[0]&&!out->constant.direction.dir[1])return false;
    out->constant.length=p->duration==UINT32_MAX?SDL_HAPTIC_INFINITY:(uint32_t)(((uint64_t)p->duration+999)/1000);
    out->constant.delay=(uint16_t)((p->delay+999)/1000);
    out->constant.level=(int16_t)((int64_t)magnitude*p->gain*32767/100000000);
    return true;
}
static uint32_t NT_MS_ABI ff_addref(struct ff_effect *e){return ++e->refs;}
static uint32_t NT_MS_ABI ff_release(struct ff_effect *e)
{
    unsigned n=--e->refs;if(n)return n;
    if(e->dev){
        struct ff_effect **p=&e->dev->effects;while(*p&&*p!=e)p=&(*p)->next;if(*p)*p=e->next;
        if(e->slot>=0)SDL_HapticDestroyEffect(e->dev->haptic,e->slot);
    }
    free(e);return 0;
}
static hr NT_MS_ABI ff_query(struct ff_effect *e,const void *iid,void **out)
{
    if(!out)return BAD;
    *out=NULL;if(!same(iid,&unknown)&&!same(iid,&effect_iid))return NOIF;
    ff_addref(e);*out=e;return 0;
}
static hr NT_MS_ABI ff_init(struct ff_effect *e,uintptr_t instance,uint32_t version,const void *id)
{(void)e;(void)instance;return version==0x800&&same(id,&constant_guid)?0:BAD;}
static hr NT_MS_ABI ff_guid(struct ff_effect *e,void *out)
{(void)e;if(!out)return BAD;memcpy(out,&constant_guid,16);return 0;}
static hr NT_MS_ABI ff_get(struct ff_effect *e,void *out,uint32_t flags)
{(void)e;(void)out;(void)flags;return UNSUP;}
static bool ff_ready(struct ff_effect *e)
{return e->dev&&e->dev->haptic&&e->dev->acquired&&(e->dev->coop&1u)&&ready(e->dev);}
static hr NT_MS_ABI ff_download(struct ff_effect *e)
{
    if(!ff_ready(e))return H(0x80040205);
    if(e->slot>=0)return 0;
    e->slot=SDL_HapticNewEffect(e->dev->haptic,&e->native);
    return e->slot>=0?0:H(0x80040201);
}
static hr NT_MS_ABI ff_unload(struct ff_effect *e)
{
    if(!e->dev)return INPUTLOST;
    if(e->slot>=0){SDL_HapticDestroyEffect(e->dev->haptic,e->slot);e->slot=-1;}
    return 0;
}
static hr NT_MS_ABI ff_start(struct ff_effect *e,uint32_t count,uint32_t flags)
{
    if(!count||(flags&~0x80000001u))return BAD;
    if(!ff_ready(e))return H(0x80040205);
    if(e->slot<0){if(flags&0x80000000u)return H(0x80040203);hr r=ff_download(e);if(r)return r;}
    if(flags&1u)ff_stop_device(e->dev);
    return SDL_HapticRunEffect(e->dev->haptic,e->slot,count)==0?0:H(0x80004005);
}
static hr NT_MS_ABI ff_stop(struct ff_effect *e)
{
    if(!e->dev)return INPUTLOST;
    return e->slot<0||SDL_HapticStopEffect(e->dev->haptic,e->slot)==0?0:H(0x80004005);
}
static hr NT_MS_ABI ff_status(struct ff_effect *e,uint32_t *out)
{
    if(!out)return BAD;
    if(!e->dev)return INPUTLOST;
    if(e->slot<0){*out=0;return 0;}
    int s=SDL_HapticGetEffectStatus(e->dev->haptic,e->slot);
    if(s<0)return UNSUP;
    *out=s?1u:0u;return 0;
}
static hr NT_MS_ABI ff_set(struct ff_effect *e,const struct guest_effect *p,uint32_t flags)
{
    if((flags&0x3ffu)!=0x3ffu||(flags&~0xa00003ffu))return UNSUP;
    SDL_HapticEffect v;if(!constant_parameters(p,&v))return BAD;
    if(!e->dev)return INPUTLOST;
    if(e->slot>=0&&SDL_HapticUpdateEffect(e->dev->haptic,e->slot,&v)!=0)return H(0x80004005);
    e->native=v;
    if(flags&0x20000000u)return ff_start(e,1,flags&0x80000000u);
    return 0;
}
static hr NT_MS_ABI ff_escape(struct ff_effect *e,void *p){(void)e;(void)p;return UNSUP;}
static const nt_guest_proc ff_vt[13]={METHOD(ff_query),METHOD(ff_addref),METHOD(ff_release),METHOD(ff_init),METHOD(ff_guid),METHOD(ff_get),METHOD(ff_set),METHOD(ff_start),METHOD(ff_stop),METHOD(ff_status),METHOD(ff_download),METHOD(ff_unload),METHOD(ff_escape)};
static hr NT_MS_ABI effect_create(struct dev *d,const void *g,const void *p,void **out,void *outer)
{
    if(!out)return BAD;
    *out=NULL;if(outer||!same(g,&constant_guid)||!d->haptic)return UNSUP;
    SDL_HapticEffect v;if(!constant_parameters(p,&v))return BAD;
    unsigned count=0;for(struct ff_effect *e=d->effects;e;e=e->next)++count;
    if(count>=16)return NOMEM;
    if(SDL_HapticEffectSupported(d->haptic,&v)!=1)return UNSUP;
    struct ff_effect *e=calloc(1,sizeof(*e));if(!e)return NOMEM;
    *e=(struct ff_effect){ff_vt,1,d,d->effects,v,-1};d->effects=e;*out=e;return 0;
}
static hr NT_MS_ABI ff_command(struct dev *d,uint32_t command)
{
    if(!d->haptic)return UNSUP;
    if(!d->acquired||!(d->coop&1u))return H(0x80040205);
    if(command==2){return SDL_HapticStopAll(d->haptic)==0?0:H(0x80004005);}
    if(command==1){ff_stop_device(d);for(struct ff_effect *e=d->effects;e;e=e->next)(void)ff_unload(e);return 0;}
    if(command==4)return SDL_HapticPause(d->haptic)==0?0:UNSUP;
    if(command==8)return SDL_HapticUnpause(d->haptic)==0?0:UNSUP;
    return UNSUP;
}
static hr NT_MS_ABI effect_enum(struct dev *d,void *cb,void *ctx,uint32_t f){(void)d;(void)cb;(void)ctx;(void)f;return UNSUP;}
static hr NT_MS_ABI effect_info(struct dev *d,void *p,const void *g){(void)d;(void)p;(void)g;return UNSUP;}
static hr NT_MS_ABI no_ptr(struct dev *d,void *p){(void)d;(void)p;return UNSUP;}
static hr NT_MS_ABI no_send(struct dev *d,uint32_t n,const void *p,uint32_t *c,uint32_t f){(void)d;(void)n;(void)p;(void)c;(void)f;return UNSUP;}
static hr NT_MS_ABI no_file(struct dev *d,const void *n,void *a,void *b,uint32_t f){(void)d;(void)n;(void)a;(void)b;(void)f;return UNSUP;}
static hr NT_MS_ABI no_write(struct dev *d,const void *n,uint32_t c,void *p,uint32_t f){(void)d;(void)n;(void)c;(void)p;(void)f;return UNSUP;}
static hr NT_MS_ABI no_action(struct dev *d,void *a,const void *n,uint32_t f){(void)d;(void)a;(void)n;(void)f;return UNSUP;}
#define UNKNOWN METHOD(query),METHOD(addref),METHOD(release)
static const nt_guest_proc root_vt[11]={UNKNOWN,METHOD(create_device),METHOD(enumerate),METHOD(status),METHOD(panel),METHOD(root_init),METHOD(find_device),METHOD(semantics),METHOD(configure)};
static const nt_guest_proc dev_vt[32]={UNKNOWN,METHOD(caps),METHOD(enum_objects),METHOD(property_get),METHOD(property_set),METHOD(acquire),METHOD(unacquire),METHOD(state),METHOD(data),METHOD(data_format),METHOD(notification),METHOD(cooperative),METHOD(info),METHOD(device_info),METHOD(panel),METHOD(dev_init),METHOD(effect_create),METHOD(effect_enum),METHOD(effect_info),METHOD(no_ptr),METHOD(ff_command),METHOD(effect_enum),METHOD(no_ptr),METHOD(poll),METHOD(no_send),METHOD(no_file),METHOD(no_write),METHOD(no_action),METHOD(no_action),METHOD(no_ptr)};
void nt_runtime_close_dinput(void)
{
    for(unsigned i=0;i<MAX_DEVICES;i++)if(devices[i])drop_device(devices[i]);
    if(haptic_started){SDL_QuitSubSystem(SDL_INIT_HAPTIC);haptic_started=false;}
    if(joystick_started){SDL_QuitSubSystem(SDL_INIT_JOYSTICK);joystick_started=false;}
    nt_runtime_dinput_clear();memset(motion,0,sizeof(motion));
}
