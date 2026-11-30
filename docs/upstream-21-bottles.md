# 21/24 — Bottles: gestión de ciclo de vida NT-Application

Estado: **implementación parcial**. El gestor de configuraciones está para
pruebas; no representa una implementación de todas las funciones de Bottles.
Referencia: [Bottles](https://github.com/bottlesdevs/Bottles), árbol consultado
`f373047004561a5609e083a6f884fde8391d4cf6` (GPL-3.0). Base NT
`f20b36395ec24ed4ddcdcebd5cd14fd6e8109c9d`. Código nuevo MIT en Python 3.11+;
no se copia código GPL ni se añade un gestor de prefijos paralelo.

## Selección

| Dominio de Bottles | Decisión |
| --- | --- |
| `template`, `conf`, `models/config` | Plantillas application/gaming/custom, configuración TOML con el mismo validador del lanzador. |
| `manager`, `library`, `importer`, `backup` (config) | Crear, listar, importar, exportar, duplicar, actualizar y retirar entradas del catálogo existente. No borrar estado. |
| `versioning`, `fvs`, `diff` | Historial SHA-256 de configuraciones, restauración explícita, publicación atómica. No snapshots del disco C:. |
| `health`, `identity`, diagnóstico | `doctor` usa el plan real de UMU/NT, incluidas dependencias Winetricks; no certifica ejecución. Auditor PE existente. |
| `component`, `dependency`, `runtime`, `umu`, `runner`, `sandbox` | Reutilizar ntnative-deps, ntnative-open, instalador por SHA y Bubblewrap/FS4. Dependencias de Winetricks continúan parciales. |
| `frontend`, accesos al escritorio | Generación explícita de entrada Desktop Entry; no instalación automática ni GUI todavía. |
| `backup` completo, `versioning` de datos, migración de prefijos | Pendiente snapshot consistente por autoridad FS4, quiescencia, ACL/inodos/xattrs/hardlinks y rollback; no copiar backing ni prometer backups íntegros. |
| `playtime`, `journal`, `queue`, `eagle`, `intel` | Pendientes: seguimiento de sesiones, cola/journal, diagnóstico avanzado de instaladores y dependencias; no equivalen a `doctor`. |
| `installer`, registro, DLL overrides, wine helpers | Bloqueados parcialmente por NT-Registry, NT-Components, MSI y carga de DLL; no scripts arbitrarios. |
| `graphics`, GPU y escalado | Integrar por dominio NT-Graphics/NT-Desktop y no duplicar proveedores; pendientes de tecnologías posteriores. |
| Steam/Epic/Ubisoft, VDF, covers externos, Proton y Flatpak | No obligatorios para ejecución nativa; catálogo local y alias ya disponibles; no suplantar plataformas, descargar contenido o asumir entitlements. |

## Contrato

`ntnative-profile` usa el catálogo existente de `ntnative-open` en
`${XDG_CONFIG_HOME:-$HOME/.config}/nt-native-linux/apps`. Los perfiles importados
se validan con el mismo esquema TOML y normalizan rutas relativas a la ubicación
original; la clonación cambia únicamente `app_id`. No se copian concesiones,
datos, archivos del programa, estado ni dependencias. Se conservan las
referencias explícitas al ejecutable y manifiesto. El historial contiene
configuración, incluidos argumentos que podrían ser sensibles: archivos 0600
nuevos, directorios 0700 nuevos, no subirlos ni exportarlos sin revisión.
No se modifica el ABI ni se ejecutan PE durante la gestión.

Los componentes del catálogo se abren sin seguir symlinks, se comprueba UID y
permisos, y los ficheros deben ser regulares sin hardlinks y de hasta 64 KiB.
`flock` del directorio serializa operaciones del gestor; los editores externos
no participan. Se escribe temporal exclusivo, fsync, link sin reemplazo o
rename de actualización y fsync del directorio. Se conserva la configuración
anterior antes de sustituir o retirar la entrada. El histórico usa SHA256 del
TOML normalizado y verifica contenido antes de restaurar. Puede quedar una
revisión no activa tras un error; no se garantiza atomicidad entre múltiples
ficheros ni resistencia a escritores maliciosos del mismo UID. No se toca C:,
backing FS4, grants ni el registro. Las sesiones FS4 supervisadas se rechazan.
Los hashes son comprobaciones de integridad, no firmas.

`doctor` delega a `ntnative-open --plan --profile ID`, no ejecuta ni descarga.
`desktop` emite una entrada que invoca `ntnative-open --profile ID` a stdout;
limita rutas del lanzador a caracteres ASCII seguros, no cambia asociaciones.
`remove` retira solamente el TOML activo, conserva historial y datos (alias de
catálogo anteriores pueden quedar sin resolver). No debe interpretarse como
un desinstalador. `restore` puede recuperar una entrada retirada.

## Comandos

```sh
make check-nt-profiles
ntnative-profile create demo /ruta/app.exe --template gaming
ntnative-profile clone demo demo-test
ntnative-profile list
ntnative-profile doctor demo
ntnative-profile export demo > demo.toml
ntnative-profile update demo demo.toml
ntnative-profile history demo
ntnative-profile restore demo SHA256_DE_CONFIGURACION
ntnative-profile desktop demo > demo.desktop
ntnative-open --profile demo
```

## Validación

Linux x86_64 6.18.57, Python 3.13.5. Cinco métodos de regresión superados
por grupos (incluidos dos ejecutados como nobody), con ResourceWarning como
error: plantillas y plan, importación/exportación/clonación, historial y
restauración, corrupción, protección de symlinks/FIFO/permisos, FS4 y
creación concurrente. La suite completa local no terminó dentro del timeout,
por ello se repitieron métodos por grupos. Tres regresiones UMU (directa,
perfil/plan, grants) superadas con el validador compartido. Backend de prueba
inerte, no se ejecutan PE. CI completa y KDE/Fedora real pendientes; no hay
MinGW local. No aumenta el porcentaje de Core4 ni se afirma compatibilidad
con juegos. No cambiar el estado global a integral mientras queden capacidades
útiles de Bottles pendientes.

## Segunda fase: capacidades independientes

`ntnative-session run ID [--queue-timeout SEGUNDOS]` es un supervisor host
opt-in sobre `ntnative-open --profile ID`. Una cola por ID usa flock del
directorio privado y tiempo monotónico (0..3600 s), sin daemon global.
Cada ejecución registra inicio, duración observada del lanzador y resultado
sin guardar argv ni entorno; `history`, `stats`, `status` consultan JSON
local, `stop` solicita la parada mediante marcador de sesión único y el
supervisor señaliza exclusivamente su hijo mediante pidfd (TERM y tras 3 s
KILL). No se aceptan PID externos. Las estadísticas incluyen el arranque y
no equivalen a tiempo de juego activo; las ejecuciones directas sin supervisor
no se cuentan. La pérdida del supervisor deja registro interrumpido sin
inventar duración; si se detecta el hijo previo vivo se bloquea otro arranque.
No se garantiza recuperación atómica del intervalo entre fork y registro ni
que procesos externos ajenos al sandbox terminen. El sandbox conserva su
política die-with-parent. No se modifica FS4 ni se habilita seguimiento remoto.
Registros privados por aplicación, máximo 10000 sesiones; archivado manual.

`ntnative-library list` une catálogo, estado de ejecutable, revisión y
estadísticas. `health` consulta kernel, afinidad, RAM, disco, sesión gráfica,
SELinux y dispositivos DRM, sin cambiar ajustes. `analyze EXE` comprueba
cabeceras/arquitectura/rangos de secciones PE y consulta el auditor nativo
para importaciones AMD64; no ejecuta el PE ni certifica seguridad o paridad.
`gui` presenta biblioteca, creación de perfiles, lanzamiento supervisado,
parada, historial, estadísticas y diagnóstico mediante KDialog de KDE
(opcional, `/usr/bin/kdialog`, no requiere otro runtime). La GUI no cubre toda
la CLI y no se ha probado visualmente; no se afirma paridad con Bottles.

`ntnative-profile checkpoint ID LABEL`, `labels ID`, `restore-label ID LABEL`
y `diff ID SHA256` añaden etiquetas inmutables y diferencias de claves sin
imprimir valores potencialmente sensibles. `bulk-template TEMPLATE ID...`
prevalida todos los perfiles (máx. 64), conserva otros campos y versiona
cada cambio. No es una transacción multifichero. `desktop ID --icon ICON`
acepta nombre de tema o ruta absoluta simple; `--install` publica en XDG
applications sin sobrescribir; `--track` usa el supervisor en el acceso directo.
No modifica asociaciones MIME ni instala iconos descargados.

Quedan dependencias arquitectónicas: snapshots, copia y restauración completa
mediados por FS4 (ACL/identidad/consistencia), importación de prefijos y registro,
instaladores MSI/COM, overrides y proveedores gráficos, y catálogo productivo
de Winetricks. El diagnóstico no incluye detección de malware, inventario de
instaladores ni heurísticas de bases remotas; esas ampliaciones y una GUI Qt
completa se mantienen como mejoras independientes no implementadas. Estado:
**implementación parcial**. No pasar a Lutris automáticamente.

Validación segunda fase: cinco pruebas host por grupos con Python 3.13.5 y
ResourceWarning como error (cola/parada, journal/recuperación, catálogo,
checkpoint/bulk/desktop, análisis con auditor simulado, rechazo FS4). Backend
inerte Linux, no PE ejecutado. Se corrige además el retorno ignorado de read()
en tests/host_session_test.c que bloqueaba CI #224 bajo -Werror; GCC con
-D_FORTIFY_SOURCE=2 -O2 -Wall -Wextra -Wpedantic -Werror compila y prueba básica
PASS. CI completa y KDE físico pendientes; no se cambia porcentaje Core4.

## Tercera fase

Los siete bloqueos se abordan con implementaciones limitadas y pruebas adicionales en [Mantenimiento y aprovisionamiento](nt-environment-provisioning.md). Sigue **implementación parcial**: snapshots FS4, conversión Wine completa, API de escritura del registro, MSI/COM, proveedores gráficos y overrides completos siguen pendientes.

## Cuarta fase

Escritura HKCU, enumeración y conversión selectiva Wine; reserva de módulo nativo completo en el cargador. Véase [contratos y bloqueos](nt-subsystem-blockers.md). Bottles sigue parcial.
