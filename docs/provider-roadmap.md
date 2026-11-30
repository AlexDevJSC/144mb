# Hoja de ruta — Modelo 5

Se sustituye el orden obligatorio de menor a mayor volumen por un grafo de
dependencias. Las 24 tecnologías se mantienen inventariadas; la revisión de
un fragmento se registra una sola vez con revisión, ruta y contrato. El estado
integral exige todo el alcance aprovechable acordado, y «para pruebas» solo
se usa después de esa integración, no por una implementación parcial.
No se modifica el estado de Bottles/Winetricks por esta reorganización.

| ID | Entrega | Depende de | Referencias o candidatos | Criterio de aceptación |
| --- | --- | --- | --- | --- |
| M5-01 | Política de módulos v1 | Base Core4/PE | Runtime actual | Decisión nativo/PE/denegado inmutable; pruebas estáticas/dinámicas; casos negativos |
| M5-02 | Contrato de proveedor versionado y conjunto coherente | M5-01 | Wine loader, ReactOS (referencia) | Admitir un proveedor experimental controlado por revisión y hashes, sin fallback por símbolo |
| M5-03 | Snapshot FS4 y restauración en nueva namespace | Autoridad FS4 | Linux/Btrfs y referencias NTFS | Quiesce, ACL, xattrs, ADS, hardlinks, identidad/inodos, recuperación WAL; prueba de dos identidades y crash |
| M5-04 | Registro tipado, seguridad y transacciones | M5-03 para persistencia mediada | Wine registry, ReactOS CM | Migración reversible, concurrencia, tipos, API W/A, broker y pruebas diferenciales |
| M5-05 | COM/OLE/RPC y activación externa | M5-02, M5-04 | Wine ole32/oleaut32/rpcrt4 | CLSID registrado, vida de objetos, guest-call boundary, marshalling y errores |
| M5-06 | Proveedores gráficos coherentes | M5-02 | DXVK, VKD3D-Proton, Wine Vulkan, Mesa | DXGI único, D3D11/D3D12, Vulkan/Wayland swapchain, resize, device loss, AMD físico |
| M5-07 | MSI, EXE, fuentes y redistribuibles | M5-03, M5-04, M5-05; M5-06 para recetas gráficas | Wine MSI, Winetricks, MinGW-w64 | Fixtures MSI/EXE con rollback y postcondiciones, catálogo productivo verificado |
| M5-08 | Integración de aplicaciones y escritorio | Contratos anteriores según función | Bottles, Winetricks, Lutris, UMU, GameMode | Restauración real, gestión gráfica, compatibilidad de recetas y UX KDE |
| M5-09 | Audio, entrada, red y servicios | M5-02 y contratos Core/IO | FAudio, Wine, PipeWire, Linux | API, objetos y fixtures de cada dominio; pruebas de errores y concurrencia |
| M5-10 | QA generalista y distribución | Todas las entregas necesarias al perfil | MinGW-w64, Proton, Wine Staging, MangoHud | CI, RPM, Fedora KDE físico; matriz de aplicaciones reales y pruebas Windows |

M5-03 y M5-06 pueden avanzar en paralelo con M5-04/05 cuando se cumplan sus
propias dependencias. No adelantar sustituciones de proveedores sin M5-02.
La arquitectura no exige terminar todo COM o todo NTFS para cada entrega
acotada de una API independiente.

## Estado de la revisión incremental
[Matriz de implementación y criterios de cierre M5-01..10](provider-model5-implementation.md).
M5-02: lock experimental PE-local, no sustitución de nativos ni certificado
ABI. M5-04: siete API ANSI adicionales. M5-07/08: política de perfil y
denegación del staging EXE incompatible. M5-10: pruebas ampliadas; aceptación
integral pendiente. No se modifica la clasificación de las 24 tecnologías.

## Próxima contribución
M5-02: definir y probar un conjunto proveedor de módulos experimental
con ABI versionada, hashes y ciclo de vida; no activar un backend
gráfico no revisado. Paralelamente M5-03: diseño de quiesce y snapshot
mediante autoridad FS4, nunca abrir backing desde el cliente.
Preservar pruebas históricas de Mines, Core4, FS4, Squadron y los gestores
de aplicaciones. No declarar WoW Forever compatible sin ejecución real.

## Evidencia
M5-01 aporta cambios de código y pruebas, no integración de upstream.
La aceptación del código corresponde a CI y revisión; no se asigna
porcentaje de compatibilidad por líneas añadidas.
