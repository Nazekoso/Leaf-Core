# Componentes de terceros

El código propio de Leaf Core usa la licencia MIT. Esta es la lista completa de lo que no es propio.

| Componente | Cómo se usa | Licencia | Compatibilidad |
|---|---|---|---|
| Módulo `AMDFamily17.bin` de [PawnIO.Modules 0.2.12](https://github.com/namazso/PawnIO.Modules/releases/tag/0.2.12) | Incluido sin modificar como recurso del ejecutable | LGPL-2.1 | Compatible: es un archivo separado que se entrega a PawnIO, no código enlazado |
| [C++/WinRT](https://github.com/microsoft/cppwinrt) | Cabeceras del SDK de Windows | MIT | Compatible |
| Biblioteca de C y C++ de Microsoft | Enlazada estáticamente (`/MT`) | Términos de Visual Studio, que permiten redistribuirla con la aplicación | Compatible |
| API de Windows | Bibliotecas del sistema | Parte de Windows | No se distribuye |

## Módulo de PawnIO (LGPL-2.1)

- Texto de la licencia: [res/pawnio/COPYING](res/pawnio/COPYING). Origen y huellas: [res/pawnio/README.md](res/pawnio/README.md).
- Cada versión publicada adjunta el código fuente del módulo (`PawnIO.Modules-0.2.12-source.zip`).
- Para usar otra versión del módulo, sustituye `res/pawnio/AMDFamily17.bin` y compila. PawnIO solo acepta módulos firmados por su autor.

## Programas que Leaf Core usa si ya están en el equipo

No se incluyen ni se instalan: el controlador [PawnIO](https://pawnio.eu/), `atiadlxx.dll` (controlador de AMD) y WinGet (Microsoft).
