/* SPDX-License-Identifier: MIT */
#ifndef NT_AUDIO_ENDPOINT_H
#define NT_AUDIO_ENDPOINT_H
#include <stdbool.h>
#include <stdint.h>
bool nt_audio_endpoint_class(const void *cls);
int32_t nt_audio_endpoint_create(const void *iid,void **out);
void nt_runtime_close_audio_endpoints(void);
#endif
