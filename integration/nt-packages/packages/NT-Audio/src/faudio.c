/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <FAudio.h>
int nti_faudio_create(void **out){if(!out)return -1;FAudio *a=NULL;uint32_t r=FAudioCreate(&a,0,FAUDIO_DEFAULT_PROCESSOR);*out=a;return (int)r;}
void nti_faudio_release(void *a){if(a)FAudio_Release((FAudio *)a);}
