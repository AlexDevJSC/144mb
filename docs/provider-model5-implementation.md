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
