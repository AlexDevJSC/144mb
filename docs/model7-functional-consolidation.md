# M7.1 — Consolidación funcional de cinco subsistemas

Objetivo del propietario: cerrar los parciales avanzados antes de abrir
otros frentes. Reutilizar el runtime y proveedores existentes, sin añadir
capas, procesos ni reimplementaciones masivas. Este PR no sustituye
Wine ni activa DXVK por configuración; PR #233 (FAudio) se valida aparte.

## Cambios de esta entrega
- Core: MEM_DECOMMIT acepta un intervalo de bytes que cruza páginas
  y el tamaño cero en la base de una reserva. Conserva la reserva,
  exige propiedad local y mantiene la política W^X. NT y Win32 comparten
  el mismo backend mmap/mprotect/madvise; el wrapper NT devuelve el
  intervalo alineado y conserva LastError. Fixtures PE verifican
  protección, datos cero al recommit, intervalo y liberación.
  Referencias: contrato VirtualFree de Microsoft y Wine 11.0
  dlls/ntdll/unix/virtual.c (db11d0fe6a169c457e23d007e20404643d067aa8).
- Desktop: la minimización SDL notifica WM_SIZE/SIZE_MINIMIZED sin
  destruir la superficie. La notificación de tamaño usa SIZE_MAXIMIZED
  si SDL confirma el estado. Prueba de cola y píxel conservado.
- Graphics: fixture PE comprueba consultas de formato del backend
  Vulkan real y no publicita render attachments que aún no soporta.
  Conserva WSI, texturas y compute M6.2.1; no añade capa de render.
- Application / persistencia de perfiles ordinarios: un nuevo test
  usa el PE existente profile-fixture.exe, no un runner simulado.
  Ejecuta sesión, instalación transaccional en copia con SHA256,
  rechazo de postcondición, backup, restore a nuevo perfil y relanzamiento.
  Comprueba que origen y destino no se alteran entre sí. No copia
  metadatos gestionados de FS4 ni sustituye su autoridad.
  El gate es obligatorio si se ejecuta explícitamente; si Bubblewrap
  no funciona retorna 77 (bloqueado). CI no lo considera evidencia.

## Criterios de promoción (alcance práctico AMD64, no paridad Windows)

| Dominio | Evidencia automatizada mínima | Bloqueos adicionales |
| --- | --- | --- |
| Core | check-pe-native-core check-pe-memory check-pe-core-objects check-pe-dll-graph check-pe-apc check-pe-teb-tls, supervisor | Carga de programas independientes y contratos pendientes de TLS/objetos; revisión de seguridad |
| Graphics | check-pe-graphics check-pe-vulkan-wsi check-pe-vulkan-compute check-pe-graphics-direct | AMD/RADV físico, DXVK/VKD3D-Proton admitidos y render D3D11/12; no basta con staging |
| FileSystem4 | check-fs4-hardlink-wal check-fs4-acl-policy check-fs4-security-metadata check-fs4-snapshot check-pe-nt-io | Restauración gestionada, identidades, WAL y SELinux físico; seguir protocolo existente |
| Desktop | check-desktop check-pe-external check-pe-displayconfig | Wayland/KDE físico, interacción, resize y foco |
| Application | check-nt-application check-nt-verified-installer check-nt-msi-payload-required check-m7-app-lifecycle | Instalador real externo, no solo fixture; MSI completo y lifecycle gestionado siguen fuera del alcance |

No marcar «funcional» si falta una puerta requerida. Las pruebas nuevas
no equivalen a ejecución física ni a cierre de todas las funciones
Windows. No contar SKIP como PASS. No modificar Core4/FS4 ni la ruta
GPU para salvar un test. Las pruebas físicas existentes se conservan.

Ejecutar en Linux con dependencias completas:
    make -j2 check check-pe check-pe-import
    make -j2 check-pe-native-core check-pe-memory check-desktop check-pe-external
    make check-m7-app-lifecycle
    make check-fs4-snapshot check-fs4-hardlink-wal check-fs4-security-metadata

Ejecutar las pruebas GPU con la configuración de docs/model6-native-direct.md.
Los registros CI deben corresponder al HEAD. Entorno del asistente sin
checkout completo ni MinGW/Vulkan, sin prueba física: no se certifica
funcionalidad antes de los resultados.

## Revisión tras integrar M7/FAudio

Se fusiona main sin descartar los cambios de FAudio. Se corrige el
fixture de escritorio para usar la declaración pública PeekMessageW.
Se amplían los contratos:
- Core: commit de intervalo no alineado en reserva existente, tanto
  VirtualAlloc como NtAllocateVirtualMemory, con tamaños redondeados
  y rechazo fuera de la reserva. No amplía permisos W+X.
- Graphics: formatos de transferencia RGBA8 y BGRA8 UNORM y sRGB
  sobre Vulkan nativo; prueba PE de clear, upload y readback en los
  cuatro formatos. No se añade readback a Present ni se afirma
  compatibilidad de rasterización o de DXVK.
- FS4: restore-portable opt-in reutiliza el restaurador offline
  existente y conserva winattrs/birthtime validados, más hardlinks,
  contenido y xattrs ordinarios. No restaura identidades, ACL, ADS,
  WAL ni reparse points. restore-plain conserva su política.
  Ejecutar como propietario de almacenamiento, no como root:
      python3 scripts/fs4_archive.py restore-portable capture.tar --destination /ruta/privada/nueva --offline-confirm
- Application: se agrega PE que escribe y devuelve 42; el test
  comprueba ausencia del destino tras ese fallo y tras hash incorrecto.
  Se mantiene la copia aislada y no se cambia la autoridad FS4.
La nueva revisión necesita CI y pruebas físicas. No se promueve ningún
dominio solo por el número de funciones ni se confunde una prueba
de persistencia portable con restauración NTFS gestionada.
