@echo off
echo Cerrando BlackHoleWallpaper, quitando inicio automatico y restaurando fondo original...
taskkill /IM BlackHoleWallpaper.exe >nul 2>&1
timeout /t 2 /nobreak >nul
taskkill /IM BlackHoleWallpaper.exe /F >nul 2>&1
reg delete "HKCU\Software\Microsoft\Windows\CurrentVersion\Run" /v BlackHoleWallpaper /f >nul 2>&1
RUNDLL32.EXE user32.dll,UpdatePerUserSystemParameters
echo Listo. El fondo original de Windows ha sido restaurado, el inicio automatico desactivado y no quedan procesos activos.
pause
