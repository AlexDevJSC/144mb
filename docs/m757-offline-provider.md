# Modelo 7.5.7 — Aprovisionamiento offline de dependencias privadas

Base: main 9c05bbbd9b01450f6a07fc5b64cbed8ef8cc7bac.
Evidencia física: Issue #239, comment 7449154817, 2026-12-06 01:24:28 UTC.
M7.5.6 descargó main, compiló, completó aplicaciones y se detuvo en check-desktop
porque el proveedor RPM no estaba instalado. No fue un nuevo fallo del conversor.

## Contrato de Lab 1.0 (sin actualizar ni otorgar privilegios al agente)

El agente existente extrae el SHA mediante git archive y usa HOME=/home/lab
dentro de Bubblewrap, con /usr de solo lectura y red aislada. El paquete de
fuentes viaja con la revisión. El agente no debe ejecutar dnf, sudo, curl,
git clone, ni recibir tokens dentro del sandbox.

- `third_party/nt-sdl25/source-lock.json`: esquema v1 de fuentes fijadas.
  80 archivos, 4.101.856 bytes de fuentes y cabeceras, cotejados con sus
  blobs Git originales; sin binarios precompilados.
- sdl2-compat e4df8a55f20da762290a78c2bbe8f8d89d01486a (Zlib) y cabeceras
  públicas SDL3 4efb4a0d95e8187a77f2574d197e6843e483c5bf (3.4.22).
  Los archivos originales se conservan sin cambios, incluidas las licencias
  y los avisos individuales de las cabeceras OpenGL/Khronos. Se aplica
  la corrección M7.5.4 solo sobre una copia de compilación.
- `scripts/verify-provider-source.py`: inventario exacto, tamaño y Git blob
  SHA-1; rechaza archivos ajenos, ausentes, enlaces y rutas no válidas.
  El lock está anclado a la revisión revisada; no es una firma independiente.
- `scripts/prepare-nt-sdl25-offline.sh`: GCC y herramientas ya presentes
  en el laboratorio. Requiere SDL3 de ejecución >= 3.2.12, ya exigido por
  la rama de compatibilidad; no requiere cabeceras SDL3 del host ni CMake.
  Adapta el Makefile.linux upstream, conserva su ABI y construye en una
  carpeta temporal. Verifica SONAME, símbolos, inventario de checksums
  SHA-256 y cache local. X11 es opcional; offscreen/Wayland son el ámbito
  de la aceptación. No reemplaza /usr/lib64/libSDL2-2.0.so.0.
- Make detecta el HOME fijo de Lab 1.0, prepara el proveedor antes de
  los targets del directorio de build y exporta la ruta privada a todos
  los perfiles, no solo el test de escritorio. Los procesos PE padre e
  hijo reciben el mismo archivo por descriptor, en solo lectura, con
  comprobación de ruta, tipo, propietario e identidad de inode. No se
  reenvían rutas de búsqueda arbitrarias del host.
- El RPM y el instalador normal conservan la ruta M7.5.6 independiente.
  La nueva receta offline no es una instalación permanente en el
  escritorio del usuario: el agente elimina su directorio temporal al
  finalizar, y prepara de nuevo al recibir otra revisión.

## Verificación y límites

- Verificación remota de inventario: los 80 blobs coinciden con los
  dos árboles upstream fijados; sin faltantes en la selección.
- Linux x86_64, kernel 6.18.64, Python 3.13.5: 8/8 pruebas unitarias del
  verificador (caso válido, corrupción, ausente, symlink, extra, duplicado,
  escape y licencia). Se cotejaron los hashes de los dos archivos locales
  con los blobs de la rama. bash -n del script inicial: PASS.
  No se dispone de libSDL3.so.0 en el contenedor local; no es un resultado
  de compilación SDL ni de Fedora.
- CI M757: reproduce git archive sin .git ni RPM privado, ejecuta como
  usuario lab, impide las herramientas de descarga por PATH, verifica
  el proveedor real, M752_SUMMARY, cola y caché. Si Bubblewrap del runner
  no permite namespaces, declara la puerta aislada BLOCKED.
- Aceptación final: Fedora físico debe mostrar NTSDL25 offline prepared,
  NTSDL25 worker-provider=/ntnative/lib/nt-native-linux/sdl25/libSDL2-2.0.so.0,
  M751_RESULT queue PASS failures=0, M752_SUMMARY siete ceros. No se acepta
  un PASS general con pruebas obligatorias omitidas. Hardware, FUSE y NTSYNC
  siguen sujetos a comprobaciones separadas.
