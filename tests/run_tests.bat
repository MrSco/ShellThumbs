@echo off
setlocal enabledelayedexpansion

pushd "%~dp0.." >nul
set "REPO_ROOT=%CD%"
set "OBJ_DIR=%REPO_ROOT%\x64\Release\tests"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"

where cl.exe >nul 2>nul
if errorlevel 1 (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    if not exist "!VSWHERE!" (
        echo [ERROR] cl.exe not in PATH and vswhere.exe not found.
        popd >nul
        exit /b 1
    )
    set "VS_INSTALL="
    for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_INSTALL=%%i"
    if "!VS_INSTALL!"=="" (
        echo [ERROR] No Visual Studio installation with x64 C++ tools found.
        popd >nul
        exit /b 1
    )
    call "!VS_INSTALL!\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>&1
    if errorlevel 1 (
        echo [ERROR] Failed to initialize MSVC x64 environment.
        popd >nul
        exit /b 1
    )
)

echo Compiling tests into %OBJ_DIR%...
cl /nologo /W4 /EHsc /std:c++latest /utf-8 /Fo:"%OBJ_DIR%\\" /I src\common tests\test_thumbnails.cpp /Fe:"%OBJ_DIR%\test_thumbnails.exe" /link ole32.lib user32.lib gdi32.lib gdiplus.lib windowscodecs.lib shlwapi.lib shell32.lib
if errorlevel 1 ( popd >nul & exit /b 1 )

cl /nologo /W4 /EHsc /std:c++latest /utf-8 /Fo:"%OBJ_DIR%\\" /I src\common tests\test_previews.cpp /Fe:"%OBJ_DIR%\test_previews.exe" /link ole32.lib user32.lib gdi32.lib gdiplus.lib windowscodecs.lib shlwapi.lib shell32.lib
if errorlevel 1 ( popd >nul & exit /b 1 )

cl /nologo /W4 /EHsc /std:c++latest /utf-8 /Fo:"%OBJ_DIR%\\" /I src\common tests\test_source_previews.cpp /Fe:"%OBJ_DIR%\test_source_previews.exe" /link ole32.lib user32.lib gdi32.lib gdiplus.lib windowscodecs.lib shlwapi.lib shell32.lib
if errorlevel 1 ( popd >nul & exit /b 1 )

cl /nologo /W4 /EHsc /std:c++latest /utf-8 /Fo:"%OBJ_DIR%\\" /DSHELLTHUMBS_ENABLE_UPDATE_CHECK /I src\common /I src\app /I src\app\services tests\test_helpers.cpp src\app\services\UpdateChecker.cpp /Fe:"%OBJ_DIR%\test_helpers.exe" /link ole32.lib oleaut32.lib user32.lib shell32.lib winhttp.lib bcrypt.lib version.lib windowsapp.lib
if errorlevel 1 ( popd >nul & exit /b 1 )

cl /nologo /W4 /EHsc /std:c++latest /utf-8 /Fo:"%OBJ_DIR%\\" /DSHELLTHUMBS_APP /I third_party/libwinui/include /I src\common /I src\app /I src\app\state /I src\app\services tests\test_app.cpp src\common\FormatRegistry.cpp src\app\state\FormatMeta.cpp src\app\state\Localization.cpp src\app\services\NativeRegistryService.cpp src\app\services\PlatformService.cpp /Fe:"%OBJ_DIR%\test_app.exe" /link ole32.lib user32.lib advapi32.lib shell32.lib shlwapi.lib windowsapp.lib
if errorlevel 1 ( popd >nul & exit /b 1 )

for /f "usebackq delims=" %%t in (`powershell -NoProfile -Command "(Get-Date).ToString('o')"`) do set "RUN_START=%%t"

echo.
echo [1/5] Running Helper Unit Tests...
"%OBJ_DIR%\test_helpers.exe"
set "HELP_ERR=%errorlevel%"

echo.
echo [2/5] Running App Unit Tests...
"%OBJ_DIR%\test_app.exe"
set "APP_ERR=%errorlevel%"

echo.
echo [3/5] Running Thumbnail Tests...
"%OBJ_DIR%\test_thumbnails.exe" %*
set "THUMB_ERR=%errorlevel%"

echo.
echo [4/5] Running Preview Tests...
"%OBJ_DIR%\test_previews.exe" %*
set "PREV_ERR=%errorlevel%"

set "SRC_ERR=0"
if "%~1"=="" (
    echo.
    echo [5/5] Running Source Preview Tests...
    "%OBJ_DIR%\test_source_previews.exe"
    set "SRC_ERR=!errorlevel!"
) else (
    echo.
    echo [5/5] Skipping Source Preview Tests - filtered extension run.
)

echo.
echo Checking for blank (single-color) thumbnails and previews...
powershell -NoProfile -Command "Add-Type -AssemblyName System.Drawing; $knownSolid = @('dwt_thumb.png','odt_thumb.png','pptx_thumb.png','pptx_preview.png','rte_thumb.png','rte_preview.png'); $blank = 0; $cutoff = [DateTime]::Parse('%RUN_START%'); Get-ChildItem 'tests\output\thumbnails\*.png','tests\output\previews\*.png' -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $cutoff } | ForEach-Object { $bmp = [System.Drawing.Bitmap]::new($_.FullName); $c0 = $bmp.GetPixel(0,0); $same = $true; for ($y=0; $y -lt $bmp.Height; $y+=8) { for ($x=0; $x -lt $bmp.Width; $x+=8) { if ($bmp.GetPixel($x,$y) -ne $c0) { $same = $false; break } } if (-not $same) { break } }; $bmp.Dispose(); if ($same) { if ($knownSolid -contains $_.Name) { Write-Host ('  [WARN] Known solid-color sample: ' + $_.Name) } else { Write-Host ('  [BLANK] ' + $_.FullName); $blank++ } } }; if ($blank -eq 0) { Write-Host '  All rendered images have non-blank content.' } else { exit 1 }"
set "BLANK_ERR=%errorlevel%"

echo.
echo ==========================================
echo              Test Suite Summary
echo ==========================================
echo   test_helpers         : exit %HELP_ERR%
echo   test_app             : exit %APP_ERR%
echo   test_thumbnails      : exit %THUMB_ERR%
echo   test_previews        : exit %PREV_ERR%
echo   test_source_previews : exit %SRC_ERR%
echo   blank_image_check    : exit %BLANK_ERR%
echo ==========================================

set "TOTAL_ERR=0"
if not "%HELP_ERR%"=="0" set "TOTAL_ERR=1"
if not "%APP_ERR%"=="0" set "TOTAL_ERR=1"
if not "%THUMB_ERR%"=="0" set "TOTAL_ERR=1"
if not "%PREV_ERR%"=="0" set "TOTAL_ERR=1"
if not "%SRC_ERR%"=="0" set "TOTAL_ERR=1"
if not "%BLANK_ERR%"=="0" set "TOTAL_ERR=1"

popd >nul
if not "%TOTAL_ERR%"=="0" (
    echo [FAIL] One or more test suites failed.
    exit /b 1
)
echo [PASS] All test suites completed successfully!
exit /b 0
