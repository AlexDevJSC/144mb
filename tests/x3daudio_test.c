/* SPDX-License-Identifier: MIT */
#include "ntnative/runtime.h"
#include <F3DAudio.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

typedef void (NT_MS_ABI *initialize_fn)(uint32_t, float, uint8_t *);
typedef void (NT_MS_ABI *calculate_fn)(const uint8_t *, const void *, const void *, uint32_t, void *);

int main(void)
{
    _Alignas(uint32_t) F3DAUDIO_HANDLE reference;
    F3DAudioInitialize(SPEAKER_STEREO, 343.5f, reference);
    F3DAUDIO_LISTENER listener = {0};
    listener.OrientFront.z = 1;
    listener.OrientTop.y = 1;
    F3DAUDIO_EMITTER emitter = {0};
    emitter.OrientFront.z = 1;
    emitter.OrientTop.y = 1;
    emitter.ChannelCount = 1;
    emitter.CurveDistanceScaler = 10;
    emitter.DopplerScaler = 1;
    const uint32_t flags = F3DAUDIO_CALCULATE_MATRIX |
        F3DAUDIO_CALCULATE_DOPPLER | F3DAUDIO_CALCULATE_LPF_DIRECT |
        F3DAUDIO_CALCULATE_REVERB;
    float previous_left = 0, previous_right = 0;
    for (int version = 0; version < 8; ++version) {
        char module[] = "x3daudio1_0.dll";
        module[10] = (char)('0' + version);
        assert(nt_runtime_module_declared(module));
        nt_guest_proc raw_init = nt_runtime_resolve(module, "X3DAudioInitialize");
        nt_guest_proc raw_calc = nt_runtime_resolve(module, "X3DAudioCalculate");
        assert(raw_init && raw_calc && !nt_runtime_resolve(module, "Unknown"));
        initialize_fn init;
        calculate_fn calc;
        memcpy(&init, &raw_init, sizeof(init));
        memcpy(&calc, &raw_calc, sizeof(calc));
        unsigned char handle[21] = {0}; /* deliberately no alignment contract */
        handle[0] = 0x7b;
        init(SPEAKER_STEREO, 343.5f, handle + 1);
        assert(handle[0] == 0x7b && !memcmp(reference, handle + 1, 20));
        for (int side = 0; side < 2; ++side) {
            emitter.Position.x = side ? 3.0f : -3.0f;
            emitter.Position.z = 4;
            emitter.Velocity.z = 2;
            float native_matrix[2] = {0}, guest_matrix[2] = {0};
            F3DAUDIO_DSP_SETTINGS native = {0}, guest = {0};
            native.pMatrixCoefficients = native_matrix;
            guest.pMatrixCoefficients = guest_matrix;
            native.SrcChannelCount = guest.SrcChannelCount = 1;
            native.DstChannelCount = guest.DstChannelCount = 2;
            F3DAudioCalculate(reference, &listener, &emitter, flags, &native);
            calc(handle + 1, &listener, &emitter, flags, &guest);
            assert(!memcmp(native_matrix, guest_matrix, sizeof(native_matrix)));
            assert(native.EmitterToListenerDistance == guest.EmitterToListenerDistance &&
                   guest.EmitterToListenerDistance == 5.0f &&
                   native.DopplerFactor == guest.DopplerFactor &&
                   isfinite(guest.DopplerFactor) &&
                   native.LPFDirectCoefficient == guest.LPFDirectCoefficient &&
                   native.ReverbLevel == guest.ReverbLevel);
            assert(guest_matrix[0] >= 0 && guest_matrix[1] >= 0 &&
                   guest_matrix[0] + guest_matrix[1] > 0);
            if (side) assert(previous_left != guest_matrix[0] ||
                             previous_right != guest_matrix[1]);
            previous_left = guest_matrix[0];
            previous_right = guest_matrix[1];
            /* Unsupported DELAY must not silently report simulated results. */
            guest.EmitterToListenerDistance = -9;
            calc(handle + 1, &listener, &emitter, F3DAUDIO_CALCULATE_DELAY, &guest);
            assert(guest.EmitterToListenerDistance == -9);
        }
    }
    puts("PASS X3DAudio 1.0-1.7: native FAudio DSP equals resolved Win64 calls");
    return 0;
}
