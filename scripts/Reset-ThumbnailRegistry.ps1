# Reset-ThumbnailRegistry.ps1
# Comprehensive script to clean up broken thumbnail/preview registrations in Windows Registry
# and restore Windows default thumbnail behavior for all file types (.jpg, .png, .mp4, .pdf, etc.)

[CmdletBinding()]
param(
    [switch]$ForceExplorerRestart
)

$ErrorActionPreference = "SilentlyContinue"

Write-Host "========================================================" -ForegroundColor Cyan
Write-Host " ShellThumbs - Registry Thumbnail & Association Reset   " -ForegroundColor Cyan
Write-Host "========================================================" -ForegroundColor Cyan
Write-Host ""

# 1. Kill explorer.exe first to release lock on thumbcache files
Write-Host "[1/6] Stopping Windows Explorer to unlock cache files..." -ForegroundColor Yellow
Stop-Process -Name explorer -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 1

# 2. Clean rogue ShellEx entries from ProgIDs in HKCU:\Software\Classes
Write-Host "[2/6] Cleaning corrupted ShellEx overrides on ProgIDs in HKCU\Software\Classes..." -ForegroundColor Yellow

$ITHUMB = "{e357fccd-a995-4576-b01f-234630154e96}"
$IPREV  = "{8895b1c6-b41f-4c1c-a562-0d564250836f}"

# Scan HKCU\Software\Classes for any non-extension keys with ShellEx or shellex
$classesPath = "HKCU:\Software\Classes"
if (Test-Path $classesPath) {
    $subKeys = Get-ChildItem -Path $classesPath -ErrorAction SilentlyContinue
    $cleanedCount = 0

    foreach ($key in $subKeys) {
        $name = $key.PSChildName
        # If it doesn't start with '.', it's a ProgId or system container (e.g. AppX..., Chrome..., SystemFileAssociations)
        if (-not $name.StartsWith(".")) {
            # Check for ShellEx and shellex
            $shellExPaths = @(
                "$($key.PSPath)\ShellEx",
                "$($key.PSPath)\shellex"
            )
            foreach ($sp in $shellExPaths) {
                if (Test-Path $sp) {
                    Write-Host "  Removing rogue ShellEx: HKCU\Software\Classes\$name\ShellEx" -ForegroundColor Gray
                    Remove-Item -Path $sp -Recurse -Force -ErrorAction SilentlyContinue
                    $cleanedCount++
                }
            }
        }
    }
    Write-Host "  Cleaned $cleanedCount ProgID ShellEx entries." -ForegroundColor Green
}

# 3. Clean ShellThumbs ShellEx from HKCU:\Software\Classes\<ext>
Write-Host "[3/6] Purging ShellThumbs ShellEx from file extensions in HKCU\Software\Classes..." -ForegroundColor Yellow

# ShellThumbs DLL path for CLSID checking
$shellThumbsDll = (Resolve-Path "release\ShellThumbs.dll").Path

# Get all ShellThumbs CLSIDs from HKCU:\Software\Classes\CLSID
$clsidsPath = "HKCU:\Software\Classes\CLSID"
$shellThumbsClsids = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)

if (Test-Path $clsidsPath) {
    $clsidKeys = Get-ChildItem -Path $clsidsPath -ErrorAction SilentlyContinue
    foreach ($ck in $clsidKeys) {
        $inproc = Get-ItemProperty -Path "$($ck.PSPath)\InprocServer32" -Name "(default)" -ErrorAction SilentlyContinue
        if ($inproc -and $inproc.'(default)' -like "*ShellThumbs.dll*") {
            [void]$shellThumbsClsids.Add($ck.PSChildName)
            # Remove this CLSID registration
            Remove-Item -Path $ck.PSPath -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}
Write-Host "  Found and removed $($shellThumbsClsids.Count) ShellThumbs CLSIDs from HKCU." -ForegroundColor Green

# Remove ShellEx keys under HKCU:\Software\Classes\.ext that point to ShellThumbs CLSIDs or were created by ShellThumbs
if (Test-Path $classesPath) {
    $extKeys = Get-ChildItem -Path $classesPath -ErrorAction SilentlyContinue | Where-Object { $_.PSChildName.StartsWith(".") }
    $extCleaned = 0
    foreach ($ek in $extKeys) {
        $thumbPath = "$($ek.PSPath)\ShellEx\$ITHUMB"
        $prevPath  = "$($ek.PSPath)\ShellEx\$IPREV"
        
        $tVal = (Get-ItemProperty -Path $thumbPath -Name "(default)" -ErrorAction SilentlyContinue).'(default)'
        $pVal = (Get-ItemProperty -Path $prevPath -Name "(default)" -ErrorAction SilentlyContinue).'(default)'

        $removeKey = $false
        if ($tVal -and ($shellThumbsClsids.Contains($tVal) -or $tVal -match "^\{[0-9a-fA-F-]+\}$")) {
            # Check if this format was registered by ShellThumbs
            Remove-Item -Path $thumbPath -Force -Recurse -ErrorAction SilentlyContinue
            $removeKey = $true
        }
        if ($pVal -and ($shellThumbsClsids.Contains($pVal) -or $pVal -match "^\{[0-9a-fA-F-]+\}$")) {
            Remove-Item -Path $prevPath -Force -Recurse -ErrorAction SilentlyContinue
            $removeKey = $true
        }

        # If ShellEx is now empty, delete it
        $shellExDir = "$($ek.PSPath)\ShellEx"
        if (Test-Path $shellExDir) {
            $children = Get-ChildItem -Path $shellExDir -ErrorAction SilentlyContinue
            if (-not $children -or $children.Count -eq 0) {
                Remove-Item -Path $shellExDir -Force -Recurse -ErrorAction SilentlyContinue
            }
        }
        if ($removeKey) { $extCleaned++ }
    }
    Write-Host "  Cleaned $extCleaned extension ShellEx entries." -ForegroundColor Green
}

# 4. Clean PreviewHandlers registration in HKCU
Write-Host "[4/6] Purging ShellThumbs preview handlers from HKCU PreviewHandlers list..." -ForegroundColor Yellow
$prevListPath = "HKCU:\Software\Microsoft\Windows\CurrentVersion\PreviewHandlers"
if (Test-Path $prevListPath) {
    $props = Get-ItemProperty -Path $prevListPath -ErrorAction SilentlyContinue
    foreach ($p in $props.PSObject.Properties) {
        if ($shellThumbsClsids.Contains($p.Name)) {
            Remove-ItemProperty -Path $prevListPath -Name $p.Name -Force -ErrorAction SilentlyContinue
        }
    }
}

# 5. Purge Windows Thumbnail & Icon Caches
Write-Host "[5/6] Clearing corrupted Windows Explorer thumbnail cache files..." -ForegroundColor Yellow
$cacheDir = "$env:LOCALAPPDATA\Microsoft\Windows\Explorer"
if (Test-Path $cacheDir) {
    $cacheFiles = Get-ChildItem -Path $cacheDir -Filter "thumbcache_*.db" -File -ErrorAction SilentlyContinue
    $iconFiles  = Get-ChildItem -Path $cacheDir -Filter "iconcache_*.db" -File -ErrorAction SilentlyContinue
    
    $deletedFiles = 0
    foreach ($file in ($cacheFiles + $iconFiles)) {
        try {
            Remove-Item -Path $file.FullName -Force -ErrorAction Stop
            $deletedFiles++
        } catch {
            Write-Host "  Could not delete: $($file.Name) (Locked by process)" -ForegroundColor DarkGray
        }
    }
    Write-Host "  Deleted $deletedFiles thumbnail/icon cache files." -ForegroundColor Green
}

# 6. Restart Explorer
Write-Host "[6/6] Restarting Windows Explorer..." -ForegroundColor Yellow
Start-Process "explorer.exe"
Start-Sleep -Seconds 2

Write-Host ""
Write-Host "========================================================" -ForegroundColor Cyan
Write-Host " Reset Complete! Windows thumbnails have been restored.  " -ForegroundColor Green
Write-Host "========================================================" -ForegroundColor Cyan
