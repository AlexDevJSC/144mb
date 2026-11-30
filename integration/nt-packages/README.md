# NT Native Linux — paquete de integración 0.1 experimental

Base de trabajo para Fedora KDE x86-64, repositorio AlexDevJSC/144mb, revisión de referencia `7ed68166981d1f42291f0deedccc332209d237d6` (consultada, no modificada). No existe NT-Wine: el código upstream se asigna a sus dominios NT y se recompone para conservar la cohesión original. Un solo runtime por proceso invitado. Los adaptadores host son experimentales y no implementan automáticamente API Win32.

## Compilar

```sh
make check                 # compila las dependencias presentes y ejecuta pruebas
make strict                # exige todos los adaptadores; falla si falta una dependencia
bash packaging/fedora/dependencies.sh  # muestra propuesta de paquetes, no instala
# bash packaging/fedora/dependencies.sh --install  # instalación explícita y con sudo
```

`build/libntintegration.so` y `build/libnt_*.a` contienen únicamente adaptadores compilados. `build/ntintegration-features.h` indica qué símbolos existen; `build/build-report.json` enumera SKIP y errores. La cabecera `include/ntintegration.h` expone interfaces host C, NO funciones con ABI Microsoft x64. No enlazar dos motores de objetos/seguridad/registro para un mismo proceso. Los adaptadores no están conectados a las exportaciones PE de 144mb. La política host I/O de NT-Core sí se conecta al lanzador Linux (no al ABI PE). No llamar desde código no confiable sin pasar por el supervisor y validar argumentos. `make check` prueba un subconjunto, no todas las funciones. `make strict` comprueba disponibilidad/compilación, no acredita paridad Windows.

## Paquetes y fuentes upstream

`modules.json` lista cada adaptador y su alcance. `upstream-sources.json` contiene el inventario de fuentes; cada receta indica URL, licencia/política y comando. No incluye binarios ni copias completas de Wine, ReactOS, Proton, DXVK o VKD3D-Proton. El importador copia **código real** desde un checkout local al commit elegido, retiene licencias, guarda hashes, distribuye los ficheros y permite reconstruir un árbol exacto para compilar con las herramientas upstream. No convierte código ni aplica parches automáticamente. Los nombres internos de Wine permanecen; son ABI y herramientas upstream, no el nombre de un paquete NT-Wine.

Ejemplo de uso con Wine (seleccionar y registrar un commit aprobado):

```sh
git clone https://github.com/wine-mirror/wine.git ../upstream-wine
SHA=$(git -C ../upstream-wine rev-parse HEAD)
python3 tools/source_layout.py import wine ../upstream-wine "$SHA" vendor/wine
python3 tools/source_layout.py assemble vendor/wine build/wine-source
# El árbol ya está reconstruido. El build Wine completo exige su propia toolchain,
# configure, dependencias y pruebas; no se ejecuta ni instala por defecto.
```

La disposición en disco separa cada archivo por dominio (incluyendo Wine Server, NTDLL, kernelbase y DLLs Win32). El build recompone rutas upstream, porque los includes, generadores, Makefile y enlaces internos de Wine requieren dicha estructura. No separar binarios interdependientes como runtimes distintos. Los ficheros sin clasificación específica van a NT-API o NT-Build. Cada submódulo se registra como ausente y la reconstrucción se bloquea si faltan submódulos: importarlos y verificar el árbol real antes de cualquier build de Proton, DXVK o VKD3D. ReactOS se conserva como referencia en NT-Research, no se compila junto al núcleo MIT. Los parches deben evaluarse, aplicarse a una rama versionada y probarse antes de importarlos como un nuevo SHA. No copiar código propietario (dgVoodoo2 es referencia funcional). No introducir bypass de anticheat ni drivers Windows.

## Integración con 144mb

```sh
bash tools/integrate_repo.sh /ruta/a/144mb
make -C /ruta/a/144mb/integration/nt-packages check
```

Copia a un subdirectorio nuevo sin modificar el Makefile original ni sustituir componentes. Consultar `integration/144mb-map.tsv`. Para integrar de verdad, enlazar el adaptador elegido en una rama, definir ownership de objetos y errores, crear un fixture PE y una prueba diferencial Windows, ejecutar CI y validar en Fedora físico. Mantener el broker/FS4 como autoridad para su dominio hasta demostrar equivalencia del reemplazo. El registro SQLite es un KV experimental, no debe sustituir el registro Wine en producción. La ABI NTSYNC se debe obtener de los headers del Fedora de destino: este kit únicamente abre el dispositivo; referencia https://docs.kernel.org/userspace-api/ntsync.html. Los scripts de KDE, systemd y sandbox no se instalan de forma automática.

## Próximas integraciones (aún no hechas)

1. Importación de un SHA real de Wine, compilación base reproducible y pruebas upstream, antes de modificar la distribución lógica.
2. Seleccionar parches Proton y ReactOS de licencia compatible; resolver dependencias y conservar una autoridad por recurso.
3. Conectar un único backend de NTSYNC con el Object Manager y sus derechos; comparar WaitAny/WaitAll y abandono de mutexes contra Windows.
4. Puente de FileSystem4 y seguridad canónica hacia el runtime elegido. Ninguna apertura directa debe eludir el broker ni las ACL.
5. Integrar DXVK y VKD3D-Proton construidos como PE, misma versión DXGI, backend RADV; validar Present, resize y recuperación.
6. Integrar audio/entrada/COM/red/registro según contratos y dependencias del cliente objetivo.
7. Aceptación KDE/Wayland/SELinux/Bubblewrap y compatibilidad real de aplicaciones. WoW Forever requiere inspección del cliente real antes de establecer prioridades de DLL/arquitectura.

La versión inicial del kit no había sido subida ni probado un EXE con el kit. Las pruebas de layout usan un repositorio git sintético. Se conservan las licencias upstream (Wine LGPL y excepciones, ReactOS mixto GPL/LGPL y otras, DXVK Zlib, demás según fuentes). La licencia MIT solo cubre los archivos originales del kit.

## 24 — GameMode

Estado: para pruebas. `NT_HOST_IO_PRIORITY=2`, `NT_HOST_PERFORMANCE=1` y `NT_HOST_INHIBIT_IDLE=1` habilitan hints host opcionales; se conserva una política explícita y no hay privilegios extra. `make check-host-ioprio check-host-session` desde la raíz prueba el contrato y el ciclo de vida con doble D-Bus. [Revisión y alcance](../../docs/upstream-24-gamemode.md).

## 23 — UMU Launcher

Estado: para pruebas. `ntnative-open` es el lanzador host integrado en Make/RPM e instalador Fedora. Perfiles XDG privados opcionales, TOML estricto, catálogo/alias local, pin de revisión instalada, plan offline, y delegación al backend PE aislado existente. No requiere Steam, UMU ni Proton. `make check-nt-application` desde la raíz. [Contrato y alcance](../../docs/upstream-23-umu-launcher.md).

## 22 — Winetricks

Motor de recetas para pruebas; integración Winetricks parcial. `ntnative-deps` gestiona dependencias PE AMD64 declarativas, caché verificada, adquisición explícita, ZIP/CAB, y comprobación previa al lanzamiento. No instala redistribuibles sin manifiesto revisado ni ejecuta scripts remotos. `make check-nt-dependencies check-nt-dependencies-pe` desde la raíz (el segundo requiere MinGW). [Contrato y alcance](../../docs/upstream-22-winetricks.md).

## 21 — Bottles

Implementación parcial. `ntnative-profile` gestiona el catálogo existente: plantillas, importación/exportación, clonación de configuración, historial SHA256 y restauración, diagnóstico y entrada Desktop Entry. No copia estado, C: ni backing FS4. `make check-nt-profiles`. [Contrato y pendientes](../../docs/upstream-21-bottles.md).

### 21 — Segunda fase

`ntnative-session run/stop/history/stats/status ID`, `ntnative-library list/health/analyze/gui`, `ntnative-profile checkpoint/labels/restore-label/diff/bulk-template` y acceso directo con `--icon --install --track`. KDialog opcional de Fedora. `make check-nt-bottles-lifecycle`. No copia datos FS4; integración aún parcial, ver límites y validación en el documento de Bottles.

### 21 — Tercera fase: mantenimiento y aprovisionamiento

`ntnative-environment`, `ntnative-registry`, `ntnative-provision`: snapshots de C: ordinario, restauración a ID nuevo, importación limitada de archivos Wine, reglas del registro existente y aprovisionamiento explícito. GPU D3D12 y DLL native-only por perfil. No aplica a backing FS4 ni ejecuta instaladores. [Contrato y bloqueos restantes](../../docs/nt-environment-provisioning.md).

## Modelo 5 — decisión vigente

La distribución de fuentes es una operación de preparación, no la integración funcional. Véanse [contrato](../../docs/provider-architecture.md) y [hoja de ruta](../../docs/provider-roadmap.md). Los estados de las 24 tecnologías se conservan; una parte útil puede adelantarse para desbloquear otro dominio. No habrá un paquete NT-Wine ni sustitución automática de proveedores existentes.
