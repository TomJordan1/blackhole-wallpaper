# Contribuir a BlackHoleWallpaper

¡Las contribuciones son bienvenidas! Este proyecto prioriza **consumo mínimo, código auditable y cero dependencias externas**.

## Principios del proyecto

1. **Ligereza primero:** evita motores web (`WebView2`, Chromium, Electron), hilos innecesarios o trabajo por píxel que pueda hacerse en la rejilla `PSGrid`.
2. **Seguridad y transparencia:** no agregues llamadas de red (`ws2_32`, `wininet`, `winhttp`), hooks de entrada (`SetWindowsHookEx`), lectura/escritura sobre la memoria de `explorer.exe` ni permisos de administrador.
3. **Código simple y sin duplicación:** mantén una única fuente de verdad para el shader ([blackhole.hlsl](blackhole.hlsl), incrustado con `#embed`) y las constantes compartidas (`ShaderParams`).
4. **100% reversible:** ningún cambio debe modificar permanentemente archivos o claves de fondo del sistema fuera de la opción voluntaria en la bandeja.

## Cómo preparar y probar cambios

1. Asegúrate de tener **MinGW-w64 GCC 15+** (con soporte C23 `#embed`) y `windres`.
2. Haz tus cambios en `blackhole.c`, `blackhole.hlsl` o `blackhole.ico`.
3. Compila y valida automáticamente los shaders ejecutando:
   ```bat
   build.bat
   ```
   El script debe terminar con código `0` (sin advertencias con `-Wall -Wextra` y pasando `BlackHoleWallpaper.exe --check`).
4. Verifica manualmente en Windows:
   - Que los iconos del escritorio sigan visibles e interactivos.
   - Que la auto-pausa baje el consumo a `0%` con una ventana maximizada encima.
   - Que **Salir y restaurar fondo original** y `Detener_y_Revertir.bat` dejen el escritorio intacto.

## Enviar un Pull Request

- Describe claramente el cambio y por qué mejora el proyecto.
- Si modificas el shader visualmente, adjunta una captura o indica qué parte cambia.
- No incluyas binarios compilados (`*.exe`, `*.res`) en el commit.
