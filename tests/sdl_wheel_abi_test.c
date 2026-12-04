/* SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "sdl_wheel_abi.h"
#include <dlfcn.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>

static unsigned failures;
#define EXPECT(expr) do { if(!(expr)){++failures;fprintf(stderr,"M752_FAIL line=%d %s SDL=%s\n",__LINE__,#expr,SDL_GetError());} } while(0)
struct capture { unsigned seen; SDL_Event event; uint32_t target; };
static int SDLCALL watch(void *opaque,SDL_Event *e)
{
    struct capture *c=opaque;
    if(e->type==SDL_MOUSEWHEEL && e->wheel.windowID==c->target){
        ++c->seen;
        /* These are synthetic inputs produced by this probe. */
        c->event=*e;
    }
    return 1;
}
static void library(const char *name)
{
    void *symbol=dlsym(RTLD_DEFAULT,name);
    Dl_info info={0};
    const int found=symbol && dladdr(symbol,&info);
    /* Library file names, not absolute machine paths. */
    const char *path=found && info.dli_fname?info.dli_fname:"unknown";
    const char *leaf=strrchr(path,'/');
    printf("M752_LIBRARY %s=%s\n",name,leaf?leaf+1:path);
    EXPECT(found);
}
static bool same(const SDL_Event *e,uint32_t id,int x,int y,uint32_t dir)
{
    return e->type==SDL_MOUSEWHEEL && e->wheel.windowID==id &&
           e->wheel.x==x && e->wheel.y==y && e->wheel.direction==dir;
}
static void trial(uint32_t id,unsigned method,unsigned flipped,unsigned index)
{
    /* Control-only queue cleanup, never used in the runtime fixture. */
    SDL_PumpEvents();SDL_FlushEvents(SDL_FIRSTEVENT,SDL_LASTEVENT);
    const int x=-2,y=1;const uint32_t dir=flipped?SDL_MOUSEWHEEL_FLIPPED:SDL_MOUSEWHEEL_NORMAL;
    SDL_Event e;
    memset(&e,0,sizeof(e)); /* including all padding and newer fields */
    e.wheel.type=SDL_MOUSEWHEEL;e.wheel.windowID=id;
    e.wheel.x=x;e.wheel.y=y;e.wheel.direction=dir;
#if SDL_VERSION_ATLEAST(2,0,18)
    e.wheel.preciseX=(float)x;e.wheel.preciseY=(float)y;
#endif
    struct capture c={.target=id};
    SDL_AddEventWatch(watch,&c);
    printf("M752_CASE method=%s flipped=%u iteration=%u\n",method?"peep_add":"push",flipped,index);
    m752_wheel_fields("before",&e);m752_wheel_bytes("before",&e);
    EXPECT(same(&e,id,x,y,dir));
    const int pushed=method?SDL_PeepEvents(&e,1,SDL_ADDEVENT,SDL_MOUSEWHEEL,SDL_MOUSEWHEEL):SDL_PushEvent(&e);
    printf("M752_PUSH result=%d watch=%u\n",pushed,c.seen);
    m752_wheel_fields("after_push",&e);m752_wheel_bytes("after_push",&e);
    EXPECT(pushed==1);EXPECT(same(&e,id,x,y,dir));
    if(c.seen){
        m752_wheel_fields("watch",&c.event);m752_wheel_bytes("watch",&c.event);
        EXPECT(c.seen==1 && same(&c.event,id,x,y,dir));
    }
    SDL_Event p;memset(&p,0xa5,sizeof(p));
    const int seen=SDL_PeepEvents(&p,1,SDL_PEEKEVENT,SDL_MOUSEWHEEL,SDL_MOUSEWHEEL);
    printf("M752_PEEP result=%d\n",seen);
    EXPECT(seen==1);
    if(seen==1){m752_wheel_fields("peek",&p);m752_wheel_bytes("peek",&p);EXPECT(same(&p,id,x,y,dir));}
    SDL_Event out;memset(&out,0xa5,sizeof(out));
    const int got=SDL_PollEvent(&out);
    printf("M752_POLL result=%d type=%u\n",got,got?(unsigned)out.type:0u);
    EXPECT(got==1 && same(&out,id,x,y,dir));
    if(got && out.type==SDL_MOUSEWHEEL){m752_wheel_fields("poll",&out);m752_wheel_bytes("poll",&out);}
    SDL_DelEventWatch(watch,&c);
    if(!got || !same(&out,id,x,y,dir)){
        /* Bounded follow-up, does not rescue the first poll. */
        for(unsigned i=0;i<8;i++){
            memset(&out,0xa5,sizeof(out));
            if(!SDL_PollEvent(&out))break;
            if(out.type==SDL_MOUSEWHEEL){m752_wheel_fields("late",&out);m752_wheel_bytes("late",&out);break;}
        }
    }
}
int main(void)
{
    m752_layout();library("SDL_PushEvent");library("SDL_PollEvent");library("SDL_PeepEvents");
    if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_EVENTS)!=0){fprintf(stderr,"M752_FAIL SDL_Init %s\n",SDL_GetError());return 1;}
    SDL_Window *w=SDL_CreateWindow("Synthetic SDL ABI probe",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,128,96,SDL_WINDOW_HIDDEN);
    if(!w){fprintf(stderr,"M752_FAIL SDL_CreateWindow %s\n",SDL_GetError());SDL_Quit();return 1;}
    printf("M752_DRIVER %s\n",SDL_GetCurrentVideoDriver());
    const uint32_t id=SDL_GetWindowID(w);
    for(unsigned method=0;method<2;++method)
        for(unsigned flipped=0;flipped<2;++flipped)
            for(unsigned i=0;i<2;++i)trial(id,method,flipped,i);
    SDL_DestroyWindow(w);SDL_Quit();
    printf("M752_RESULT standalone %s failures=%u\n",failures?"FAIL":"PASS",failures);
    return failures?1:0;
}
