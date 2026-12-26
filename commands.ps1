<#
Everything for setting up and running kekcd. In this folder:

  .\kekcd setup          install what is needed and build the board's program
  .\kekcd flash [COM5]   put that program on the board
  .\kekcd start          run the PC program now; it starts again if it crashes
  .\kekcd stop           stop it until the next  .\kekcd start
  .\kekcd autostart on   also run it at every sign-in;  off  ends that
  .\kekcd restart        stop and start it, such as after changing config.toml
  .\kekcd check          say what config.toml means, or what is wrong in it
  .\kekcd log            show the last lines of the PC program's log
  .\kekcd report         report a bug on GitHub; shows what it fills in first
  .\kekcd idea           ask for something new on GitHub
  .\kekcd test           run the tests of both programs and draw every screen
  .\kekcd remove         stop it and take its task out of Windows
#>
param([string]$Command = 'help', [string]$Option = '', [string]$Board = 'E32R28T')

$ErrorActionPreference = 'Stop'
$pc = Join-Path $PSScriptRoot 'pc'
$firmware = Join-Path $PSScriptRoot 'firmware'
$pcPython = Join-Path $pc '.venv\Scripts\python.exe'
$firmwarePython = Join-Path $firmware '.venv\Scripts\python.exe'
# The project's old name. Installed copies are found by it, so it stays.
$task = 'Desk deck companion'
$issues = 'https://github.com/dominic-salas/kekcd/issues/new'

function Invoke-Step([string]$Folder, [string]$Program, [string[]]$Arguments) {
    Push-Location $Folder
    try { & $Program @Arguments } finally { Pop-Location }
    if ($LASTEXITCODE) { throw "That did not work: $Program $Arguments" }
}

function Assert-Setup {
    if (-not ((Test-Path $pcPython) -and (Test-Path $firmwarePython))) {
        throw 'Run  .\kekcd setup  first.'
    }
}

function Get-Companion { Get-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue }

# True until the program itself has gone, which is a little later than its task.
function Test-Running {
    $mutex = $null
    $found = [Threading.Mutex]::TryOpenExisting('Local\DeskDeckCompanion', [ref]$mutex)
    if ($mutex) { $mutex.Dispose() }
    $companion = Get-Companion
    return $found -or [bool]($companion -and $companion.State -eq 'Running')
}

function Stop-Companion {
    if (-not (Get-Companion)) { return }
    Disable-ScheduledTask -TaskName $task | Out-Null
    Stop-ScheduledTask -TaskName $task
    for ($i = 0; $i -lt 60 -and (Test-Running); $i++) { Start-Sleep -Milliseconds 250 }
    if (Test-Running) { throw 'The PC program does not stop. End pythonw in Task Manager.' }
}

function Test-AtSignIn {
    $companion = Get-Companion
    return [bool]($companion -and @($companion.Triggers | Where-Object { $_ }).Count)
}

# A task of this user, without administrator rights. keep.py brings the program back if it dies.
function Register-Companion([bool]$AtSignIn) {
    $user = [System.Security.Principal.WindowsIdentity]::GetCurrent().Name
    $parts = @{
        # pythonw has no window or console.
        Action    = New-ScheduledTaskAction -WorkingDirectory $pc -Argument ('"{0}"' -f (Join-Path $pc 'keep.py')) `
            -Execute (Join-Path $pc '.venv\Scripts\pythonw.exe')
        Principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
        # Priority 7 is below normal.
        Settings  = New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew -Priority 7 `
            -ExecutionTimeLimit ([TimeSpan]::Zero) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
    }
    if ($AtSignIn) { $parts.Trigger = New-ScheduledTaskTrigger -AtLogOn -User $user }
    Register-ScheduledTask -TaskName $task @parts -Force | Out-Null
}

function Start-Companion([bool]$AtSignIn = (Test-AtSignIn)) {
    Register-Companion $AtSignIn
    Start-ScheduledTask -TaskName $task
}

switch ($Command) {
    'setup' {
        if (-not (Get-Command uv -ErrorAction SilentlyContinue)) {
            throw "uv is missing. Run  winget install astral-sh.uv  then open a new terminal and try again."
        }
        $config = Join-Path $PSScriptRoot 'config.toml'
        if (-not (Test-Path $config)) {
            Copy-Item (Join-Path $PSScriptRoot 'config.example.toml') $config
        }
        Invoke-Step $pc 'uv' @('sync', '--frozen')
        if (-not (Test-Path $firmwarePython)) {
            Invoke-Step $firmware 'uv' @('venv', '--python', '3.13', '.venv')
        }
        Invoke-Step $firmware 'uv' @('pip', 'install', '--python', $firmwarePython, '-r', 'requirements.txt')
        Invoke-Step $firmware $firmwarePython @('tools/gen_assets.py')
        'Building the board program. The first time downloads about 2 GB and takes several minutes.'
        Invoke-Step $firmware $firmwarePython @('tools/pio.py', 'run', '-e', $Board)
        'Done. Plug the board in and run  .\kekcd flash'
    }
    'flash' {
        Assert-Setup
        $was = Test-Running
        Stop-Companion
        $arguments = @('tools/pio.py', 'run', '-e', $Board, '-t', 'upload')
        if ($Option) { $arguments += @('--upload-port', $Option) }
        try {
            Invoke-Step $firmware $firmwarePython @('tools/gen_assets.py')
            Invoke-Step $firmware $firmwarePython $arguments
        } finally {
            if ($was) { Start-Companion }
        }
        if (-not $was) { 'Done. Now run  .\kekcd start' }
    }
    'start' {
        Assert-Setup
        if (Test-Running) { 'It is already running.'; break }
        Start-Companion
        'Started. To have it start when you sign in:  .\kekcd autostart on'
    }
    'stop' { Stop-Companion }
    'restart' {
        Assert-Setup
        if (-not (Get-Companion)) {
            throw 'It is not set up to run yet. Use  .\kekcd start'
        }
        Stop-Companion
        Start-Companion
    }
    'autostart' {
        Assert-Setup
        if ($Option -notin 'on', 'off') { throw 'Use  .\kekcd autostart on  or  .\kekcd autostart off' }
        $was = Test-Running
        Stop-Companion
        if ($was) { Start-Companion ($Option -eq 'on') } else { Register-Companion ($Option -eq 'on') }
        "Starting at sign-in is $Option."
    }
    'remove' {
        Stop-Companion
        if (Get-Companion) { Unregister-ScheduledTask -TaskName $task -Confirm:$false }
    }
    'check' {
        Assert-Setup
        Invoke-Step $pc $pcPython @('app.py', '--check')
        if (Test-Running) { 'The PC program is running.' } else { 'The PC program is not running.' }
    }
    'log' {
        $log = Join-Path $PSScriptRoot 'data\companion.log'
        if (Test-Path $log) { Get-Content $log -Tail 40 } else { 'There is no log yet.' }
    }
    'report' {
        # Versions only: never settings, the log or anything else that could be private.
        $version = (Select-String -Path (Join-Path $pc 'pyproject.toml') -Pattern '^version = "(.+)"').Matches[0].Groups[1].Value
        $setup = "kekcd $version`nWindows $([Environment]::OSVersion.Version)"
        'This goes into the form on GitHub, and nothing else:'
        ''
        $setup
        ''
        'You can change it there. Nothing is posted until you press the button on that page.'
        if ((Read-Host 'Open the form in your browser? (y/n)') -eq 'y') {
            Start-Process "${issues}?template=bug_report.yml&setup=$([uri]::EscapeDataString($setup))"
        }
    }
    'idea' { Start-Process "${issues}?template=idea.yml" }
    'test' {
        Assert-Setup
        Invoke-Step $pc $pcPython @('-m', 'pytest', '-q')
        Invoke-Step $firmware $firmwarePython @('tools/gen_assets.py')
        Invoke-Step $firmware $firmwarePython @('tools/host.py', 'all')
        'The screens are in firmware\screenshots.'
    }
    default { Get-Help $PSCommandPath | Out-Null; (Get-Content $PSCommandPath -TotalCount 16)[1..14] }
}
