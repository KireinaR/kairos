# Removes Kairos: the %ProgramFiles%\Kairos folder and its PATH entry.
# The calibration in %ProgramData%\kairos stays; delete it to remove it too.
param([switch]$Elevated)  # set when the script starts itself as administrator
$ErrorActionPreference = 'Stop'

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) {
    Start-Process powershell -Verb RunAs -Wait -ArgumentList @(
        '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", '-Elevated')
    exit
}

function Row($label, $text, $color = 'Gray') {
    Write-Host ('  {0,-10}  ' -f $label) -NoNewline
    Write-Host $text -ForegroundColor $color
}

$dst = Join-Path $env:ProgramFiles 'Kairos'
$bin = Join-Path $dst 'bin'

Write-Host ''
Write-Host '  Kairos uninstaller' -ForegroundColor Magenta
Write-Host '  --------------------------------------------'

# A locked clock is reset first, so it does not stay after Kairos is gone.
$exe = Join-Path $bin 'kairos.exe'
if (Test-Path $exe) { & $exe reset | Out-Null }

$key = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
$path = (Get-Item $key).GetValue('Path', '', 'DoNotExpandEnvironmentNames')
$parts = $path -split ';' | Where-Object { $_ -ne '' }
if ($parts -contains $bin) {
    Set-ItemProperty -Path $key -Name 'Path' -Value (($parts | Where-Object { $_ -ne $bin }) -join ';') -Type ExpandString
    Row 'PATH' "removed $bin" Green
}

# This script is in the folder that it removes: remove the folder after it ends.
Start-Process cmd -WindowStyle Hidden -ArgumentList "/c timeout /t 2 >nul & rmdir /s /q `"$dst`""
Row 'Removed' $dst Green
Row 'Kept' "$env:ProgramData\kairos (the calibration)"
Write-Host ''

# The administrator window closes at the end: keep it open to read it.
if ($Elevated) { Read-Host '  Press Enter to close' | Out-Null }
