# 24 — GameMode: perfil host de E/S por lanzamiento

Referencia: FeralInteractive/GameMode, `a74b8106a2236d1f2696aa44c93bc4c8ef13b42e`.
Se revisaron `README.md`, `LICENSE.txt`, `daemon/gamemode-ioprio.c`,
`daemon/gamemode-sched.c` y `daemon/gamemode-context.c`. Licencia BSD-3-Clause;
la implementación NT es original MIT basada en UAPI Linux, no copia de C upstream.

## Decisiones

- Adoptar I/O best effort por lanzamiento. El lanzador confiable invoca `ioprio_get`
  y `ioprio_set` sobre su propio hilo antes de `execv` de Bubblewrap. No acepta PID
  externo ni modifica el planificador NT; el modo se hereda por fork/exec ordinario.
- `NT_HOST_IO_PRIORITY=0..7` explícito en el entorno del host; ausente desactiva.
  Valor inválido aborta antes de preparar recursos del invitado. Si hay una
  prioridad no predeterminada se conserva íntegra, incluidos hints. Si el kernel
  deniega o no soporta la operación, advertencia y lanzamiento normal; no se
  intenta elevar privilegios. Si falla readback puede haberse aplicado la petición.
- No se exporta al PE ni se añade al entorno limpiado por Bubblewrap. No cambia
  la política del shell padre, el broker de almacenamiento, otros clientes o
  hilos existentes. El cambio acaba con los procesos que lo heredan. El efecto
  real depende del scheduler del dispositivo y no cubre E/S de un servicio separado.
- No adoptar gobernador CPU, overclock, GPU sysfs, core parking, SCHED_ISO,
  renice automático, scripts de configuración ni servicio D-Bus paralelo.
  Ya existe una autoridad NT de planificación/afinidad; los cambios globales
  requieren una política independiente y medición. Inhibición de pantalla se
  pospone hasta integrar una política de escritorio por ventana.

## Uso y validación

```sh
make check-host-ioprio
NT_HOST_IO_PRIORITY=2 build/pe-isolated-run /ruta/programa.exe
```

La prueba host cubre configuración inválida, modo apagado, aplicación real,
conservación de política explícita, herencia fork/exec y ausencia de cambios en
padre. Restricciones del kernel se identifican como SKIP, no como PASS de E/S.
Validación local del módulo: GCC 14.2.0, Linux x86_64 6.18.57, C17 con
-Wall -Wextra -Wpedantic -Werror, compilación normal y UBSan: ambos PASS.
No se pudo clonar 144mb desde el entorno local por DNS. Compilación completa,
fixture PE/Bubblewrap y efecto real sobre FPS/latencia pendientes de CI/Fedora.
No se declara mejora de rendimiento ni ampliación de equivalencia NT/Win32.
