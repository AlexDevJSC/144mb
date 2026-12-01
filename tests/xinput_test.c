/* SPDX-License-Identifier: MIT */
#include "xinput_guest.h"
#include <SDL.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    assert(SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER)==0);
    int index=SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,6,15,0);
    assert(index>=0 && SDL_IsGameController(index));
    SDL_Joystick *j=SDL_JoystickOpen(index);assert(j);
    assert(SDL_JoystickSetVirtualAxis(j,SDL_CONTROLLER_AXIS_TRIGGERLEFT,INT16_MIN)==0);
    assert(SDL_JoystickSetVirtualAxis(j,SDL_CONTROLLER_AXIS_TRIGGERRIGHT,INT16_MIN)==0);
    struct nt_xinput_state a,b;
    assert(nt_XInputGetState(4,&a)==87);
    assert(nt_XInputGetState(0,&a)==0);
    assert(SDL_JoystickSetVirtualButton(j,SDL_CONTROLLER_BUTTON_A,1)==0);
    assert(SDL_JoystickSetVirtualAxis(j,SDL_CONTROLLER_AXIS_LEFTX,12345)==0);
    assert(SDL_JoystickSetVirtualAxis(j,SDL_CONTROLLER_AXIS_LEFTY,-23456)==0);
    assert(nt_XInputGetState(0,&b)==0 && b.packet!=a.packet &&
           (b.pad.buttons&0x1000) && b.pad.lx==12345 && b.pad.ly==23456);
    a=b;assert(nt_XInputGetState(0,&b)==0 && a.packet==b.packet);
    struct nt_xinput_keystroke key;
    assert(nt_XInputGetKeystroke(255,0,&key)==0 && key.user==0 && key.key==0x5800 && key.flags==1);
    struct nt_xinput_battery battery;
    assert(nt_XInputGetBatteryInformation(0,0,&battery)==0);
    assert(nt_XInputGetBatteryInformation(0,1,&battery)==0 && battery.type==0);
    assert(nt_runtime_resolve_ordinal("xinput1_3.dll",100) &&
           !nt_runtime_resolve("xinput1_3.dll","XInputGetStateEx"));
    struct nt_xinput_caps caps;
    assert(nt_XInputGetCapabilities(0,0,&caps)==0 && (caps.pad.buttons&0x1000));
    nt_XInputEnable(0);assert(nt_XInputGetState(0,&b)==0 && !b.pad.buttons && !b.pad.lx);
    nt_XInputEnable(1);assert(nt_XInputGetState(0,&b)==0 && (b.pad.buttons&0x1000));
    SDL_JoystickClose(j);assert(SDL_JoystickDetachVirtual(index)==0);
    assert(nt_XInputGetState(0,&b)==1167);
    nt_runtime_close_xinput();SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    puts("PASS SDL virtual controller, XInput Win64 state, capabilities, disable and disconnect");
    return 0;
}
