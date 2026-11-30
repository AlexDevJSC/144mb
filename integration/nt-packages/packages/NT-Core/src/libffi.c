/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <ffi.h>
#include <errno.h>
int nti_ffi_u64_pair(void (*fn)(void),uint64_t a,uint64_t b,uint64_t *out){if(!fn||!out){errno=EINVAL;return -1;}ffi_cif c;ffi_type *types[]={&ffi_type_uint64,&ffi_type_uint64};void *args[]={&a,&b};if(ffi_prep_cif(&c,FFI_DEFAULT_ABI,2,&ffi_type_uint64,types)!=FFI_OK){errno=EINVAL;return -1;}ffi_call(&c,fn,out,args);return 0;}
