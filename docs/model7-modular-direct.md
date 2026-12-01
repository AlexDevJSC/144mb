# Modelo 7 — NT Modular Direct: reutilizar antes de reimplementar

Propuesta incremental sobre Modelo 6.2. No es una nueva capa de runtime,
no es un paquete NT-Wine, no es una declaración de compatibilidad Windows.
Conservar el cargador, FS4, broker, Core4, aislamiento y ruta gráfica
directa mientras no exista reemplazo funcional equivalente y medido.

## Regla de desarrollo

1. Reutilizar directamente una biblioteca de Linux o una familia PE
   revisada cuando su ABI, dependencias, licencia y propiedad lo permitan.
2. Adaptar únicamente las fronteras incompatibles. Mantener el código
   upstream coherente; no extraer una DLL de Wine ignorando sus imports
   Unix/PE, wineserver, win32u o estructuras compartidas.
3. Desarrollar código propio solo si falta una alternativa compatible o
   una diferencia de semántica/rendimiento medible lo justifica.
4. Seleccionar el proveedor al resolver el módulo, no por llamada.
   No introducir IPC, despacho universal, ni copias globales por modularidad.
5. Un propietario por recurso y por módulo. No mezclar objetos COM de
   proveedores diferentes ni eludir FS4, SELinux o la compuerta PE existente.

## Entregas por valor, no por número de API

| Frente | Reutilizar | Criterio real |
| --- | --- | --- |
| Runtime | Wine NTDLL/kernelbase/kernel32, servidor y familias coherentes; ReactOS referencia por archivo | Construir revisión fija, probar contratos y decidir autoridad de objetos/registro/FS4 antes de sustituir un módulo. No ejecutar Wine externo como fallback. |
| Gráficos | DXVK + VKD3D-Proton, puente Wine Vulkan y generadores, Mesa RADV | Aprovechar staging M6 y auditoría #232; cerrar imports/ABI, validar familia DXGI y primer render PE, no implementar Vulkan función por función si la adaptación es viable. |
| Aplicaciones | Recetas de Winetricks/Lutris y capacidades Bottles/UMU ya existentes | Reusar recetas revisadas y herramientas actuales, ejecutar instalador real y probar rollback. |
| Audio | FAudio, PipeWire, contratos Wine | Integrar familias completas pequeñas con ABI real; después XAudio2/COM y dispositivos. |
| QA | Suites upstream y existentes | Misma carga, mismos permisos y revisión; pruebas PE y Fedora física. |

No exigir reescritura completa de Core4/FS4 antes de un módulo independiente.
Wine completo puede ser un candidato coherente, pero introducirlo como
runtime paralelo perdería la autoridad única; no está integrado aquí.

## Primera entrega real: X3DAudio legado

Wine 11.0 (db11d0fe6a169c457e23d007e20404643d067aa8) contiene
dlls/x3daudio1_0..7/*.spec y dlls/xaudio2_7/x3daudio.c. Los ocho módulos
AMD64 exportan X3DAudioInitialize (void en legado) y X3DAudioCalculate.
Wine delega DSP a FAudio. Se aplica el mismo contrato público mediante
un adaptador MIT propio de dos funciones; no se copia código LGPL ni se
implementan algoritmos acústicos. FAudio permanece biblioteca del sistema
con licencia Zlib. Referencia del API FAudio:
https://github.com/FNA-XNA/FAudio/blob/eef1236252441060be18eb4a801c3f4d288c300c/include/F3DAudio.h
Referencia Wine:
https://github.com/wine-mirror/wine/blob/db11d0fe6a169c457e23d007e20404643d067aa8/dlls/xaudio2_7/x3daudio.c

El build enlaza FAudio cuando pkg-config FAudio está presente. El RPM y
la CI de Linux exigen la dependencia. Los ocho nombres se resuelven al
mismo par de exports Win64, sin lookup por muestra. Si no se construye
con FAudio no se publica esta familia; se conserva el comportamiento
histórico del loader, sin fallback por símbolo. El handle de 20 bytes
se copia a una variable alineada para el ABI C, y los buffers DSP se
utilizan directamente. No hay nuevo broker ni dispositivo, mezcla o
privilegio. El adaptador no aporta XAudio2, WASAPI, reproducción física
ni conformidad completa de X3DAudio. FAudio no implementa DELAY y el
adaptador rechaza esa bandera (void, LastError NOT_SUPPORTED, sin
alterar salida). El soporte de geometría/curvas depende de FAudio;
no se certifican entradas inválidas o memoria invitada arbitraria.
No se añaden nombres u ordinales sin evidencia.

Pruebas:
- make check-x3daudio: compara matrices, Doppler, LPF, reverb y distancia
  de llamadas resueltas Win64 con llamadas directas al mismo FAudio.
- make check-pe-x3daudio: PE MinGW con IAT real a 1_7, carga dinámica y
  cálculo de izquierda/derecha con los ocho nombres, más FreeLibrary.
- make -j2 check check-pe: regresiones históricas.
- La CI debe confirmar este head; el contenedor local no dispone de
  libFAudio de desarrollo ni checkout completo (DNS GitHub bloqueado).

Próxima entrega: usar los resultados del auditor M6.2.1 para seleccionar
una familia real upstream y cerrar sus dependencias, incluyendo
el puente Vulkan de Wine si es viable sin duplicar autoridades.
No declarar ejecutados DXVK/VKD3D-Proton ni Wine por el hecho de
compilar sus fuentes.
