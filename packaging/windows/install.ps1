# Installs Kairos from this folder to %ProgramFiles%\Kairos and adds its bin
# folder to the system PATH. Run install.cmd, or this script as administrator.
# To remove Kairos: %ProgramFiles%\Kairos\uninstall.ps1
param(
    [switch]$Elevated,  # set when the script starts itself as administrator
    [switch]$Pause      # set by install.cmd: keep the window open at the end
)
$ErrorActionPreference = 'Stop'

# Administrator rights: for Program Files and the system PATH.
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) {
    Write-Host "  Kairos needs administrator rights to install. Asking Windows..."
    Start-Process powershell -Verb RunAs -Wait -ArgumentList @(
        '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", '-Elevated')
    exit
}

function Row($label, $text, $color = 'Gray') {
    Write-Host ('  {0,-10}  ' -f $label) -NoNewline
    Write-Host $text -ForegroundColor $color
}

$src = $PSScriptRoot
$dst = Join-Path $env:ProgramFiles 'Kairos'
$bin = Join-Path $dst 'bin'

Write-Host ''
Write-Host '  Kairos installer' -ForegroundColor Magenta
Write-Host '  --------------------------------------------'
if (-not (Test-Path (Join-Path $src 'bin\kairos.exe'))) {
    Row 'Error' 'bin\kairos.exe is not in this folder: extract the whole zip first' Red
    exit 1
}

# Copy the files. An old version is replaced.
New-Item -ItemType Directory -Force -Path $dst | Out-Null
foreach ($item in 'bin', 'include', 'lib', 'integrations', 'README.md', 'LICENSE', 'uninstall.ps1') {
    $from = Join-Path $src $item
    if (Test-Path $from) { Copy-Item $from -Destination $dst -Recurse -Force }
}
Row 'Installed' $dst Green

# The system PATH, read from the registry without expanding %VARS%, so the
# entries stay as they are.
$key = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
$path = (Get-Item $key).GetValue('Path', '', 'DoNotExpandEnvironmentNames')
$parts = $path -split ';' | Where-Object { $_ -ne '' }
if ($parts -contains $bin) {
    Row 'PATH' 'already has the Kairos bin folder'
} else {
    $new = (($parts + $bin) -join ';')
    Set-ItemProperty -Path $key -Name 'Path' -Value $new -Type ExpandString
    Row 'PATH' "added $bin" Green
}

# Tell running programs that the environment changed.
Add-Type -Namespace Win32 -Name Env -MemberDefinition @'
[DllImport("user32.dll", SetLastError = true, CharSet = CharSet.Auto)]
public static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint Msg, UIntPtr wParam, string lParam,
    uint fuFlags, uint uTimeout, out UIntPtr lpdwResult);
'@
$result = [UIntPtr]::Zero
[Win32.Env]::SendMessageTimeout([IntPtr]0xffff, 0x1A, [UIntPtr]::Zero, 'Environment', 2, 5000, [ref]$result) | Out-Null

Write-Host ''
Row 'Next' 'open a new terminal as administrator, then run:' Magenta
Row '' 'kairos status'
Row '' 'kairos calibrate -- llama-bench -m <model.gguf> -ngl 99 -p 0 -n 256 -r 3'
Write-Host ''

# The administrator window closes at the end: keep it open to read it.
if ($Elevated -or $Pause) { Read-Host '  Press Enter to close' | Out-Null }
