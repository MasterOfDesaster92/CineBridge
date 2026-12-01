<#
.SYNOPSIS
  Installiert den CineBridge Companion für den angemeldeten Benutzer (Autostart + Neustart bei Absturz).

.DESCRIPTION
  - kopiert CineBridge.Companion.exe nach %LOCALAPPDATA%\Programs\CineBridge
  - legt die Aufgabe "CineBridge Companion" an: Start bei Anmeldung, Neustart innerhalb 1 min, falls er nicht läuft
  - optional: Firewall-Regel für den WebSocket-Port (braucht Administratorrechte)
  Der Companion läuft bewusst in der Benutzersitzung (kein Dienst), weil er MPC-HC und die Anzeige sieht.

.EXAMPLE
  .\Install-CineBridge.ps1 -ExePath .\CineBridge.Companion.exe -OpenFirewall
#>
[CmdletBinding()]
param(
    [string]$ExePath = (Join-Path $PSScriptRoot 'CineBridge.Companion.exe'),
    [string]$InstallDir = (Join-Path $env:LOCALAPPDATA 'Programs\CineBridge'),
    [int]$Port = 8765,
    [switch]$OpenFirewall
)
$ErrorActionPreference = 'Stop'
$taskName = 'CineBridge Companion'

if (-not (Test-Path $ExePath)) { throw "Datei nicht gefunden: $ExePath" }

# Laufende Instanz beenden, damit die Datei ersetzt werden kann.
# Vorhandene Aufgabe vorher abschalten, sonst startet der Minuten-Auslöser die alte Datei während des Kopierens.
if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) {
    Disable-ScheduledTask -TaskName $taskName | Out-Null
}
Get-Process -Name 'CineBridge.Companion' -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500

New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null
$target = Join-Path $InstallDir 'CineBridge.Companion.exe'
Copy-Item -Force $ExePath $target

$user = "$env:USERDOMAIN\$env:USERNAME"
$action = New-ScheduledTaskAction -Execute $target
# Zwei Auslöser: bei Anmeldung und zusätzlich jede Minute. "Neustart bei Fehler" der Aufgabenplanung greift nicht,
# wenn der Prozess abstürzt oder beendet wird; der Minuten-Auslöser startet ihn dann neu.
# Läuft er noch, verhindert IgnoreNew eine zweite Instanz.
$triggers = @(
    (New-ScheduledTaskTrigger -AtLogOn -User $user),
    (New-ScheduledTaskTrigger -Once -At (Get-Date) -RepetitionInterval (New-TimeSpan -Minutes 1))
)
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew -StartWhenAvailable
$principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $triggers -Settings $settings `
    -Principal $principal -Force | Out-Null

if ($OpenFirewall) {
    $rule = 'CineBridge Companion'
    Get-NetFirewallRule -DisplayName $rule -ErrorAction SilentlyContinue | Remove-NetFirewallRule
    New-NetFirewallRule -DisplayName $rule -Direction Inbound -Protocol TCP -LocalPort $Port `
        -Profile Private,Domain -Action Allow | Out-Null
    # mDNS (UDP 5353) für die automatische Erkennung in Home Assistant
    New-NetFirewallRule -DisplayName "$rule mDNS" -Direction Inbound -Protocol UDP -LocalPort 5353 `
        -Profile Private,Domain -Action Allow | Out-Null
}

Start-ScheduledTask -TaskName $taskName
Write-Host "Installiert nach $InstallDir und gestartet."
Write-Host "Token und Port: $env:APPDATA\CineBridge\config.json (oder Tray-Symbol > 'Token kopieren')"
if (-not $OpenFirewall) {
    Write-Host "Hinweis: Ohne Firewall-Regel erreicht Home Assistant den Port $Port evtl. nicht. Mit -OpenFirewall (als Administrator) anlegen."
}
