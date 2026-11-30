# NT-Application: bloqueos de Bottles, tercera fase

Estado: **implementación parcial**. Esta fase se construye sobre PR #225,
commit `11726947ffec522758b5440bbdaa1245faa02489`. Código original MIT, sin
copiar Bottles, Wine o Winetricks. El alcance se limita a las interfaces ya
implementadas y no habilita ejecución fuera del sandbox.

## Matriz de los siete bloqueos

| Función | Avance de esta fase | Pendiente |
| --- | --- | --- |
| Copias de entornos | Snapshot offline de C: ordinario con manifiesto SHA256, límites y verificación | Snapshot consistente en FS4 con ACL, enlaces, WAL, ADS y metadatos; exportación de configuración sigue separada |
| Restauración de datos | Copia verificada a ID nuevo, publicación sin reemplazo | Restauración mediada FS4 y restauración en sitio |
| Importación Wine | Inspección y copia de `drive_c` ordinario, sin enlaces ni registro | Conversión de hives, dosdevices y semántica Wine/NT; no se afirma que el prefijo funcione |
| Instaladores automatizados | Aprovisionamiento explícito de recetas DLL y reglas de registro, preflight y readback | MSI/EXE, COM, instaladores que requieran otras API y catálogo productivo |
| Configuración gráfica | Preferencia explícita de GPU por perfil para el dispositivo por defecto de D3D12 | DXVK, VKD3D-Proton, presentación, ajustes gráficos restantes |
| Reglas del registro | HKCU/HKLM, REG_SZ/DWORD/BINARY en formato que consume registry.c, gate de arranque | API de escritura invitada, vistas, transacciones, enumeración, tipos restantes, seguridad mediada |
| DLL overrides | Política native-only explícita en el grafo: impide fallback externo, mantiene exports nativos | Native/external preferido, overrides por símbolo y selección de providers protegidos tras arquitectura unificada |

## Datos de perfil: contrato offline

```
ntnative-environment backup demo snapshot-1 --offline-confirm
ntnative-environment verify snapshot-1
ntnative-environment restore-new snapshot-1 demo-restored --offline-confirm
ntnative-environment inspect-wine /ruta/prefix
ntnative-environment import-wine-files /ruta/prefix demo-import --offline-confirm
```

La raíz del perfil se obtiene de `ntnative-deps.drive`, con su lock de runtime.
Se usa además el mismo lock de sesión de `ntnative-session` (rechaza un hijo
vivo o supervisor activo). Es **obligatorio** cerrar también todos los procesos
arrancados directamente con pe-isolated-run/ntnative-open y cualquier escritor
externo antes de usar estas herramientas: no existe aún un lock universal de
vida del perfil. Las comprobaciones de identidad/tamaño/mtime/ctime y la doble
lectura detectan cambios observables, pero no son una captura atómica de un
árbol activo. No ejecutar como root o sobre almacenamiento FS4, incluso si
no anuncia su mediación. No se copian concesiones, historial, sesión ni catálogo;
para configuración usar `ntnative-profile export/import` separadamente.

Los snapshots viven en `$XDG_STATE_HOME/nt-native-snapshots/ID` (o fallback
`.local/state`). Cada snapshot contiene C: y manifest.json con nombres, tipos,
modos, tamaños y SHA256. Se verifican los bytes y se rechazan duplicados por
casefold, symlinks, hardlinks, objetos especiales, cambios de montaje incluso
bind-mount, UID ajeno, modos con escritura ajena/setid y metadatos extendidos
(excepto el etiquetado SELinux propio del destino, no copiado). No se conservan
inode, timestamps, propietario de grupo, ACL, xattrs, sparse layout, ADS o
reparse points. 2 GiB, 20000 entradas, 64 niveles, manifiesto 8 MiB. Staging en
el mismo directorio y `renameat2(RENAME_NOREPLACE)` con fsync; no se sobrescribe
un perfil o snapshot existente. Un fallo de fsync después del rename puede
dejar un destino publicado; comprobar `verify`. No hay garantía ante pérdida
de energía ni escritor malicioso del mismo UID. No se utilizan archivos tar
ni rutas procedentes de un manifiesto para escribir: el árbol se recorre por
fd y el manifiesto se compara con el resultado. SHA256 no es firma.

`inspect-wine` y `import-wine-files` abren únicamente `drive_c` de un prefijo
cerrado y confiable del propio usuario. No siguen `dosdevices`, no importan
user.reg/system.reg, no crean un lanzador, ni certifican compatibilidad. Un
prefijo que contenga links o metadatos no soportados es rechazado. Tras una
restauración/importación se puede registrar un perfil de configuración por
separado con el ID nuevo. No se ejecutan archivos del prefijo.

## Reglas del registro y aprovisionamiento

Ejemplo de `registry.toml`:

```toml
schema = 1
[[values]]
hive = "HKCU"
key = 'Software\Demo'
name = "Language"
type = "sz"
value = "es"
[[values]]
hive = "HKLM"
key = 'Software\Demo'
name = "Feature"
type = "dword"
value = 1
```

`type=binary` exige hex, nombre vacío representa valor por defecto. Se escribe
exclusivamente en C:/Registry/HKCU o HKLM del perfil, nunca registro del host.
El formato nativo actual de `src/runtime/registry.c` (UTF-8 sin NUL `.sz`,
DWORD decimal ASCII `.dword`, bytes `.bin`) es la única autoridad de lectura.
Nombres ASCII acotados, sin rutas ni dispositivos; se rechazan colisiones de
caso o tipos y valores duplicados. 128 reglas, entrada 256 KiB y valor 64 KiB.
`--replace` permite actualizar un valor existente del mismo tipo; cambiar tipo
se rechaza. Plan no escribe; verify retorna 1 si falta/difiere. Apply usa lock
de sesión y drive, publicación individual atómica, no transacción de conjunto;
no usar con perfil activo ni FS4. La fase 4 añade RegSetValueExW y otras APIs HKCU; este aprovisionador sigue siendo offline. Véase [contrato](nt-subsystem-blockers.md).

```sh
ntnative-registry plan --app-id demo --rules registry.toml
ntnative-registry apply --app-id demo --rules registry.toml --offline-confirm
ntnative-registry verify --app-id demo --rules registry.toml
ntnative-provision plan demo
ntnative-provision apply demo --offline-confirm
```

En el catálogo TOML `[nt]` se puede agregar `registry_rules = "registry.toml"`
y `dependencies = "deps.toml"`. Las rutas son relativas al perfil. El launcher
verifica ambas antes de ejecutar, no instala. `ntnative-provision apply` usa
las dos autoridades existentes, opcional `--online` para las recetas HTTPS y
`--replace-registry` para reemplazo de mismo tipo. Prevalida ambos planes;
las etapas son separadas y una puede persistir aunque otra falle, no hay
transacción conjunta. No ejecuta instaladores EXE/MSI, scripts ni DLL.

## Políticas de GPU y DLL

En `[nt]`: `gpu_preference = "amd"` (auto/amd/intel/nvidia/cpu) y
`dll_native_only = ["example.dll"]` (máximo 16 nombres canónicos). Requieren
runtime actual, no se permiten junto a un pin de revisión en el perfil.
El lanzador C valida `NT_HOST_GPU_PREFERENCE` y `NT_HOST_DLL_NATIVE_ONLY`
y solo reenvía estos valores acotados al worker, tras limpiar el entorno.
No se exponen rutas de drivers, LD_PRELOAD, dispositivos o grants adicionales.
D3D12 usa la preferencia solo si el invitado no solicita adaptador concreto:
si no existe dispositivo del tipo/vendor elegido, devuelve UNSUPPORTED en vez
de elegir silenciosamente otro. No reordena DXGI, no cambia LUID ni selección
explícita, no garantiza acceso a GPU en Bubblewrap. `native-only` impide carga
externa de los módulos listados, nunca antepone una DLL externa a las exports
nativas. Si no hay export nativa, se mantiene importación no resuelta. No
constituye frontera de seguridad frente al propio código invitado. El valor
ausente conserva la política histórica; no se habilita fallback inseguro.

## Evidencia

Python 3.13.5 Linux x86_64 6.18.57, cuatro métodos de regresión host ejecutados
por grupos como nobody con ResourceWarning como error: snapshot, restore,
integridad, rechazo de hardlinks/xattrs/links/FS4/lock, importación de datos
Wine, registro, gates y aprovisionamiento. La suite conjunta local agotó
el timeout; no confundir con una ejecución conjunta verde. Backend de prueba
inerte. Política C compilada con GCC 14.2.0 C17 -Werror -D_FORTIFY_SOURCE=2 y
UBSan; pruebas PASS. `check-nt-environment` incluye un probe de lectura real
con el runtime de repo (pendiente CI; las pruebas host se saltan si root,
porque las herramientas rechazan root). `check-nt-dll-native-only` prueba un
fixture PE controlado (pendiente CI). Sin compilación completa local, sin
aceptación física Fedora KDE ni GPU real. No cambia Core4 ni se afirma
paridad de Wine, Bottles o Windows. No avanzar automáticamente a Lutris.
