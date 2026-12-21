# Contribuir a Leaf Core

1. Haz un fork y crea una rama a partir de `main`.
2. Compila y pasa las pruebas: `powershell -ExecutionPolicy Bypass -File .\build.ps1 -Tests`.
3. Abre un pull request que explique qué cambia y cómo lo has probado.

## Reglas del proyecto

- Sin dependencias nuevas si Windows ya ofrece lo necesario. El resultado es un único `LeafCore.exe`.
- La interfaz nunca se bloquea: el trabajo largo va en un hilo y avisa con `Host::Post`.
- Nada irreversible sin confirmación. Desinstalar siempre abre el asistente de la propia aplicación.
- Los textos se escriben en español dentro de `T(L"...")`. Añade la traducción en `tools/lang_table.py`, ejecútalo y comprueba que `python tools/lang_keys.py --missing` no muestra nada.
- La lógica nueva lleva su comprobación en `tests/selftest.cpp`. Las pruebas no tocan datos reales.
- Los archivos fuente usan UTF-8. No los edites con `Get-Content`/`Set-Content` de PowerShell 5.1, porque estropean los acentos.
- Puedes usar herramientas de IA. Indícalo en el pull request y revisa el resultado antes de enviarlo.

No incluyas contraseñas, tokens ni datos personales en el código, las capturas o los registros.

Las contribuciones se publican con la licencia MIT del proyecto.
