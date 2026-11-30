/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <wayland-client.h>
int nti_wayland_roundtrip(void){struct wl_display *d=wl_display_connect(NULL);if(!d)return -1;int r=wl_display_roundtrip(d);wl_display_disconnect(d);return r<0?-1:0;}
