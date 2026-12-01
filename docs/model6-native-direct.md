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

## Primera entrega M6-01 / M6-02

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
