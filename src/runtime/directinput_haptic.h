/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_DIRECTINPUT_HAPTIC_H
#define NTNATIVE_DIRECTINPUT_HAPTIC_H
/* Internal Win64-to-SDL effect descriptor conversion, shared by production
 * and the hardware-independent acceptance test. No host device is opened. */
#include <SDL.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
struct guest_effect {uint32_t size,flags,duration,sample,gain,trigger,repeat,axes;
    const uint32_t *axis_ids;const int32_t *direction;const void *envelope;
    uint32_t bytes;const void *params;uint32_t delay;};
_Static_assert(sizeof(struct guest_effect)==80,"DIEFFECT Win64");
static inline bool constant_parameters(const struct guest_effect *p,SDL_HapticEffect *out)
{
    if(!out||!p||p->size!=sizeof(*p)||p->flags!=0x11u||!p->duration||p->gain>10000||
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

#endif
