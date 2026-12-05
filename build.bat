@echo off
setlocal
cd /d "%~dp0"

set "GCC=gcc"
where gcc >nul 2>&1 || set "GCC=C:\msys64\mingw64\bin\gcc.exe"
if not exist "%GCC%" (
    where gcc >nul 2>&1 || (
        echo No se encontro gcc en PATH ni en C:\msys64\mingw64\bin\gcc.exe
        exit /b 1
    )
)

set "WINDRES=windres"
where windres >nul 2>&1 || set "WINDRES=C:\msys64\mingw64\bin\windres.exe"
if not exist "%WINDRES%" (
    where windres >nul 2>&1 || (
        echo No se encontro windres en PATH ni en C:\msys64\mingw64\bin\windres.exe
        exit /b 1
    )
)

"%WINDRES%" blackhole.rc -O coff -o blackhole.res
if errorlevel 1 (
    echo Error al compilar recursos.
    exit /b 1
)

"%GCC%" -std=c23 -O2 -Wall -Wextra -municode -mwindows -static blackhole.c blackhole.res -o BlackHoleWallpaper.exe -ld3d11 -ldxgi -ld3dcompiler_47 -lshell32 -luser32 -lgdi32 -ladvapi32
set "ERR=%errorlevel%"
del /q blackhole.res >nul 2>&1
if not "%ERR%"=="0" (
    echo Error al compilar.
    exit /b %ERR%
)

"%~dp0BlackHoleWallpaper.exe" --check
if errorlevel 1 (
    echo Error al validar blackhole.hlsl.
    exit /b 1
)
echo Compilacion y validacion de shader exitosas: BlackHoleWallpaper.exe
