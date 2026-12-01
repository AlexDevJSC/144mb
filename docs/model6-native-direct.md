# Modelo 6 — NT Native Direct

Decisión adoptada por petición del propietario (2026-12-01).
Base: ae181a3c75355f536525378c784f266592cecfc4, PR #228.
Evoluciona el Modelo 5, no lo elimina. Los hitos M5, contratos y resultados
previos se conservan; no se reclasifica como integrado lo no probado.

## Objetivo y límites

Ruta lógica: PE AMD64 -> NT-Graphics -> GPU -> compositor/pantalla.
Las instrucciones x86-64 siguen ejecutándose directamente en CPU.
NT-Graphics conserva una autoridad de dispositivo, colas, imágenes,
sincronización y DXGI. Adaptar Direct3D a Vulkan es una traducción de
API, no emulación de CPU/GPU. El driver Linux/Mesa/RADV y el kernel
amdgpu/DRM conservan su responsabilidad. El compositor KWin puede
componer o copiar imágenes por razones propias; no prometer direct scanout.
No exigir que DXVK/VKD3D-Proton estén implementados en el kernel.
Enlazar, adaptar o sustituir un proveedor solo tras verificar su ABI,
licencia y pruebas como conjunto coherente, sin duplicar autoridades.
No ejecutar Wine/Proton externo; no copiar código con licencia
incompatible al runtime MIT.

El límite usuario/kernel sigue el beneficio medible:

| Dominio | Autoridad |
| --- | --- |
| CPU/PE | cargador y ABI NT en usuario; instrucciones CPU nativas |
| Planificación/esperas | Linux, ntsync donde esté disponible; Core4 y broker según contratos |
| Memoria | Linux VM, secciones NT, mapeos y permisos existentes |
| I/O y seguridad | FS4/ACL/SELinux, VFS, sin abrir backing desde cliente |
| Gráficos | NT-Graphics en usuario; Vulkan/Mesa/DRM/amdgpu; KWin |
| Escritorio | NT-Desktop, misma ventana HWND; SDL para eventos y 2D; no framebuffer CPU por fotograma 3D |

Un driver AMD propio de Direct3D sin Vulkan sería otro proyecto,
solo candidato si una medición demuestra que el proveedor es el cuello.
No se añaden módulos de kernel sin necesidad, ABI estable, modelo de
amenazas, aislamiento y resultados verificables. No ampliar permisos
DRM, desactivar SELinux, ni usar acceso DRM master directo desde un PE.

## Primera entrega M6-01 / M6-02 (histórica)

La política de presentación es inmutable desde la primera fábrica DXGI.
En el perfil actual:

    [nt]
    present_mode = "direct"

El valor por defecto es direct. Mientras no haya ruta DXGI WSI integrada,
CreateSwapChain[ForHwnd] devuelve DXGI_ERROR_UNSUPPORTED con salida nula.
No se finge un Present exitoso, no se hace fallback automático.
Para pruebas controladas se conserva:

    [nt]
    present_mode = "diagnostic-readback"

NT_HOST_PRESENT_MODE acepta exactamente direct o diagnostic-readback.
El lanzador valida y pasa la variable al sandbox; no se admite override
en FS4 supervisado ni runtimes fijados antiguos. El plan informa
direct_dxgi_ready=false. Es una política funcional, no frontera de
seguridad ante código invitado dentro del proceso. GDI 2D sigue intacto.
Consecuencia: un juego que solo pudiera usar el swapchain experimental
de M5 necesitará opt-in diagnóstico hasta integrar M6-03.

Prueba host real (no PE, no DXGI): src/tools/graphics_direct_probe.c.
Crea una ventana Vulkan SDL, solicita extensiones de superficie al
libvkd3d, crea dispositivo D3D12 con VK_KHR_swapchain y la misma cola,
envuelve las VkImage de WSI como ID3D12Resource con la API pública
vkd3d_create_image_resource, renderiza dos colores con D3D12 y presenta
la misma imagen mediante vkQueuePresentKHR. SDL no pinta los píxeles.
No usa Map, CopyResource, readback ni una imagen intermedia del runtime.
El compositor puede realizar sus propias operaciones.
La prueba es deliberadamente síncrona y no sirve como benchmark de FPS.
Falla si no hay superficie, GPU apropiada, formato, cola o recursos.
No cae en lavapipe por defecto; CPU requiere NT_HOST_GPU_PREFERENCE=cpu
para CI explícita. Los objetos no cruzan a código PE todavía.
Referencia ABI: libvkd3d API >=1.2 y Vulkan WSI. Código MIT original.

    # Fedora KDE, como usuario habitual; requiere SDL2 y Vulkan + vkd3d dev:
    NT_HOST_GPU_PREFERENCE=amd make check-graphics-direct
    make check-host-profile-policy check-nt-application
    make check-pe-graphics

La primera prueba debe ejecutarse en una sesión gráfica real o entorno
CI de WSI. CI usa Xvfb y Lavapipe para comprobar funcionalidad software;
no acredita Wayland/KDE ni hardware AMD. En Fedora físico usar el
backend Wayland SDL si está disponible y registrar el GPU indicado.
El último target verifica PE Vulkan, rechazo directo aún no implementado
y readback explícito. No sustituir este rechazo por éxito hasta probar
la ruta directa real desde un PE.

## Segunda entrega — integración experimental M6-01..07

La ruta directa ya tiene implementación PE/DXGI en `dxgi_wsi.inc`.
No confundir con el probe host de la primera entrega. Se preserva HWND
y su autoridad NT; se sustituye temporalmente su ventana SDL software
por una ventana SDL Vulkan (Wayland/X11). No hay composición GDI sobre
el swapchain 3D. Al liberar la cadena se restaura la ventana software.
Los backbuffers lógicos son imágenes VkImage con memoria GPU local
envueltas como ID3D12Resource con la API pública libvkd3d. Present se
traduce a COPY_SOURCE; una operación vkCmdBlitImage entrega el buffer
lógico a la imagen WSI adquirida, permite escalado y conversión RGBA/BGRA,
y transiciona a PRESENT_SRC_KHR. Cero readback CPU del runtime; una
copia GPU->GPU, no zero-copy global. FIFO, semáforos por imagen,
fences por buffer, y espera D3D12 antes de blit. No se espera la cola
completa cada fotograma; aún hay sincronización CPU, y no se garantiza
rendimiento superior. Resize valida referencias; si la recreación falla,
se invalida la cadena sin fallback. Límites de memoria, dimensiones,
cadenas y tiempo de espera. Sin HDR, tearing, modos avanzados ni
compatibilidad completa con D3D12. La telemetría registra frames,
bytes GPU, bytes de píxeles CPU, esperas y tiempo de llamada Present.

`make check-pe-graphics-direct` ejecuta PE con creación DXGI HWND,
presentación múltiple y resize. `make check-pe-graphics` conserva rechazo
offscreen, diagnóstico explícito y prueba del puente Vulkan Win64.
Este último incorpora 23 exports adicionales de buffer/memoria,
pool/command buffer, fill/copy, map y fence/submit con validación de
propiedad y límites; la ejecución síncrona demuestra transferencia,
no implementa Vulkan 1.3 completo. No se admite todavía DXVK/VKD3D-Proton.

Acceso GPU opt-in por perfil, ejemplo (verificar nodo real mediante
lspci y /dev/dri/by-path; no se supone que renderD128 sea AMD):

    [nt]
    gpu_preference = "amd"
    gpu_render_node = "renderD128"
    present_mode = "direct"
    gpu_sync = "nt-event"

Solo se concede el render node seleccionado, validado como dispositivo
DRM de carácter, y su árbol sysfs de dispositivo en solo lectura.
No card*, ni DRM master, ni quitar SELinux, ni ampliar FS4 supervisado.
El plan indica implementación experimental pero readiness no certificada.
`gpu_sync = "ntsync"` solicita explícitamente el UAPI de Linux para los
eventos privados de fences gráficos, no para todos los objetos NT.
Requiere header de distribución y /dev/ntsync autorizado; no hay
fallback silencioso. Ver `make check-nt-kernel-event-required`. La
prueba opcional distingue SKIP; no se cuenta como éxito del kernel real.
Referencia: Linux v6.14, include/uapi/linux/ntsync.h, commit
38fec10eb60d687e30c8c6b5420d86e8149f7557.

### Familia upstream
Preparación explícita de DXVK 2.4.1 (0cf05780abd7250c2cd713b7749cf32180157cf5)
y VKD3D-Proton 2.13 (81ac2f2cc689fe6b0b729bf4eebfc3580b4b4fb9).
Se seleccionaron versiones concretas con DXGI compartido, no se afirma
que sean las últimas. El script `scripts/model6-provider-stage.py`
obtiene las revisiones/submódulos, compila PE64 con Meson/MinGW,
registra hashes/licencias y audita importaciones en staging privado.
No instala ni ejecuta DLL, y no modifica autoridad gráfica del runtime.
Requiere Internet, toolchain cross, Meson, Ninja y herramientas SPIR-V.
Los binarios reales, cierre de imports transitivos, ABI Vulkan Win64
1.3/WSI/extensiones, revisión de licencias transitivas y pruebas de
juegos son gates pendientes; un manifest STAGED no significa ADMITTED.
No se incluyen fuentes LGPL o zlib en archivos MIT del runtime.

    make build/pe-import-audit
    python3 scripts/model6-provider-stage.py --stage /ruta/nueva/staging

### Evidencia
CI de fe9c6c6: Linux y host D3D12 WSI (dos frames, Lavapipe/X11) correctos,
Fedora falló en fixture DXGI diagnóstico (62). Revisión intermedia
12b431d: etapas Linux M6 D3D12 WSI y PE ABI/readback, regresiones M5,
FS4, Windows scheduler y supervisor completadas correctamente;
RPM Fedora compilado, instalación y UBSan todavía en curso al consultar.
No certificar HEAD final por evidencia de un commit anterior.
Prueba física explícita (no ejecutada por CI):

    python3 scripts/model6-qa.py --gpu amd --report /ruta/nueva/informe --render-node renderD128

Elegir el nodo real, añadir --ntsync solo si autorizado. Los logs
registran GPU, versión, tiempos, telemetría, estado y SHA256. Los tiempos
son de proceso/fixture, no FPS comparables de juego; los modos realizan
cargas distintas. No se ejecutan juegos automáticamente. Windows y
Mines/Squadron/WoW Forever quedan NOT_RUN hasta prueba real.

## Plan por dependencias

| ID | Entrega | Criterio |
| --- | --- | --- |
| M6-01 | Política y autoridad directas | Una ruta elegida, sin fallback silencioso, plan, negativas |
| M6-02 | Prueba de GPU/WSI con D3D12 | Dos imágenes presentadas, cero bytes de píxeles leídos a CPU por NT |
| M6-03 | Integrar DXGI HWND con WSI | Un HWND, autoridad de superficie, destrucción ordenada, cola y recursos del mismo dispositivo; PE real Present/resize, sin readback |
| M6-04 | Escalado a videojuegos | Semáforos, múltiples frames en vuelo, formatos, resize, occlusion/device loss, medición de latencia |
| M6-05 | Familia gráfica upstream coherente | D3D11/12, DXGI, Vulkan Win64 extensiones; proveedores revisados DXVK/VKD3D-Proton sin mezcla de objetos |
| M6-06 | Kernel selectivo | Justificar mejoras por benchmark y conservar ACL/FS4/Core4; no portar API de usuario a ring 0 |
| M6-07 | Validación diferencial y física | Mines, Squadron, WoW Forever según compatibilidad; AMD real Fedora KDE, Windows como referencia |

No se pierden M5-03/04/05/07/08/09/10 (FS4, registro KTM, COM/RPC, MSI,
aplicaciones, servicios, distribución). M6-03 puede avanzar en paralelo.
La transición M6-02 a M6-03 debe resolver la diferencia entre índice
de backbuffer DXGI y adquisición WSI, formato/extent y propiedad HWND.
Si se requiere una copia GPU->GPU, contabilizarla; prohibido usar
readback CPU como ruta normal. No garantizar zero-copy global.

## Evidencia y mediciones

CI de ae181a3: ACL y supervisor correctos, gates Linux de registro,
MSI real (2 casos), COM, loader y FS4 correctos. Build and test falló
en Ubuntu y Fedora por include vk_video de las cabeceras Vulkan para
MinGW; se corrige copiando solo headers Vulkan/vk_video al build PE,
no headers libc Linux. El test de presentación no llegó a ejecutarse.
Esta revisión requiere CI propia. El contenedor actual no tiene
SDK Vulkan/SDL ni MinGW, por lo que no se certifica el nuevo probe
localmente. El resultado de Lavapipe no sustituye pruebas AMD.

Medir con mismo juego, escena, resolución, driver, GPU, modo de energía,
present mode y número de frames; reportar p50/p95/p99 frametime, FPS,
CPU, GPU, RAM/VRAM, bytes readback por frame, copies GPU, latencia y
errores. Comparar misma versión y mismos requisitos de calidad.
Un fotograma 3840x2160 RGBA8 contiene 33.177.600 bytes; a 60 FPS
una copia completa equivale a 1.99 GB/s teóricos. No afirmar FPS por ello.

## Modelo 6.1 — M6-04, M6-05 y M6-06

Base main: 5be54329f40232910795e6f90b1b5bc2bb21f6b0 (PR #228 fusionado).
La revisión 12b431d de M6 superó los tres workflows; esto no acredita
esta revisión nueva ni el hardware físico.

### M6-04
Se conserva una sola transferencia GPU->GPU, sin readback. Selección de
formato WSI prioriza el formato lógico. Si formato y extensión coinciden
se usa vkCmdCopyImage; de lo contrario, vkCmdBlitImage. Se cachea un
command buffer por par backbuffer lógico / imagen WSI (máximo 4 x 8);
reutilización tras fence; recreación completa en resize. El fixture
real presenta 26 fotogramas, más que la capacidad de la caché por cadena.
Telemetría: copy_frames, blit_frames, recorded, cache_hits, blocked_fences,
d3d12_wait_ns, bytes CPU=0. No se declaran aumentos de FPS.
Se consulta fence antes de bloquear; la ordenación D3D12 se conserva:
vkd3d_acquire_vk_queue no garantiza drenar ops pendientes en todas las
versiones de libvkd3d (referencia ValveSoftware/vkd3d proton_7.0,
libs/vkd3d/command.c). No se elimina el fence de interoperabilidad.
FIFO y espera de reutilización de buffer siguen siendo limitaciones.

### M6-05
Envío Vulkan real asíncrono: máximo 16 batches pendientes por dispositivo,
16 semáforos binarios, fences propios para submit sin fence y retiro
por vkGetFenceStatus. WaitForFences copia y fija sus handles, libera el
mutex global durante la espera y evita destrucción/reset concurrente;
timeout acotado a diez segundos. Los objetos pendientes no se liberan
ni se reutilizan prematuramente. Se admite signal->wait y se rechaza
wait-before-signal, resignal sin consumo y semáforos ajenos. El fixture
PE verifica copia/fill, señalización y negativas. Es un subconjunto
conservador, no Vulkan conforme ni soporte timeline.

VK_KHR_surface y VK_KHR_win32_surface: negociación explícita de extensiones,
traducción de requisitos SDL, lease HWND único, consultas de soporte,
capacidades, formatos y modos; prueba PE en Xvfb. No se anuncia todavía
VK_KHR_swapchain para invitado; crear/destruir superficies requiere
hilo propietario del escritorio. DXGI nativo conserva su WSI independiente.

Se recupera el staging de las revisiones fijadas DXVK 2.4.1
(0cf05780abd7250c2cd713b7749cf32180157cf5) y VKD3D-Proton 2.13
(81ac2f2cc689fe6b0b729bf4eebfc3580b4b4fb9) con workflow dedicado.
Conserva SHA256, submódulos, licencias y logs de auditoría. Una arista
a módulo hermano es candidata no verificada, no prueba de export.
No se ejecutan DLL ni se cambia la autoridad de módulos reservados.
Las licencias y compatibilidad transitivas, Vulkan 1.3, swapchain,
pipeline/imagen/descriptor y ejecución upstream siguen pendientes.

### M6-06
Broker IPC v2: generación atómica compartida en el gate y FUTEX_WAKE
después de señal/evento/semaphore release. Las esperas mixtas usan
futex_waitv sobre generación local + compartida, muestreada antes
de comprobar estado bajo el gate. No se transfiere autoridad de consumo
al futex: WaitAll, auto-reset, APC y validación de HANDLE siguen bajo
el contrato previo. Watchdog 100ms para muerte de propietario; fallback
10ms si kernel/sandbox no permite futex_waitv. Broker y runtime deben
actualizarse juntos; v1 se rechaza. Prueba mixta local/remota.
NTSYNC: eventos privados gráficos comparten una namespace de kernel
mediante dup de la descripción abierta; WaitAny/WaitAll real bajo UAPI.
No se convierte todavía todo el espacio de objetos NT a NTSYNC.
El render node explícito se valida además por sysfs real y vendor PCI
si hay preferencia AMD/Intel/NVIDIA. Sin DRM master, privilegios,
cambios SELinux ni apertura de FS4 supervisado.

Pruebas:
    make -j2 check check-pe
    make check-object-broker check-host-profile-policy
    make check-nt-kernel-event
    make check-nt-kernel-event-required  # falla si no hay NTSYNC físico
    NT_HOST_GPU_PREFERENCE=amd make check-pe-graphics-direct check-pe-vulkan-wsi
    python3 scripts/model6-provider-stage.py --stage /ruta/nueva/staging

La CI es virtual; ejecutar última revisión en Fedora KDE/RADV y registrar
vendor, resolución, backend, latencia, caché y fotogramas antes de
clasificar rendimiento o compatibilidad de juego.


## Modelo 6.2 — M6-03/04/05/06

PR #231, rama feature/m6-2-wsi-upstream-sync, sobre main 9a244c3
(PR #229 fusionado). Mantiene las autoridades, aislamiento y licencias.
No se afirma conformidad DXGI/Vulkan general ni certificación física.

### M6-03: DXGI y ventanas
ResizeTarget windowed usa SetWindowPos sin cambiar modo de pantalla.
La recreación WSI usa oldSwapchain tras retirar la cola, conserva HWND,
SDL lease, superficie, recursos D3D12 lógicos e índice actual. OUT_OF_DATE
requiere retry; SUBOPTIMAL marca refresh. SURFACE_LOST se distingue y
no se disfraza de éxito. Si Vulkan retira oldSwapchain y falla la creación,
la cadena se invalida. SetSourceSize acotado al tamaño del buffer,
recorte desde (0,0), invalida caché, ResizeBuffers restaura extensión.
No hay fullscreen exclusivo, HDR, tearing ni waitable-object latency.
Fixture PE: 27 Present, identidad COM antes/después de ResizeTarget,
SetSourceSize válido y rechazo fuera de rango, resize y caché.

### M6-04: latencia, rendimiento y medición
Se envía primero Signal D3D12; se solapa la espera WSI/acquire con el
trabajo D3D12 pendiente. Antes de leer el buffer se comprueba/completa
el fence de interoperabilidad. Si cualquier sincronización falla se
cuarentenan recursos; no se elimina la garantía de orden de libvkd3d.
Se registra espera residual D3D12, bytes de región fuente, copia/blit,
cache hits, refreshes. NT_GRAPHICS_MEASURE=1 genera hasta 256 muestras
por cadena. El fixture 720p usa el mismo EXE para ambos modos, 122
Present correctos, descarta 12 muestras de calentamiento y calcula
p50/p95/p99/media. Compara duración CPU de Present, no FPS ni latencia
de escaneo; FIFO y readback tienen pacing distinto.

    python3 scripts/model6-present-benchmark.py --gpu amd --repeat 3 --report /ruta/nueva/benchmark

CI de software con Xvfb/Lavapipe y artefacto JSON/logs; no sustituye
medición en AMD/RADV/KDE. No prometer ganancia porcentual.

### M6-05: Vulkan PE y upstream
El opt-in de perfil `vulkan_experimental_swapchain = true` (o variable
host NT_VULKAN_EXPERIMENTAL_SWAPCHAIN=1) habilita la negociación
experimental VK_KHR_swapchain sobre superficie Win32 ya existente.
Solo runtime actual no supervisado; no cambia permisos DRM/FS4.
Usa VkSwapchainKHR e imágenes WSI reales, un swapchain activo por
superficie, hasta 8 imágenes, FIFO, RGBA/BGRA8, transferencia destino,
cola exclusiva, acquire con fence real, semáforo binario, clear,
transición de layout y Present. Se retiran waits de semáforo con una
submission vacía/fence antes de Present para no prestar semáforos al
motor de presentación; no es una ruta de baja latencia final.
oldSwapchain se retira de forma explícita, sin admitir adquisición
posterior; el dueño conserva la cadena hasta destruirla. No se admiten
todos los formatos/usos/extensiones ni acquire2, timeline, multi-swap.
Se limita la API anunciada a 1.0; se rechazan features no implementadas.
No es conformidad Vulkan 1.0 completa.

Se añaden 9 operaciones reales de imagen/vista y consultas: imágenes
2D RGBA/BGRA8 de un nivel/capa, memoria vinculada sin alias, vistas,
clear, layout y copy image->buffer. Un buffer y una imagen por
asignación, ownership de cola conservador. El fixture verifica los
256 bytes de una textura GPU, readback solo para prueba.
Se añaden 15 operaciones de shader/cómputo: SPIR-V 1.0, descriptor
storage buffer (un binding/una set), pipeline layout, shader module,
compute pipeline y dispatch. Fixture compila GLSL propio a SPIR-V con
glslangValidator y verifica 64 palabras escritas por el shader.
No gráficos rasterizados Vulkan, pipelines gráficos, descriptor
indexing, render passes, dynamic rendering, sincronización2 ni Vulkan
1.3. No se ha implementado validación SPIR-V completa; código invitado
se prueba en fixture confiable, no se considera frontera de seguridad.

Upstream: se añade mingw-w64-tools para WIDL, explícito preflight
y logging de fallos de Meson. CI 46618440316 completó la compilación
y auditoría de DXVK 2.4.1 + VKD3D-Proton 2.13; artefacto 15471917399
contiene manifest, hashes y logs, no distribución de DLL. Estado
STAGED_NOT_ADMITTED. Se conservan revisiones y licencias, no se ejecuta
Wine/Proton externo. Falta cierre y prueba ABI de todos los imports,
admisión de familia coherente y ejecución real.

### M6-06: kernel
La capa privada NTSYNC usa el UAPI del sistema (Linux v6.14, ntsync.h
y Documentation/userspace-api/ntsync.rst). Se amplía creación de
eventos manuales/auto, reset, semáforos con release/query y mutex
recursivo con unlock/abandon. Espera múltiple distingue READY, TIMEOUT,
ABANDONED (adquisición ocurrió) y ERROR. Prueba real WaitAll mixto,
overflow, recursión y abandono. Aún no se mueve autoridad global de
HANDLEs, APC, broker, hilos/procesos a NTSYNC. La ruta privada anterior
de fences sigue usando NTSYNC si se elige; el resto conserva el backend
existente. No afirmar prueba física cuando /dev/ntsync no existe.

    make check-pe-graphics-direct check-pe-vulkan-wsi check-pe-vulkan-compute
    make check-nt-kernel-event-required
    python3 scripts/model6-qa.py --gpu amd --report /ruta/nueva/informe --render-node renderD128 --ntsync --benchmark

Elegir nodo real y disponer de permiso; `--ntsync` requiere dispositivo
físico, no activar si no está autorizado. El target requerido falla si
falta. No se cambia SELinux ni se instalan módulos propios.

### Evidencia intermedia
Revisión 09eea32: workflow 46620050654, job linux 142547263896, etapas
M6 D3D12 direct Vulkan WSI y M6 PE ABI/readback/compute en verde;
host prueba 2 frames, PE DXGI 27 frames (2 + 25) con CPU pixel bytes=0,
una recreación WSI; PE guest swapchain y compute ejecutados. Vulkan
transfer texture fixture incluido en ese commit. El resto del workflow
se canceló al subir nuevas revisiones. Las optimizaciones de solapamiento,
recorte, oldSwapchain guest y benchmark CI se incorporaron después:
requieren su propia validación. No acreditar HEAD nuevo con CI anterior.
Contenedor local: GCC 14.2, kernel 6.18.64, sin SDK Vulkan/SDL/vkd3d,
MinGW, DNS GitHub ni /dev/ntsync. Sin mediciones físicas.

## Modelo 6.2.1 — subida de imágenes y auditoría de familia

Continuación de #231 fusionado en b2beff1. Dos exports Vulkan nuevos:
vkCmdCopyBufferToImage copia realmente un buffer transfer-source a una
imagen 2D RGBA/BGRA8 completa, con memoria vinculada, layout explícito,
región única y límites validados; vkResetCommandPool recicla buffers
retirados y elimina referencias registradas sin sustituir sus handles.
No se amplía la versión Vulkan anunciada, ni el acceso al kernel.
El fixture PE existente verifica clear, subida de 256 bytes no uniformes,
readback exacto, rechazo de offset fuera de rango y reutilización del pool.
No se añade readback a la ruta de presentación.

La auditoría PE añade --all-imports y --exports (sin mapear/ejecutar DLL).
El manifest schema 2 clasifica aristas por símbolo exacto, ordinal, módulo
hermano, forwarder, coincidencia nativa o ausencia. Una DLL hermana tiene
precedencia en la hipótesis de familia upstream, aunque exista un export
nativo homónimo. Los forwarders permanecen sin resolver; el manifest no
prueba ABI, imports dinámicos, delay-load, inicialización ni licencias
transitivas y no concede admisión. Pruebas sintéticas de tablas PE y
clasificación incluidas. El PR nuevo requiere CI propia; no acredita
hardware real ni ejecución de DXVK/VKD3D-Proton.
