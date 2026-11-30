/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <libavformat/avformat.h>
int nti_ffmpeg_stream_count(const char *file){AVFormatContext *f=NULL;int r=avformat_open_input(&f,file,NULL,NULL);if(r<0)return r;r=avformat_find_stream_info(f,NULL);if(r>=0)r=(int)f->nb_streams;avformat_close_input(&f);return r;}
