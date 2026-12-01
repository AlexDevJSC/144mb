/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_X3DAUDIO_H
#define NTNATIVE_X3DAUDIO_H
#include "ntnative/runtime.h"
#include <stdint.h>

/* Win64 legacy X3DAudio exports. The SDK structures contain only
 * fixed-width values and pointers. FAudio headers stay private. */
void NT_MS_ABI nt_X3DAudioInitialize(uint32_t mask, float speed, uint8_t *handle);
void NT_MS_ABI nt_X3DAudioCalculate(const uint8_t *handle, const void *listener,
                                  const void *emitter, uint32_t flags, void *settings);
#endif
