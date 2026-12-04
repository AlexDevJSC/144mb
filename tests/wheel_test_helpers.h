/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_WHEEL_TEST_HELPERS_H
#define NTNATIVE_WHEEL_TEST_HELPERS_H
#include "wheel_diagnostic.h"
#include "sdl_wheel_abi.h"
#include <SDL.h>
#include <stdio.h>
static void print_wheel_axis(const char *axis,const struct nt_wheel_axis_trace *a)
{
    printf("M751_AXIS %s delta=%d suppressed=%d attempted=%d converted=%d enqueued=%d mouse=%d,%d screen=%d,%d error=%u\n",
           axis,a->delta,a->suppressed,a->attempted,a->converted,a->enqueued,a->x,a->y,
           a->screen_x,a->screen_y,a->conversion_error);
}
static void print_wheel_trace(const char *label,const struct nt_wheel_trace *r)
{
    printf("M751_TRACE %s target=%u last=%u polls=%u polled=%u empty=%u seen=%u matched=%u enabled=%d popup=%d direction=%d sdl=%d,%d queue=%u,%u overflow=%d\n",
           label,r->target,r->last_id,r->polls,r->polled,r->poll_empty,r->seen,r->matched,
           r->enabled,r->popup,r->direction,r->x,r->y,r->queue_before,r->queue_after,r->queue_overflow);
    printf("M752_RUNTIME_RECEIVE type=%u which=%u x=%d y=%d direction=%d\n",r->event_type,r->which,r->x,r->y,r->direction);
    print_wheel_axis("vertical",&r->vertical);
    print_wheel_axis("horizontal",&r->horizontal);
    fflush(stdout);
}
static void print_wheel_environment(void)
{
    SDL_version linked;SDL_GetVersion(&linked);
    const char *driver=SDL_GetCurrentVideoDriver();
    printf("M751_ENV SDL_header=%u.%u.%u SDL_linked=%u.%u.%u driver=%s\n",
           (unsigned)SDL_MAJOR_VERSION,(unsigned)SDL_MINOR_VERSION,(unsigned)SDL_PATCHLEVEL,
           (unsigned)linked.major,(unsigned)linked.minor,(unsigned)linked.patch,driver?driver:"none");
    m752_layout();
    fflush(stdout);
}
#endif
