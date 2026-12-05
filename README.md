<h1 align="center"> BlackHole </h1>

<p align="center">
  <img src="docs/preview.png" width="720" alt="Vista previa de BlackHoleWallpaper en ASCII art monocromático">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/C-C23-00599C?style=for-the-badge&logo=c&logoColor=white" alt="C23">
  <img src="https://img.shields.io/badge/Direct3D-11-5C2D91?style=for-the-badge&logo=windows&logoColor=white" alt="Direct3D 11">
  <img src="https://img.shields.io/badge/HLSL-Shader_4.0-107C10?style=for-the-badge" alt="HLSL">
  <img src="https://img.shields.io/badge/Windows-10_%2F_11-0078D6?style=for-the-badge&logo=windows11&logoColor=white" alt="Windows 10/11">
  <img src="https://img.shields.io/badge/License-MIT-lightgrey?style=for-the-badge" alt="MIT License">
</p>

Fondo animado nativo para Windows 10 y Windows 11 escrito en **C** y **Direct3D 11 + HLSL**, diseñado para renderizar un agujero negro en **ASCII art monocromático** a 12 FPS (estilo *Spider-Man: Across the Spider-Verse*) de forma pixel-perfect y con consumo prácticamente nulo, evitando motores pesados como WebView2/Chromium o el renderizado en CPU de Rainmeter u otras opciones para fondos personalizados.

## Alcance y rendimiento

El proyecto está pensado para uso personal en escritorio Windows (portátil o PC de escritorio) bajo una sesión estándar de usuario, sin servicios en segundo plano, sin permisos de administrador y sin alterar los archivos ni la configuración del wallpaper original de Windows.

En mediciones reales sobre un portátil con pantalla `1920×1080` al `125%` de escala (`Intel Iris Xe`), la ejecución activa a `12 FPS` consume **~`0.08%` de CPU total** (`0.92%` de 1 núcleo), **~`3.87 MB` de RAM activa** (`WorkingSet`) y **~`1.87%` de iGPU** cuando el escritorio está visible; al maximizar cualquier ventana sobre el monitor, cae a **`0.00%` de CPU y `0.00%` de GPU**.

No requiere dependencias externas en tiempo de ejecución, bases de datos ni conexión a internet. Toda la lógica vive en un único ejecutable compilado localmente (`~240 KB`).

## ✨ Características

* **ASCII art pixel-perfect (`DPI-aware`):** Declara `PER_MONITOR_AWARE_V2` para dibujar en píxeles físicos reales (`1:1`), evitando el estiramiento y desenfoque que produce el escalado de Windows (p. ej. al `125%`).
* **Pipeline GPU de 2 pases:** (1) `PSGrid` evalúa el agujero negro únicamente sobre la rejilla activa (`140×36 = 5,040` celdas) en una textura `R8G8_UNORM`, y (2) `PSMain` dibuja los glifos bitmap `5×7` (`@ # % ? * + = - : , .`) en escala `2×` con un único *lookup* por píxel.
* **Ventana recortada + fondo negro estático:** La superficie animada Direct3D 11 cubre solo la zona del agujero y su estela (`1680×648` en `1920×1080`) sobre una ventana negra `#000000` pintada una sola vez con GDI (`0%` CPU / `0%` GPU).
* **Estela simétrica sin estrellas de fondo:** El disco interno aplica un Doppler sutil mientras la estela exterior gira y se esparce en 360° hasta disolverse por completo en negro puro.
* **Ritmo escalonado a 12 FPS:** Cuantiza el tiempo y presenta a `~83 ms` por cuadro para lograr el movimiento característico estilo *Spider-Verse* con el menor gasto energético posible.
* **Auto-pausa inteligente:** Detecta ventanas maximizadas o en pantalla completa en el mismo monitor (`MonitorFromWindow`) y pausa el renderizado al instante; también se detiene durante la suspensión del sistema (`WM_POWERBROADCAST`).
* **Animaciones de entrada y salida:** Al iniciar, nace desde un punto central y abre el horizonte con una onda expansiva (*"pum"*); al salir, implosiona hacia el centro, hace un *pop* y desvanece suavemente (`SetLayeredWindowAttributes`) hacia tu wallpaper original.
* **Compatible con Windows 11 24H2 / 26H2+:** Se acopla como ventana hija (`WS_CHILD | WS_EX_LAYERED`) dentro de `Progman` debajo de `SHELLDLL_DefView` (con respaldo clásico `WorkerW`), manteniendo los iconos del escritorio visibles e interactivos y reintentando automáticamente si Explorer aún está arrancando.
* **Recuperación ante reinicio de GPU:** Si `Present` devuelve `DXGI_ERROR_DEVICE_REMOVED` o `DXGI_ERROR_DEVICE_RESET`, libera y reconstruye el dispositivo Direct3D 11 sin bloquear la aplicación.
* **Bandeja del sistema e inicio opcional:** Menú contextual con **Pausar/Reanudar animación**, **Iniciar con Windows** (desmarcado por defecto; escribe únicamente `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\BlackHoleWallpaper` con ruta entrecomillada) y **Salir y restaurar fondo original**.
* **Icono pixel-art multi-DPI:** Incluye resoluciones nativas `16×16`, `20×20` (`125%` DPI), `24×24` (`150%` DPI), `32×32`, `48×48` y `256×256` sobre fondo transparente.

## 🛠️ Stack Tecnológico

* **Core:** C (estándar **C23** con `#embed` para incrustar el shader sin duplicarlo) + Win32 API.
* **Gráficos:** Direct3D 11, DXGI (`DXGI_SWAP_EFFECT_FLIP_DISCARD`) y GDI (`BLACK_BRUSH` estático).
* **Shaders:** HLSL (`vs_4_0` y `ps_4_0`), compilados con `D3DCompileFromFile` / `D3DCompile` (`d3dcompiler_47.dll`).
* **Compilación:** MinGW-w64 GCC 15+ (`windres` + `gcc -std=c23 -static`).

## 📂 Estructura del repositorio

```text
BlackHoleWallpaper/
│
├── blackhole.c              # Host Win32, bandeja del sistema, auto-pausa, acoplamiento al escritorio y D3D11.
├── blackhole.hlsl           # Shader HLSL (VSMain, PSGrid, PSMain) con fuente bitmap 5x7 y animaciones.
├── blackhole.ico            # Icono pixel-art multi-DPI (16, 20, 24, 32, 48 y 256 px).
├── blackhole.rc             # Recurso Win32 para incrustar el icono en el ejecutable.
├── build.bat                # Compila recursos, enlaza BlackHoleWallpaper.exe y valida shaders (--check).
├── Detener_y_Revertir.bat   # Cierra la app, limpia la clave opcional de inicio y repinta el wallpaper.
├── docs/
│   └── preview.png          # Captura generada desde el shader a 1680x648.
├── .gitignore               # Excluye binarios compilados (*.exe, *.res) y archivos temporales.
└── LICENSE                  # Licencia MIT.
```

## 🚀 Compilación y uso

### Requisitos para compilar
* Windows 10 / 11 (x64).
* **MinGW-w64 GCC 15+** (p. ej. desde [MSYS2](https://www.msys2.org/)) en el `PATH` o en `C:\msys64\mingw64\bin\`.

### Compilar
```bat
build.bat
```
El script genera `BlackHoleWallpaper.exe`, limpia el archivo temporal `blackhole.res` y ejecuta `BlackHoleWallpaper.exe --check` para verificar la compilación de `VSMain`, `PSGrid` y `PSMain` en `blackhole.hlsl`.

### Ejecutar y revertir
* Abre `BlackHoleWallpaper.exe` y minimiza las ventanas (`Win + D`) para verlo en el escritorio.
* Si quieres editar parámetros visuales (tamaño, brillo, estela) sin recompilar, modifica `blackhole.hlsl` junto al `.exe` y vuelve a abrirlo (si no está presente, usa la copia incrustada con `#embed`).
* Para revertir por completo: clic derecho en el icono de la bandeja → **Salir y restaurar fondo original**, o ejecuta `Detener_y_Revertir.bat`.

## 🔒 Seguridad y verificación

* **Sin red ni telemetría:** El binario no enlaza `ws2_32.dll`, `wininet.dll` ni `winhttp.dll`.
* **Sin ejecución de procesos ni lectura de memoria ajena:** No importa `CreateProcess`, `ShellExecute`, `LoadLibrary`, `SetWindowsHookEx` ni accede a la memoria de `explorer.exe`.
* **Importaciones verificadas (`objdump -p`):** Únicamente enlaza `ADVAPI32.dll` (5 funciones de Registro solo para la opción voluntaria `HKCU\...\Run`), `d3d11.dll`, `D3DCOMPILER_47.dll`, `GDI32.dll`, `KERNEL32.dll`, `msvcrt.dll`, `SHELL32.dll` y `USER32.dll`.
* **Validación automática de shaders:** `BlackHoleWallpaper.exe --check` comprueba los tres puntos de entrada HLSL al finalizar cada compilación en `build.bat`.

## 🤝 Contribuciones

Si quieres proponer mejoras o reportar algún problema, revisa [CONTRIBUTING.md](CONTRIBUTING.md) antes de abrir un Pull Request.
