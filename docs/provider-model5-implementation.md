# Modelo 5 — implementación y criterios de cierre
Estado: propuesta incremental para revisión; NO significa paridad Windows.

## M5-01: selección de módulos
Conservar la propiedad nativa y la política del grafo. En esta revisión se
rechazan errores de enumeración del directorio y se abre la DLL con
O_NONBLOCK para que un FIFO no detenga la admisión. La selección de un
conjunto PE-local no puede sobreponerse a una DLL reservada. Pruebas:
check-host-profile-policy, check-nt-loader-ownership y check-pe-dll-graph.

## M5-02: admisión versionada experimental
Nueva sintaxis host y perfil TOML: 1:ID:REV:DLL=SHA256[,DLL=SHA256...].
ID: 1–64 caracteres ASCII minúsculos, números, guion y subrayado.
REV: 40 hex minúsculos (identificador de revisión declarado por el host).
Máximo 16 nombres canónicos distintos y 3200 caracteres.
Cada SHA256 fija los bytes de una DLL de la carpeta de aplicación.
Una ausencia, colisión con propietario nativo, restricción v1 o hash
incorrecto impide crear el grafo. Se vuelve a verificar el buffer exacto
antes de mapear la DLL. Omitir el lock conserva el comportamiento v1.
No se sigue un symlink, ni se concede acceso host adicional.
La configuración es de confianza del host, no firma de autenticidad,
certificado ABI ni frontera contra código máquina invitado. REV identifica
una revisión declarada, no demuestra procedencia. No se acredita que los
módulos formen un conjunto ABI compatible; eso requiere fixtures reales.
El lock solo está soportado para runtime actual no supervisado.
No hay sustitución de nativos, activación automática de todos los miembros,
catálogo firmado, dependencias upstream ni descarga.
Pendiente: manifiesto instalado bajo autoridad del host, firma y raíces
de confianza, versionado host/guest y grupos de propiedad, resolución
recursiva por conjunto y rollback de inicialización. Para activar un
proveedor alternativo, validar ABI, ownership y ciclo de vida por familia.

## M5-03: FS4
Pendiente de código de snapshots mediados. Introducir operaciones de
autoridad PREPARE/QUIESCE/CAPTURE/COMMIT/ABORT; no abrir el backing desde
el cliente. La autoridad debe bloquear nuevas mutaciones y drenar las
existentes, fijar un epoch y capturar contenido, enlaces duros agrupados
por identidad, ADS, descriptores de seguridad, atributos y xattrs. Un
manifiesto versionado debe contener identidades lógicas y hashes. Publicar
solo después de persistir datos, WAL y directorio. Restaurar siempre a una
namespace nueva; remapear identidades sin modificar una sesión viva.
Btrfs puede optimizar la copia si cumple el contrato, no suplirlo.
Cierre: dos identidades con permisos diferentes, ACL y ADS conservados,
hardlinks, mutación concurrente, caída en cada punto de commit, recuperación
idempotente; denegación de acceso al backing y ausencia de pérdida de datos.

## M5-04: registro
Siete variantes ANSI nuevas sobre el mismo registro Unicode (Open/Create/
Set/Query/DeleteValue/EnumKey/EnumValue). CP_ACP usa la conversión NLS
existente; REG_SZ mide bytes ANSI incluyendo NUL, DWORD/BINARY conservan
los bytes. Reutiliza el guard de lectura W. No cambia el formato de
persistencia, no da permisos HKLM ni habilita registro remoto.
Limitaciones heredadas: solo SZ/DWORD/BINARY, tamaño limitado, sin cambio
de tipo, notificaciones, transacciones multi-valor ni WOW64 separado.
El siguiente formato requiere migración reversible y autoridad FS4:
registro tipado con longitud, tipo, datos, versión, ACL e identidad.
Un WAL transaccional debe garantizar publicación atómica, rollback tras
caída, aislamiento entre procesos y control de derechos de las claves.
Cierre: comparación Windows W/A, tamaños insuficientes, nombres Unicode,
tipo cambiante, dos escritores, crash y migración sin pérdida. No marcar
integral hasta ejecutar los casos.

## M5-05: COM/OLE/RPC
Preservar fábricas WIC existentes. Implementar registro CLSID/IID ligado
a M5-04, activación in-process mediante el loader, validación de llamadas
guest, IUnknown y referencias; no dlopen de PE. Después apartamentos
STA/MTA, marshalling y proxy/stub por interfaz, activación local externa
sobre broker autorizado, OLE automation (VARIANT/BSTR/SAFEARRAY) y RPC.
Cierre: DLL fixture con DllGetClassObject, QueryInterface/CreateInstance,
agregación y locks; STA/MTA, cross-process, teardown, registro y fallos.
No se declara integración de Wine COM en esta revisión.

## M5-06: gráficos
Mantener el actual D3D12/vkd3d y DXGI de Vulkan. No activar DXVK o
VKD3D-Proton mediante un simple allowlist: requiere una autoridad DXGI
compartida o una familia de módulos indivisible con objetos COM y
compatibilidad de ABI. Añadir adaptador Vulkan/Wayland de superficie y
swapchain con presentación, resize, sincronización y pérdida de dispositivo.
Cierre: fixtures D3D9/11/12, resolución de adaptador y recursos compartidos,
captura/presentación real, resize/device loss, rendimiento reproducible y
prueba física AMD/RADV. Mantener nativos hasta validar reemplazo y retorno.

## M5-07: instaladores
El instalador EXE único ya verifica contenido y cabecera; la revisión
rechaza perfiles con provider_lock antes de provisionar dependencias o
registro, pues su staging de un solo EXE no satisface un conjunto DLL.
Pendiente: manifiesto de sidecars verificados y dependencias, MSI database,
tablas y secuencias estándar, acciones de archivos y registro mediante
autoridad, rollback de instalación/desinstalación. Fuentes y redistribuibles
solo a partir de fuentes y licencias revisadas, sin ejecutar descargas
arbitrarias. Cierre: fixtures MSI/EXE con postcondiciones, fallo inducido,
rollback, reparación y desinstalación.

## M5-08: integración de aplicaciones
El lanzador ntnative-open acepta provider_lock en perfil y lo expone en
el plan offline; rechaza configuración incompatible con revisión histórica
o sesión FS4 supervisada. El gestor existente de perfiles usa el parser
del lanzador y serialización genérica. Pendiente probar exportación,
importación, checkpoint/restore y UI de lock, e integrar backups FS4,
recetas verificadas Winetricks, catálogo Lutris, lanzadores KDE, métricas
y lifecycle coordinado con la autoridad NT. Cierre: mismo entorno en
plan/ejecución y reinicio, restauración real, gestión de errores y pruebas UI.

## M5-09: servicios
Conservar los backends actuales de Winsock, entrada, escritorio y FluidSynth.
Inventariar contratos pendientes, definir un propietario de audio,
dispositivo y socket; FAudio sobre PipeWire, WASAPI/DirectSound/XAudio2,
entrada raw/HID/XInput, Winsock síncrono/asíncrono y servicios SCM bajo
broker. No otorgar permisos host nuevos por una DLL. Cierre: fixtures de
mezcla y captura, cambios de dispositivo, foco y mandos, TCP/UDP/DNS,
errores, cancellation/IOCP, arranque/parada de servicios, permisos y
concurrencia. Integración de upstream no realizada.

## M5-10: validación
El nuevo check-nt-provider-lock se agrega a make check. Se amplían
check-nt-loader-ownership, check-nt-registry-mutation, check-nt-application
y check-nt-verified-installer. Antes de promover un hito, exigir:
- make -j2 check check-pe; con MinGW, check-pe-import y check-pe-dll-graph.
- Pruebas diferenciales en Windows y registro de versión/arquitectura.
- RPM/instalación, Wayland y AMD en Fedora KDE físico; ningún SKIP contado PASS.
- Matriz de aplicaciones reales separando resolución de imports, arranque,
  interacción, instalación, persistencia y rendimiento. Mines y Squadron
  conservan sus evidencias históricas; WoW Forever requiere ejecución real.
- No elevar porcentaje ni estado de las 24 tecnologías por un adaptador.

## Evidencia local
Linux 6.18.57 x86_64; GCC Debian 14.2.0; OpenSSL 3.5.7.
Los tres blobs exactos se reconstruyeron y verificaron por Git hash-object:
host_profile_policy.h 173758f89d2058f4baa7c4b0aeeaf18220a9578e;
provider_lock.h b2601cb6b0b223f27ae96543297d4e2ad2d39e7d;
provider_lock_test.c 9e118213f330e6fe842250386d5db0f4de0468cc.
gcc -std=c17 -Wall -Wextra -Wpedantic -Werror -O2 -D_FORTIFY_SOURCE=2 provider_lock_test.c -lcrypto -o test; ./test: PASS.
gcc -std=c17 -Wall -Wextra -Wpedantic -Werror -O1 -g -fsanitize=undefined -fno-sanitize-recover=all provider_lock_test.c -lcrypto -o test-ubsan; ./test-ubsan: PASS.
Clonado completo bloqueado por DNS; no MinGW, ni compilación integral,
ni pruebas PE/registry/launcher/installer locales, ni Fedora físico.
CI y revisión pendientes al publicar. Código original MIT, no upstream
importado; OpenSSL ya era dependencia del runtime.

## Segunda fase — ampliación funcional (2026-12-01)

Los objetivos del propietario son M5-01/04/07/08 integral, M5-02 ampliado,
M5-03/05/06/09 implementación parcial y M5-10 validación física delegada.
Son objetivos, no certificaciones. Esta revisión añade código original MIT,
sin incorporar Wine, ReactOS, DXVK, VKD3D-Proton o FAudio.

| Hito | Incremento funcional | Bloqueo para aceptación |
| --- | --- | --- |
| M5-01 | Normalización ASCII, rechazo de cabecera PE incorrecta, pin de módulos locked, cuarentena tras attach fallido | CI completa y casos restantes de vida de módulo |
| M5-02 | Sustitución de propietario de módulo completo en fixture revisado msimg32, sin fallback por símbolo, misma política estática/dinámica | Constructor solo de prueba; no catálogo firmado ni ABI real de familia upstream |
| M5-03 | Captura offline de autoridad, flock compartido en servicio y workers cooperantes, lease exclusivo para captura, manifiesto con hashes, xattrs, inodos, hardlinks y publicación sin sobrescritura | Restauración, remapeo ACL/ADS, WAL/crash y escritores no cooperantes |
| M5-04 | REG_QWORD little endian y REG_EXPAND_SZ, consultas A/W y aprovisionamiento sincronizado, prueba de reapertura | Cambio de tipo, transacciones multi-valor, ACL, tipos restantes, FS4 remoto |
| M5-05 | oleaut32 nativo con BSTR y VARIANT de escalares/BSTR; GUID, memoria COM y CoInitialize en ole32 | SAFEARRAY, interfaces COM, activación externa, marshalling/RPC y paridad Windows |
| M5-06 | LUID sintético de UUID Vulkan, búsqueda y misma identidad DXGI/D3D12 entre fábricas | DXVK/VKD3D-Proton, D3D11, presentación Wayland y AMD físico |
| M5-07 | EXE y hasta 16 sidecars explícitos fijados por SHA256, staging privado con límite agregado 512 MiB | MSI, rollback, postcondiciones, recetas productivas; perfil con provider_lock sigue rechazado |
| M5-08 | ntnative-open --verify-providers: diagnóstico offline de bytes y cabecera sin lanzar ni crear perfil | integración de catálogos, UI y restauración FS4, firma/ABI |
| M5-09 | UDP sendto/recvfrom, consulta de peer/opciones, shutdown, byte order y WSASetLastError con fixture PE | DNS, async, audio/FAudio, entrada y SCM |
| M5-10 | scripts/model5-qa.py, informe por target, revisión exacta y resultados manuales NOT_RUN | CI completa, Windows diferencial y Fedora físico |

El constructor de sustitución está restringido a la prueba controlada. El
lanzador normal sigue rechazando locks que reclamen módulos reservados.
oleaut32 ahora tiene propietario nativo parcial, no se permite mezclarlo
con una DLL externa por símbolo. No afirmar compatibilidad OLE completa.
La captura FS4 guarda datos y atributos crudos, no es una imagen restaurable;
no debe ejecutarse sobre una sesión viva o sobre datos bajo escritores
que no participan en el lease. No ofrece recuperación de WAL por sí misma.
Los tipos nuevos del registro se almacenan en .qword (8 bytes little endian)
y .expand (UTF-8 sin NUL); no se expanden variables en RegQueryValueEx.
El diagnóstico de proveedores comprueba integridad y tipo de imagen, no
autenticidad, resolución de imports o seguridad de ejecución.

### Validación física voluntaria

Desde la revisión del PR en Fedora, como usuario normal y con las
dependencias de compilación habituales instaladas:

    python3 scripts/model5-qa.py --report ./m5-qa
    python3 scripts/model5-qa.py --report ./m5-graphics --group graphics

El directorio debe ser nuevo. Adjuntar report.json y logs de los fallos.
Revisar datos del sistema antes de compartir. Un resultado REVIEW_SKIP
no es PASS. La matriz manual de Mines, Squadron, WoW Forever e instaladores
queda NOT_RUN hasta que el propietario ejecute pruebas reales. Registrar
arranque, interacción, cierre, persistencia, error exacto y rendimiento;
no ejecutar instaladores desconocidos ni desactivar aislamiento. No
programa tareas ni ejecuta juegos automáticamente.

### Evidencia

En CI del primer head de #228, el fallo del target de ownership fue
un argumento SHA256 vacío por expansión Make. Se sustituyó por un
invocador Python que calcula el hash y pasa argumentos directamente.
La fase nueva no está compilada íntegramente en el contenedor (DNS GitHub
bloqueado, sin checkout completo). Los resultados de la CI de commits
anteriores no certifican el head nuevo; conservar PR en borrador.


## Tercera fase — implementación hacia cierre integral (2026-12-01)

Objetivo: todos M5 integrales. La tabla describe alcance nuevo, no
certificación. Se conserva la separación entre pruebas sintéticas,
ejecución PE, validación diferencial Windows y Fedora físico.

| Hito | Incremento de tercera fase | Bloqueos de integralidad |
| --- | --- | --- |
| M5-01 | GetModuleHandleExW incrementa referencia o fija módulo externo por backend; inicialización de forwarders tardíos; cuarentena de dependencias fallidas | CI de revisión final; TLS dinámico, rollback total y ciclos |
| M5-02 | Misma autoridad de referencias y propietario en imports/LoadLibrary/GetModuleHandleEx | Sustitución solo fixture; falta catálogo firmado, familias ABI reales y proveedores upstream |
| M5-03 | Verificador estricto de archivo de captura, manifiesto, hashes y hardlinks; restauración a directorio nuevo solo de datos no gestionados | Remapear IDs, ADS, ACL NT, WAL, reparse points, crash/servicio y dos identidades |
| M5-04 | MULTI_SZ UTF-16LE canónico, NONE con bytes vacíos, DWORD big-endian y RegFlushKey; formatos A/W y aprovisionamiento sincronizados | Cambio de tipo y transacciones multi-valor, eliminación/seguridad de claves, WOW64 y FS4 remoto |
| M5-05 | 15 APIs SAFEARRAY de escalares/BSTR unidimensionales, descriptor AMD64, bounds, lock/access, copia profunda VARIANT y BSTR | Dimensiones múltiples, SAFEARRAY de interfaces/VARIANT, activación externa, marshalling/RPC |
| M5-06 | Datos privados DXGI por GUID en fábrica/adaptador, tamaño, reemplazo y destrucción | Swapchain/present/resize, DXVK, VKD3D-Proton, D3D11, objetos de interfaz y AMD físico |
| M5-07 | Instalar EXE sobre copia descartable y publicar C: nuevo solo con exit 0 y postcondiciones SHA256; mantener política DLL/GPU | MSI, actualización in-place con rollback, acciones, fuentes/redistribuibles y datos gestionados FS4 |
| M5-08 | Diagnóstico CLI/KDE de plan, import audit, estado de sesión e integridad de proveedores con estados separados | Integración real de catálogos externos, firma, entorno FS4 y pruebas KDE físicas |
| M5-09 | getaddrinfo/freeaddrinfo nativos, traducción explícita de ADDRINFOA/IPv4/IPv6, flags y WSA errores | DNS Unicode, async IOCP, audio/FAudio, SCM, entrada |
| M5-10 | Gates de CI tempranos, captura de revisión, hashes de logs y cobertura explícita de QA | CI final, pruebas Windows y Fedora físico; ningún NOT_RUN o SKIP es PASS |

### Uso de las nuevas herramientas

Captura previa de FS4 por propietario dedicado (sin root, servicio
parado y todos los escritores cooperantes cerrados). Verificar:

    python3 scripts/fs4_archive.py verify /ruta/privada/capture.tar

Restaurar solo datos no gestionados, a un directorio que no existe:

    python3 scripts/fs4_archive.py restore-plain /ruta/privada/capture.tar \
        --destination /ruta/privada/new-tree --offline-confirm

No usar esta salida como restauración de namespace NT gestionado.
El verificador admite xattrs y metadatos crudos del archivo; la
restauración rechaza xattrs NT/ACL, nombres internos, enlaces simbólicos,
modos inseguros, propietarios distintos y colisiones por casefold. El
etiquetado SELinux lo asigna la política del destino. No copiar
security.selinux de la fuente. El archivo no está firmado. No se
sobrescriben datos existentes. Se usa renameat2(RENAME_NOREPLACE).
Un error fsync posterior a publicación puede dejar destino publicado;
verificar antes de reintentar. No es rollback WAL ni remapeo de identidad.

Instalador EXE opcional a una nueva identidad de datos (no crea catálogo):

    ntnative-provision install-exe demo --offline-confirm \
        --file /ruta/setup.exe --sha256 HASH_EXE \
        --new-app demo-installed --expect-file 'Program Files/Demo/app.exe=HASH_APP'

Usar hashes SHA256 completos y reales. El original se copia con el
escáner conservador de ntnative-environment, sin datos gestionados,
hardlinks, ACL ni reparse points; un instalador que genere metadatos
no soportados será rechazado en vez de publicarse. El lock de sesión
solo cubre participantes cooperantes; cerrar lanzamientos directos.
Los archivos de la instalación se validan en una copia privada antes
de publicar. No cubre cambios fuera de C:, MSI o un rollback en sitio.
Sin ejecución de Wine o Proton como fallback.

    ntnative-library diagnose demo
    python3 scripts/model5-qa.py --report ./m5-qa-phase3

Un audit de imports con no resueltos no prueba ejecución; el informe
mantiene compatibility_verified=false. La herramienta QA no ejecuta
Mines, Squadron, WoW Forever ni instaladores desconocidos por su cuenta.
Los hashes de los logs permiten verificar integridad, no autenticidad.

### Validación y estado de la fase

El head anterior abcc721490674e259b22a74e9aa99fa59adaa252 obtuvo
fedora-rpm, filesystem4-linux, windows-native-scheduler, FileSystem4
ACL fast gate y Experimental thread supervisor exitosos. El job linux
falló al enlazar native-services.exe: el fichero ws2_32.def de prueba
no incluía las ocho nuevas funciones. En esta fase se corrigió el
archivo con ordinales y se añadieron nombres DNS. La nueva CI debe
validar el código nuevo; los resultados del head anterior no lo
certifican. El checkout local sigue bloqueado por DNS y no hay MinGW.
Ninguna familia upstream se declara integrada ni ningún hito integral
hasta cerrar sus bloqueos y completar las pruebas correspondientes.


## Cuarta fase — proveedores, registro, MSI y presentación (2026-12-01)

Base comprobada: a0d733c6b18d1606e4e6a957a7b3a795027f0605.
Los tres workflows de la tercera fase terminaron correctamente. La
cuarta fase necesita resultados propios.

| Hito | Incremento implementado | Pendiente |
| --- | --- | --- |
| M5-02 | msitools/libmsi del sistema para leer MSI; libarchive para CAB; puente Win64 a Vulkan nativo con 18 exports, instancias, dispositivos, colas, resolución controlada y ciclo de vida | Catálogo firmado, Vulkan 1.3, extensiones, comandos/recursos, WSI, DXVK y VKD3D-Proton reales |
| M5-04 | Transacción offline del árbol Registry completo, validación de reglas y readback antes de renameat2(EXCHANGE); primera creación con NOREPLACE; conversión de tipo explícita | KTM y transacciones desde PE, ACL, WOW64, FS4, escritores no cooperantes, recuperación automática tras caída |
| M5-06 | Swapchain HWND D3D12 con 2–4 imágenes RGBA8, copy-to-readback, fence, presentación SDL y ResizeBuffers; GetPixel; fixture PE de colores y redimensionado | WSI directo, D3D11, sincronización avanzada, formatos HDR, tearing, pantalla completa, GPU AMD física y proveedores DXVK/VKD3D-Proton |
| M5-07 | Inspección real de File/Media y despliegue de CAB interno con hashes por archivo y publicación de perfil nuevo; fixture MSI construido con msibuild | Motor de secuencias, Directory/Feature/Component, acciones, registro de producto, actualización/reparación/desinstalación y FS4 gestionado |

El puente Vulkan solo expone un subconjunto experimental de Vulkan 1.0.
No es una implementación Vulkan conforme, ni admite las extensiones
que requieren DXVK o VKD3D-Proton. Los punteros que devuelve GIPA/GDPA
pasan por el resolver de exports NT, no son punteros ELF entregados al
PE. No hay fallback a DLL externas para vulkan-1.dll. La implementación
usa los handles nativos bajo una tabla acotada y un lock; no constituye
una barrera de seguridad frente a PE malicioso dentro del proceso.

La presentación copia píxeles de la GPU por CPU hacia el GDI/SDL
existente; es síncrona, no zero-copy, no ofrece sincronización vertical
ni acredita rendimiento de juegos. No se mezcla la ABI COM de
proveedores gráficos extranjeros. El fixture comprueba los píxeles de
dos frames y el rechazo de resize con referencia externa viva.

La transacción del registro solo se admite con el perfil inactivo y
sin metadatos gestionados que el escáner no pueda copiar. El intercambio
de directorios es atómico para la publicación, pero no es un WAL de
recuperación: un fallo después del intercambio puede haber publicado
el árbol nuevo y dejado la copia anterior. No reintentar a ciegas.
La exclusión depende del lease cooperante; detener lanzamientos directos.

Ejemplo de uso MSI (hashes completos y de origen confiable):

    ntnative-provision inspect-msi demo --file package.msi --sha256 HASH_MSI
    ntnative-provision install-msi-payload demo --file package.msi --sha256 HASH_MSI --offline-confirm --new-app demo-installed --msi-file 'Payload=Program Files/Demo/payload.bin=HASH_FILE'

Instalar msitools desde la distribución si no está disponible. Solo
paquetes de confianza: msiinfo es un parser nativo del host, ejecutado
como usuario con límites de recursos, no aislado como un PE. La
integridad SHA256 no demuestra autenticidad. Se rechazan CAB externos,
tablas no admitidas y destinos existentes. El despliegue exige mapa
explícito para todos los File rows; no interpreta ni ejecuta secuencias
MSI y no registra el producto como instalado.

Pruebas dirigidas:
    
    make check-nt-registry-mutation check-nt-environment
    make check-nt-msi-payload-required
    make check-pe-graphics

El último target también ejecuta el fixture Vulkan PE. CI instala
msitools y selecciona Lavapipe para el gate gráfico. Ninguna prueba de
esta revisión se declara exitosa sin resultado de CI. No se fusiona el
PR hasta revisar resultados. Continúan pendientes las pruebas físicas
y diferenciales.
