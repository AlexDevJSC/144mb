# 24 — GameMode: perfil de recursos host integrado

Estado: **PARA PRUEBAS**. Integración de todo lo seleccionado para el alcance
NT Native Linux; no equivale a copiar GameMode íntegro ni a certificar Fedora.
Referencia: FeralInteractive/GameMode, `a74b8106a2236d1f2696aa44c93bc4c8ef13b42e`.
Licencia BSD-3-Clause; código NT original MIT basado en interfaces públicas.
Revisión: README, LICENSE, daemon/{gamemode-ioprio,gamemode-sched,gamemode-context,
gamemode-cpu,gamemode-gpu,gamemode-dbus,gamemode-config,gamemode-wine}.c,
common/{common-pidfds,common-power,common-profile}.c, util/x3dmodectl.c y el
inventario del árbol upstream. No se redistribuye código upstream.

## Disposición funcional

| Capacidad GameMode | Decisión final |
| --- | --- |
| I/O best effort | NT-Core: ioprio_get/set de hilo propio antes de exec; conserva política explícita, no modifica broker separado. |
| Nice, prioridad y afinidad | Reutilizar autoridad Core4: pruebas process-priority-class, process-affinity-mask, thread-group-affinity y dynamic-priority-boost. No imponer renice host por encima de semántica Win32. |
| Gobernador CPU y perfil plataforma | NT-Core: solicitar `performance` por HoldProfile de Power Profiles Daemon / proveedor compatible; decisión del servicio y sin escrituras sysfs. |
| Inhibición de pantalla | Solicitud de escritorio org.freedesktop.ScreenSaver, cookie ligada a conexión; opt-in, no desbloquea sesión. |
| Ciclo de vida y clientes concurrentes | Guardian por lanzamiento, pidfd de dueño, cookies y conexiones independientes; autoridad del servicio existente arbitra solicitudes. |
| Configuración y detección Wine | Entorno explícito del lanzador Linux confiable, sin configuración desde directorio invitado; no necesita inferir PID de Wine. |
| GPU clock / NVIDIA overclock / AMD manual perf | Rechazados como mutaciones globales específicas de dispositivo y ajenas a ABI NT. El perfil plataforma puede influir según proveedor; no prometer control GPU. El driver Linux/Mesa conserva gestión dinámica. |
| Core parking / X3D sysfs, split-lock, SCHED_ISO | Rechazados: afectan otros procesos, seguridad o requieren política/kernel específico. Afinidad selectiva ya pertenece a Core4. |
| Scripts personalizados, pkexec, PAM, daemon propio | Rechazados: arbitrarios, ampliación de permisos o duplicidad de autoridad. No copiar. |

## Contrato de sesión host

`NT_HOST_IO_PRIORITY=0..7` (ausente desactiva); `NT_HOST_PERFORMANCE=0/1` y
`NT_HOST_INHIBIT_IDLE=0/1` (ausentes desactivan). Valores inválidos se rechazan
antes de preparar recursos del invitado. El modo predeterminado es inalterado.
El lanzador aplica únicamente hints opcionales al final de su ruta de preparación,
antes de exec de Bubblewrap, sin transmitir variables ni conexiones D-Bus al PE.
El guardian es hijo del lanzador de un solo hilo, sin elevación ni root, cierra
**todos** los FD salvo pidfd del propietario y canal de respuesta mediante
close_range; no conserva FD de perfiles, broker, grants ni stdio. Si no puede
aislar FD no solicita recursos. El PID del propietario se mantiene al hacer exec;
poll sobre pidfd detecta salida normal, fallo exec y SIGKILL sin PID reuse.
El guardian libera las cookies y desconecta; al morir su conexión se pierde.
Límites: no es daemon persistente, no sigue procesos ajenos, no cubre por sí solo
clientes que vivan fuera del árbol de Bubblewrap ni restauración de hardware si
un servicio externo incumple su contrato. No depende de una API de GameMode.

El proveedor se carga por ABI pública de libsystemd.so.0 (opcional). Se prueba
primero org.freedesktop.UPower.PowerProfiles y luego net.hadess.PowerProfiles;
se usa HoldProfile/ReleaseProfile. Para pantalla, Inhibit/UnInhibit del servicio
org.freedesktop.ScreenSaver. Si el proveedor no está, deniega o falta capability,
se informa de los hints no adquiridos y se conserva la ejecución. Timeout de
llamada 750 ms y de arranque 5 s; si se supera, se termina el hijo propio
sin intentar elevar privilegios. Si solo se adquiere una solicitud, esa se mantiene.
Nunca escribir sysfs, alterar SELinux ni instalar reglas PAM/polkit. El usuario
puede cambiar políticas desde Fedora/KDE; las solicitudes no garantizan FPS.

## Pruebas y uso

```
make check-host-ioprio check-host-session
NT_HOST_IO_PRIORITY=2 NT_HOST_PERFORMANCE=1 NT_HOST_INHIBIT_IDLE=1 \
    build/pe-isolated-run /ruta/programa.exe
```

La primera fase pasó CI completa en 56262f5686317cdff0d5a880e63898058e106d5b.
Nueva fase: GCC 14.2.0, Linux x86_64 6.18.57, C17 estricto y UBSan: PASS local
como usuario nobody, con fork/exec, pidfd, SIGKILL, cierre de FD, opciones
inválidas, fallback legacy, denegación y timeout. La interfaz D-Bus se prueba
con doble de ABI controlado; no es prueba de servicios reales. Sonda sin servicio
real retorna máscara 0 sin abortar. No se dispone de Bubblewrap ni sesión KDE
física en entorno local y DNS impide clonar 144mb. CI completa del nuevo SHA y
prueba de aceptación con servicios reales (dos sesiones, liberación de leases,
fallo de exec/kill y restauración según servicio) pendientes. El estado pasa a
COMPLETADA solo tras validación y merge. Core4 96% documental no cambia.
