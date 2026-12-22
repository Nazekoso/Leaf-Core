# Leaf Core: arquitectura y plan

Documento histórico del diseño (el proyecto se llamó Windows Toolkit hasta el 19/12/2026). La compilación, las versiones y las actualizaciones están en [DISTRIBUCION.md](DISTRIBUCION.md).

Proyecto nuevo e independiente. No reutiliza código ni arquitectura de la versión anterior; esta solo sirve de referencia visual. Los tres BAT son la referencia funcional.

## 1. Análisis de los BAT

| BAT | Operación original | Cómo se traslada |
|---|---|---|
| Cleaner 2.0 | `del/rd %LocalAppData%\Temp` | Recorrido nativo (`FindFirstFileExW`), borra contenido, conserva la carpeta raíz, no sigue enlaces/junctions, continúa ante archivos bloqueados o sin permiso. |
| Cleaner 2.0 | `del/rd C:\Windows\Temp` | Igual, requiere administrador. |
| Cleaner 2.0 | `Clear-RecycleBin -Confirm:$false` | `SHQueryRecycleBinW` (tamaño y número) + `SHEmptyRecycleBinW` sin confirmación. |
| Cleaner 2.0 | `Cleanmgr` | `ShellExecuteEx("cleanmgr.exe")` al final, solo si está marcado (desmarcado por defecto). |
| Reparar Windows | `sfc /scannow` y 3 x `DISM` | `CreateProcessW` con `CREATE_NO_WINDOW`, salida capturada por tubería, uno tras otro, código de salida real. Requiere administrador. |
| Updater | `winget upgrade` / `--all` | Análisis por paquete y actualización individual por ID exacto. Nunca `--all`. Exclusiones propias persistentes. |

El comando `stop` del final de Cleaner no es un comando válido de Windows: se ignora.

## 2. Tecnologías

- C++20, x64, Win32 puro. Runtime estático (`/MT`): no requiere VC++ Redistributable.
- Direct2D 1.1 + DirectWrite para dibujar; swap chain DXGI con alfa premultiplicado presentada mediante **DirectComposition**, para que la interfaz sea translúcida sobre el material del sistema.
- Material de fondo: Windows 11 22H2+ usa `DWMWA_SYSTEMBACKDROP_TYPE` (Acrylic/Mica); Windows 11 21H2 usa `DWMWA_MICA_EFFECT`; Windows 10 recurre a un fondo degradado propio con "aurora" multicolor suave (el Acrylic no documentado de Windows 10 va a tirones al arrastrar la ventana, así que no lo uso).
- Barra de título personalizada con snap layouts, esquinas redondeadas en Windows 11.
- WinGet: CLI de `winget.exe` sin ventana, salida analizada por columnas. Un paquete cuyo ID salga truncado o ambiguo se marca como "información insuficiente" y nunca se actualiza automáticamente.
- Todo lo que no forma parte de Windows queda fuera: sin .NET, Python, Node ni DLL externas.

## 3. Arquitectura (módulos)

```
src/
  main.cpp                 entrada, instancia única, argumentos (--elevated --page=)
  core/
    App                    bucle de mensajes, cola de tareas a la UI
    Window                 ventana sin marco, hit-test, DPI por monitor
    Renderer               D3D11 + D2D + DComp, presentación bajo demanda
    Backdrop               detección de versión y material (Acrylic/Mica/fallback)
    Theme                  claro/oscuro, detección del tema de Windows, color de acento
    Anim                   interpolaciones con easing y muelles; reloj por fotograma
    Worker                 hilos en segundo plano, cancelación, mensajes seguros a la UI
    Settings               %LOCALAPPDATA%\LeafCore\settings.ini y exclusions.txt
    Elevation              detección de admin y relanzamiento con UAC
    Process                CreateProcess sin ventana, lectura de salida (UTF-8/UTF-16)
  ui/                      widgets propios: Button, Checkbox, InfoBadge(!), Tooltip,
                           Spinner/barra indeterminada, Card, NavRail, ScrollList
  modules/
    Cleaner                motor de limpieza + pantalla principal
    Repair                 SFC/DISM secuencial + pantalla
    Updater                análisis WinGet, exclusiones, cola de actualización + pantalla
tests/                     autopruebas del motor (carpetas temporales falsas, archivos bloqueados)
dist/LeafCore.exe    entregable
```

Reglas: la UI nunca bloquea; todo trabajo pesado corre en `Worker` y comunica resultados por mensajes. Se redibuja solo cuando hay animaciones o cambios, para que la CPU esté en reposo cuando la app está quieta.

## 4. Experiencia de usuario

- Al abrir: pantalla **Cleaner**. Botón grande "INICIAR LIMPIEZA" en el centro, debajo cuatro tarjetas con casilla e icono `!` con tooltip del comando BAT original.
- Navegación lateral mínima: Cleaner (destacado), Reparar, Updater; selector de tema abajo.
- Resultados integrados por operación: estado, archivos eliminados, espacio liberado, no eliminados, errores.
- Progreso: real solo cuando existe (DISM informa porcentaje); en el resto, barra luminosa indeterminada continua. Sin porcentajes ni tiempos inventados.
- Updater: lista de tarjetas con nombre, ID, versión instalada y disponible, origen, casilla, estado y candado de exclusión. Botones: Seleccionar todas, Deseleccionar, Actualizar seleccionadas, Actualizar todo (excluye siempre los bloqueados).

## 5. Permisos

- Manifiesto `asInvoker`: la app arranca sin elevar.
- Temp del usuario, papelera y Updater no requieren admin.
- Windows\Temp y Reparar requieren admin: si no lo hay, se informa y se ofrece "Reiniciar como administrador" (relanza la app elevada en la misma pantalla).
- No se modifica el registro (solo se lee el tema de Windows), no se tocan servicios ni protecciones.

## 6. Compatibilidad Windows 10 / 11

- Acrylic/Mica del sistema solo en Windows 11; en Windows 10 se usa el fondo propio.
- Esquinas redondeadas y barra oscura nativa según versión.
- WinGet puede faltar (Windows 10 LTSC, equipos sin App Installer): Updater lo indica sin afectar a los otros módulos.
- SFC muestra salida en UTF-16 al redirigirse; DISM en la página de códigos OEM: ambos se decodifican.

## 7. Fases

1. **Base**: ventana, renderizador DComp/D2D, materiales, temas, animaciones, navegación. Compilar y comprobar visualmente (capturas).
2. **Cleaner**: motor + autopruebas sobre carpetas falsas con archivos bloqueados y de solo lectura; después la pantalla.
3. **Repair**: ejecución secuencial, captura de salida, códigos de salida, política: si un paso falla se continúa con los siguientes y el resultado final queda "completado con errores".
4. **Updater**: análisis, exclusiones persistentes, actualización individual y múltiple.
5. **Pruebas reales** (con tu autorización para cada una) y compilación final estática, verificando dependencias del exe.
6. **Entrega** de `dist\LeafCore.exe`.

## 8. Pruebas seguras

- Cleaner se prueba primero sobre carpetas temporales falsas creadas por las pruebas. Limpiar tus Temp reales o la papelera solo con tu permiso.
- SFC/DISM reales solo con tu permiso (tardan y requieren admin).
- WinGet: el análisis es de solo lectura; actualizar un paquete real solo con tu permiso y del paquete que elijas.

## 9. Planificación actual (decisión definitiva de Sergio, 20/12/2026)

Solo planificación: no hay autorización para desarrollar nada de esta sección hasta que Sergio apruebe cada fase.

### 9.1 Secciones del desarrollo actual

```
Mantenimiento   Cleaner · Repair · Updater
Sistema         Monitor (Monitor del sistema | Inicio de Windows)
Administración  Aplicaciones
Ajustes (abajo, igual que ahora)
```

- **Cleaner**: se mantiene exactamente como está. Sin analizador ni cambios de funcionamiento.
- **Repair**: se mantiene como está.
- **Updater**: se mantiene la gestión de actualizaciones actual.
- **Ajustes** e **idiomas**: se mantienen como están.
- **Monitor** (nueva): dos apartados independientes con la misma identidad visual, elegidos con el selector segmentado que ya usa Updater.
- **Aplicaciones** (nueva): sección independiente para consultar y gestionar el software instalado.

Encaje en la arquitectura: cada sección nueva es un `Page` (`Host.h`) con su motor en `src/modules/*Engine` y el trabajo pesado en hilos, como Updater.

### 9.2 Monitor: Sistema

| Dato | API |
|---|---|
| CPU total y por núcleo | `GetSystemTimes`; PDH `\Processor Information(*)\% Processor Utility` (mismo valor que el Administrador de tareas) |
| RAM | `GlobalMemoryStatusEx`, `GetPerformanceInfo` |
| GPU | PDH `\GPU Engine(*)\Utilization Percentage`, `\GPU Adapter Memory(*)`; DXGI `QueryVideoMemoryInfo` |
| Discos | PDH `\PhysicalDisk(*)\% Disk Time`, `Disk Read/Write Bytes/sec` |
| Procesos y consumo | `NtQuerySystemInformation(SystemProcessInformation)` o Toolhelp32; `GetProcessTimes`, `GetProcessMemoryInfo`, `GetProcessIoCounters`; GPU por proceso desde las instancias `pid_` de PDH |
| Temperatura GPU | API oficiales de los fabricantes que trae el propio driver, cargadas solo si existen: AMD ADLX/ADL (`atiadlxx.dll`), NVIDIA NVAPI (`nvapi64.dll`); Intel: no disponible |
| Temperatura CPU | **No hay API pública en modo usuario.** Las herramientas que la leen usan un driver de kernel (WinRing0), bloqueado por la lista de drivers vulnerables de Microsoft: no se usará. Se mostrará "No disponible"; como mucho la zona térmica ACPI (WMI) rotulada como tal, nunca como temperatura de CPU |

Rendimiento: muestreo a 1 Hz en un hilo solo mientras Monitor está visible; los gráficos interpolan entre muestras durante ~300 ms y vuelven a reposo, sin redibujar a 60 fps permanentemente. Al salir de Monitor el muestreo se detiene (CPU en reposo como ahora).

Complejidad: **media-alta** (gráficos nuevos, lista de procesos ordenable y PDH).

### 9.3 Monitor: Inicio de Windows

| Necesidad | API / mecanismo |
|---|---|
| Entradas | `HKCU`/`HKLM` `...\CurrentVersion\Run` (y `WOW6432Node`), carpetas Inicio de usuario y común (`SHGetKnownFolderPath`), tareas programadas de inicio de sesión (`ITaskService`) |
| Habilitar/deshabilitar | el mismo mecanismo que el Administrador de tareas: claves `Explorer\StartupApproved\Run`, `Run32` y `StartupFolder` (marca de activado/desactivado); para tareas, `IRegisteredTask::put_Enabled`. No se borra ninguna entrada |
| Fabricante y ubicación | firma `WinVerifyTrust` + certificado; `GetFileVersionInfo` (CompanyName) |
| Impacto | no hay API pública del "impacto" del Administrador de tareas. Se usará el registro `Microsoft-Windows-Diagnostics-Performance/Operational` (`EvtQuery`) cuando tenga datos; si no, "Sin datos" |
| Sospechosas / duplicadas | sin firma, ruta en Temp o AppData con nombre aleatorio, archivo destino inexistente, mismo destino repetido |

Las entradas de `HKLM` y las tareas de todos los usuarios requieren admin (se pide solo al cambiarlas). Antes de desactivar algo firmado por Microsoft o de seguridad/controladores (audio, táctil, antivirus) se muestra una advertencia.

Complejidad: **media**.

### 9.4 Aplicaciones

Reutiliza el motor de la fase A del Updater (`ListInstalled`, `IsEssential`, `Uninstall`, asistente siempre visible, confirmación). Se añade:

- Fecha (`InstallDate`), tamaño (`EstimatedSize`; si falta, cálculo opcional de `InstallLocation` en segundo plano), ubicación, icono (`DisplayIcon` → `PrivateExtractIconsW` → WIC → bitmap D2D).
- Buscar, filtrar y ordenar por nombre, fabricante, fecha o tamaño.
- Apps de Microsoft Store: listado con `Windows.Management.Deployment.PackageManager` (C++/WinRT, incluido en el SDK, sin dependencias). Como no tienen asistente, su botón abre la página de la app en Configuración de Windows; Leaf Core no las quita en silencio.
- "Potencialmente innecesarias": solo una etiqueta con motivo (lista curada de software promocional/prueba, apps duplicadas de la misma familia), nunca acción automática.
- Esenciales (Windows, runtimes, controladores) marcadas y sin botón de desinstalar.

Complejidad: **media** (la mitad ya existe).

### 9.5 Conflictos y decisiones

- **Navegación**: hoy son 3 secciones + Ajustes y atajos Ctrl+1..3. Pasan a 5 + Ajustes, con separadores de grupo (Mantenimiento / Sistema / Administración) en la barra lateral de 84 px y Ctrl+1..5. Es el único cambio visual en lo existente; se hará en la fase de infraestructura, sin rediseñar.
- **Updater "Todas las apps" y Aplicaciones** se solapan. Se mantienen ambos (Updater no se toca) usando el mismo motor; una sola desinstalación a la vez en toda la app (bloqueo compartido).
- **Idiomas**: los textos nuevos se añaden a la tabla en es/en/fr/de; el sistema de idiomas no cambia.
- **Tamaño del exe**: hoy ~0,8 MB; estimación final ~1,1 MB. Sin dependencias nuevas.
- **Elevación**: se sigue arrancando sin admin. Piden admin solo: cambiar entradas de inicio de `HKLM`/tareas comunes y los detalles de procesos protegidos (sin admin se muestra lo accesible).

### 9.6 Orden de implementación

1. **Infraestructura común** (pequeña): grupos en la barra lateral, selector segmentado compartido, primitivas de gráfico (línea/área animada), extraer el motor de apps a un módulo común.
2. **Aplicaciones** (media).
3. **Monitor: Inicio de Windows** (media).
4. **Monitor: Monitor del sistema** (media-alta).

Cada fase: compilar, pruebas automáticas, pruebas de interfaz sin acciones reales, respaldo del exe y commit; las acciones reales (desactivar inicio, desinstalar) solo con autorización de Sergio.

### 9.7 Descartado o pospuesto

- **Drivers: descartado** del desarrollo actual. No se crea la sección ni se añade a la barra lateral ni a la interfaz; no se implementa detección, descarga ni instalación de controladores. La investigación previa de fuentes de drivers queda solo como referencia histórica.
- **Analizador de almacenamiento: pospuesto** a una versión futura. No se integra en Cleaner; nada de análisis de unidades, carpetas o archivos grandes.
- **Detección de duplicados: pospuesta** junto con el Analizador.

## 10. Reparar › Arreglos (encargo de Sergio, 22/12/2026)

Referencia: FixWin 11.2, de The Windows Club (desarrollador: Paras Sidhu). No es de Microsoft. Solo se tomó la lista de problemas que resuelve; el código es propio. Este encargo sustituye a «Repair se mantiene como está» (9.1) y a «No se modifica el registro» (5) para esta vista.

Motor `FixesEngine` (sin interfaz) y vista `FixesView`, dentro de `RepairPage`. Reglas:

- Cada arreglo pide confirmación y dice qué cambia. Solo se ejecuta uno a la vez.
- Son 22 arreglos y reparan averías; no cambian preferencias (Sergio, 22/12/2026). Por eso no hay arreglos para acoplar ventanas, notificaciones ni hibernación, y no se señalan un tamaño de paginación puesto a mano ni un icono ocultado por el usuario.
- Diagnosticar solo lee. Si a este Windows le falta el componente (Defender, Store, búsqueda...), el arreglo no se muestra: no es una avería. Si su servicio está desactivado, se explica y no se ofrece.
- `memory`: compara la RAM de la placa (SMBIOS) con la que usa Windows y lee `truncatememory`, `removememory` y `numproc` de la entrada de arranque actual en el registro (`HKLM\BCD00000000`), sin interpretar textos de `bcdedit`. Solo quita esos límites, tras `bcdedit /export` y con «Deshacer» del valor exacto. Falta anormal: más de la cuarta parte y más de 1,5 GB; en ese caso, sin límite de arranque, solo explica.
- `netstuck`: usa el indicador de conectividad de Windows. Va de menos a más y comprueba después de cada paso: cachés DNS y ARP, renovar DHCP (solo si el adaptador lo usa) y reiniciar el adaptador en una sola operación Plug and Play. No cambia configuración. Winsock y TCP/IP quedan como último recurso.
- Registrar aplicaciones de Windows tiene un máximo de 2 minutos por paquete; después se cancela.
- Antes de cambiar un valor del registro se guarda en `%LOCALAPPDATA%\LeafCore\arreglos\<id>.undo`. Sin copia no hay cambio. «Deshacer» lo restaura. Si la copia no se puede leer o nombra otros valores, no se cambia nada.
- El Firewall se exporta antes de restablecerlo. TCP/IP guarda `red.txt` como referencia (sin deshacer automático). Si ya había una copia, se conserva con su fecha en el nombre.
- Las carpetas de Windows Update se renombran a `.leafcore`, no se borran.
- Punto de restauración opcional en los arreglos de más alcance. Si se pide y falla, no se cambia nada.

Descartado de FixWin:

| Función | Motivo |
|---|---|
| Internet Explorer, Windows Media Player, Sticky Notes, Office antiguo, imagen de recuperación | Obsoleto |
| Vaciar la Papelera dañada, borrar listas de accesos, restablecer Edge, Bloc de notas, teclado y panel táctil | Borra datos o preferencias |
| Restablecer directivas de grupo, contraseñas, activación, reactivar Windows Script Host | Afecta a la seguridad o a la licencia |
| Registrar todas las DLL o todas las aplicaciones | Puede causar más fallos; SFC, DISM y los arreglos concretos cubren el caso |
| Filtros de CD/DVD, Wi-Fi tras actualizar, WSL, Sandbox, batería | Muy específico o depende de controladores |
| OneDrive | Se gestiona en Monitor › Inicio de Windows |
| Solucionadores de problemas | Windows los ha trasladado: se abre su página en Configuración |

Pruebas: `selftest` usa un registro aislado y carpetas falsas; `tests\window\fixes.ps1` maneja la interfaz en modo simulado.

## 11. Unidades: panel y herramientas de cada disco (encargo de Sergio, 22/12/2026)

«Analizar» examina todos los discos; después cada uno tiene su «Sanar». Un clic en el disco abre su panel: Resumen, Salud, Velocidad, Sectores y Herramientas. FixWin no tiene apartado de discos ni usa CHKDSK: estas herramientas son propias.

Motores: `DrivesEngine` (inventario, SMART, comprobaciones de Windows) y `DriveToolsEngine` (herramientas). Vistas: `DrivesPage` (lista) y `DriveDetail` (panel). La lógica trabaja sobre `BlockDev`, así que las pruebas usan discos simulados.

- **«Sanar» nunca pierde datos**: conecta el disco, quita el modo de solo lectura, recupera el sector de arranque de la partición desde su copia, repara el sistema de archivos y optimiza. En la unidad de Windows, la reparación queda para el próximo reinicio.
- **Sectores ilegibles**: se vuelven a leer; lo que responde se conserva y el resto se escribe con ceros para que el disco lo reasigne. Su contenido se pierde y se avisa de los archivos afectados.
- **Almacenamiento falso**: se escriben marcas al principio y en 128 puntos, se busca dónde aparecen y se devuelve lo que había. Si es falso, «Ajustar» crea una tabla MBR con una partición del tamaño real (GPT guarda una copia al final, donde no hay nada). El chip sigue anunciando su capacidad falsa: no se puede cambiar desde Windows.
- **Dejar como nuevo**: rápido (particiones y formato) o completo (escribe y comprueba cada sector antes). El daño físico no se arregla: se aparta y se dice.
- **Doble confirmación** en todo lo que pueda perder datos: una casilla, o escribir BORRAR si se borra el disco.
- **Protecciones**: no se borra el disco de Windows, el de arranque, el de la memoria virtual, el que contiene Leaf Core ni los que forman un conjunto; si no se puede comprobar, tampoco. Antes de escribir se comprueba que el disco sigue siendo el mismo (modelo, serie, firmware y tamaño) y se bloquean sus volúmenes: con un archivo abierto no se empieza.

Pruebas: `selftest` (discos simulados), `tests\window\vhd.ps1` (herramientas reales sobre un disco virtual temporal) y `tests\window\drives.ps1` (interfaz, en modo simulado). Ninguna escribe en discos reales, salvo el archivo temporal de la prueba de velocidad si se lanza a mano.
