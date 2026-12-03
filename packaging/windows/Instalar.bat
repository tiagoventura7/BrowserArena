@echo off
setlocal
rem Browser Arena - instalador (Windows). Feche o Resolume antes de correr.
set "SRC=%~dp0"
set "ENGINE=%LOCALAPPDATA%\BrowserArena\Engine"

for /f "usebackq delims=" %%D in (`powershell -NoProfile -Command "[Environment]::GetFolderPath('MyDocuments')"`) do set "DOCS=%%D"
if "%DOCS%"=="" set "DOCS=%USERPROFILE%\Documents"
set "FX=%DOCS%\Resolume Arena\Extra Effects"

echo.
echo  Browser Arena
echo  -------------
echo  Motor (Chromium):  %ENGINE%
echo  Plugin:            %FX%\BrowserArena.dll
echo.

taskkill /IM BrowserArenaEngine.exe /F >nul 2>&1
robocopy "%SRC%BrowserArenaEngine" "%ENGINE%" /MIR /R:2 /W:1 /NFL /NDL /NJH /NJS /NP >nul
if %ERRORLEVEL% GEQ 8 (
    echo  ERRO: nao foi possivel copiar o motor para %ENGINE%
    pause
    exit /b 1
)
if not exist "%FX%" mkdir "%FX%"
copy /Y "%SRC%BrowserArena.dll" "%FX%\" >nul
if errorlevel 1 (
    echo  ERRO: nao foi possivel copiar o plugin. O Resolume esta aberto?
    pause
    exit /b 1
)
echo  Instalado. Abra o Resolume Arena: o plugin aparece em Sources como "Browser Arena".
echo  (Se nao aparecer, adicione a pasta acima em Preferences ^> Video ^> Extra Effects.)
echo.
pause
