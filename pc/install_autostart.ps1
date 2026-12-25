<#
Starts the companion when you sign in and brings it back if it stops. Per user, no administrator rights.
  .\install_autostart.ps1              register
  .\install_autostart.ps1 -Uninstall   stop and remove
#>
param([switch]$Uninstall)

$ErrorActionPreference = 'Stop'
$name = 'Desk deck companion'

if ($Uninstall) {
    if (Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue) {
        Stop-ScheduledTask -TaskName $name
        Unregister-ScheduledTask -TaskName $name -Confirm:$false
    }
    return
}

$python = Join-Path $PSScriptRoot '.venv\Scripts\pythonw.exe'
if (-not (Test-Path $python)) { throw "Missing $python. Run 'uv sync' in this folder first." }
$user = [System.Security.Principal.WindowsIdentity]::GetCurrent().Name

# pythonw has no window or console, so the task runs it directly and can watch it.
$action = New-ScheduledTaskAction -Execute $python -WorkingDirectory $PSScriptRoot `
    -Argument ('"{0}"' -f (Join-Path $PSScriptRoot 'app.py'))
$trigger = New-ScheduledTaskTrigger -AtLogOn -User $user
# Restart-on-failure misses a program that started and exited later, so the logon
# trigger also repeats. A running companion is left alone (IgnoreNew). Only a
# -Once trigger can build a repetition; leaving out the duration means forever.
$trigger.Repetition = (New-ScheduledTaskTrigger -Once -At (Get-Date) `
        -RepetitionInterval (New-TimeSpan -Minutes 5)).Repetition
$principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
# Priority 7 is below normal. Waking the computer is off unless asked for.
$settings = New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew -Priority 7 `
    -ExecutionTimeLimit ([TimeSpan]::Zero) -RestartCount 10 `
    -RestartInterval (New-TimeSpan -Minutes 1) -AllowStartIfOnBatteries `
    -DontStopIfGoingOnBatteries

Register-ScheduledTask -TaskName $name -Action $action -Trigger $trigger `
    -Principal $principal -Settings $settings -Force | Out-Null
Start-ScheduledTask -TaskName $name
"Registered and started '$name'. The 5-minute check begins at your next sign-in."
