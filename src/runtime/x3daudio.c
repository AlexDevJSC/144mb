/* SPDX-License-Identifier: MIT */
#include "x3daudio.h"
#include "compat.h"
#include <F3DAudio.h>
#include <float.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

/* Win64 public SDK offsets (also independently checked in the PE fixture).
 * FAudio packs its structures; every accessed field has the same offset.
 * A distance curve's trailing padding is not accessed. */
_Static_assert(sizeof(void *) == 8, "AMD64 only");
_Static_assert(F3DAUDIO_HANDLE_BYTESIZE == 20, "X3DAudio handle");
_Static_assert(sizeof(F3DAUDIO_LISTENER) == 56 &&
               offsetof(F3DAUDIO_LISTENER, pCone) == 48, "listener ABI");
_Static_assert(sizeof(F3DAUDIO_EMITTER) == 128 &&
               offsetof(F3DAUDIO_EMITTER, ChannelCount) == 64 &&
               offsetof(F3DAUDIO_EMITTER, pChannelAzimuths) == 72 &&
               offsetof(F3DAUDIO_EMITTER, pReverbCurve) == 112 &&
               offsetof(F3DAUDIO_EMITTER, DopplerScaler) == 124, "emitter ABI");
_Static_assert(sizeof(F3DAUDIO_DSP_SETTINGS) == 56 &&
               offsetof(F3DAUDIO_DSP_SETTINGS, SrcChannelCount) == 16 &&
               offsetof(F3DAUDIO_DSP_SETTINGS, DopplerFactor) == 36 &&
               offsetof(F3DAUDIO_DSP_SETTINGS, EmitterToListenerDistance) == 44,
               "DSP ABI");
_Static_assert(sizeof(F3DAUDIO_DISTANCE_CURVE_POINT) == 8 &&
               offsetof(F3DAUDIO_DISTANCE_CURVE, PointCount) == 8 &&
               sizeof(F3DAUDIO_CONE) == 32, "curve and cone ABI");

static bool known_mask(uint32_t mask)
{
    switch (mask) {
    case SPEAKER_MONO: case SPEAKER_STEREO: case SPEAKER_2POINT1:
    case SPEAKER_SURROUND: case SPEAKER_QUAD: case SPEAKER_4POINT1:
    case SPEAKER_5POINT1: case SPEAKER_7POINT1:
    case SPEAKER_5POINT1_SURROUND: case SPEAKER_7POINT1_SURROUND:
        return true;
    default: return false;
    }
}

void NT_MS_ABI nt_X3DAudioInitialize(uint32_t mask, float speed, uint8_t *handle)
{
    if (!handle || !known_mask(mask) || !isfinite(speed) || speed < FLT_MIN) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return;
    }
    /* The guest handle is a byte array and need not be aligned. */
    _Alignas(uint32_t) F3DAUDIO_HANDLE aligned;
    F3DAudioInitialize(mask, speed, aligned);
    memcpy(handle, aligned, sizeof(aligned));
}

void NT_MS_ABI nt_X3DAudioCalculate(const uint8_t *handle, const void *listener,
                                  const void *emitter, uint32_t flags, void *settings)
{
    const uint32_t supported = F3DAUDIO_CALCULATE_MATRIX |
        F3DAUDIO_CALCULATE_LPF_DIRECT | F3DAUDIO_CALCULATE_LPF_REVERB |
        F3DAUDIO_CALCULATE_REVERB | F3DAUDIO_CALCULATE_DOPPLER |
        F3DAUDIO_CALCULATE_EMITTER_ANGLE | F3DAUDIO_CALCULATE_ZEROCENTER |
        F3DAUDIO_CALCULATE_REDIRECT_TO_LFE;
    if (flags & ~supported) {
        /* FAudio does not implement stereo DELAY. Never fake its result. */
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return;
    }
    const F3DAUDIO_EMITTER *e = emitter;
    F3DAUDIO_DSP_SETTINGS *d = settings;
    if (!handle || !listener || !e || !d ||
        ((flags & F3DAUDIO_CALCULATE_MATRIX) &&
         (!d->pMatrixCoefficients || !d->SrcChannelCount ||
          !d->DstChannelCount || d->SrcChannelCount != e->ChannelCount))) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return;
    }
    _Alignas(uint32_t) F3DAUDIO_HANDLE aligned;
    memcpy(aligned, handle, sizeof(aligned));
    /* No reimplementation of DSP, provider lookup, allocation, IPC or
     * lock per call. FAudio consumes the caller's buffers synchronously.
     * Full validity of geometry/curves and handle lifetime is the caller's
     * contract, just as for other in-process native backends. */
    F3DAudioCalculate(aligned, listener, e, flags, d);
}
