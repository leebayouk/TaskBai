#Requires -RunAsAdministrator
$ErrorActionPreference = "Stop"
$KeyPath = "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\taskmgr.exe"
if (Test-Path $KeyPath) {
    $props = Get-ItemProperty -Path $KeyPath -ErrorAction SilentlyContinue
    if ($null -ne $props -and $null -ne $props.Debugger) {
        Remove-ItemProperty -Path $KeyPath -Name "Debugger" -Force
        Write-Host "Removed IFEO Debugger override for taskmgr.exe." -ForegroundColor Green
    }
    $remaining = (Get-Item -Path $KeyPath).Property
    $subkeys = Get-ChildItem -Path $KeyPath -ErrorAction SilentlyContinue
    if ($remaining.Count -eq 0 -and $subkeys.Count -eq 0) {
        Remove-Item -Path $KeyPath -Force
    }
} else {
    Write-Host "Stock Windows Task Manager is already active." -ForegroundColor Green
}
