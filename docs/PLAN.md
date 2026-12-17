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
