# 23/24 — UMU Launcher: integración NT-Application

Estado: **para pruebas**, integración integral de las capacidades seleccionadas,
no implementación de Proton ni paridad Steam. Base NT `3c84de06d4057752ccbe93b8a1aec678491f06bd`.
Referencia: [UMU Launcher](https://github.com/Open-Wine-Components/umu-launcher),
revisión consultada `e2b203a1fdd2af9f35166f5713cb3f85d72587e2`, GPL-3.0.
Implementación original MIT en Python 3.11+ basada en contratos públicos;
no se copia código GPL ni se añade Python al runtime PE en C.

## Selección por subsistema

| Fuente UMU | Decisión en NT |
| --- | --- |
| `umu_run.py`, `umu_plugins.py`, docs | CLI y TOML estrictos; argumento vectorial sin shell; selección de ejecutable, revisión y perfil por aplicación. |
| `setup_pfx`, GAMEID/STORE | Estado y configuración XDG privados por ID; mismo ID conserva datos; catálogo local y alias por tienda, sin scripts automáticos. |
| `build_command`, `run_command` | `execve` del lanzador nativo vecino o de una revisión instalada, opciones de host antes de `--`, salida/señales del proceso real. No se repite el sandbox. |
| `umu_runtime.py`, `umu_proton.py` | Reutilizar `packaging/fedora/install.sh`: adquisición explícita por SHA Git, staging, flock, publicación por rename y enlace current atómico. Selección de una revisión local, listado y rollback por lanzamiento. Sin descargas durante la ejecución. |
| `umu_util.py`, `umu_bspatch.py`, `src/lib.rs` | No introducir otro formato de paquetes, tar, delta/resume, verificador de firma ni clave de UMU: no se consume su infraestructura remota. DXC ya tiene SHA256 fijado por instalador. Una revisión local no es una firma de distribución. |
| Steam Runtime/pressure-vessel, Proton variables/prefix, Steam/Proton verbs | No aplicables al backend NT nativo. Bubblewrap y perfil C: existentes son las autoridades. No se simula Steam ni se modifica el ABI. |
| Protonfixes/Winetricks/DB remota | Catálogo local y opciones tipadas; no se ejecuta código de terceros ni se descargan correcciones. Recetas Winetricks se evaluarán en su revisión propia #22; no son necesarias para el lanzador nativo. |
| Gamescope/Steam overlay, X11 PID/window properties | Específicas de Steam; no cambiar propiedades ajenas. Presentación/overlay pertenecen a NT-Graphics/NT-Desktop, no al lanzador. |
| Zenity/logging | Diagnóstico stderr, `--plan` JSON sin argumentos, códigos de salida exactos; sin GUI adicional ni logs que incluyan tokens. |
| Packaging/Rust build | Make, RPM e instalador Fedora existentes; sin cargo, VDF, Steam o Wine. |

## Contrato de lanzamiento

`ntnative-open` se instala junto a `pe-isolated-run` y delega toda ejecución
PE al backend actual. El comando directo conserva el perfil de usuario
histórico, salvo que se elija explícitamente `--app-id`. Con un perfil nuevo
no se migra el C: anterior ni se copian permisos recordados. La separación
no constituye por sí sola una frontera de seguridad entre procesos host del
mismo UID. No ejecutar configuraciones no confiables ni como administrador.

- IDs de aplicación: 1–64 caracteres ASCII minúsculos, dígitos, `.`, `_`, `-`,
  con primer carácter alfanumérico. Directorios privados 0700, sin symlink en
  los directorios de aplicación. Creación concurrente sin sobrescribir datos.
- TOML `[nt]`: `exe` y `app_id` obligatorios; `args` array de cadenas; `runtime`
  SHA de 40 caracteres, `store` metadato, `performance` e `inhibit_idle` booleanos,
  `io_priority` entero 0–7. Máximo 64 KiB; fichero regular; claves extra rechazadas.
- Rutas relativas al fichero de configuración; `~/` es el HOME del usuario.
  No expansion de shell. `--share`, `--drive`, `--unc` solo como concesiones
  explícitas del host, validadas por el lanzador C. Nunca desde TOML.
- Las sesiones supervisadas FS4 no admiten perfiles ni revisiones alternativas.
  Se mantiene el entorno del supervisor para el lanzamiento directo.
- `--runtime SHA` solo selecciona un binario local instalado por usuario en
  `~/.local/share/nt-native-linux/versions/SHA/bin/pe-isolated-run`; no ejecuta
  un `PROTONPATH` arbitrario ni busca en PATH. Sin fallback automático si falta.
  Un runtime anterior puede no soportar todas las funcionalidades modernas;
  el pin explícito no certifica seguridad ni compatibilidad de una versión antigua.
- `--plan` no ejecuta ni crea perfiles; no sustituye preflight PE, política de
  concesiones ni validación del sandbox. Los errores de configuración retornan 2.

## Ejemplos

```sh
make check-nt-application
make all
build/ntnative-open --app-id wow-forever /ruta/WoW.exe
build/ntnative-open --plan --config perfil.toml
build/ntnative-open --list-runtimes
build/ntnative-open --runtime SHA_INSTALADO /ruta/app.exe
```

```toml
[nt]
app_id = "example-game"
exe = "~/Games/example/game.exe"
args = ["--fullscreen", "argumento con espacios"]
store = "gog"
performance = true
inhibit_idle = true
io_priority = 2
```

Para un catálogo reutilizable guardar `example-game.toml` en
`${XDG_CONFIG_HOME:-$HOME/.config}/nt-native-linux/apps/`. En el mismo directorio,
`aliases.toml` puede contener:

```toml
[aliases.gog]
"product-123" = "example-game"
[aliases.egs]
example = "example-game"
```

`ntnative-open --profile example-game`, `ntnative-open --list-profiles`,
`ntnative-open --store gog --store-id product-123`. El usuario selecciona y
mantiene el catálogo; no hay red ni cambios silenciosos. La adquisición de una
revisión sigue siendo explícita: `bash packaging/fedora/install.sh SHA` desde
una copia revisada, no desde un perfil. El instalador conserva versiones previas.

## Validación

Pruebas host con Python 3.13.5 en Linux x86-64: lanzador copiado en layout instalado,
backend ELF/script inerte que devuelve argv/entorno y código 37 (no ejecuta PE).
Ocho métodos de regresión cubren catálogo, alias, concurrencia, argv literal,
concesiones explícitas, perfiles privados, pin ausente/no confiable, denegación
FS4, TOML inválido, FIFO, tamaños y symlink. Ejecución por grupos locales con
`-W error::ResourceWarning`. El árbol completo no pudo clonarse por DNS;
compilación/CI del repositorio y aceptación real KDE/PE quedan pendientes.
No se afirma compatibilidad con WoW ni aumento del porcentaje Core4.
