$candidates = @(
    (Join-Path $PSScriptRoot "ShellThumbs.exe"),
    (Join-Path (Split-Path $PSScriptRoot -Parent) "release\ShellThumbs.exe")
)
$exe = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if ($exe) {
    $proc = Start-Process -FilePath $exe -ArgumentList "--uninstall", "--quiet" -Wait -PassThru
    if ($proc.ExitCode -ne 0) {
        Write-Error "ShellThumbs uninstall exited with code $($proc.ExitCode)."
        exit $proc.ExitCode
    }
    Write-Host "ShellThumbs extensions uninstalled successfully."
} else {
    Write-Error "ShellThumbs.exe not found in $PSScriptRoot or release\."
    exit 1
}
