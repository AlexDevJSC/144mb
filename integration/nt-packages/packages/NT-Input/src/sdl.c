/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <SDL.h>
int nti_sdl_joysticks(void){if(SDL_InitSubSystem(SDL_INIT_JOYSTICK)<0)return -1;int n=SDL_NumJoysticks();SDL_QuitSubSystem(SDL_INIT_JOYSTICK);return n;}
