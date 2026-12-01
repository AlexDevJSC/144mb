# Modelo 5 — arquitectura híbrida por proveedores NT

**Vigencia:** base conservada por [Modelo 6 NT Native Direct](model6-native-direct.md), que prevalece en la ruta de presentación gráfica y en la integración selectiva del kernel.
Estado: decisión adoptada por el propietario; implementación inicial v1.
Fecha: 2026-11-30. Base: 6f2a5b2066095ca915d5ad97048f3179b9d74c08.

## Invariantes

Linux sigue siendo el kernel y propietario de sus drivers. El runtime NT
mantiene ABI Microsoft x64, frontera invitado/host, aislamiento Bubblewrap,
SELinux, Core4 y autoridad FileSystem4. Las herramientas de aplicación
orquestan; no implementan otro registro, otra seguridad o un segundo loader.
No hay paquete NT-Wine ni fallback automático a Wine/Proton externo.
Los dominios son contratos lógicos y no obligan a dividir hoy todos los
ficheros existentes ni a lanzar procesos o instalar RPM separados.

Cada recurso compartido (handle, proceso, objeto, clave, archivo, dispositivo)
tiene un único propietario de estado. Cada DLL tiene un propietario de módulo
completo durante la vida del grafo. Cuando módulos comparten objetos y ABI
(p.ej. DXGI/D3D11/D3D12), se admiten como conjunto coherente, no como
selecciones independientes de símbolos. No se puede descargar una DLL y
elegirla automáticamente sobre un proveedor nativo. Una migración de estado
exige un formato, prueba de compatibilidad y ruta de retorno documentados.

## V1: contrato de resolución PE implementado

La autoridad actual sigue siendo el catálogo de exports nativas
(`src/runtime/exports.c`) y el grafo PE (`src/pe/dll_graph.c`).
`nt_provider_policy` de `src/runtime/host_profile_policy.h` distingue tres
resultados: NATIVE, PE_LOCAL y DENIED. La política se copia al crear el grafo,
antes de ejecutar código invitado. El nombre se normaliza al basename DLL.
No se añaden rutas host, `dlopen` de PE ni permisos. Las familias centrales
y los módulos nativos declarados permanecen reservados incluso si faltan
exports; D3D12, DXGI, D3DCompiler, DXCompiler y Streamline también se
reservan en builds sin backend gráfico.

Orden de decisión: propietario nativo reservado; bloqueo explícito
native-only de módulo no nativo; restricción externa opcional; PE local.
Una lista de admisión jamás convierte un módulo nativo en externo.
No hay fallback por símbolo. Los imports por ordinal, nombre, dependencias
recursivas y LoadLibrary utilizan el mismo grafo. Si falta un símbolo de
un proveedor elegido, se devuelve el error real; no se cambia propietario.
Se rechazan nombres de archivo ambiguos por casing incluso si hay un
match exacto. Los módulos externos siguen sujetos a las restricciones
del cargador PE existente; admitirlos no acredita ABI o seguridad.

En `[nt]` de un perfil, `dll_external_allow = ["companion.dll"]` permite
únicamente ese nombre externo y conserva nativos. `[]` deniega todos los
externos. Ausente conserva el comportamiento histórico; `dll_native_only`
tiene precedencia si coincide. Máximo 16 nombres canónicos por lista.
El host acepta NT_HOST_DLL_EXTERNAL_ALLOW y NT_HOST_DLL_NATIVE_ONLY,
validándolos antes de Bubblewrap, con solo estas variables tipadas
reenviadas. `ntnative-open --plan --profile ID` muestra la lista
(serializada por comas o null si ausente), no realiza descargas. La nueva
regla requiere runtime actual y no se admite en perfiles supervisados.
No es una frontera de seguridad contra código invitado que ya ejecuta
instrucciones nativas, ni un verificador criptográfico de DLL.

##Extensión experimental M5-02

El lock PE-local de revisión y digest fija los bytes admitidos y deniega
la creación del grafo si algún miembro no es admisible. No modifica la
autoridad de módulos nativos. No hay certificado de ABI, firma de
procedencia ni sustitución completa. Véase [contrato y límites de la
revisión](provider-model5-implementation.md# m5-02-admisión-versionada-experimental).

## Contrato de admisión de futuros proveedores

Antes de habilitar uno nuevo, el PR debe declarar: dominio y autoridad
del recurso; conjunto indivisible de módulos y API sets; revisión exacta
upstream, licencias por archivo y dependencias transitivas; ABI host/guest
y versionado de interfaz; inicialización, referencias, hilos y teardown;
requisitos de sandbox, permisos y formatos persistentes; selección
explícita, fallo sin fallback y reversión previa al lanzamiento.
Se admiten primero fixtures reproducibles y comparación con el proveedor
anterior. Se exigen pruebas negativas (ausencia, versión errónea, colisiones,
API no implementada) y regresiones. No se cambia un proveedor con objetos
vivos. Las capas de terceros quedan en los dominios NT correspondientes,
con sus licencias preservadas y sin copiar LGPL/GPL al código MIT.
Un adaptador host o una receta de importación no es una integración PE.
El catálogo de futuros proveedores versionados, su admisión criptográfica
y la sustitución completa de módulos nativos NO están implementados en v1.

## Dominios y proveedores

| Dominio | Autoridad actual (alcance parcial salvo evidencia) | Candidato, no activo por esta decisión |
| --- | --- | --- |
| NT-Core / objetos | runtime y broker NT, Linux | Wine NTDLL/server por contrato; ReactOS referencia |
| NT-Loader / NT-API | grafo PE y exports | semántica y código adaptable Wine loader |
| NT-FileSystem / I/O / Security | FileSystem4, servicio y broker | referencias Wine/ReactOS; Linux FUSE, Btrfs |
| NT-Registry | hive actual | modelo de registro Wine/ReactOS adaptado a la misma autoridad |
| NT-Components | COM/WIC parcial | Wine COM/OLE/RPC, por etapas |
| NT-Graphics | libvkd3d, Vulkan, SDL/Cairo | DXVK + VKD3D-Proton con DXGI común, Wine Vulkan |
| NT-Audio | FluidSynth y adaptadores host | FAudio, PipeWire |
| NT-Network | Winsock parcial | Wine Winsock y Linux |
| NT-Desktop/Input | SDL/Wayland, KWin | interfaces Wine y herramientas Linux |
| NT-Application | lanzador/perfiles/recetas propios | MSI Wine, Lutris, completar Bottles/Winetricks |
| NT-QA | CI y fixtures controlados | pruebas Wine/ReactOS, MangoHud opt-in |

Ver [inventario de las 24 fuentes](../integration/nt-packages/upstream-sources.json)
para procedencia; ver [hoja de ruta](provider-roadmap.md) para orden y criterios.
No se elevan porcentajes ni estados por esta decisión.
