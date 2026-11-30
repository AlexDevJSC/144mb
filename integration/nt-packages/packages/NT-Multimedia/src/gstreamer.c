/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <gst/gst.h>
int nti_gst_has_element(const char *n){GError *e=NULL;if(!gst_init_check(NULL,NULL,&e)){if(e)g_error_free(e);return -1;}GstElementFactory *f=gst_element_factory_find(n);if(!f)return 0;gst_object_unref(f);return 1;}
