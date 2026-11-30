/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <spirv-tools/libspirv.h>
int nti_spirv_validate(const uint32_t *w,size_t n){spv_context c=spvContextCreate(SPV_ENV_VULKAN_1_0);if(!c)return SPV_ERROR_OUT_OF_MEMORY;spv_const_binary_t b={w,n};spv_diagnostic d=NULL;spv_result_t r=spvValidate(c,&b,&d);spvDiagnosticDestroy(d);spvContextDestroy(c);return r;}
