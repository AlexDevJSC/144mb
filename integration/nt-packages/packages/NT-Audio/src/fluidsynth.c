/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <fluidsynth.h>
int nti_midi_note(const char *sf,int note,float *out,int frames){if(!sf||!out||frames<=0||note<0||note>127)return -1;fluid_settings_t *s=new_fluid_settings();if(!s)return -1;fluid_synth_t *f=new_fluid_synth(s);int r=-1;if(f&&fluid_synth_sfload(f,sf,1)>=0&&fluid_synth_noteon(f,0,note,100)==FLUID_OK)r=fluid_synth_write_float(f,frames,out,0,2,out,1,2);if(f)delete_fluid_synth(f);delete_fluid_settings(s);return r;}
