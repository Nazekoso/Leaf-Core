# Leaf Core

Mantenimiento de Windows en una sola aplicación pequeña, sin instalador ni dependencias.

> **Estado: beta.** Todavía no hay una versión estable. Las versiones de prueba se llaman `0.x.y-beta.N`.

*English: Leaf Core is a small, portable Windows maintenance app (cleanup, repair, app updates, system monitor, drive health, installed apps). It is in beta, MIT-licensed, available in Spanish, English, French and German, and developed with AI assistance.*

## Qué hace

| Sección | Para qué sirve |
|---|---|
| Limpieza | Borra archivos temporales y vacía la papelera |
| Reparar | Ejecuta SFC y DISM paso a paso, y ofrece 22 arreglos para averías concretas de Windows, con copia previa cuando cambian algo |
| Updater | Busca y actualiza las aplicaciones instaladas (WinGet) |
| Monitor | CPU, memoria, GPU, discos, procesos y programas de inicio, con solución para las entradas rotas |
| Unidades | Salud (SMART), velocidad, mapa de sectores y reparación de cada disco; detección de almacenamiento falso |
| Aplicaciones | Lista, búsqueda y desinstalación con el asistente de cada aplicación; quita de la lista las que ya no tienen desinstalador, con copia para restaurarlas |
| Ajustes | Cuatro temas estacionales, modo claro u oscuro, cuatro idiomas y actualizaciones |

## Instalar

1. Descarga `LeafCore.exe` de la [última versión](https://github.com/Nazekoso/Leaf-Core/releases).
2. Guárdalo donde quieras y ábrelo. No necesita instalación.

Requiere Windows 10 u 11 de 64 bits. El ejecutable no tiene firma digital de pago, así que SmartScreen puede avisar la primera vez: «Más información» y «Ejecutar de todas formas». Puedes comprobar la descarga con el archivo `SHA256SUMS.txt` de la misma versión.

## Actualizar

Leaf Core busca versiones nuevas al abrirse y cada seis horas. Cuando hay una, muestra un aviso con los cambios y dos botones: **Actualizar ahora** y **Recordar más tarde**. La descarga se comprueba con SHA-256, la aplicación se reinicia sola y tus preferencias se conservan. Si la versión nueva no arranca, vuelve la anterior.

También puedes buscar actualizaciones o volver a la versión anterior en **Ajustes › Actualizaciones**.

Para saber si hay versiones nuevas, la aplicación consulta `api.github.com`. No envía datos personales ni estadísticas.

## Compilar

Hace falta Windows y las [Build Tools de Visual Studio 2022](https://visualstudio.microsoft.com/visual-cpp-build-tools/) con «Desarrollo para el escritorio con C++».

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Tests
```

El resultado queda en `dist\LeafCore.exe`. Todo lo demás (publicar versiones, el actualizador, trabajar desde otro PC) está en [docs/DISTRIBUCION.md](docs/DISTRIBUCION.md).

## Contribuir

Las propuestas y los cambios son bienvenidos: consulta [CONTRIBUTING.md](CONTRIBUTING.md).

## Licencia y créditos

Leaf Core se publica con la [licencia MIT](LICENSE). El componente de terceros incluido conserva la suya: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

**Este proyecto se ha desarrollado con asistencia de inteligencia artificial.** Los detalles están en [CREDITS.md](CREDITS.md).
