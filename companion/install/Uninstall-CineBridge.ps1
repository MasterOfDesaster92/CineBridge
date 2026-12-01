<# Entfernt Aufgabe, Programmdateien und Firewall-Regeln des CineBridge Companion (Konfiguration bleibt erhalten). #>
[CmdletBinding()]
param([string]$InstallDir = (Join-Path $env:LOCALAPPDATA 'Programs\CineBridge'))
$ErrorActionPreference = 'Continue'
Stop-ScheduledTask -TaskName 'CineBridge Companion' -ErrorAction SilentlyContinue
Unregister-ScheduledTask -TaskName 'CineBridge Companion' -Confirm:$false -ErrorAction SilentlyContinue
Get-Process -Name 'CineBridge.Companion' -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
Remove-Item -Recurse -Force $InstallDir -ErrorAction SilentlyContinue
Get-NetFirewallRule -DisplayName 'CineBridge Companion*' -ErrorAction SilentlyContinue | Remove-NetFirewallRule -ErrorAction SilentlyContinue
Write-Host "Entfernt. Die Konfiguration unter $env:APPDATA\CineBridge wurde nicht gelöscht."
