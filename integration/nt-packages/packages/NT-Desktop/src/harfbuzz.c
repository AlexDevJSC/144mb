/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <hb.h>
#include <hb-ot.h>
int nti_shape_count(const char *file,const char *text){hb_blob_t *b=hb_blob_create_from_file(file);if(!hb_blob_get_length(b)){hb_blob_destroy(b);return -1;}hb_face_t *f=hb_face_create(b,0);hb_font_t *font=hb_font_create(f);hb_ot_font_set_funcs(font);hb_buffer_t *buf=hb_buffer_create();hb_buffer_add_utf8(buf,text,-1,0,-1);hb_buffer_guess_segment_properties(buf);hb_shape(font,buf,NULL,0);int r=(int)hb_buffer_get_length(buf);hb_buffer_destroy(buf);hb_font_destroy(font);hb_face_destroy(f);hb_blob_destroy(b);return r;}
