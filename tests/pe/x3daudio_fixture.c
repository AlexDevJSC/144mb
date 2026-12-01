/* SPDX-License-Identifier: MIT */
#include <windows.h>
#include <x3daudio.h>
#include <stddef.h>

_Static_assert(sizeof(X3DAUDIO_LISTENER) == 56 &&
               offsetof(X3DAUDIO_LISTENER, pCone) == 48, "listener layout");
_Static_assert(sizeof(X3DAUDIO_EMITTER) == 128 &&
               offsetof(X3DAUDIO_EMITTER, ChannelCount) == 64 &&
               offsetof(X3DAUDIO_EMITTER, pChannelAzimuths) == 72 &&
               offsetof(X3DAUDIO_EMITTER, pReverbCurve) == 112 &&
               offsetof(X3DAUDIO_EMITTER, DopplerScaler) == 124, "emitter layout");
_Static_assert(sizeof(X3DAUDIO_DSP_SETTINGS) == 56 &&
               offsetof(X3DAUDIO_DSP_SETTINGS, DopplerFactor) == 36 &&
               offsetof(X3DAUDIO_DSP_SETTINGS, EmitterToListenerDistance) == 44,
               "DSP layout");

typedef void (WINAPI *legacy_init)(UINT32, float, BYTE *);
typedef void (WINAPI *calculate)(const BYTE *, const X3DAUDIO_LISTENER *,
                                const X3DAUDIO_EMITTER *, UINT32, X3DAUDIO_DSP_SETTINGS *);

int import_fixture_entry(void)
{
    X3DAUDIO_LISTENER listener = {0};
    X3DAUDIO_EMITTER emitter = {0};
    listener.OrientFront.z = emitter.OrientFront.z = 1;
    listener.OrientTop.y = emitter.OrientTop.y = 1;
    emitter.ChannelCount = 1;
    emitter.CurveDistanceScaler = 10;
    emitter.DopplerScaler = 1;
    emitter.Position.x = 3;
    emitter.Position.z = 4;
    float matrix[2] = {0};
    X3DAUDIO_DSP_SETTINGS out = {0};
    out.pMatrixCoefficients = matrix;
    out.SrcChannelCount = 1;
    out.DstChannelCount = 2;
    const UINT32 flags = X3DAUDIO_CALCULATE_MATRIX | X3DAUDIO_CALCULATE_DOPPLER;
    char name[] = "x3daudio1_0.dll";
    for (unsigned int i = 0; i < 8; ++i) {
        name[10] = (char)('0' + i);
        HMODULE module = LoadLibraryA(name);
        if (!module) return 10 + (int)i;
        FARPROC p = GetProcAddress(module, "X3DAudioInitialize");
        FARPROC q = GetProcAddress(module, "X3DAudioCalculate");
        if (!p || !q || GetProcAddress(module, "Missing")) return 20 + (int)i;
        legacy_init init;
        calculate calc;
        __builtin_memcpy(&init, &p, sizeof(init));
        __builtin_memcpy(&calc, &q, sizeof(calc));
        X3DAUDIO_HANDLE handle;
        init(SPEAKER_STEREO, 343.5f, handle);
        out.EmitterToListenerDistance = -1;
        matrix[0] = matrix[1] = -1;
        calc(handle, &listener, &emitter, flags, &out);
        if (out.EmitterToListenerDistance != 5 || out.DopplerFactor != 1 ||
            !(matrix[0] >= 0 && matrix[1] >= 0 && matrix[0]+matrix[1] > 0))
            return 30 + (int)i;
        float first = matrix[0], second = matrix[1];
        emitter.Position.x = -3;
        /* Static IAT import from x3daudio1_7, with the same native provider. */
        X3DAudioCalculate(handle, &listener, &emitter, flags, &out);
        if (out.EmitterToListenerDistance != 5 ||
            (matrix[0] == first && matrix[1] == second)) return 40 + (int)i;
        emitter.Position.x = 3;
        if (!FreeLibrary(module)) return 50 + (int)i;
    }
    return 0;
}
