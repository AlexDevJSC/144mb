# Instrucciones para Codex y colaboradores

Trabaja sobre Linux x86-64. Lee `README.md`, `docs/architecture.md`,
`docs/reuse.md` y la tarea correspondiente en `docs/backlog.md` antes
de modificar código. Usa una rama corta por tarea.

## Contratos

- Define entradas, salidas, tamaños, alineación, ABI, códigos NTSTATUS,
  permisos y efectos parciales observables antes de implementar una API.
- Verifica los contratos con documentación pública y pruebas sintéticas
  en Linux. Registra la versión de la referencia, el comando y el resultado.
- Usa Linux estándar y conserva los caminos de error. Las primitivas de
  objetos y memoria deben tener límites explícitos de vida, propiedad y
  concurrencia. Conserva SELinux y el principio de mínimo privilegio.
- Mantén el código de Windows invitado separado de las interfaces del host.
  La ejecución de PE de laboratorio se limita a fixtures generados en el
  propio build. El soporte de PE externos exige diseño y revisión de
  aislamiento previos.
- Registra la licencia y el origen de cada dependencia. Usa SPDX para
  código propio, sin copiar implementaciones externas a los módulos MIT.
  Excluye código filtrado, DLL propietarias y bypasses de DRM o antitrampas.

## Verificación y entrega

- Ejecuta todas las pruebas en Linux x86-64, incluidos los PE de laboratorio.
  Usa `make -j2 check check-pe` con GCC y binutils. Con MinGW-w64
  disponible, ejecuta también `make check-pe-import`.
  Si no está disponible la herramienta PE, ejecuta `make check` y
  registra la limitación.
- Para cambios de parser o ABI, repite las pruebas con UBSan y agrega un
  caso mínimo que cubra el fallo. Para cambios observables, añade un
  fixture reproducible que se ejecute en Linux.
- Registra compilador, kernel, arquitectura, backend y comandos. Separa
  resultados locales de CI y de mediciones externas. Usa las indicaciones
  de `docs/validation.md` para comparar rendimiento.
- Presenta un PR con justificación, evidencia, revisión y alcance de
  licencia. Deja la fusión al mantenedor después de revisión y CI.
- Si se coordinan agentes, separa investigación, código y revisión.
  Cada resultado debe incluir evidencia que el integrador pueda
  verificar. Usa directorios de build distintos para pruebas simultáneas.

## Modelo 6 (decisión arquitectónica vigente)

Aplica [NT Native Direct](docs/model6-native-direct.md). La ruta gráfica normal debe mantener las imágenes en GPU, sin readback ni GDI por fotograma. DirectX, COM y MSI permanecen en usuario; integrar kernel solo con beneficio medido y preservando FS4/ACL/SELinux/Core4. No aceptar una ruta directa por un cambio de nombre o contrato. El readback M5 queda explícitamente limitado a diagnóstico. Mantén los siguientes invariantes del Modelo 5.

Usa [el contrato de proveedores](docs/provider-architecture.md) y la
[hoja de ruta por dependencias](docs/provider-roadmap.md) como punto de
partida de cada nueva contribución. El backlog histórico se conserva como
referencia, no como orden obligatorio. No hay un paquete NT-Wine ni una
obligación de agotar las 24 tecnologías por tamaño. Conserva una única
autoridad de estado por subsistema y un propietario por módulo PE. El
código de proveedores candidatos no se considera integrado hasta que
exista adaptación funcional, licencia registrada, pruebas y revisión.

## Modelo 7 Modular Direct (propuesta incremental)

Consulta [la decisión M7](docs/model7-modular-direct.md) antes de añadir
una nueva implementación Windows. Busca primero una familia upstream
o biblioteca Linux utilizable; registra el motivo concreto de no
reutilizarla si se decide desarrollar código propio. La integración
debe ejecutar un contrato real desde PE, no solo preparar fuentes o
resolver imports. No introducir intermediarios por modularidad,
duplicar autoridades ni habilitar fallback externo. Se conservan
los invariantes M5/M6 y las puertas de pruebas de cada dominio.
