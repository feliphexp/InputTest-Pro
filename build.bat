@echo off
setlocal
cd /d "%~dp0"
set CHERE_INVOKING=1
"C:\devkitPro\msys2\usr\bin\bash.exe" -l -c "make"
if errorlevel 1 (
    echo.
    echo [ERRO] Falha na compilacao de InputTest-Pro.nro.
    exit /b 1
)
echo.
echo [OK] InputTest-Pro.nro compilado com sucesso!
