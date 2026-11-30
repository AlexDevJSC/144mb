# 22/24 — Winetricks: gestión de dependencias NT-Application

Estado: **implementación parcial del proyecto Winetricks; motor de recetas para pruebas**.
Referencia revisada: [Winetricks](https://github.com/Winetricks/winetricks/tree/f3890f670867b5ffbc3938726db45c0f7d16c8ba),
commit `f3890f670867b5ffbc3938726db45c0f7d16c8ba`, LGPL-2.1 (ver `COPYING`).
Base NT `ad034c64ef350864a5f101e3b3fd0b7d84e45fa6`. Código nuevo MIT en Python,
sin copiar el script LGPL ni sus recetas. Winetricks no se instala como backend.

## Selección y alcance

| Capacidad de Winetricks | Decisión |
| --- | --- |
| `w_metadata`, `w_call`, `w_do_call`, lista de verbos | Receta declarativa TOML, IDs, DAG, orden topológico y conflictos; catálogo por aplicación. |
| `w_download`, `w_verify_sha256sum`, caché y descargas manuales | Fuentes locales, HTTPS explícito, TLS, SHA256 obligatorio, caché de contenido, modo offline. |
| `w_try_unzip`, `w_try_cabextract` | Selección de un miembro ZIP/CAB, sin extraer árboles ni ejecutar SFX; CAB usa ABI de libarchive del host. |
| `winetricks_is_installed`, `list-installed`, `list-cached` | Plan y verificación real por hash, no marcador ficticio; idempotencia. |
| `winetricks_get_file_arch`, `w_try_cp_dll` | Admisión PE32+ AMD64 y publicación sin sobrescribir en la raíz /game del perfil privado, que ya usa el DLL graph. |
| Detección de dependencias | Reusar `pe-import-audit --unresolved`; indicar familia y receta candidata, incluida su clausura transitiva declarada. |
| Prefijos y CLI/GUI | Reusar perfiles UMU/NT-Application, `ntnative-open`, stderr y JSON; no otro gestor de prefijos. |
| Autoinstalación | Separar adquisición/instalación explícita de verificación previa a arrancar; no instalar durante un lanzamiento. |
| `w_override_dlls`, overrides de API sets, registry/regedit/regsvr32, MSI, instaladores EXE, configuración de versiones Windows | No traducir falsamente las claves Wine. Requieren contratos NT y pruebas de los subsistemas reales. No se ejecutan scripts ni instaladores arbitrarios. |
| Fuentes/registro de fuentes, .NET, VC++ redistributables, D3DX, XAudio y demás verbos | Pendiente catálogo de recetas productivas con dependencias, licencia, hashes y validación de ABI/ejecución. Las familias se diagnostican, no se marcan instaladas. No se distribuye código propietario. |
| Actualización del script, borrado de prefijos, PPA/sudo, GUI Wine | Reusar actualización por SHA de Fedora; no autoactualización, elevación, borrado destructivo ni cambios de host globales. |

## Contrato de la implementación

`ntnative-deps` es una herramienta host, no una exportación Win32. El usuario
selecciona expresamente un manifiesto de confianza. No utilizar como root ni
con procesos del perfil abiertos. Para una sesión FileSystem4 supervisada se
rechazan instalaciones y verificaciones alternativas. Se rechazan directorios
privados con xattrs `user.ntnative.*`, symlinks, permisos ajenos, rutas no
normalizadas, colisiones de mayúsculas/minúsculas y hardlinks preexistentes.
No se reemplaza el broker ni se modifica el almacenamiento de servicio.
Esto no protege contra un proceso host malicioso del mismo UID, ni certifica
seguridad de cualquier montaje que no anuncie su mediación. No usar en un
backing FS4, incluso si se omiten sus variables de entorno.

La raíz es `${XDG_STATE_HOME:-$HOME/.local/state}/nt-native-apps/ID/nt-native-linux/C:`,
exactamente la que usa el lanzador UMU con `--app-id`. El gestor comparte flock
de directorio de runtime con la migración C; rechaza `drive-c` legacy para no
migrar fuera del gestor. El perfil se termina de preparar al lanzar el PE.
Publicación de cada DLL por fichero temporal exclusivo, fsync, link sin
reemplazo y fsync del directorio. Se prevalidan todos los archivos faltantes
antes de publicar alguno. No se promete atomicidad de todo el conjunto ante
pérdida de energía o cambios de un escritor externo; las DLL publicadas
pueden quedar tras un fallo y el siguiente verify/install detecta el estado.
Las instalaciones repetidas preservan inodos de archivos ya verificados.

Manifiesto máximo 64 KiB, 1..64 paquetes, nombres DLL ASCII en minúscula y sin
rutas, hashes SHA256 exactos, payload individual máximo 64 MiB, total de
nuevas DLL máximo 256 MiB. Se bloquean nombres de DLL del runtime y API sets,
incluidas D3D12/DXGI/VCRUNTIME140. La comprobación PE es una admisión mínima;
no verifica todas las importaciones, exportaciones, firmas ni ABI. El cargador
real conserva la decisión de cargar. No hay un modo de sobrescribir DLL
nativas ni de copiar binarios de arquitectura x86.

El caché en `${XDG_CACHE_HOME:-$HOME/.cache}/nt-native-linux/dependencies/SHA256`
se verifica al reutilizar. Una fuente local se lee sin seguir symlink final;
URLs solo HTTPS con validación TLS y sin redirección HTTP; `--online` habilita
la adquisición explícita, no se acepta la URL como garantía de licencia.
Los hashes los fija el mantenedor del manifiesto: no derivarlos de contenido
no confiable. No se implementa reanudación parcial ni firma de paquetes;
para archivos pequeños y acotados se descarga de nuevo si es necesario.
CAB (libarchive.so.13) y ZIP requieren hash del contenedor y del miembro,
selección única y extracción en memoria; no se ejecuta ningún archivo.

## Uso

```sh
make check-nt-dependencies
ntnative-deps audit juego.exe --manifest deps.toml
ntnative-deps plan --app-id demo --manifest deps.toml
ntnative-deps fetch --manifest deps.toml --online  # opcional, solo caché
ntnative-deps install --app-id demo --manifest deps.toml
ntnative-deps verify --app-id demo --manifest deps.toml
ntnative-open --app-id demo --deps deps.toml juego.exe
```

En perfil `[nt]` se puede declarar `dependencies = "deps.toml"` (relativo al
perfil). El plan no escribe; el lanzamiento verifica y falla si falta una
DLL o su contenido difiere. El audit devuelve 1 para importaciones nativas
directas no resueltas; una receta candidata no garantiza que ese símbolo
esté exportado. No inspecciona dependencias tardías/dinámicas; `requires`
representa dependencias declaradas por el mantenedor, no inferidas como verdad.

Ejemplo de estructura (los SHA deben proceder del artefacto legítimo, no se
incluyen valores ficticios ejecutables):

```toml
schema = 1
[[packages]]
id = "example"
dll = "example.dll"
sha256 = "REEMPLAZAR_POR_SHA256_VERIFICADO"
source = "example.dll"
# Alternativamente url HTTPS; para ZIP/CAB añadir archive_sha256 y member.
# archive_format = "cab"  # predeterminado zip
# requires = ["otro-id"]
```

## Validación

Linux x86-64 6.18.57, Python 3.13.5, GNU binutils 2.44, libarchive 3.7.4.
Pruebas locales por grupos con `-W error::ResourceWarning`: DLL PE32+ AMD64
real generada con as/objcopy/ld, DAG, SHA incorrecto, x86, ZIP/CAB, TLS local
con certificado propio y rechazo de downgrade HTTP, caché, idempotencia,
concurrencia, aislamiento de perfil, FS4, colisiones y bloqueo del lanzador.
Backend de ejecución y auditor simulados en estas pruebas host; no se afirma
compatibilidad de un redistribuible real. La prueba CI adicional
`check-nt-dependencies-pe` usa `guest_companion.dll`/`guest-loader-static.exe`
generados por el repositorio, auditor real y `pe-external-host` real (solo
fixture, no PE de terceros). No ejecutada localmente por falta de MinGW y
checkout completo (DNS). CI y Fedora físico pendientes. No se altera el
porcentaje del Core4.

La integración integral solo se declarará tras seleccionar y materializar
recetas productivas realmente compatibles, y resolver la frontera de
instaladores/registro/fuentes con los correspondientes subsistemas NT. No
se considera que una plantilla de receta equivale a instalar .NET o VC++.
