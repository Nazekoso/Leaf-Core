# Créditos

## Autoría

- **Sergio ([Nazekoso](https://github.com/Nazekoso))**: idea, dirección del proyecto, diseño, decisiones y pruebas.
- **Claude, de Anthropic, mediante Claude Code**: asistencia de inteligencia artificial en la programación, el diseño de la interfaz, las traducciones, las pruebas y la documentación.

Leaf Core se ha desarrollado con asistencia de inteligencia artificial. Buena parte del código fuente se ha escrito con ella, siguiendo las indicaciones y la revisión de su autor. Los commits hechos con esa ayuda llevan la línea `Co-Authored-By: Claude`.

## Tecnologías

| Tecnología | Uso |
|---|---|
| C++20 y Win32 | Toda la aplicación |
| Direct2D, DirectWrite, Direct3D 11, DirectComposition y DWM | Interfaz |
| UI Automation | Accesibilidad (Narrador y teclado) |
| C++/WinRT | Aplicaciones de Microsoft Store y lectura de JSON |
| WinHTTP y CNG (BCrypt) | Descarga de actualizaciones y SHA-256 |
| WMI, PDH, SetupAPI e IOCTL de almacenamiento | Monitor y Unidades |
| WinGet, SFC, DISM, chkdsk y defrag | Herramientas de Windows que Leaf Core ejecuta |
| AMD Display Library, del controlador de AMD | Temperatura de la GPU, si está presente |
| PawnIO | Temperatura de la CPU, si está instalado |

## Herramientas

MSVC Build Tools 2022, SDK de Windows, PowerShell, Python (tabla de idiomas y pruebas), Git, GitHub CLI y GitHub Actions.
