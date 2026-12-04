/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_SDL_WHEEL_ABI_H
#define NTNATIVE_SDL_WHEEL_ABI_H
#include <SDL.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* Report only synthetic wheel fields. Never dump uninitialized union
 * padding, pointers, unrelated real input or event bytes beyond direction. */
static inline void m752_wheel_fields(const char *stage,const SDL_Event *e)
{
    printf("M752_FIELDS %s type=%u window=%u which=%u x=%d y=%d dir=%u\n",
           stage,(unsigned)e->type,(unsigned)e->wheel.windowID,
           (unsigned)e->wheel.which,e->wheel.x,e->wheel.y,(unsigned)e->wheel.direction);
    fflush(stdout);
}
static inline void m752_wheel_bytes(const char *stage,const SDL_Event *e)
{
    const unsigned char *p=(const unsigned char *)e;
    const size_t n=offsetof(SDL_MouseWheelEvent,direction)+sizeof(e->wheel.direction);
    printf("M752_BYTES %s len=%zu hex=",stage,n);
    for(size_t i=0;i<n;++i)printf("%02x",(unsigned)p[i]);
    putchar('\n');fflush(stdout);
}
static inline void m752_layout(void)
{
    SDL_version v;SDL_GetVersion(&v);
    printf("M752_ABI header=%u.%u.%u linked=%u.%u.%u event=%zu/%zu wheel=%zu/%zu offsets type=%zu timestamp=%zu window=%zu which=%zu x=%zu y=%zu direction=%zu\n",
           (unsigned)SDL_MAJOR_VERSION,(unsigned)SDL_MINOR_VERSION,(unsigned)SDL_PATCHLEVEL,
           (unsigned)v.major,(unsigned)v.minor,(unsigned)v.patch,
           sizeof(SDL_Event),_Alignof(SDL_Event),sizeof(SDL_MouseWheelEvent),_Alignof(SDL_MouseWheelEvent),
           offsetof(SDL_MouseWheelEvent,type),offsetof(SDL_MouseWheelEvent,timestamp),
           offsetof(SDL_MouseWheelEvent,windowID),offsetof(SDL_MouseWheelEvent,which),
           offsetof(SDL_MouseWheelEvent,x),offsetof(SDL_MouseWheelEvent,y),
           offsetof(SDL_MouseWheelEvent,direction));
    fflush(stdout);
}
#endif
