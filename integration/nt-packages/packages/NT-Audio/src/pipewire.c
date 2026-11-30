/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <pipewire/pipewire.h>
const char *nti_pipewire_version(void){return pw_get_library_version();}
