# Compilar, publicar y actualizar Leaf Core

## Compilar

Requisitos: Windows 10 u 11 de 64 bits y las Build Tools de Visual Studio 2022 (compilador x64 de C++ y SDK de Windows 10.0.22621 o posterior). Python solo hace falta para las traducciones y las pruebas del actualizador.

| Orden | Resultado |
|---|---|
| `.\build.ps1` | `dist\LeafCore.exe` y `dist\SHA256SUMS.txt` |
| `.\build.ps1 -Tests` | Lo mismo, tras pasar las pruebas automáticas |
| `.\build.ps1 -OnlyTests` | Solo las pruebas automáticas |
| `.\build.ps1 -TestHooks` | `build\hooks\LeafCore.exe`, para las pruebas de interfaz. Nunca se publica |

Si PowerShell bloquea el script, ejecútalo así: `powershell -ExecutionPolicy Bypass -File .\build.ps1`.

La compilación es repetible: el mismo código, con el mismo compilador y en la misma carpeta, da el mismo SHA-256. En otra carpeta o con otro compilador cambia, así que el ejecutable que publica GitHub Actions no coincide byte a byte con el de tu PC.

`build.ps1` falla si el ejecutable no es x64 o no lleva la versión de `src\core\Version.h`.

## Versiones beta y estables

- Beta: `X.Y.Z-beta.N`. Ejemplo: `0.9.0-beta.2`.
- Estable: `X.Y.Z`. Ejemplo: `1.0.0`.
- La etiqueta de Git es la versión con una `v` delante: `v0.9.0-beta.2`.

Quien usa una beta recibe betas nuevas y también la versión estable cuando salga. Quien usa una versión estable solo recibe versiones estables.

La 1.0 no se publica sin la decisión expresa de Sergio. Por eso una etiqueta sin `-beta.N` solo deja un borrador en GitHub.

## Publicar una versión

1. Cambia la versión en `src\core\Version.h`, en los dos sitios: `LC_VERSION` y `LC_VERSION_NUM`.
2. Añade una sección `## X.Y.Z-beta.N` al principio de `CHANGELOG.md`. Los puntos que empiezan por `-` aparecen en el aviso de la aplicación (los cinco primeros), así que escríbelos cortos y para el usuario.
3. Compila y prueba: `.\build.ps1 -Tests`.
4. Guarda y sube los cambios:

   ```powershell
   git commit -am "Leaf Core 0.9.0-beta.2"
   ```
   ```powershell
   git push
   ```

5. Crea y sube la etiqueta:

   ```powershell
   git tag -a v0.9.0-beta.2 -m "Leaf Core 0.9.0-beta.2"
   ```
   ```powershell
   git push origin v0.9.0-beta.2
   ```

GitHub Actions compila, prueba y publica la Release. Tarda unos minutos y se ve en la pestaña [Actions](https://github.com/Nazekoso/Leaf-Core/actions). Las aplicaciones instaladas la ofrecen en su siguiente comprobación.

Para publicar una versión estable, sube la etiqueta sin sufijo, abre el borrador en [Releases](https://github.com/Nazekoso/Leaf-Core/releases), revísalo y pulsa **Publish release**.

No reutilices nunca una etiqueta ni cambies el `LeafCore.exe` de una Release ya publicada. Si algo sale mal, publica otra versión.

## Contenido de una Release

| Archivo | Para qué |
|---|---|
| `LeafCore.exe` | La aplicación completa. El actualizador busca este nombre exacto |
| `SHA256SUMS.txt` | Comprobar la descarga a mano |
| `LICENSE`, `THIRD-PARTY-NOTICES.md`, `LGPL-2.1.txt` | Licencias |
| `PawnIO.Modules-0.2.12-source.zip` | Código fuente del módulo LGPL incluido |

## Retirar una versión o volver a una anterior

- **Retirar una versión con fallos:** bórrala de Releases o márcala como borrador. Dejará de ofrecerse, pero quien ya la instaló la conserva hasta que publiques otra con un número mayor.
- **En un equipo:** Ajustes › Actualizaciones › «Volver a la versión …». Leaf Core guarda la última versión sustituida en `%LOCALAPPDATA%\LeafCore\previous\LeafCore.exe`.
- **A mano:** cierra Leaf Core, descarga el `LeafCore.exe` que quieras de Releases y sustituye el tuyo. Las preferencias no están junto al ejecutable, así que no se pierden.
- **El código:** `git switch --detach v0.9.0-beta.1`.

## Cómo funciona el actualizador

Código: `src\modules\SelfUpdateEngine.*` (lógica) y `src\modules\SelfUpdateUi.*` (interfaz).

1. **Comprobar.** Al abrirse y cada seis horas, consulta `https://api.github.com/repos/Nazekoso/Leaf-Core/releases`. Sin conexión no muestra nada, salvo que el usuario haya pulsado «Buscar actualizaciones».
2. **Elegir.** Toma la versión mayor que la instalada que tenga un `LeafCore.exe` con su huella SHA-256 y cuya descarga esté en ese mismo repositorio.
3. **Descargar.** En segundo plano, a `%LOCALAPPDATA%\LeafCore\update`. Comprueba tamaño, SHA-256, que sea de 64 bits y que su versión sea la anunciada. Si algo no coincide, lo borra.
4. **Instalar.** Copia el ejecutable actual como `LeafCoreUpdater.exe`, lo inicia y cierra la aplicación. Si hay una operación en curso, espera a que termine. El actualizador:
   - guarda la versión actual en `previous`;
   - copia la nueva junto a la instalada, vuelve a comprobar su SHA-256 y la pone en su sitio con un único cambio de nombre, de modo que un corte de luz nunca deja la aplicación a medias;
   - pide permiso de administrador solo si la carpeta lo exige, y solo para ese paso.
5. **Confirmar.** Abre la versión nueva y espera a que muestre su ventana. Si se cierra o no aparece en 45 segundos, restaura la anterior y lo explica.

El archivo `update\lock` impide dos actualizaciones a la vez. Las preferencias (`settings.ini` y `exclusions.txt`) no se tocan.

«Recordar más tarde» oculta esa versión durante 24 horas.

### Por qué es propio

Se compararon [Velopack](https://docs.velopack.io/) y [WinSparkle](https://github.com/vslavik/winsparkle). Los dos añaden una DLL. Velopack necesita además su propio empaquetador, y WinSparkle un archivo de versiones aparte y su propia ventana. Leaf Core es un solo ejecutable portátil, y Windows ya trae lo necesario (WinHTTP, SHA-256 y JSON).

### Límite de seguridad

La huella SHA-256 la da GitHub, así que protege de descargas dañadas o alteradas por el camino, pero no de alguien que controle la cuenta de GitHub. Activa la verificación en dos pasos en esa cuenta. Firmar el ejecutable exigiría un certificado de pago.

### Probarlo sin publicar nada

```powershell
.\build.ps1 -TestHooks -TestVersion 0.9.0-beta.1
```
```powershell
.\build.ps1 -TestHooks -TestVersion 0.9.0-beta.2
```
```powershell
.\tests\window\selfupdate.ps1 -Case ok
```

Otros casos: `badhash`, `cut`, `broken`, `later`, `offline` y `busy`. Usan un servidor local y una carpeta aislada dentro de `build`.

## GitHub Actions

`.github\workflows\build.yml` compila y prueba cada cambio en `main` y cada pull request, y publica las etiquetas `v*`. Usa los equipos estándar de GitHub, gratuitos en repositorios públicos, y no necesita ningún secreto propio.

## Trabajar desde otro PC

1. Instala las herramientas:

   ```powershell
   winget install --id Git.Git --exact
   ```
   ```powershell
   winget install --id GitHub.cli --exact
   ```
   ```powershell
   winget install --id Microsoft.VisualStudio.2022.BuildTools --exact --override "--passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
   ```

2. Inicia sesión y descarga el proyecto:

   ```powershell
   gh auth login --hostname github.com --git-protocol https --web --scopes workflow
   ```
   ```powershell
   gh repo clone Nazekoso/Leaf-Core
   ```

3. Configura tu nombre para los commits. La dirección `noreply` evita publicar tu correo:

   ```powershell
   git config --global user.name "Sergio"
   ```
   ```powershell
   git config --global user.email "153457277+Nazekoso@users.noreply.github.com"
   ```

4. Compila con `.\build.ps1 -Tests`.

Antes de empezar en un PC, ejecuta `git pull`. Al terminar, `git push`.
