# Windows Toolkit (nueva versión): arquitectura y plan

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
    Settings               %LOCALAPPDATA%\WindowsToolkit\settings.ini y exclusions.txt
    Elevation              detección de admin y relanzamiento con UAC
    Process                CreateProcess sin ventana, lectura de salida (UTF-8/UTF-16)
  ui/                      widgets propios: Button, Checkbox, InfoBadge(!), Tooltip,
                           Spinner/barra indeterminada, Card, NavRail, ScrollList
  modules/
    Cleaner                motor de limpieza + pantalla principal
    Repair                 SFC/DISM secuencial + pantalla
    Updater                análisis WinGet, exclusiones, cola de actualización + pantalla
tests/                     autopruebas del motor (carpetas temporales falsas, archivos bloqueados)
dist/WindowsToolkit.exe    entregable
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
6. **Entrega** de `dist\WindowsToolkit.exe`.

## 8. Pruebas seguras

- Cleaner se prueba primero sobre carpetas temporales falsas creadas por las pruebas. Limpiar tus Temp reales o la papelera solo con tu permiso.
- SFC/DISM reales solo con tu permiso (tardan y requieren admin).
- WinGet: el análisis es de solo lectura; actualizar un paquete real solo con tu permiso y del paquete que elijas.

## 9. Ampliaciones planificadas (20/12/2026, sin implementar)

Pedidas por Sergio: Analizador de almacenamiento en Cleaner, sección Monitor (Sistema e Inicio de Windows) y sección Aplicaciones. Solo planificadas: no se toca código hasta su aprobación por fases. Cleaner, Repair, Updater, Ajustes e idiomas no cambian salvo lo indicado en "Conflictos".

### 9.1 Organización prevista

```
Mantenimiento   Cleaner (Limpieza | Almacenamiento) · Repair · Updater · Drivers
Sistema         Monitor (Sistema | Inicio de Windows)
Administración  Aplicaciones
Ajustes (abajo, igual que ahora)
```

Encaje en la arquitectura actual: cada sección es un `Page` nuevo (`Host.h`), con su motor en `src/modules/*Engine` y trabajo pesado en hilos, como Updater. Las subsecciones son vistas internas de la página con el mismo selector segmentado que ya usa Updater ("Con actualización | Todas las apps"), así Cleaner y Monitor no se convierten en secciones aparte.

### 9.2 Analizador de almacenamiento (dentro de Cleaner)

| Necesidad | API de Windows |
|---|---|
| Unidades, total/ocupado/libre | `GetLogicalDriveStringsW`, `GetDriveTypeW`, `GetDiskFreeSpaceExW`, `GetVolumeInformationW` |
| Recorrer carpetas rápido | `FindFirstFileExW` (`FindExInfoBasic`, `FIND_FIRST_EX_LARGE_FETCH`); opcional con admin en NTFS: lectura de la MFT con `FSCTL_ENUM_USN_DATA` (método de WizTree, mucho más rápido) |
| Tamaño real en disco | tamaño asignado de cada entrada; no seguir puntos de reanálisis (junctions/symlinks) para no contar dos veces ni entrar en bucles |
| Categorías | por extensión (vídeo, imagen, audio, documentos, comprimidos, ejecutables, sistema, otros) |
| Duplicados (opcional) | agrupar por tamaño → hash del primer bloque → SHA-256 completo con `BCrypt` (CNG, incluido en Windows) |
| Eliminar | `IFileOperation` con envío a la Papelera por defecto y confirmación previa; nunca automático |

Seguridad: lista protegida (Windows, Program Files, ProgramData, WinSxS, raíz de perfiles, archivos con atributo de sistema, pagefile/hiberfil/swapfile); los archivos personales solo se eliminan si el usuario los selecciona y confirma. El análisis se lanza a mano, por unidad o carpeta, se puede cancelar, corre en segundo plano y guarda en memoria solo el árbol de carpetas y los N archivos más grandes.

Complejidad: **alta** (rendimiento del escaneo, memoria, navegación por árbol y visual tipo mapa). Duplicados: **media**, fase aparte.

### 9.3 Monitor: Sistema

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

### 9.4 Monitor: Inicio de Windows

| Necesidad | API / mecanismo |
|---|---|
| Entradas | `HKCU`/`HKLM` `...\CurrentVersion\Run` (y `WOW6432Node`), carpetas Inicio de usuario y común (`SHGetKnownFolderPath`), tareas programadas de inicio de sesión (`ITaskService`) |
| Habilitar/deshabilitar | el mismo mecanismo que el Administrador de tareas: claves `Explorer\StartupApproved\Run`, `Run32` y `StartupFolder` (marca de activado/desactivado); para tareas, `IRegisteredTask::put_Enabled`. No se borra ninguna entrada |
| Fabricante y ubicación | firma `WinVerifyTrust` + certificado; `GetFileVersionInfo` (CompanyName) |
| Impacto | no hay API pública del "impacto" del Administrador de tareas. Se usará el registro `Microsoft-Windows-Diagnostics-Performance/Operational` (`EvtQuery`) cuando tenga datos; si no, "Sin datos" |
| Sospechosas / duplicadas | sin firma, ruta en Temp o AppData con nombre aleatorio, archivo destino inexistente, mismo destino repetido |

Las entradas de `HKLM` y las tareas de todos los usuarios requieren admin (se pide solo al cambiarlas). Antes de desactivar algo firmado por Microsoft o de seguridad/controladores (audio, táctil, antivirus) se muestra una advertencia.

Complejidad: **media**.

### 9.5 Aplicaciones

Reutiliza el motor de la fase A del Updater (`ListInstalled`, `IsEssential`, `Uninstall`, asistente siempre visible, confirmación). Se añade:

- Fecha (`InstallDate`), tamaño (`EstimatedSize`; si falta, cálculo opcional de `InstallLocation` en segundo plano), ubicación, icono (`DisplayIcon` → `PrivateExtractIconsW` → WIC → bitmap D2D).
- Buscar, filtrar y ordenar por nombre, fabricante, fecha o tamaño.
- Apps de Microsoft Store: listado con `Windows.Management.Deployment.PackageManager` (C++/WinRT, incluido en el SDK, sin dependencias). Como no tienen asistente, su botón abre la página de la app en Configuración de Windows; Leaf Core no las quita en silencio.
- "Potencialmente innecesarias": solo una etiqueta con motivo (lista curada de software promocional/prueba, apps duplicadas de la misma familia), nunca acción automática.
- Esenciales (Windows, runtimes, controladores) marcadas y sin botón de desinstalar.

Complejidad: **media** (la mitad ya existe).

### 9.6 Conflictos y decisiones

- **Navegación**: hoy son 3 secciones + Ajustes y atajos Ctrl+1..3. Pasan a 6 + Ajustes con separadores de grupo (Mantenimiento / Sistema / Administración) en la barra lateral de 84 px y Ctrl+1..6. Es el único cambio visual en lo existente; se hará en la fase de infraestructura, sin rediseñar.
- **Updater "Todas las apps" y Aplicaciones** se solapan. Se mantienen ambos (Updater no se toca) usando el mismo motor; una sola desinstalación a la vez en toda la app (bloqueo compartido) para que no haya dos asistentes a la vez.
- **Cleaner**: la limpieza actual queda igual; el analizador es otra vista dentro de la misma página.
- **Idiomas**: los textos nuevos se añaden a la tabla en es/en/fr/de; el sistema de idiomas no cambia.
- **Tamaño del exe**: hoy ~0,8 MB; estimación final 1,1-1,3 MB. Sin dependencias nuevas.
- **Elevación**: se sigue arrancando sin admin. Piden admin solo: lectura rápida de la MFT, cambiar entradas de inicio de `HKLM`/tareas comunes, y detalles de procesos protegidos (si no hay admin se muestra lo accesible).

### 9.7 Orden de implementación propuesto

1. **Infraestructura común** (pequeña): grupos en la barra lateral, selector segmentado compartido, primitivas de gráfico (línea/área animada), extraer el motor de apps a un módulo común.
2. **Aplicaciones** (media): reaprovecha la fase A; entrega rápida y de bajo riesgo.
3. **Monitor: Inicio de Windows** (media): API claras y cambios reversibles.
4. **Monitor: Sistema** (media-alta): gráficos y muestreo.
5. **Cleaner: Analizador de almacenamiento** (alta), y después **Duplicados** (media).
6. **Drivers** (fases B y C): en pausa hasta que Sergio lo decida; ver la arquitectura de Drivers.

Cada fase: compilar, pruebas automáticas, pruebas de interfaz sin acciones reales, respaldo del exe y commit; las acciones reales (eliminar, desactivar inicio, desinstalar) solo con autorización de Sergio.
