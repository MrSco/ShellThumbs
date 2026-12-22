<#
.SYNOPSIS
    Unified build script for ShellThumbs (Portable EXE & Windows Installer).

.PARAMETER Target
    Release configuration to build: portable, installer, or all (default).

.PARAMETER Version
    Four-part version string embedded in binaries and installer.

.PARAMETER SkipDll
    Reuse the existing ShellThumbs.dll and skip its build.

.PARAMETER SkipApp
    Build ShellThumbs.dll only; do not build ShellThumbs.exe.

.PARAMETER PurgeAndRestart
    After a successful build, clear Explorer thumbnail/icon caches and restart Explorer.

.PARAMETER Fast
    Disable LTCG and use unoptimized code for the DLL and app build.

.EXAMPLE
    .\build.ps1 -Target portable
    .\build.ps1 -Target installer -Version 1.0.0.0
    .\build.ps1 -Target all
#>
[CmdletBinding()]
param(
    [ValidateSet("portable", "installer", "all")]
    [string]$Target = "all",

    [string]$Version = "",

    [switch]$SkipDll,

    [switch]$SkipApp,

    [switch]$PurgeAndRestart,

    [switch]$Fast
)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

function Import-VsDevEnvironment {
    if ((Get-Command cl.exe -ErrorAction SilentlyContinue) -and (Get-Command msbuild.exe -ErrorAction SilentlyContinue)) {
        Write-Host "Using active MSVC x64 environment..." -ForegroundColor Cyan
        return
    }

    $vcvars = $null
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsInstall = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1
        if ($vsInstall) {
            $candidate = Join-Path $vsInstall "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path $candidate) { $vcvars = $candidate }
        }
    }

    if (-not $vcvars) {
        throw "vcvars64.bat not found via vswhere.exe. Please install Visual Studio with C++ Desktop Development."
    }

    Write-Host "Initializing MSVC x64 environment..." -ForegroundColor Cyan
    $envDump = cmd /c "`"$vcvars`" >nul 2>&1 && set"
    foreach ($line in $envDump) {
        if ($line -match "^([^=]+)=(.*)$") {
            [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
        }
    }
}

function Find-WindowsSdkBin {
    $cmd = Get-Command makeappx.exe -ErrorAction SilentlyContinue
    if ($cmd) {
        $dir = Split-Path $cmd.Source -Parent
        if (Test-Path (Join-Path $dir "makepri.exe")) { return $dir }
    }

    $kitsBin = "${env:ProgramFiles(x86)}\Windows Kits\10\bin"
    if (Test-Path $kitsBin) {
        $found = Get-ChildItem -Path $kitsBin -Directory -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending |
            ForEach-Object { Join-Path $_.FullName "x64" } |
            Where-Object { (Test-Path "$_\makeappx.exe") -and (Test-Path "$_\makepri.exe") } |
            Select-Object -First 1
        if ($found) { return $found }
    }
    throw "Windows SDK tools (makeappx.exe / makepri.exe) not found."
}

function Build-ShellDll {
    $vc5Lib = "third_party\gpr_vc5\build\Release\vc5_decoder.lib"
    if (-not (Test-Path $vc5Lib)) {
        Write-Host "`n[0/3] Building third_party/gpr_vc5 (vc5_decoder.lib)..." -ForegroundColor Yellow
        & cmake -S "third_party\gpr_vc5" -B "third_party\gpr_vc5\build" -A x64
        if ($LASTEXITCODE -ne 0) { throw "CMake configure failed for third_party/gpr_vc5." }
        & cmake --build "third_party\gpr_vc5\build" --config Release --target vc5_decoder
        if ($LASTEXITCODE -ne 0) { throw "CMake build failed for vc5_decoder." }
    }

    $optMode = if ($Fast) { "Fast (No LTCG)" } else { "Release|x64" }
    Write-Host "`n[1/3] Building ShellThumbs.dll ($optMode)..." -ForegroundColor Yellow
    $verStr = if ($Version) { $Version } else { "1.0.0.0" }
    $vParts = $verStr.Split('.')
    $vMaj = if ($vParts.Count -gt 0) { $vParts[0] } else { "1" }
    $vMin = if ($vParts.Count -gt 1) { $vParts[1] } else { "0" }
    $vBld = if ($vParts.Count -gt 2) { $vParts[2] } else { "0" }
    $vRev = if ($vParts.Count -gt 3) { $vParts[3] } else { "0" }
    $msbArgs = @(
        "ShellThumbs.vcxproj",
        "/p:Configuration=Release",
        "/p:Platform=x64",
        "/p:AppVerMaj=$vMaj",
        "/p:AppVerMin=$vMin",
        "/p:AppVerBld=$vBld",
        "/p:AppVerRev=$vRev",
        "/p:AppVersionStr=$verStr",
        "/m",
        "/v:m"
    )
    # The project asks for Visual Studio 2026 (v145). Visual Studio 2022's newest tools build it too.
    if ("$env:VCToolsVersion" -like "14.4*") {
        $msbArgs += @("/p:PlatformToolset=v143", "/p:LanguageStandard=stdcpplatest")
    }
    if ($Fast) {
        $msbArgs += "/p:WholeProgramOptimization=false"
    }
    & msbuild @msbArgs
    if ($LASTEXITCODE -ne 0) { throw "MSBuild failed for ShellThumbs.vcxproj." }

    if (-not (Test-Path "release")) { New-Item -ItemType Directory -Path "release" | Out-Null }
    Copy-Item "x64\Release\ShellThumbs.dll" "release\ShellThumbs.dll" -Force
    Write-Host "  Deployed release\ShellThumbs.dll" -ForegroundColor Green
}

function Configure-LibWinUi {
    Write-Host "`n  Configuring third_party/libwinui for the ShellThumbs app..." -ForegroundColor Yellow
    & cmake -S "third_party\libwinui" -B "third_party\libwinui\build" `
        -DLIBWINUI_BUILD_TESTS=OFF -DLIBWINUI_BUILD_EXAMPLES=OFF -DLIBWINUI_BUILD_MODULES=OFF `
        -DLIBWINUI_ENABLE_UNITY_BUILD=ON -DLIBWINUI_ENABLE_PCH=ON
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed for third_party/libwinui." }
}

function Compress-EmbeddedDll {
    param(
        [string]$SourceDll,
        [string]$DestPath
    )
    if (-not (Get-TypeData -TypeName "ShellThumbsLzms" -ErrorAction SilentlyContinue) -and -not ("ShellThumbsLzms" -as [type])) {
        Add-Type -TypeDefinition @"
using System;
using System.IO;
using System.Runtime.InteropServices;

public static class ShellThumbsLzms {
    [DllImport("Cabinet.dll", SetLastError = true)]
    static extern bool CreateCompressor(uint Algorithm, IntPtr AllocationRoutines, out IntPtr CompressorHandle);

    [DllImport("Cabinet.dll", SetLastError = true)]
    static extern bool Compress(IntPtr CompressorHandle, byte[] UncompressedData, UIntPtr UncompressedDataSize,
        byte[] CompressedBuffer, UIntPtr CompressedBufferSize, out UIntPtr CompressedDataSize);

    [DllImport("Cabinet.dll", SetLastError = true)]
    static extern bool CloseCompressor(IntPtr CompressorHandle);

    public static void CompressFile(string srcPath, string dstPath) {
        byte[] src = File.ReadAllBytes(srcPath);
        IntPtr hComp;
        if (!CreateCompressor(5 /* COMPRESS_ALGORITHM_LZMS */, IntPtr.Zero, out hComp))
            throw new InvalidOperationException("CreateCompressor failed: " + Marshal.GetLastWin32Error());
        try {
            UIntPtr needed;
            Compress(hComp, src, (UIntPtr)src.Length, null, UIntPtr.Zero, out needed);
            byte[] dst = new byte[(int)needed];
            UIntPtr written;
            if (!Compress(hComp, src, (UIntPtr)src.Length, dst, needed, out written))
                throw new InvalidOperationException("Compress failed: " + Marshal.GetLastWin32Error());
            using (var fs = File.Create(dstPath))
            using (var bw = new BinaryWriter(fs)) {
                bw.Write(new byte[] { (byte)'S', (byte)'T', (byte)'L', (byte)'Z' });
                bw.Write((uint)src.Length);
                bw.Write(dst, 0, (int)written);
            }
        } finally {
            CloseCompressor(hComp);
        }
    }
}
"@
    }
    $absSrc = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($SourceDll)
    $absDst = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($DestPath)
    [ShellThumbsLzms]::CompressFile($absSrc, $absDst)
}

function Build-AppBinary {
    param(
        [string]$FlavorName,
        [string[]]$Defines,
        [string]$IntermediateDir,
        [string]$OutputExe
    )

    Write-Host "`nBuilding ShellThumbs.exe ($FlavorName)..." -ForegroundColor Yellow
    if (-not (Test-Path $IntermediateDir)) { New-Item -ItemType Directory -Path $IntermediateDir -Force | Out-Null }
    $outParent = Split-Path $OutputExe -Parent
    if ($outParent -and (-not (Test-Path $outParent))) { New-Item -ItemType Directory -Path $outParent -Force | Out-Null }

    $sourceDll = if (Test-Path "release\ShellThumbs.dll") { "release\ShellThumbs.dll" } elseif (Test-Path "x64\Release\ShellThumbs.dll") { "x64\Release\ShellThumbs.dll" } else { $null }
    if (-not $sourceDll) { throw "ShellThumbs.dll not found for embedding." }
    $compressedDll = "$IntermediateDir\ShellThumbs.dll"
    Compress-EmbeddedDll -SourceDll $sourceDll -DestPath $compressedDll
    $origKb = [math]::Round((Get-Item $sourceDll).Length / 1KB, 1)
    $compKb = [math]::Round((Get-Item $compressedDll).Length / 1KB, 1)
    Write-Host "  Compressed embedded DLL: $origKb KB -> $compKb KB (LZMS)" -ForegroundColor DarkGray

    $resFile = "$IntermediateDir\app.res"
    $verComma = if ($Version) { $Version.Replace('.', ',') } else { "1,0,0,0" }
    $verStr = if ($Version) { $Version } else { "1.0.0.0" }
    & rc /nologo /d "APP_VERSION_COMMA=$verComma" /d "APP_VERSION_STR=$verStr" /fo $resFile /i $IntermediateDir /i src\app\resources /i src\assets /i release /i x64\Release /i . src\app\resources\app.rc
    if ($LASTEXITCODE -ne 0) { throw "Resource compilation failed for $FlavorName." }

    $running = Get-Process -Name "ShellThumbs" -ErrorAction SilentlyContinue
    if ($running) {
        Write-Host "  Closing running ShellThumbs process..." -ForegroundColor Yellow
        $running | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 300
    }

    $defArgs = @($Defines | ForEach-Object { "/D$_" })
    $libs = @(
        "third_party/libwinui/build/Release/winui.lib",
        $resFile,
        "d2d1.lib", "dxguid.lib", "dwrite.lib", "user32.lib", "gdi32.lib", "ole32.lib",
        "shell32.lib", "comctl32.lib", "windowscodecs.lib", "d3d11.lib", "dxgi.lib", "dcomp.lib",
        "comdlg32.lib", "prntvpt.lib", "winspool.lib", "dwmapi.lib", "windowsapp.lib",
        "uiautomationcore.lib", "shcore.lib", "shlwapi.lib", "uxtheme.lib", "advapi32.lib",
        "imm32.lib", "wtsapi32.lib", "version.lib", "cabinet.lib"
    )
    if ($Defines -contains "SHELLTHUMBS_ENABLE_UPDATE_CHECK") {
        $libs += @("winhttp.lib", "bcrypt.lib")
    }

    [string[]]$optFlags = if ($Fast) { @("/Od") } else { @("/O1", "/Gy", "/GL") }
    [string[]]$linkOptFlags = if ($Fast) { @() } else { @("/LTCG", "/OPT:REF", "/OPT:ICF", "/INCREMENTAL:NO") }
    & cl /nologo /MP /std:c++latest /EHsc /MD @optFlags /utf-8 @defArgs `
        /I third_party/libwinui/include /I third_party/libwinui/build/cppwinrt_generated `
        /I src/ui /I src/ui/controls /I src/app /I src/app/state /I src/app/services /I src/app/resources /I src/common `
        src/app/main.cpp `
        src/app/WindowUtils.cpp `
        src/app/MainWindow.cpp `
        src/app/state/FormatMeta.cpp `
        src/app/state/AppState.cpp `
        src/app/state/Localization.cpp `
        src/app/services/UpdateChecker.cpp `
        src/app/services/NativeRegistryService.cpp `
        src/app/services/PlatformService.cpp `
        src/ui/pages/FormatsPage.cpp `
        src/ui/pages/SettingsPage.cpp `
        src/ui/pages/CustomizationsPage.cpp `
        src/ui/pages/FileSizePage.cpp `
        src/ui/pages/DiagnosticsPage.cpp `
        src/common/FormatRegistry.cpp `
        @libs `
        "/Fo:$IntermediateDir\" "/Fe:$OutputExe" `
        /link @linkOptFlags /MANIFEST:EMBED /MANIFESTINPUT:src\app\resources\app.manifest

    if ($LASTEXITCODE -ne 0) { throw "Compilation failed for $FlavorName ($OutputExe)." }
    Unblock-File -Path $OutputExe -ErrorAction SilentlyContinue
    Write-Host "  Built $OutputExe" -ForegroundColor Green
}

function Resolve-BuildVersion {
    param([string]$ExplicitVersion)
    if ($ExplicitVersion) { return $ExplicitVersion }
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $gitTag = (& git describe --tags --abbrev=0 --match "v*" 2>$null | Select-Object -First 1)
    } finally {
        $ErrorActionPreference = $prevEap
    }
    if ($LASTEXITCODE -eq 0 -and $gitTag) {
        $clean = $gitTag.Trim().TrimStart('v', 'V').Split('-')[0]
        $parts = @($clean.Split('.') | Where-Object { $_ -match '^\d+$' })
        if ($parts.Count -ge 1) {
            while ($parts.Count -lt 4) { $parts += '0' }
            return ($parts[0..3] -join '.')
        }
    }
    return "1.0.0.0"
}

# --- Execution ---
$Version = Resolve-BuildVersion -ExplicitVersion $Version
Write-Host "Using build version: $Version" -ForegroundColor DarkGray
Import-VsDevEnvironment

if (-not $SkipDll) {
    Build-ShellDll
}

if ($SkipApp) {
    Write-Host "`nSkipping ShellThumbs.exe (-SkipApp)." -ForegroundColor Cyan
    Write-Host "`nBuild completed successfully!" -ForegroundColor Green
    exit 0
}

if (-not (Test-Path "third_party\libwinui\CMakeLists.txt")) {
    throw "third_party/libwinui is missing. Run 'git submodule update --init --recursive' to fetch it."
}

Configure-LibWinUi
Write-Host "`n[libwinui] Building only the winui library..." -ForegroundColor Yellow
$libWinUiJobs = [Math]::Min([Environment]::ProcessorCount, 6)
& cmake --build "third_party/libwinui/build" --config Release --target winui --parallel $libWinUiJobs
if ($LASTEXITCODE -ne 0) { throw "CMake build failed for the libwinui winui target." }

Write-Host "`nBuilding target: $Target" -ForegroundColor Yellow
Build-AppBinary -FlavorName "ShellThumbs Portable (Update Check)" `
    -Defines @("SHELLTHUMBS_APP", "SHELLTHUMBS_ENABLE_UPDATE_CHECK") `
    -IntermediateDir "x64\Release\app_github" `
    -OutputExe "release\ShellThumbs.exe"

if ($Target -eq "installer" -or $Target -eq "all") {
    $iscc = Get-Command iscc.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
    if (-not $iscc) {
        $iscc = @(
            "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
            "${env:ProgramFiles}\Inno Setup 6\ISCC.exe",
            "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
        ) | Where-Object { Test-Path $_ } | Select-Object -First 1
    }
    if ($iscc -and (Test-Path "scripts\installer.iss")) {
        Write-Host "`nBuilding ShellThumbsSetup.exe (Inno Setup)..." -ForegroundColor Yellow
        $verStr = if ($Version) { $Version } else { "1.0.0.0" }
        & $iscc /Q "/DMyAppVersion=$verStr" "scripts\installer.iss"
        if ($LASTEXITCODE -ne 0) { throw "Inno Setup compilation failed for scripts\installer.iss." }
        Write-Host "  Built release\ShellThumbsSetup.exe" -ForegroundColor Green
    } elseif ($Target -eq "installer") {
        throw "Inno Setup 6 (ISCC.exe) not found."
    }
}

Write-Host "`nBuild completed successfully!" -ForegroundColor Green

if ($PurgeAndRestart) {
    Write-Host "`n[Post-Build] Purging thumbnail/icon cache and restarting Explorer..." -ForegroundColor Yellow
    Stop-Process -Name "prevhost" -Force -ErrorAction SilentlyContinue
    Stop-Process -Name "explorer" -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 600
    $expCache = Join-Path $env:LOCALAPPDATA "Microsoft\Windows\Explorer"
    if (Test-Path $expCache) {
        Get-ChildItem -Path $expCache -Filter "thumbcache_*" -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
        Get-ChildItem -Path $expCache -Filter "iconcache_*" -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    }
    if (-not (Get-Process -Name "explorer" -ErrorAction SilentlyContinue)) {
        Start-Process "explorer.exe"
    }
    Write-Host "  Explorer restarted and cache purged." -ForegroundColor Green
}
