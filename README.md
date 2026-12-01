# nt-native-linux

Base experimental de una capa de compatibilidad NT y Win32 integrada en
Linux. El objetivo es ejecutar aplicaciones de Windows en Fedora KDE Plasma
manteniendo el kernel y los controladores de Linux. Cada implementación
reproduce un contrato observable mediante recursos del anfitrión. El objetivo
inicial es x86-64 con gráficos AMD mediante amdgpu y Mesa RADV.

## Modelo 7 — NT Modular Direct (primera entrega experimental)

[Primera tanda de integración Application, Audio, Desktop e Input](docs/model7-first-integration-wave.md).

[Decisión de reutilización y criterios de integración](docs/model7-modular-direct.md).
Reutilizar implementaciones existentes antes de crear equivalentes nuevos.
Primera familia X3DAudio 1.0–1.7: ABI PE Win64 conectada directamente
a FAudio Linux, sin motor DSP propio. No se sustituye NT-Core ni FS4;
las rutas gráficas del Modelo 6 se conservan. Pruebas:
`make check-x3daudio check-pe-x3daudio` (FAudio y MinGW requeridos).

## Modelo 6 — NT Native Direct

Decisión vigente: [NT Native Direct](docs/model6-native-direct.md), evolución del Modelo 5. NT-Graphics unificado, GPU residente, WSI directo sin readback CPU como ruta normal. Integración selectiva con Linux kernel; sin Wine/Proton externo. La primera prueba host D3D12/WSI se ejecuta con `make check-graphics-direct` (sesión gráfica). DXGI directo desde PE implementado experimentalmente (`make check-pe-graphics-direct`), sin certificación física; `present_mode = "diagnostic-readback"` habilita expresamente la ruta experimental anterior. El plan distingue implementación experimental y `direct_dxgi_ready=false` (sin certificación). M6.1 añade caché WSI, envíos Vulkan asíncronos, negociación de superficies Win32 y notificaciones kernel del broker. M6.2 amplía la recreación WSI/DXGI, el recorte fuente, el solapamiento de esperas, la swapchain Vulkan PE experimental, texturas, cómputo y primitivas privadas NTSYNC; no equivale a Vulkan 1.3 ni a proveedores upstream admitidos. Ver la documentación M6 para concesión DRM, NTSYNC, staging upstream y QA física.

### Base conservada del Modelo 5

Desarrollo por dependencias y selección
de proveedores coherentes, preservando el runtime actual y Linux como
kernel. No existe un paquete NT-Wine ni un orden obligatorio por volumen.
Los 24 proyectos siguen inventariados, con su estado y evidencia.

- [Contrato de proveedores](docs/provider-architecture.md)
- [Hoja de ruta por subsistemas](docs/provider-roadmap.md)

Primera implementación de política de módulos: en `[nt]` del perfil,
`dll_external_allow = ["guest_companion.dll"]` restringe las DLL PE locales
(no reemplaza un módulo nativo); `[]` las desactiva y omitir el campo
conserva la resolución histórica. Las reglas se fijan al crear el grafo.
El plan offline expone la restricción seleccionada.
`make check-host-profile-policy check-nt-application` y
`make check-nt-loader-ownership` (MinGW requerido para este último).
No se afirma que DXVK, Wine o VKD3D-Proton estén integrados.

### Admisión experimental M5-02

La opción de perfil `provider_lock` (o variable host
`NT_HOST_PROVIDER_LOCK`) fija un conjunto de DLL PE locales por SHA256.
Formato `1:ID:REV:DLL=SHA256[,DLL=SHA256...]`, con revisión Git de
40 hex y digest SHA256 de 64 hex. Sin rutas ni descargas; máximo 16 DLL.
No reemplaza nativos, no certifica el ABI y no está soportado para
sesiones FS4 supervisadas ni revisiones antiguas. La ausencia del campo
mantiene la política v1. El hash debe obtenerse de un artefacto revisado
y confiable; un hash calculado de código desconocido no autentica el origen.
`make check-nt-provider-lock check-nt-loader-ownership`.
[Avances y criterios de cierre M5-01..10](docs/provider-model5-implementation.md).

## Estado de la base 0.1.0

- `NtQueryPerformanceCounter` en C, respaldado por `CLOCK_BOOTTIME`.
- Un programa de prueba PE32+ AMD64 que llama a esa implementación mediante
  el ABI Microsoft x64. El anfitrión ejecuta el código de un binario de prueba
  generado e incrustado durante el build.
- Un segundo PE de consola, compilado con MinGW-w64, importa
  `ntdll.dll!NtQueryPerformanceCounter`. Linux resuelve esa importación con
  la implementación propia.
- El runtime expone equivalentes con alcance probado en Linux para las 197
  importaciones directas de Mines. Un PE de control verifica la llamada
  Win32 al reloj. Otro abre y pinta una ventana SDL, crea controles y
  resuelve 21 importaciones, incluida `COMCTL32.dll #17`.
- `pe-import-audit` lee las importaciones directas de un PE AMD64 y
  cuenta las que tienen un equivalente registrado.
- Un microbenchmark y un spec RPM para el comando ELF de diagnóstico.
- Existe un primer cargador PE32+ AMD64 con relocaciones DIR64, IAT y
  permisos W^X, más un lanzador Linux con Bubblewrap.
  Se verificaron victoria y derrota de Mines en Linux fuera de pantalla.
  El usuario ha confirmado también ambos finales en su portátil Fedora KDE.
  La revisión posterior amplía los diálogos y los menús a partir de los fallos
  comunicados. El alcance probado se detalla en `docs/mines-compatibility.md`.
  El cargador prepara la plantilla TLS del ejecutable en cada hilo
  invitado. TEB/PEB completos y procesos NT generales siguen pendientes.
- El lanzador proporciona un perfil persistente de usuario para las variables
  `APPDATA`, `LOCALAPPDATA`, `USERPROFILE`, `TEMP` y `TMP`. Se verificó el
  guardado y la recuperación de preferencias de Mines y de un PE independiente.
- Las aplicaciones pueden acceder directamente a carpetas elegidas de Linux
  mediante sus rutas de usuario de Windows. El runtime implementa el
  subconjunto de `SHGetKnownFolderPath` que corresponde a esas carpetas.
- NTDLL, KERNEL32 y KERNELBASE comparten los servicios de reloj y objetos.
  USER32 y el perfil de win32u consultan el mismo escritorio SDL. La IAT y
  el cargador dinámico usan un registro común de módulos y API sets.
  [Capa Kernel/User](docs/kernel-user.md).

`nt-vulkan-probe` comprueba el cargador y los dispositivos Vulkan.
El perfil D3D12 crea dispositivos, colas y recursos a través de vkd3d y
Vulkan. El perfil DXGI enumera adaptadores Vulkan. La ruta experimental de readback de M5 es únicamente diagnóstico explícito; presentación DXGI/WSI desde PE experimental mediante copia exacta o blit GPU->GPU sin readback CPU. El probe M6 comprueba D3D12 sobre imágenes WSI sin copia al CPU (host, no PE).

## Compilar y probar

Para instalar desde GitHub en Fedora x86-64, usa el
[instalador para tu usuario](packaging/fedora/README.md#instalación-para-tu-usuario).

En Linux x86-64 con GCC, GNU Make, GNU binutils, pkg-config, SDL 2, Cairo, libffi y OpenSSL 3 de desarrollo:

```sh
make
make check
make check-pe
make check-pe-image
build/nt-vulkan-probe
make benchmark
# Con MinGW-w64: make check-pe-external (PE de escritorio generado)

```

`make check-pe` requiere que `ld -V` liste `i386pep` y que `objdump -i`
liste `pe-x86-64`. El build genera `build/nt-counter.exe` y
`build/pe-host`. Ejecuta `build/pe-host` para repetir la prueba. El PE
espera una función entregada por el anfitrión y no tiene un punto de entrada
de aplicación Windows convencional. Todas las pruebas se ejecutan en Linux.

Con MinGW-w64 AMD64 instalado, `make check-pe-import` genera los
ejecutables de prueba NT y Win32, muestra sus tablas de importación y
los ejecuta en los anfitriones correspondientes. Cada anfitrión ejecuta
exclusivamente el PE generado e incrustado en el build.

El mismo lanzador sirve para cada EXE compatible. Requiere Bubblewrap.

```sh
build/pe-isolated-run /ruta/al/programa.exe
build/pe-isolated-run --share "Documents=$(xdg-user-dir DOCUMENTS)" /ruta/al/programa.exe
```

El acceso a carpetas de Linux se habilita por lanzamiento. La cobertura
funcional se comprueba con cada aplicación. [Límites y modelo de aislamiento](docs/isolated-loader.md).

Con MinGW-w64 y una sesión Wayland o X11 activa, `make check-desktop`
prueba la ventana desde el anfitrión Linux y desde un PE. En CI se usa
`sh tests/pe/run_wayland.sh make -j2 check-desktop` con Weston.

Usa el auditor para medir la cobertura de un archivo externo.

```sh
make
build/pe-import-audit --unresolved /ruta/a/mines.exe
```

Squadron121 DX12 tiene 324 de 324 importaciones directas con un equivalente
registrado cuando están instalados los backends requeridos. El ejecutable
original completó la prueba Autoplay Lab en 32 niveles sin gráficos, con
28 partidas que despejaron el tablero. El modo gráfico en Codex se detuvo
en la selección de adaptador. El juego requiere Direct3D 12 Feature Level
12_0 y descarta el único adaptador disponible, Mesa lavapipe.
[Cobertura y prueba de arranque](docs/squadron-compatibility.md).

El auditor lee una copia del archivo de hasta 128 MiB. Informa sobre
las importaciones directas y devuelve 0 si todas tienen un equivalente,
1 si quedan llamadas pendientes y 2 si el formato o la lectura fallan.
El indicador opcional añade la biblioteca y el símbolo de cada importación
pendiente.

La prueba Linux y el comando de diagnóstico se compilan por separado del PE.
Puedes probar el destino del paquete sin privilegios con `make install
DESTDIR="$PWD/build-stage" PREFIX=/usr`.

## Navegación

| Ruta | Contenido |
| --- | --- |
| [include/ntnative](include/ntnative) y [src/runtime](src/runtime) | ABI interno y código de compatibilidad |
| [tests](tests) | Contratos, PE controlados y medición en Linux |
| [Arquitectura](docs/architecture.md) | Límites entre el kernel, el runtime y el escritorio |
| [Capa Kernel/User](docs/kernel-user.md) | ABI, objetos compartidos y módulos de Windows |
| [E/S de archivos NT](docs/kernel-user.md#es-síncrona-nativa-del-mismo-handle-continuación-de-pr-61) | Lectura, escritura, metadatos y sincronización sobre handles compartidos |
| [Núcleo NT: estado y criterios](docs/nt-core-readiness.md) | Siete componentes críticos, pruebas y límites pendientes |
| [Base transversal del prototipo NT/Win32](docs/nt-core-prototype-foundations.md) | Estado de las siete bases y nueva capa de secciones compartidas NT/Win32 |
| [Broker NT entre procesos](docs/nt-object-broker.md) | IPC Unix con nombres compartidos, memfd, eventos, semáforos, referencias y pruebas con procesos independientes |
| [Prueba del componente 4 en Fedora físico](scripts/fedora-check-stage4.sh) | Puerta de aceptación que rechaza los tests aislados omitidos y conserva los límites de compatibilidad |
| [Informe NT144 QA Fedora 45 (16-11-2026)](docs/fedora45-nt144qa-validation-2026-11-16.md) | Tres ejecuciones reportadas, matriz por componente, bloqueo reproducible de `KERNEL32.dll!lstrcmpW` y criterios de aceptación para colaboradores |
| [Correcciones y aceptación de Fedora 45](docs/fedora45-qa-remediation.md) | Exportaciones lstrcmpA/W, auditoría PE previa, FluidSynth obligatorio, pruebas de prioridad y clasificación de SKIP |
| [Mediación de alias DOS 8.3](docs/dos83-mediation.md) | Renombrados cooperantes, reconciliación Linux/inotify, comandos y límites |
| [P2.3: FUSE3 + Landlock](docs/dos83-p2-3-fuse.md) | Vista POSIX mediada antes de renombrados, aislamiento de escritura por proceso, [aceptación Fedora](scripts/fedora-p2-3-acceptance.sh) y límites de seguridad |
| [Orden de desarrollo NT](docs/nt-core-development-order.md) | Prioridad acordada 4 → 5 → 2 → 3 → 1 → 6 → 7 y criterios de transición |
| [Reutilización y licencias](docs/reuse.md) | Inventario, fuentes y dependencias |
| [Decisiones](docs/decisions.md) | Fundamento, alcance y condiciones de revisión |
| [Validación](docs/validation.md) | Pruebas realizadas y plan comparativo |
| [Cargador aislado](docs/isolated-loader.md) | Mapeo PE, prueba sintética, ejecución y límites |
| [Compatibilidad de Mines](docs/mines-compatibility.md) | Importaciones, errores y límites verificados en Linux |
| [Backlog](docs/backlog.md) | Tareas ordenadas y definición del siguiente PR |
| [Fedora](packaging/fedora/README.md) | Compilación RPM y validación en VM |
| [AGENTS.md](AGENTS.md) | Instrucciones reproducibles para Codex |

El código y la documentación originales están bajo la [licencia MIT](LICENSE).
Las dependencias de la plataforma conservan sus licencias. La comparación con
Wine, Proton y ReactOS se documenta por separado del código que se ejecuta.

## Paquetes NT de integración experimental (0.1)

[Fuentes, adaptadores host y recetas upstream](integration/nt-packages/README.md).
El kit distribuye el código upstream por dominio NT, sin un subsistema NT-Wine.
Está separado del runtime PE actual: no sustituye Core4, FileSystem4 ni el broker.

```sh
make check-nt-packages         # compila y prueba dependencias presentes
make check-nt-packages-strict  # falla si falta un adaptador o dependencia
```

La integración no descarga ni instala dependencias automáticamente. Los informes
incluidos en `integration/nt-packages/validation/` son evidencia histórica local;
la CI del repositorio y la aceptación física Fedora deben evaluarse por separado.

### Perfil host de E/S (NT-Core, revisión 24/GameMode)

Opcional, solo para el lanzamiento: `NT_HOST_IO_PRIORITY=2 build/pe-isolated-run /ruta/programa.exe`.
El valor es 0–7 (0 es la prioridad best effort mayor); ausente no cambia nada.
Opcionalmente `NT_HOST_PERFORMANCE=1` solicita el perfil performance al servicio del host y `NT_HOST_INHIBIT_IDLE=1` solicita inhibición de pantalla de la sesión. Las cookies se liberan al terminar el lanzador, sin exponer D-Bus al PE. No se necesita GameMode ni se cambia el planificador NT. `make check-host-ioprio check-host-session`. Estado de la selección GameMode: para pruebas; servicios reales Fedora/KDE pendientes.
[Contrato y límites](docs/upstream-24-gamemode.md).

### Lanzador NT-Application (revisión 23/UMU Launcher)

```sh
make check-nt-application
build/ntnative-open --app-id example-game /ruta/app.exe
build/ntnative-open --plan --config perfil.toml
build/ntnative-open --list-runtimes
```

Sin `--app-id` conserva el perfil histórico. Con perfil, usa estado y configuración privados por aplicación. El catálogo local y las revisiones instaladas se seleccionan explícitamente sin descargas ni scripts remotos. Las sesiones supervisadas FS4 no admiten override de perfil o revisión. [Contrato, ejemplos y límites](docs/upstream-23-umu-launcher.md). Estado: para pruebas.

### Gestión de dependencias (NT-Application, revisión 22/Winetricks)

```sh
make check-nt-dependencies
ntnative-deps audit programa.exe --manifest deps.toml
ntnative-deps plan --app-id demo --manifest deps.toml
ntnative-deps install --app-id demo --manifest deps.toml
ntnative-open --app-id demo --deps deps.toml programa.exe
```

Manifiestos TOML de confianza, SHA256, caché offline, ZIP/CAB, publicación sin sobrescritura y verificación previa al arranque. No ejecutar como root o sobre almacenamiento FS4 mediado; no se ejecutan instaladores automáticamente. El motor está para pruebas; Winetricks sigue parcial por catálogo productivo y contratos pendientes. [Contrato y límites](docs/upstream-22-winetricks.md).

### Gestión de perfiles (NT-Application, revisión 21/Bottles)

```sh
make check-nt-profiles
ntnative-profile create demo /ruta/app.exe --template gaming
ntnative-profile clone demo demo-test
ntnative-profile doctor demo
ntnative-profile history demo
ntnative-open --profile demo
```

Importación/exportación, historial y restauración de configuración, sin copiar datos ni permisos. Estado parcial: snapshots de datos, GUI y otras capacidades pendientes. [Contrato y límites](docs/upstream-21-bottles.md).

### Biblioteca, sesiones y versionado (Bottles, segunda fase)

```sh
make check-nt-bottles-lifecycle
ntnative-session run demo --queue-timeout 60
ntnative-session stats demo
ntnative-library list
ntnative-library health
ntnative-library analyze /ruta/app.exe
ntnative-library gui # requiere kdialog opcional
ntnative-profile checkpoint demo stable
ntnative-profile desktop demo --track --install --icon applications-games
```

Seguimiento opt-in de duración del lanzador, cola por ID, parada por pidfd y journal local. Configuraciones versionadas, sin cambios a datos FS4. [Alcance y límites](docs/upstream-21-bottles.md). GUI física pendiente.

### Mantenimiento y aprovisionamiento de perfiles

```sh
ntnative-environment backup demo snapshot-1 --offline-confirm
ntnative-environment restore-new snapshot-1 demo-restored --offline-confirm
ntnative-registry apply --app-id demo --rules registry.toml --offline-confirm
ntnative-provision plan demo
ntnative-provision apply demo --offline-confirm
make check-nt-environment check-host-profile-policy
```

Solo perfiles ordinarios offline; no backing FS4 ni modificación de ACL. Política GPU D3D12 y DLL native-only opcionales. [Contrato y límites](docs/nt-environment-provisioning.md).

### Registro invitado y propiedad de módulos PE

`make check-nt-registry-mutation`; creación/escritura/borrado/enumeración HKCU W, HKLM de solo lectura y rechazo de acceso remoto no implementado. `ntnative-registry convert-wine ~/.wine/user.reg --hive HKCU --key-prefix 'Software\Demo'` produce reglas TOML para revisión. `make check-nt-loader-ownership` comprueba que un módulo nativo no mezcla exportaciones de una DLL externa. [Alcance](docs/nt-subsystem-blockers.md).

`ntnative-provision install-exe ID --file setup.exe --sha256 HASH --offline-confirm` executes an explicit verified AMD64 installer through the native runtime. No MSI engine or installation-success guarantee. `make check-nt-verified-installer`.

[Modelo 7.3: contratos Network y Registry](docs/model7-3-network-registry.md).
