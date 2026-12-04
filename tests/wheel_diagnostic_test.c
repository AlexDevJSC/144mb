/* SPDX-License-Identifier: MIT */
#include "windesktop.h"
#include "raw_input.h"
#include "wheel_test_helpers.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>

enum { VERTICAL=0x20a,HORIZONTAL=0x20e,INPUT=0xff };
static unsigned failures;
#define EXPECT(expr) do { if(!(expr)){++failures;fprintf(stderr,"M751_FAIL line=%d %s\n",__LINE__,#expr);} } while(0)
static intptr_t NT_MS_ABI procedure(uintptr_t w,uint32_t m,uintptr_t a,intptr_t b)
{
    return nt_DefWindowProcA(w,m,a,b);
}
static int peek(uintptr_t w,uint32_t type,struct nt_message *msg)
{
    memset(msg,0,sizeof(*msg));
    return nt_PeekMessageW(msg,w,type,type,1);
}
static void coords(uintptr_t w)
{
    SDL_Window *native=SDL_GetWindowFromID(nt_runtime_window_id(w));
    int x=0,y=0,mx=0,my=0;
    SDL_GetWindowPosition(native,&x,&y);SDL_GetMouseState(&mx,&my);
    const struct nt_point input[]={{0,0},{17,29},{-5,-9},{mx,my}};
    for(unsigned i=0;i<sizeof(input)/sizeof(input[0]);++i){
        struct nt_point p=input[i];
        const int forward=nt_ClientToScreen(w,&p);
        const uint32_t err=nt_GetLastError();
        const int sx=p.x,sy=p.y;
        const int back=forward?nt_ScreenToClient(w,&p):0;
        printf("M751_COORD native=%d,%d input=%d,%d screen=%d,%d forward=%d back=%d error=%u\n",
               x,y,input[i].x,input[i].y,sx,sy,forward,back,err);
        EXPECT(forward && back && p.x==input[i].x && p.y==input[i].y);
        EXPECT((int64_t)sx==(int64_t)x+input[i].x && (int64_t)sy==(int64_t)y+input[i].y);
    }
    struct nt_point bad={123,-456};
    EXPECT(!nt_ClientToScreen(UINTPTR_MAX,&bad)&&bad.x==123&&bad.y==-456);
    if(x||y){
        struct nt_point edge={x>0?INT32_MAX:x<0?INT32_MIN:0,y>0?INT32_MAX:y<0?INT32_MIN:0};
        const struct nt_point original=edge;
        EXPECT(!nt_ClientToScreen(w,&edge)&&edge.x==original.x&&edge.y==original.y);
    }
}
static void registration(uintptr_t w,uint32_t flags,unsigned expected)
{
    struct nt_raw_input_device r={1,2,flags,flags==1?0:w};
    EXPECT(nt_RegisterRawInputDevices(&r,1,sizeof(r)));
    struct nt_raw_input_device entries[2]={{0}};uint32_t count=2;
    uint32_t result=nt_GetRegisteredRawInputDevices(entries,&count,sizeof(entries[0]));
    printf("M751_RAW_REG mode=%u result=%u count=%u flags=%u\n",flags,result,count,entries[0].flags);
    EXPECT(result==expected);
    if(expected)EXPECT(entries[0].flags==flags&&entries[0].window==w);
}
static void raw_packet(uintptr_t w,uint16_t flag,int16_t delta,int expected)
{
    struct nt_message msg;
    const int got=peek(w,INPUT,&msg);
    printf("M751_RAW_PACKET expected=%d got=%d flag=%u delta=%d\n",expected,got,flag,delta);
    EXPECT(got==expected);
    if(!got)return;
    unsigned char data[48]={0};uint32_t size=sizeof(data);
    uint32_t received=nt_GetRawInputData((uintptr_t)msg.lparam,0x10000003,data,&size,24);
    uint16_t buttons=0;int16_t wheel=0;memcpy(&buttons,data+28,2);memcpy(&wheel,data+30,2);
    EXPECT(received==sizeof(data)&&buttons==flag&&wheel==delta);
}
static void raw(uintptr_t w)
{
    const uint32_t modes[]={1,0,0x30,1};
    for(unsigned i=0;i<4;i++){
        const uint32_t mode=modes[i];
        registration(w,mode,mode==1?0:1);
        const bool suppress=nt_runtime_raw_mouse(w,0,0,0x400,120);
        printf("M751_RAW_DIRECT mode=%u suppress=%d\n",mode,suppress);
        EXPECT(suppress==(mode==0x30));
        raw_packet(w,0x400,120,mode!=1);
    }
}
static void check_axis(const struct nt_message *msg,int got,int16_t delta,const struct nt_wheel_axis_trace *axis)
{
    EXPECT(got&&((int16_t)(msg->wparam>>16)==delta));
    if(got){
        EXPECT((int16_t)msg->lparam==(int16_t)axis->screen_x &&
               (int16_t)((uint32_t)msg->lparam>>16)==(int16_t)axis->screen_y);
    }
}
static void queue(uintptr_t w)
{
    const uint32_t modes[]={1,0,0x30,1};
    const uint32_t id=nt_runtime_window_id(w);
    for(unsigned i=0;i<4;i++){
        const uint32_t mode=modes[i];
        registration(w,mode,mode==1?0:1);
        /* Exercise normal and flipped input with both axes. No event flush,
         * no sleeps or retries before the first acceptance measurement. */
        for(unsigned flipped=0;flipped<2;flipped++){
            SDL_Event e;memset(&e,0,sizeof(e));e.wheel.type=SDL_MOUSEWHEEL;
            e.wheel.windowID=id;e.wheel.y=1;e.wheel.x=-2;
#if SDL_VERSION_ATLEAST(2,0,18)
            e.wheel.preciseX=-2.0f;e.wheel.preciseY=1.0f;
#endif
            e.wheel.direction=flipped?SDL_MOUSEWHEEL_FLIPPED:SDL_MOUSEWHEEL_NORMAL;
            const int16_t v=flipped?-120:120,h=flipped?240:-240;
            EXPECT(nt_runtime_wheel_trace_begin(id));
            m752_wheel_fields("runtime_before",&e);m752_wheel_bytes("runtime_before",&e);
            const int pushed=SDL_PushEvent(&e);EXPECT(pushed==1);
            m752_wheel_fields("runtime_after_push",&e);m752_wheel_bytes("runtime_after_push",&e);
            struct nt_message vm,hm;
            const int vg=peek(w,VERTICAL,&vm);
            const uint32_t error=nt_GetLastError();
            struct nt_wheel_trace trace={0};
            EXPECT(nt_runtime_wheel_trace_end(&trace));
            SDL_Event pending={0};
            const int queued=SDL_PeepEvents(&pending,1,SDL_PEEKEVENT,SDL_MOUSEWHEEL,SDL_MOUSEWHEEL);
            const int hg=peek(w,HORIZONTAL,&hm);
            printf("M751_QUEUE mode=%u flipped=%u pushed=%d first=%d second_axis=%d error=%u pending=%d pending_id=%u\n",
                   mode,flipped,pushed,vg,hg,error,queued,queued>0?pending.wheel.windowID:0u);
            print_wheel_trace("queue-first",&trace);
            EXPECT(trace.matched==1&&trace.enabled==1&&trace.popup==0&&
                   trace.vertical.delta==v&&trace.horizontal.delta==h&&!trace.queue_overflow);
            if(mode==0x30){
                EXPECT(!vg&&!hg&&trace.vertical.suppressed&&trace.horizontal.suppressed&&
                       !trace.vertical.enqueued&&!trace.horizontal.enqueued);
            }else{
                EXPECT(!trace.vertical.suppressed&&!trace.horizontal.suppressed&&
                       trace.vertical.converted&&trace.horizontal.converted&&
                       trace.vertical.enqueued&&trace.horizontal.enqueued);
                check_axis(&vm,vg,v,&trace.vertical);
                check_axis(&hm,hg,h,&trace.horizontal);
            }
            if(mode!=1){raw_packet(w,0x400,v,1);raw_packet(w,0x800,h,1);}
            struct nt_message extra;
            EXPECT(!peek(w,INPUT,&extra));
            /* Retry only as a diagnostic after a failure; the case remains failed. */
            if(mode!=0x30 && (!vg||!hg)){
                EXPECT(nt_runtime_wheel_trace_begin(id));
                const int rv=peek(w,VERTICAL,&extra);
                struct nt_wheel_trace retry={0};
                EXPECT(nt_runtime_wheel_trace_end(&retry));
                printf("M751_QUEUE_RETRY vertical=%d delta=%d\n",rv,(int16_t)(extra.wparam>>16));
                print_wheel_trace("queue-retry",&retry);
                (void)peek(w,HORIZONTAL,&extra);
            }
        }
    }
    registration(w,1,0);
}
int main(int argc,char **argv)
{
    if(argc!=2 || (strcmp(argv[1],"coordinates")&&strcmp(argv[1],"raw")&&strcmp(argv[1],"queue")))return 2;
    if(!nt_runtime_open_desktop()){fprintf(stderr,"M751_FAIL desktop initialization\n");return 1;}
    print_wheel_environment();
    const struct nt_window_class cls={.proc=procedure,.name="WheelDiagnostic",.instance=1};
    if(!nt_RegisterClassA(&cls)){fprintf(stderr,"M751_FAIL class\n");return 1;}
    uintptr_t w=nt_CreateWindowExA(0,cls.name,"Wheel diagnostic",0,INT32_MIN,INT32_MIN,128,96,0,0,1,NULL);
    if(!w){fprintf(stderr,"M751_FAIL window\n");return 1;}
    nt_ShowWindow(w,5);
    if(!strcmp(argv[1],"coordinates"))coords(w);
    else if(!strcmp(argv[1],"raw"))raw(w);
    else queue(w);
    nt_DestroyWindow(w);nt_runtime_close_desktop();
    printf("M751_RESULT %s %s failures=%u\n",argv[1],failures?"FAIL":"PASS",failures);
    return failures?1:0;
}
