# M7.2 — Primera tanda de integración
Prioridad acordada: Application, Audio, Desktop e Input. Mantener el
runtime directo, el aislamiento y una autoridad por recurso. No crear
un motor alternativo ni ejecutar Wine/Proton externo.

Base: M7.1 fusionado (7420a61289f70ca4c68c9cabdb77f6800b68572e).
Sus tres workflows finalizaron con éxito; el job Linux llegó a ejecutar
el paso de instalación/rollback/restore PE aislado.

## Application
`ntnative-profile import-lutris ID recipe.json --game-dir /ruta --deps reviewed.toml`
migra el bloque game de un documento Lutris en JSON, con argumentos
literales y una ruta confinada a un directorio elegido por el usuario.
Reutiliza el catálogo, perfiles, launcher y validador de manifiestos
de dependencias (estilo Winetricks). No ejecuta acciones de instalador,
descargas, prefijos, runner, scripts o variables de entorno Lutris.
El formato YAML completo, traducción de acciones Winetricks y MSI
completo siguen pendientes. Prueba de catálogo y rechazo de acciones.

## Audio
Se conserva X3DAudio vía FAudio. WinMM waveOut ahora reproduce PCM
S16LE mono/estéreo en SDL, usando el dispositivo de audio real elegido
por SDL (dummy en CI). Soporta abrir/consultar, preparar, encolar,
pausar, reanudar, posición, reset y cerrar, con WHDR_DONE cuando SDL
consume el buffer. No es una medición de reproducción acústica; no
implementa CALLBACK_FUNCTION/WINDOW/EVENT, bucles, waveIn, XAudio2,
WASAPI o todo winmm.dll. El invitado conserva buffer/cabecera hasta DONE.
No se ejecuta código invitado desde el hilo SDL de audio. La salida
se cierra antes de desmontar el escritorio. Prueba PE con PCM real,
estado de cola, consumo y error de cierre prematuro.

## Desktop / Input
Rueda vertical y horizontal se convierten en WM_MOUSEWHEEL y
WM_MOUSEHWHEEL, con delta y coordenadas; se conserva Raw Input NOLEGACY
y la navegación interna de menús. XInput 9.1.0 y 1.1–1.4 resuelven
GetState, SetState y GetCapabilities, con Enable en 1.x. SDL gestiona
mapeo HID, hotplug y vibración si el dispositivo la soporta.
Cuatro slots, packet number solo cambia con nuevo estado; sin mando
se retorna desconectado. No se declaran audio endpoints de mando,
batería, keystroke, DirectInput/HID general, ni garantía de mandos
físicos. Prueba de mando virtual SDL y PE de imports estáticos/dinámicos.

## Validación
`make check-nt-profiles check-desktop check-xinput check-pe-xinput check-pe-waveout`
más regresiones existentes. En CI se usa SDL offscreen/dummy y mando
virtual; no se sustituye prueba real por simulaciones de retorno.
No declarar funcionalidad completa de ningún dominio hasta probar
las cargas objetivo, audio y mandos físicos y escritorio KDE/Wayland.

## Continuación de la misma primera tanda
- Application: además de JSON, admite YAML de Lutris con PyYAML SafeLoader,
  límite de eventos, profundidad y tamaño; sin tags, aliases ni claves
  duplicadas. `ntnative-provision install-lutris ID --recipe recipe.yaml
  --file setup.exe --sha256 HASH --offline-confirm --new-app DEST
  --expect-file C_RELATIVE=HASH` traduce un único wineexec de selección
  local N/A a la transacción existente. No ejecuta Wine ni descarga
  código. Prueba real de instalación aislada por esta ruta.
- Audio: U8/S16/S32 PCM y F32, eventos CALLBACK_EVENT de objetos NT
  locales retenidos (no handles nuevos), señal de apertura/consumo/cierre,
  prueba PE con DuplicateHandle y cierre del original. Los eventos
  brokered, callbacks de código invitado, bucles, captura, WASAPI y
  XAudio2 siguen fuera de este contrato.
- Input: XInput 1.3/1.4 añade batería y pulsaciones obtenidas por sondeo
  con FIFO y repetición, ordinals públicos y GetStateEx ordinal 100.
  No promete eventos más breves que el sondeo, diagonales específicas,
  batería química exacta, dispositivos de audio o DirectInput.
- Desktop: mensajes de foco SDL, consulta GetFocus de ventana principal,
  restauración y maximización. No equivale al modelo global de focus
  multi-thread de Windows, ni concede foco contra el compositor.
La primera revisión del PR #235 se fusionó mientras se ampliaba la rama. Esta continuación conserva el mismo Modelo 7.2 y no requiere revertir main. Los tests previos de
XInput y WinMM pasaron en CI antes de esta ampliación; exigir nuevos
resultados en el HEAD y pruebas físicas, no reutilizar un PASS viejo.

### XAudio2: reuse the existing mixer
Modern xaudio2_8.dll / xaudio2_9.dll factories (exports 1 and 7) now
create Win64 IXAudio2-shaped objects with native FAudio engine, source,
mastering and default-route submix voices. Adapt the packed FAudio
buffer and state structs explicitly; no copy of PCM data or new mixer.
Supported: PCM U8/S16/S32/F32, source submit/loop/start/stop/flush/state,
volume, channel volumes, master matrix, engine start/stop/commit,
performance data, mastering channel mask, IUnknown identity/refcount.
Callbacks, custom routing/effects/XAPO, nondefault device selection,
legacy XAudio2 COM, and WASAPI remain unimplemented; return explicit
errors rather than run guest code on an unregistered mixer thread.
Engine/voice teardown precedes desktop shutdown. PE fixture calls both
factory ABIs and verifies real queued PCM consumption in FAudio dummy
output. Physical audio and CI of this head are required.
References: Wine 11.0 include/xaudio2.idl and dlls/xaudio2_8,9 specs;
FAudio include/FAudio.h (eef1236252441060be18eb4a801c3f4d288c300c).

### Acceptance correction
CI 46646832872 compiled the FAudio bridge, passed XInput and WinMM,
and failed XAudio2 fixture code 12. Upstream FAudio resets totalSamples
at EOS (src/FAudio_internal.c); test now checks non-EOS consumption and
EOS reset independently. Native USEFILTER source/submix filters are
also implemented via FAudio, with a PE round-trip check. This does not
close XAPO or guest mixer callbacks.

Application now also accepts up to eight pinned local EXEs and sixteen
reviewed wineexec tasks with repeated executable IDs, through one atomic
profile transaction. Use repeated --local-file ID=LOCAL_EXE=SHA256.
All payloads are staged before execution; failure of any step prevents
publication. No external downloads, shell, Wine prefix or arbitrary
Winetricks execution. Multi-step PE success and failure tests extend
the existing real isolated lifecycle. MSI engine remains separate.

Desktop focus now reuses the control manager for GetFocus and bounded
SetFocus on the existing desktop owner thread; compositor refusals
remain errors. Clearing focus is tested against SDL notifications.
This is not a Windows multi-thread input-queue implementation.

WASAPI initial shared-mode provider: native COM activation of
MMDeviceEnumerator, default virtual SDL render/capture endpoints,
collection, device IDs, IAudioClient, IAudioRenderClient and
IAudioCaptureClient. PCM/float, bounded buffers, padding, start/stop/reset,
local NT event-driven notification. SDL owns format conversion/transport.
No physical hardware clock is claimed (capture TIMESTAMP_ERROR).
No exclusive mode, endpoint notifications, properties, session manager,
IAudioClient2/3 or endpoint volume yet. No new sandbox permission.
PE fixture exercises render consumption and capture packet on dummy SDL.
References Wine 11.0 mmdeviceapi.idl/audioclient.idl public contracts.

DirectInput8 A/W now exposes native SDL-backed keyboard, mouse and
joystick devices, device/object enumeration, capabilities, data formats,
nonexclusive acquisition, polling, relative mouse and joystick axes,
buttons/POVs and device-wide range. Keyboard maps SDL scancodes to DIK
explicitly. Desktop owns the sole event pump; no global input hook.
Unsupported buffered data, exclusive acquisition, force feedback,
action mapping and arbitrary HID reports remain explicit refusals.
PE fixture validates ABI/device/data-format admission; physical input
and additional state tests are required before promotion.

Native DirectInput acceptance now also opens an SDL virtual joystick,
sets axes/button/POV, acquires the device through the Win64 vtable,
checks state and input loss. This is actual backend state, not a
constant successful result. Physical gamepads, keyboard layouts and
compositor input still need on-device verification.

DirectInput buffered: DIPROP_BUFFERSIZE (0..4096 records per device),
DIDEVICEOBJECTDATA 16/24-byte layouts, timestamps, sequence, peek,
overflow and local NT event notification. Keyboard/mouse changes are
captured from the existing SDL event path; joystick changes are sampled
on Poll/GetDeviceState/GetDeviceData (no claim of intermediate transitions
between polls). Native virtual joystick test checks buffer and peek.

MSI standard local InstallFiles: libmsi resolves Directory, Component,
Feature, FeatureComponents and the reviewed unconditional execution
sequence. plan-msi-standard computes Windows destinations; install-msi-standard
requires explicit per-file SHA256 and publishes via the existing atomic
payload transaction. It refuses conditions, custom actions, alternate
sequences, non-file keypaths and unsupported tables rather than claiming
success. Product registration, uninstall, repair, registry/shortcut/service
actions and full MSI engine remain open. Real msibuild fixture added.

WASAPI process-local sessions: clients join a flow/GUID session; shared
ISimpleAudioVolume gain and mute affect real SDL render mixing, while
IAudioSessionControl exposes state, name, icon and grouping. No additional
mixer-thread mutex. Session notification callbacks, global session manager,
endpoint volume and physical exclusive access remain unsupported.
PE test checks session and volume contracts. No claim of physical output.

Native XAPO subset: CreateAudioVolumeMeter on XAudio2 2.8/2.9 and
CreateAudioReverb on 2.8 create retained IUnknown wrappers of FAudioFX.
SetEffectChain admits a single known native effect with unchanged channel
count; enable/disable, state and volume meter peak/RMS use actual FAudio.
The effect stays alive after the caller releases it. Native reverb uses
default parameters. Guest-defined IXAPO processing, direct IXAPO QI,
CreateFX and 2.9 reverb parameters remain unsupported. PE fixture checks
native meter attachment, enable/disable, parameters and ownership.

Winetricks data-only verb selection: 33 individual D3DX AMD64 names
and two complete groups (d3dx9/d3dx10), mapped to a reviewed manifest
and its dependency closure. ntnative-deps winetricks-verbs lists mappings;
winetricks-plan/fetch/install/verify accepts --verb and --manifest.
The existing SHA256, PE, native DLL ownership and storage gates remain.
No redistributed Microsoft payloads or unverified hashes; these are
recipe selectors, not evidence that the proprietary DLLs execute.
VC redistributable installers, fonts and other non-DLL verbs remain open.

Raw Input device enumeration: GetRawInputDeviceList, registered-device
query, GetRawInputDeviceInfo A/W for the actual logical keyboard/mouse
handles emitted in WM_INPUT; shared SDL-to-Windows scan translation.
Device names are logical NTNative identifiers, not physical HID paths.
Generic USB/Bluetooth HID report descriptors, SetupAPI/HidD and arbitrary
report I/O remain unimplemented; no new host device permissions.

Cross-thread focus: message-only guest queues register their thread IDs
with automatic cleanup. GetGUIThreadInfo and top-level HWND thread
queries use owner snapshots. AttachThreadInput admits owner/worker pairs;
attached worker SetFocus marshals a handle to the SDL owner during its
existing pump, with a bounded 2-second wait. Independent queues see no
focus. Native pthread test verifies attach, clear focus and detach.
No cross-process attach, secondary SDL window owners, complete message
queue merging, keyboard state reset or arbitrary thread-to-thread send.

DirectInput Force Feedback constant force: SDL_Haptic capability check,
CreateEffect, retained effect object, validated Cartesian constant force,
Download/Unload/Start/Stop/status and device reset/pause/stop commands.
Foreground exclusive joystick admission is local to this runtime (not
an OS-wide device lock), and all effects stop on loss of acquisition.
No effect is advertised for a non-haptic device. This is a bounded
constant-force path, not all DirectInput effect types; physical haptic
hardware validation and additional automated tests remain necessary.

## Estado de validación de la revisión ampliada
La base b643a02 superó los tres workflows. En 28bcac6 el job Linux
superó X3DAudio, XInput, WinMM, XAudio2 con medidor nativo, WASAPI
con sesiones y DirectInput con buffer. La compilación de desktop-test
falló por una declaración ausente de GetCurrentThreadId en el fixture;
se usa gettid host para la prueba pthread. El nuevo HEAD requiere CI.
La prueba de dispositivo virtual comprueba que no se anuncie Force
Feedback sin hardware y que CreateEffect falle explícitamente. No es
una validación de fuerza física.

Bloqueos de software aún abiertos: MSI completo y verbos no DLL;
XAudio2 callbacks invitados (provenance/TLS/reentrancia del mixer),
IXAPO general, WASAPI exclusivo real y gestión global de sesiones;
ventanas propiedad de hilos UI secundarios; HID general y demás tipos
de efectos de fuerza. No se reclasifican como simples pruebas físicas.

## Revalidación de contratos M7.2

El commit 2037c1cf347c60003dfe09cfef445d8196b0fd58 superó los tres
workflows (ACL: 46654867527; supervisor: 46654867465; build: 46654867544),
con los cinco jobs del build en verde. El alcance acotado de MSI
InstallFiles, recetas D3DX, XAudio2/medidor FAudioFX, WASAPI compartido,
foco adjunto, DirectInput buffered y Raw Input queda validado en CI.

La revisión de pruebas posterior añade una conversión háptica compartida
entre producción y test (sin duplicar la lógica), casos límite del
formato Win64 DIEFFECT, notificación NT real, desbordamiento de la cola
con transiciones reales de joystick virtual, formato legado de 16 bytes
y cinco iteraciones de aceptación de audio/entrada/escritorio. No hay
resultado de actuador físico en estas pruebas. Los contratos de software
abiertos enumerados arriba no se consideran completados por CI.
