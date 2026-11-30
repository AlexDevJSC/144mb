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
