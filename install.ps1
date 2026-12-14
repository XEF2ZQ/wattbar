# Start wattbar at every login (current user only, no administrator rights) and start it now.
#
#   powershell -ExecutionPolicy Bypass -File install.ps1             show each report from the battery driver
#   powershell -ExecutionPolicy Bypass -File install.ps1 -Mode 1     read and show every 1 s
#   powershell -ExecutionPolicy Bypass -File install.ps1 -Mode avg   read every 1 s, show 4 s averages
#   powershell -ExecutionPolicy Bypass -File install.ps1 -Uninstall  close it and remove it from startup
#
# The only thing it changes is one registry value:
#   HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run\wattbar
param(
    [ValidatePattern('^(avg|[0-9]+)?$')][string]$Mode = '',
    [switch]$Uninstall
)

$exe = Join-Path $PSScriptRoot 'wattbar.exe'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
if (-not (Test-Path $exe)) { throw 'wattbar.exe is missing. Run build.cmd first.' }

# Close a running copy, so that the new mode takes effect.
& $exe quit
for ($i = 0; (Get-Process wattbar -ErrorAction SilentlyContinue) -and $i -lt 50; $i++) { Start-Sleep -Milliseconds 100 }
if (Get-Process wattbar -ErrorAction SilentlyContinue) { throw 'The running wattbar did not close within 5 seconds.' }

if ($Uninstall) {
    Remove-ItemProperty -Path $run -Name wattbar -ErrorAction SilentlyContinue
    'wattbar is closed and will not start at login any more. You can delete this folder.'
    return
}

$cmd = "`"$exe`""
if ($Mode) { $cmd += " $Mode" }
Set-ItemProperty -Path $run -Name wattbar -Value $cmd
if ($Mode) { Start-Process $exe -ArgumentList $Mode } else { Start-Process $exe }
"starts at login as: " + (Get-ItemProperty -Path $run -Name wattbar).wattbar
"running now:        " + [bool](Get-Process wattbar -ErrorAction SilentlyContinue)
